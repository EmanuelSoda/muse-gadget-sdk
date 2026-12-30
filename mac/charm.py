# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""The charm on the Mac, connected to your own Muse.

Pairs the Mac with the Muse app as a community gadget (the Linux client's own
pairing, over CoreBluetooth), then opens the simulator's charm window as that
gadget: hold Talk and your Muse hears it, answers in the window and aloud, and
its own picture is the character. Text typed in the terminal is sent too.

Muse's commands here are the window's own: answer cards, and with Run apps on
in its Settings, small apps in the firmware's sandbox (WebAssembly). Unlike the
Linux client's, none reaches the Mac's files or shell.
"""

from __future__ import annotations

import argparse
import array
import asyncio
import base64
import colorsys
import concurrent.futures
import contextlib
import email.utils
import getpass
import io
import json
import logging
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
import types
import typing
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
STATE = Path.home() / "Library/Application Support/Muse Charm"
LOG = Path.home() / "Library/Logs/Muse Charm.log"
os.environ.setdefault("MUSEGADGET_STATE_DIR", str(STATE))
sys.path[:0] = [str(REPO / "linux/src"), str(HERE)]

import board_clips  # noqa: E402
from musegadget import service, __version__, config, identity, muse_api, pair, server_hosts, tls  # noqa: E402
from musegadget.ble_framing import CHUNK_STAGGER_S, MAX_PACKET_BYTES  # noqa: E402
from musegadget.ble_setup import BluetoothUnavailable  # noqa: E402
from musegadget.link_client import DeviceDescription, LinkSession, Outcome  # noqa: E402
from musegadget.muse_turn import MuseTurn  # noqa: E402
from musegadget.service import Service, send_and_wait  # noqa: E402
from musegadget.noise import Header  # noqa: E402
from musegadget.streaming import HTTPStatusError  # noqa: E402
from musegadget.voice_audio import LiveAudio  # noqa: E402
from musegadget.voice_call import (  # noqa: E402
    TRANSPORT_READY_TIMEOUT_S, TranscriptDone, VoiceCall, pcm_rms)

log = logging.getLogger("charm")
service.BACKOFF_MAX_S = 10.0   # someone is looking at the window: not a minute between tries

TOKEN_PAGE = "https://gadgets.muse.ai/settings/sdk-tokens"
PANEL = 466
ANSWER_WAIT_S = 1200     # Muse may be writing an app: its first takes many minutes
STILL_AT_IT_S = 60       # then the screen says that Muse is still working
REPLY_SETTLED_S = 1.0    # a finished message is said after this, while Muse works on
PAGE_CHARS = 48          # what the reply page shows at once
CALL_IDLE_S = 60         # a call nobody speaks in ends
CALL_MAX_S = 30 * 60
CALL_APP_ID = "hatch-web"  # as voice-call sends: Muse refuses a call without one
READ_S_PER_CHAR = 0.06   # a page without speech stays this long
TICK_S = 0.05
MAX_PICTURE_BYTES = 8 * 1024 * 1024
LOOK_S = 20               # how often the character is looked at for a change
BOARD_WAIT_S = 600        # for a new look's last video, before a board gets the others without it
BOARD_RETRY_S = 300       # after animations for a board that couldn't be made or saved
LOOK_LATE_S = 3600        # a new look's videos are made by then
CLIP_PX, CLIP_FPS = 400, 24   # the animations' size, as the home shows them, and speed
CARE = r"1( \d{1,4}){3}( [01]){2} \d{1,12}"   # the window's line for the charm's needs (muse_care.h)
CHOICES = {"look": "auto|dark|light", "orientation": "[0-4]"}   # made in the window's Settings, kept for next time
IDENTITY_PATH = "/api/gadget/identity"
# The board's own guide tells Muse about cards and apps; the Mac's charm has the same.
_BOARD_GUIDE = (REPO / "esp32/devices/guides/muse-waveshare-s3-175c-charm.md").read_text(encoding="utf-8")
GUIDE = f"""# Charm preview

A preview of a small round-screen charm (466x466), in a window on the owner's Mac. The owner holds Talk and speaks, or
types; replies show a few words at a time and are read aloud. Keep replies short and plain: no lists, tables or links.

## Answer{_BOARD_GUIDE.partition("## Answer")[2].partition("## Controls")[0]}## Controls

- Hold Space or the character: talk. A click at the top shows the clock and the controls.
- In an app, Esc leaves it, and so does holding Space for 2 seconds. Without one, Esc closes the window.
- Settings: click the top, then the gear. Run apps is there.

## Limits

- Its commands only draw in that window. It can't reach the Mac's files or shell.
"""
APP_GUIDE = REPO / "esp32/components/muse_apps/sdk/MUSE.md"
APP_GUIDE_PATH = "workspace/gadgets/sdk/MUSE.md"   # among the Muse's own files
VM_PART = 8 * 1024
COMMAND_MARGIN_S = 30   # beyond a command's own time, so the firmware's answer comes first


# ---- pairing ---------------------------------------------------------------


def ble_name(node_id: str) -> str:
    """The name the Mac advertises: short enough to go out whole.

    The Muse apps list a gadget by its name: "MuseGadget" or "MG-", then
    anything (linux/tests/test_identity.py). Beside the 128-bit service id
    CoreBluetooth has room for 8 characters of name, so the Linux client's
    MuseGadgetXXXXXX would be cut to MuseGadg and never listed. The apps read
    the node id from get_device_info, not from here.
    """
    return "MG-" + node_id[-5:].upper()


class MacBleServer:
    """ble_server.BleServer's interface, over the Charm Bluetooth helper.

    LaunchServices opens the helper, so macOS asks about Bluetooth for the
    helper itself: a terminal without its own Bluetooth entry would have the
    helper killed. Two pipes carry its lines.
    """

    helper = HERE / "build/Charm Bluetooth.app"
    OPEN_S = 60   # time to answer macOS's own Bluetooth question

    def __init__(self, local_name, on_write, on_disconnect) -> None:
        self._name = ble_name(local_name)
        self._on_write, self._on_disconnect = on_write, on_disconnect
        self._mtu = MAX_PACKET_BYTES + 3
        self._proc = None
        self._ready = threading.Event()
        self._done = threading.Event()
        self._error = ""
        self._phone = False

    def open(self) -> None:
        self._end_earlier()
        self._folder = tempfile.TemporaryDirectory()
        to, back = (os.path.join(self._folder.name, name) for name in ("to", "back"))
        os.mkfifo(to, 0o600)
        os.mkfifo(back, 0o600)
        # Both ways, so neither open waits for the helper to open its end.
        self._out = os.fdopen(os.open(back, os.O_RDWR), "rb", buffering=0)
        self._in = os.fdopen(os.open(to, os.O_RDWR), "wb", buffering=0)
        self._proc = subprocess.Popen(["/usr/bin/open", "-W", "-n", "-g", "--stdin", to, "--stdout", back,
                                       str(self.helper), "--args", self._name])
        threading.Thread(target=self._read, name="ble", daemon=True).start()
        threading.Thread(target=self._watch, name="ble-exit", daemon=True).start()
        if not self._ready.wait(self.OPEN_S) or self._error:
            self._close()
            raise BluetoothUnavailable(self._error or "Bluetooth didn't start in time.")

    def _end_earlier(self) -> None:
        """End a helper an earlier run left behind (one paused with Ctrl-Z, say): it would still advertise, and
        nothing would answer the phone."""
        subprocess.run(["/usr/bin/pkill", "-f", "Charm Bluetooth.app/Contents/MacOS/ble_peripheral"], check=False)

    def _read(self) -> None:
        for line in io.TextIOWrapper(io.BufferedReader(self._out), errors="replace"):
            word, _, rest = line.strip().partition(" ")
            if word == "ready":
                self._ready.set()
            elif word == "mtu":
                self._mtu = int(rest)
            elif word == "rx":
                if not self._phone:
                    self._phone = True
                    print("Your phone is connected. Follow what the Muse app asks.", flush=True)
                self._on_write(bytes.fromhex(rest))
            elif word == "gone":
                self._phone = False
                print("Your phone disconnected.", flush=True)
                self._on_disconnect()
            elif word == "error":
                self._error = rest
                self._ready.set()
                self._done.set()

    def _watch(self) -> None:
        self._proc.wait()
        self._error = self._error or "The Bluetooth helper stopped."
        self._ready.set()
        self._done.set()

    def run(self) -> None:
        self._done.wait()
        self._close()

    def stop(self) -> None:
        self._done.set()

    def mtu(self) -> int:
        return self._mtu

    def send_packets(self, packets) -> None:
        for i, packet in enumerate(packets):
            if i:
                time.sleep(CHUNK_STAGGER_S)
            with contextlib.suppress(OSError, ValueError):   # the helper is gone: setup is ending
                self._in.write(f"tx {packet.hex()}\n".encode())

    def disconnect(self, delay: float) -> None:
        """CoreBluetooth can't end a phone's connection; the app does, on the error it was told."""

    def _close(self) -> None:
        if self._proc and self._proc.poll() is None:
            self._in.write(b"quit\n")
            with contextlib.suppress(subprocess.TimeoutExpired):
                self._proc.wait(5)


def ensure_token() -> None:
    try:
        if config.sdk_token():
            return
    except ValueError:
        print("The saved SDK token isn't valid.")
    print(f"\nPairing needs an SDK token. Make one here, signed in to your Muse account:\n  {TOKEN_PAGE}\n"
          "Paste it below. It isn't shown, and it stays on this Mac.")
    while True:
        token = getpass.getpass("SDK token: ").strip()
        os.environ[config.SDK_TOKEN_ENV] = token
        try:
            valid = bool(config.sdk_token())
        except ValueError:
            valid = False
        finally:
            del os.environ[config.SDK_TOKEN_ENV]
        if valid:
            break
        print("That isn't a whole token (it starts with mgst_). Copy it again.")
    config._make_dir(config.state_dir())
    path = config.state_dir() / config.SDK_TOKEN_FILE
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w") as f:
        f.write(token + "\n")


def pair_if_needed() -> bool:
    state, _ = config.pairing_state()
    if state not in (config.GONE, config.REJECTED, config.INVALID):
        return True
    ensure_token()
    sys.modules["musegadget.ble_server"] = types.SimpleNamespace(BleServer=MacBleServer)

    def on_open(window) -> None:
        print(f"""
Pairing is open for {window.timeout_s // 60} minutes. In the Muse app on your phone:
  1. Settings > Devices > Developer mode: turn on "Allow community devices".
  2. Settings > Devices > + (Add Device), and choose {ble_name(window.ble_name)}
     (it may show under this Mac's name).
  3. Say yes to the community device warning, and pick the Wi-Fi network shown.
""", flush=True)

    result = pair.pair(on_open=on_open)
    if result.outcome in (pair.PairOutcome.PAIRED, pair.PairOutcome.ALREADY_PAIRED):
        print("Paired.")
        return True
    print("Not paired: " + (result.sdk_token_problem or "the time ran out, or setup was stopped."))
    return False


# ---- the window --------------------------------------------------------------


class Window:
    """The simulator, run as this gadget's screen (MUSE_SIM_BRIDGE in its main.c)."""

    def __init__(self, command, folder: Path, env=None) -> None:
        self.command, self.folder, self.env = command, folder, env or {}
        self.proc = None

    async def open(self) -> None:
        env = {**os.environ, "MUSE_SIM_BOARD": "w175", "MUSE_SIM_UI": "charm",
               "MUSE_SIM_BRIDGE": str(self.folder), **self.env}
        self.log = open(self.folder / "window.log", "wb")
        self.proc = await asyncio.create_subprocess_exec(
            *self.command, stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, stderr=self.log, env=env,
            limit=4 * 1024 * 1024)   # a command's answer is one line

    def set(self, **settings) -> None:
        for key, value in settings.items():
            if isinstance(value, bool):
                value = str(value).lower()
            self.send(key, " ".join(str(value).split()).encode()[:1900].decode(errors="ignore"))

    def send(self, key: str, line: str) -> None:
        """One line, whole."""
        if self.proc and self.proc.returncode is None and not self.proc.stdin.is_closing():
            self.proc.stdin.write(f"{key}={line}\n".encode())

    async def events(self):
        while line := await self.proc.stdout.readline():
            word, _, rest = line.decode(errors="replace").strip().partition(" ")
            if word.startswith("@"):
                yield word[1:], rest

    async def close(self) -> None:
        if self.proc and self.proc.returncode is None:
            self.proc.terminate()
            await self.proc.wait()


# ---- the character -----------------------------------------------------------


def picture_path(identity_reply: object, below: bool = False) -> str | None:
    """The Muse's own still from GET /api/gadget/identity, as face_identity_parse() and face_identity_url()
    (esp32/main/mg_face_core.c) choose it. Only a path on the Gadget API is taken.
    below: the next smaller copy, which a board keeps when the first is too large for it; None without one."""
    reply = identity_reply if isinstance(identity_reply, dict) else {}
    result = reply.get("result") if reply.get("ok") is True else None
    avatar = result.get("avatar") if isinstance(result, dict) else None
    image = avatar.get("image") if isinstance(avatar, dict) else None
    if not isinstance(image, dict):
        return None
    for shade in ("dark", "light"):
        url = image.get(shade)
        if isinstance(url, str) and re.fullmatch(r"/api/gadget/[!-~]{1,370}", url):
            break
    else:
        return None
    stills = avatar.get("still_renditions")
    stills = stills if isinstance(stills, dict) else {}
    sizes = [n for n in stills.get("sizes") or [] if type(n) is int and 1 <= n <= 4096]
    if sizes and "jpeg" in (stills.get("formats") or []):
        size = min((n for n in sizes if n >= PANEL), default=max(sizes))
        if below:
            size = max((n for n in sizes if n < size), default=None)
        return f"{url}&size={size}&format=jpeg" if size else None
    return None if below else url


class File(typing.NamedTuple):
    etag: str | None
    modified: float | None
    data: bytes


def http_time(value: str | None) -> float | None:
    try:
        return email.utils.parsedate_to_datetime(value).timestamp()
    except (TypeError, ValueError):
        return None


def clip_paths(identity_reply: dict) -> dict[str, tuple[str, str]]:
    """The Muse's own videos of its character, by the window's name for them, each with ffmpeg's
    crop.
    Only paths on the Gadget API are taken."""
    avatar = identity_reply["result"]["avatar"]
    videos = avatar.get("video_variants")
    videos = videos if isinstance(videos, dict) else {}
    call = avatar.get("call_idle_videos")
    found = {}
    for name, urls in (("idle", videos.get("idle")), ("talk", call), ("work", videos.get("working")),
                       ("wave", videos.get("waking")), ("play", videos.get("making_something")),
                       ("cheer", videos.get("milestone_level_up"))):
        url = urls.get("dark") if isinstance(urls, dict) else None
        if isinstance(url, str) and re.fullmatch(r"/api/gadget/[!-~]{1,370}", url):
            # The call's is tall: its top four fifths, in a square.
            found[name] = url, "crop=iw:min(ih\\,iw*1.35):0:0,pad=ih:ih:(ow-iw)/2" if urls is call else "null"
    return found


def write_clip(video: bytes, crop: str, path: Path, fps: int = CLIP_FPS, edge: int = CLIP_PX) -> int:
    """The video as the raw pictures the window plays; how many. `edge`: as detailed as pictures of that size."""
    import imageio_ffmpeg
    source = path.with_suffix(".mp4")
    source.write_bytes(video)
    subprocess.run(["/usr/bin/nice", imageio_ffmpeg.get_ffmpeg_exe(), "-v", "error", "-nostdin", "-y", "-protocol_whitelist", "file",
                    "-f", "mp4", "-i", str(source), "-t", "12", "-an", "-vf",
                    f"{crop},fps={fps},scale={edge}:{edge}:flags=lanczos,scale={CLIP_PX}:{CLIP_PX}", "-pix_fmt", "rgb565le",
                    "-f", "rawvideo", str(path)], check=True, capture_output=True, timeout=60)
    source.unlink()
    return path.stat().st_size // (CLIP_PX * CLIP_PX * 2)


def accent(theme: object) -> str | None:
    """The Muse's chat color, strong enough to carry white signs."""
    if not isinstance(theme, str) or not re.fullmatch(r"#[0-9a-fA-F]{6}", theme):
        return None
    hue, strength, _ = colorsys.rgb_to_hsv(*(int(theme[i:i + 2], 16) / 255 for i in (1, 3, 5)))
    if strength < 0.05:
        return None   # a gray
    return "".join(f"{round(v * 255):02x}" for v in colorsys.hsv_to_rgb(hue, 0.68, 0.92))


def write_face(picture: bytes, path: Path) -> None:
    """The picture as the panel-sized file the window takes."""
    from PIL import Image
    Image.MAX_IMAGE_PIXELS = 4096 * 4096
    im = Image.open(io.BytesIO(picture)).convert("RGBA")
    box = im.getchannel("A").getbbox()
    im = im.crop(box) if box else im
    scale = PANEL / max(im.size)
    im = im.resize((max(1, round(im.width * scale)), max(1, round(im.height * scale))), Image.LANCZOS)
    face = Image.new("RGB", (PANEL, PANEL))
    face.paste(im, ((PANEL - im.width) // 2, (PANEL - im.height) // 2), im)
    face.save(path, format="PPM")


class Kept:
    """The last look as it came, on this Mac only: the window opens with it while the Muse is asleep or away."""

    def __init__(self) -> None:
        self.folder = config.state_dir() / "look"
        self.clips = {}   # name -> [ETag, crop]
        self.about = {}

    def read(self) -> dict:
        try:
            self.about = json.loads((self.folder / "look.json").read_text())
            self.clips = self.about["clips"]
            return self.about
        except (OSError, ValueError, KeyError, TypeError):
            self.about, self.clips = {}, {}
            return {}

    def _file(self, name: str, data: bytes) -> None:
        self.folder.mkdir(mode=0o700, parents=True, exist_ok=True)
        part = self.folder / f"{name}.part"
        part.write_bytes(data)
        part.replace(self.folder / name)

    def _about(self) -> None:
        self._file("look.json", json.dumps({**self.about, "clips": self.clips}).encode())

    def picture(self, data: bytes, etag: str, modified: float | None, color: str | None) -> None:
        self.forget()   # the last look's videos too
        self._file("picture", data)
        self.about, self.clips = {"etag": etag, "modified": modified, "accent": color}, {}
        self._about()

    def clip(self, name: str, data: bytes, etag: str | None, crop: str) -> None:
        self._file(f"{name}.mp4", data)
        self.clips[name] = [etag, crop]
        self._about()

    def drop(self, name: str) -> None:
        if self.clips.pop(name, None):
            (self.folder / f"{name}.mp4").unlink(missing_ok=True)
            self._about()

    def forget(self) -> None:
        shutil.rmtree(self.folder, ignore_errors=True)


# ---- the reply ---------------------------------------------------------------


def pages(text: str, limit: int = PAGE_CHARS) -> list[str]:
    """The reply in pieces the screen holds, cut after a sentence where one ends near enough."""
    out, line = [], ""
    for word in re.sub(r"[*_`#]+", "", text).split():
        if line and (len(line) + 1 + len(word) > limit or (line[-1] in ".!?" and len(line) > limit // 2)):
            out.append(line)
            line = ""
        line = f"{line} {word}" if line else word
    return out + [line] if line else out


def loudness(wav: bytes) -> list[float]:
    """The voice's level every TICK_S, 0 to 1."""
    with wave.open(io.BytesIO(wav)) as w:
        samples = array.array("h", w.readframes(w.getnframes()))
        step = max(1, int(w.getframerate() * TICK_S) * w.getnchannels())
    levels = []
    for i in range(0, len(samples), step):
        part = samples[i:i + step]
        levels.append((sum(v * v for v in part) / len(part)) ** 0.5)
    top = max(levels, default=0) or 1
    return [min(1.0, v / top) for v in levels]


class Charm(Service):
    """The gadget: a Service whose sessions carry the window's turns."""

    window: Window
    _turn = None
    _call_task = None
    _vm = None
    _sound = True
    _look = None       # the shown picture's ETag
    _look_at = None    # when it was made
    _accent = None
    _clips = 0
    _key = _key_small = None   # a board's names for the picture, and for its smaller copy
    _small = None      # where that is
    _offered = frozenset()     # the videos the account has for a board
    _board_late = 0.0
    _board_seen = _board_done = None   # the animations last seen, and last saved, for a board
    _board_next = 0.0
    _kept = None
    as_device = False  # only what a charm on a real board does (--as-device)
    _told_away = False
    _again = None      # set to connect anew
    _guided = False    # the app guide is among the Muse's files

    def __post_init__(self) -> None:
        super().__post_init__()
        self._shown = {}   # the playing animations: name -> (ETag, file)
        self._past = {}    # the last look's: name -> ETag
        self._past_until = 0.0
        self._videos = {}  # the ones a board plays: name -> the account's own file
        self.vm_requests = {}   # the apps' own, under way: id -> task

    async def serve(self, session, vm, stop) -> Outcome:
        self._vm = vm
        self._again = asyncio.Event()
        running, again = asyncio.ensure_future(session.run(stop)), asyncio.ensure_future(self._again.wait())
        live = asyncio.ensure_future(self._live(session))
        link = "connecting"
        try:
            await asyncio.wait({running, again}, return_when=asyncio.FIRST_COMPLETED)
            outcome = await running if running.done() else Outcome.CLOSED
            link = "offline" if outcome is Outcome.UNREACHABLE else link
            return outcome
        finally:
            for task in (live, again, self._turn, self._call_task):
                if task is not None:
                    task.cancel()
                    await asyncio.gather(task, return_exceptions=True)
            running.cancel()
            await asyncio.gather(running, return_exceptions=True)
            self.window.set(ready=False, link=link, call="unavailable", face="idle", caption="")
            if link == "offline" and not self._told_away:
                self._told_away = True
                print("Your Muse isn't answering; it may be asleep. Open the Muse app on your phone to wake it.", flush=True)

    def connect_again(self) -> None:
        """Run apps went on or off: Muse is told the commands only as a gadget connects."""
        if self._again:
            self._again.set()

    async def _live(self, session) -> None:
        await session.wait_registered(60)
        self._told_away = False
        self.window.set(link="online", call="available", ready=True)
        print("Connected. Hold Space (or Talk) in the window and speak, or type here and press Return.", flush=True)
        while True:
            busy = [t for t in (self._turn, self._call_task) if t is not None and not t.done()]
            if not busy:
                try:
                    await self._character(session)
                except Exception as exc:  # noqa: BLE001 - what's shown stays; talking works without it
                    log.info("character: %s", type(exc).__name__)
                    if self._look is None:
                        print(f"Couldn't get your Muse's picture yet ({type(exc).__name__}).")
                try:
                    await self._for_boards(session)
                except Exception as exc:  # noqa: BLE001 - only a board misses it; tried again later
                    self._board_next = time.monotonic() + BOARD_RETRY_S
                    log.info("board animations: %s: %s", type(exc).__name__, exc)
                try:
                    if "app.run" in self.executor.specs() and not self._guided:
                        self._guided = True   # tried once a run
                        new = await board_clips.save_file(session, APP_GUIDE_PATH, APP_GUIDE.read_bytes())
                        log.info("app guide: %s", "saved" if new else "already there")
                except Exception as exc:  # noqa: BLE001 - Muse says it's missing if it needs it
                    log.info("app guide: %s: %s", type(exc).__name__, exc)
            await asyncio.sleep(LOOK_S)

    async def restore(self) -> bool:
        """Shows the last look again, before the Muse answers. False: none is kept."""
        self._kept = Kept()
        about = self._kept.read()
        try:
            face = self.window.folder / "muse.ppm"
            picture = (self._kept.folder / "picture").read_bytes()
            await asyncio.to_thread(write_face, picture, face)
            self._look, self._look_at, color = about["etag"], about["modified"], about["accent"]
        except (OSError, ValueError, KeyError):
            return False
        self._key = board_clips.picture_key(picture)
        if color:
            self._accent = color
            self.window.set(accent=color)
        self.window.set(avatar_face=face)
        return True

    async def restore_clips(self) -> None:
        async def one(name, etag, crop) -> None:
            try:
                await self._play(name, (self._kept.folder / f"{name}.mp4").read_bytes(), etag, crop)
            except Exception as exc:  # noqa: BLE001 - asked for again once the Muse answers
                log.info("character: kept %s: %s", name, type(exc).__name__)
        await asyncio.gather(*(one(name, *kept) for name, kept in self._kept.clips.items()))

    async def _character(self, session) -> None:
        """Shows the account's character as it is now. Muse has no notice for a change, and its files keep their
        addresses, so each is asked for by its ETag: an unchanged one costs a few bytes."""
        reply = await session.request("GET", IDENTITY_PATH, service="gadget")
        path = picture_path(reply["response"])
        if not path:
            if self._look is None and reply["status"] == 200:
                self._look = ""
                print("Your Muse has no picture to show; the stand-in stays.")
            return
        self._small = picture_path(reply["response"], below=True)
        color = accent(reply["response"]["result"]["avatar"].get("chat_theme_color"))
        if color and color != self._accent:
            self._accent = color
            self.window.set(accent=color)
        original = path.partition("&size=")[0]   # its own date, not a smaller copy's
        look = await self._file(session, original, self._look, body=False)
        if look:
            face = self.window.folder / "muse.ppm"
            picture = await self._file(session, path)
            await asyncio.to_thread(write_face, picture.data, face)
            self._key, self._key_small = board_clips.picture_key(picture.data), None
            self._board_late = time.monotonic() + BOARD_WAIT_S
            print("Your Muse's character has a new look." if self._look else
                  "Your Muse's own picture is the character now.", flush=True)
            log.info("character: a new picture")
            self._look, self._look_at = look.etag or "", look.modified
            if self._kept:
                self._keep(self._kept.picture, picture.data, self._look, self._look_at, self._accent)
            self._past = {name: etag for name, (etag, _) in self._shown.items()}
            self._past_until = time.monotonic() + LOOK_LATE_S
            for name in list(self._shown):   # the last look's
                self._drop(name)
            self.window.set(avatar_face=face)
        clips = clip_paths(reply["response"])
        if self.as_device:   # not even fetched: a board has no use for the rest (_play)
            clips = {name: clip for name, clip in clips.items() if name in board_clips.KINDS}
        self._offered = frozenset(clips) & frozenset(board_clips.KINDS)
        for name in set(self._shown) - set(clips):
            self._drop(name)
        for name, (url, crop) in clips.items():
            try:
                await self._animation(session, name, url, crop)
            except Exception as exc:  # noqa: BLE001 - the still picture moves instead; asked again next time
                log.info("character: %s: %s", name, type(exc).__name__)

    async def _animation(self, session, name: str, url: str, crop: str) -> None:
        shown = self._shown.get(name)
        # A new look's videos come a minute or more after its picture: until then these are the last look's. By their
        # dates, and by their ETags for an older look picked again, whose picture is older than any of them.
        have = shown[0] if shown else self._past.get(name) if time.monotonic() < self._past_until else None
        video = await self._file(session, url, have, newer_than=self._look_at)
        if not video:
            return
        await self._play(name, video.data, video.etag, crop)
        if self._kept:
            self._keep(self._kept.clip, name, video.data, video.etag, crop)
        log.info("character: a new animation, %s", name)

    @staticmethod
    def _keep(write, *what) -> None:
        try:
            write(*what)
        except OSError as exc:   # a full disk: it is only asked for again next time
            log.info("character: not kept: %s", type(exc).__name__)

    async def _play(self, name: str, video: bytes, etag: str | None, crop: str) -> None:
        if self.as_device and name not in board_clips.KINDS:
            return   # a board leaves its processor to the sound: no video while Muse speaks
        shown = self._shown.get(name)
        fps, edge = (board_clips.FPS, board_clips.EDGE) if self.as_device else (CLIP_FPS, CLIP_PX)
        self._clips += 1   # a new file each time: the window still plays the last one
        raw = self.window.folder / f"{name}{self._clips}.rgb565"
        count = await asyncio.to_thread(write_clip, video, crop, raw, fps, edge)
        self.window.set(**{f"clip.{name}": f"{CLIP_PX} {CLIP_PX} {count} {round(1000 / fps)} {raw}"})
        if shown:
            shown[1].unlink(missing_ok=True)
        self._shown[name] = etag, raw
        if name in board_clips.KINDS:
            self._videos[name] = video

    async def _for_boards(self, session) -> None:
        """Saves the animations for a charm on a real board, once the same ones were there at two looks and none is
        missing: a new look's videos come one by one."""
        now = self._key, tuple((name, self._shown[name][0]) for name in board_clips.KINDS if name in self._videos)
        settled, self._board_seen = now == self._board_seen, now
        clock = time.monotonic()
        if (not settled or now == self._board_done or "idle" not in self._videos or clock < self._board_next or
                (self._offered - set(self._videos) and clock < self._board_late)):
            return
        if self._small and not self._key_small:
            self._key_small = board_clips.picture_key((await self._file(session, self._small)).data)
        keys = [key for key in (self._key, self._key_small) if key]
        try:
            packs = await asyncio.to_thread(board_clips.make, keys, dict(self._videos))
        except ValueError as exc:   # these never will: not made again
            self._board_done = now
            log.info("board animations: %s", exc)
            return
        saved = [await board_clips.save(session, path, pack) for path, pack in zip(board_clips.PATHS, packs)]
        self._board_done = now
        log.info("board animations: %s, %d KB", "saved" if any(saved) else "already there", len(packs[0]) // 1024)

    def _drop(self, name: str) -> None:
        self._videos.pop(name, None)
        self.window.set(**{f"clip.{name}": "none"})
        self._shown.pop(name)[1].unlink(missing_ok=True)
        if self._kept:
            self._keep(self._kept.drop, name)

    async def _file(self, session, path: str, etag: str | None = None, body: bool = True,
                    newer_than: float | None = None) -> File | None:
        """The file, or None when it's still the one with this ETag, or is from before `newer_than`. A picture that
        old has no videos on the way (LOOK_LATE_S), so then any will do."""
        headers = [Header("If-None-Match", etag)] if etag else []
        async with session.stream_http("GET", path, service="gadget", headers=headers,
                                       max_buffer_bytes=MAX_PICTURE_BYTES) as stream:
            if stream.status == 304:
                return None
            if stream.status != 200:
                raise ConnectionError(f"HTTP {stream.status}")
            said = {h.key.lower(): h.value for h in stream.headers}
            file = File(said.get("etag"), http_time(said.get("last-modified")), b"")
            now = http_time(said.get("date")) or time.time()
            if newer_than and file.modified and file.modified < newer_than and now - newer_than < LOOK_LATE_S:
                return None
            if etag and file.etag == etag:
                return None
            data = bytearray()
            if body:
                async for chunk in stream:
                    data += chunk
                    if len(data) > MAX_PICTURE_BYTES:
                        raise ValueError("the file is too large")
        return file._replace(data=bytes(data))

    async def run_window(self) -> None:
        """The window's events, until it closes."""
        async for event, rest in self.window.events():
            if event == "talk":
                self._stop_turn()
            elif event == "voice" and rest != "none":
                path, _, loudest = rest.rpartition(" ")
                log.info("talk: heard, loudest %s of 32767", loudest)
                if int(loudest) < 40:
                    self.window.set(face="idle")
                    print("The microphone was silent. Allow it for your terminal app in System Settings > "
                          "Privacy & Security > Microphone, or type here instead.")
                    continue
                wav = Path(path).read_bytes()
                Path(path).unlink()
                self.ask(lambda s: s.send_voice(wav, output_modality=self._modality(), device="mcu-wearable"))
            elif event == "call":
                self._call_button(rest == "1")
            elif event == "sound":
                self._sound = rest == "1"
                log.info("sound: %s", "on" if self._sound else "off")
            elif event == "away":
                log.info("a press while not connected")
            elif event == "care" and re.fullmatch(CARE, rest):
                self._save("care", rest)   # how fed, amused and rested the charm is
            elif event in CHOICES and re.fullmatch(CHOICES[event], rest):
                self._save(f"choice-{event}", rest)
            elif event == "commands":
                self.executor.offer(rest)
            elif event == "result":
                self.executor.answered(rest)
            elif event == "apps":
                with contextlib.suppress(OSError):
                    on = config.state_dir() / "apps-on"
                    on.touch() if rest == "1" else on.unlink(missing_ok=True)
            elif event == "vm":
                number, verb, path, body, headers = rest.split(" ", 4)
                task = asyncio.ensure_future(self._for_app(number, verb, path, json.loads(headers), body))
                self.vm_requests[number] = task
                task.add_done_callback(lambda _, number=number: self.vm_requests.pop(number, None))
            elif event == "vmcancel":
                if rest in self.vm_requests:
                    self.vm_requests[rest].cancel()
            elif event == "error":
                log.info("window: %s", rest)
                print("Window: " + rest)
        self.stop()

    async def _for_app(self, number: str, verb: str, path: str, headers: list, body: str) -> None:
        """A request the app engine makes of the Muse's VM, as a board makes it over its own connection: an app's file,
        its saved state, the chat. The answer goes back in parts; the last says so, whatever happened."""
        def give(status: int, end: bool, data: bytes = b"") -> None:
            self.window.send("vmreply", f"{number} {status} {int(end)} {base64.b64encode(data).decode() or '-'}")
        try:
            session = self._routable()
            if session is None:
                raise ConnectionError("not connected")
            sent = b"" if body == "-" else base64.b64decode(body, validate=True)
            async with session.stream_http(verb, path, sent, headers=[
                    Header(k, v) for k, v in zip(headers[::2], headers[1::2])], max_buffer_bytes=2 * 1024 * 1024) as stream:
                give(stream.status, False)
                async for chunk in stream:
                    for at in range(0, len(chunk), VM_PART):
                        give(0, False, chunk[at:at + VM_PART])
            give(0, True)
        except Exception as exc:  # noqa: BLE001 - the app hears that it failed
            log.info("an app's request: %s", type(exc).__name__)
            give(-1, True)

    @staticmethod
    def _save(name: str, line: str) -> None:
        """Kept for next time, on this Mac only."""
        path = config.state_dir() / name
        try:
            path.with_suffix(".part").write_text(line)
            path.with_suffix(".part").replace(path)
        except OSError as exc:
            log.info("%s: not kept: %s", name, type(exc).__name__)

    def restore_care(self) -> None:
        with contextlib.suppress(OSError, ValueError):
            line = (config.state_dir() / "care").read_text()
            if re.fullmatch(CARE, line):
                self.window.set(care=line)

    def restore_choices(self) -> None:
        for name, allowed in CHOICES.items():
            with contextlib.suppress(OSError, ValueError):
                line = (config.state_dir() / f"choice-{name}").read_text()
                if re.fullmatch(allowed, line):
                    self.window.set(**{name: line})

    def ask_text(self, text: str) -> None:
        self._stop_turn()
        self.ask(lambda s: s.send_chat(text, output_modality=self._modality(), device="mcu-wearable"))

    def _modality(self) -> str:
        return "voice" if self._sound else "text"

    def _stop_turn(self) -> None:
        if self._turn is not None:
            self._turn.cancel()
            self._turn = None

    def ask(self, send) -> None:
        session = self._current
        if session is None or not session.registered.is_set():
            self.window.set(face="idle")
            print("Not connected yet.")
            return
        self._turn = asyncio.ensure_future(self._answer(session, send))

    async def _answer(self, session, send) -> None:
        self.window.set(caption="", face="thinking")
        turn = MuseTurn()
        waiting = asyncio.ensure_future(
            send_and_wait(session, lambda: send(session), None, ANSWER_WAIT_S, turn=turn))
        try:
            said = await self._say_meanwhile(session, turn, waiting)
            result = await waiting
            text = result.get("reply")
            if not text:
                why = result.get("error") or result.get("detail") or "it finished without words"
                print(f"No answer: {why}")
                log.info("talk: no answer")
                self.window.set(caption="I didn't get an answer. Try again.")
                await asyncio.sleep(3)
                return
            log.info("talk: %s", "answered in part" if result.get("partial") else "answered")
            for reply in [r for r in turn.replies.values() if r.text.strip() and r.message_id not in said]:
                print(f"Muse: {reply.text}", flush=True)
                await self._say(session, reply)
        except Exception as exc:  # noqa: BLE001 - one turn failing leaves the window usable
            print(f"That turn failed: {type(exc).__name__}: {exc}")
            log.info("talk: failed: %s", type(exc).__name__)
        finally:
            waiting.cancel()
            await asyncio.gather(waiting, return_exceptions=True)
            if self._turn is None or self._turn is asyncio.current_task():   # else the next turn's own
                self.window.set(level=0, caption="", face="idle")

    async def _say_meanwhile(self, session, turn: MuseTurn, waiting: asyncio.Future) -> set[str]:
        """Says each message Muse finishes while it works on, as "I'm making it" before an app; returns their ids."""
        said, done_at, started, told = set(), {}, time.monotonic(), False
        while not waiting.done():
            await asyncio.wait({waiting}, timeout=0.2)
            now = time.monotonic()
            for reply in list(turn.replies.values()):
                if waiting.done() or not reply.done or not reply.text.strip() or reply.message_id in said:
                    continue
                if now - done_at.setdefault(reply.message_id, now) >= REPLY_SETTLED_S:
                    said.add(reply.message_id)
                    log.info("talk: a first word, Muse works on")
                    print(f"Muse: {reply.text}", flush=True)
                    await self._say(session, reply)
                    self.window.set(level=0, caption="", face="thinking")
                    started, told = time.monotonic(), False
            if not told and not waiting.done() and time.monotonic() - started >= STILL_AT_IT_S:
                told = True
                self.window.set(caption="Still working on it")
        return said

    def _call_button(self, on: bool) -> None:
        running = self._call_task is not None and not self._call_task.done()
        if on and not running:
            self._stop_turn()
            self._call_task = asyncio.ensure_future(self._call())
        elif not on and running:
            self._call_task.cancel()

    async def _call(self) -> None:
        """A live call, as `musegadget voice-call --live` makes it: on a session of its own beside the gadget's."""
        audio = None
        try:
            if self._current is None or not self._current.registered.is_set():
                raise ConnectionError("the charm isn't connected yet")
            self.window.set(call="connecting")
            print("Calling...", flush=True)
            audio = await asyncio.to_thread(self._open_audio)
            reason = await self._talk_live(audio)
            print(f"Call ended ({reason}).", flush=True)
            log.info("call: ended (%s)", reason)
            self.window.set(call="ended")
        except asyncio.CancelledError:
            print("Call ended.", flush=True)
            self.window.set(call="ended")
            raise
        except Exception as exc:  # noqa: BLE001 - a call failing leaves the charm usable
            log.info("call failed: %s", exc if isinstance(exc, HTTPStatusError) else type(exc).__name__)
            print(f"The call failed: {type(exc).__name__}: {exc}", flush=True)
            self.window.set(call="failed")
        finally:
            if audio is not None:
                audio.close()

    def _open_audio(self):
        charm = self

        class Audio(LiveAudio):
            async def frames(self):
                async for pcm in super().frames():
                    charm._heard(pcm)
                    yield pcm

            def write(self, pcm: bytes) -> int:   # the Speaker control mutes a call too
                charm._heard(pcm)
                return super().write(pcm if charm._sound else bytes(len(pcm)))
        return Audio()

    def _heard(self, pcm: bytes) -> None:
        """Either voice in a call moves the sound wave."""
        self.window.set(level=f"{min(1.0, pcm_rms(pcm) / 5000):.2f}")

    def _call_session(self) -> LinkSession:
        pairing = config.pairing_state()[1] or {}
        owner = config.pairing_owner(pairing)
        return LinkSession(
            noise_host=server_hosts.noise_host(pairing.get("noise_host")), vm_id=muse_api.vm_session_id(self._vm),
            vm_auth_token=self._vm["vm_auth_token"], register_device=False, app_id=CALL_APP_ID,
            device=DeviceDescription(self.identity.node_id, "Charm preview", __version__, {}),
            run_command=self.executor.run, owner_guard=lambda: config.pairing_is(owner))

    async def _talk_live(self, audio) -> str:
        session, stop = self._call_session(), asyncio.Event()
        connection = asyncio.ensure_future(session.run(stop))

        def heard(event) -> None:
            if isinstance(event, TranscriptDone):
                print(f"Muse: {event.text}", flush=True)

        try:
            await session.wait_transport_ready(TRANSPORT_READY_TIMEOUT_S)
            call = VoiceCall(session, device_id=self.identity.node_id, idle_timeout=CALL_IDLE_S,
                             overall_timeout=CALL_MAX_S, on_event=heard)

            async def live() -> None:
                await call.ready.wait()
                self.window.set(call="live")
                log.info("call: live")
                print("You're in a call. Just talk; press End call to stop.", flush=True)

            showing = asyncio.ensure_future(live())
            try:
                return await call.run(audio.frames(), audio, realtime_input=True)
            finally:
                showing.cancel()
        finally:
            stop.set()
            done, _ = await asyncio.wait({connection}, timeout=3)
            if not done:
                connection.cancel()
            await asyncio.gather(connection, return_exceptions=True)

    async def _speech(self, session, message_id: str) -> tuple[Path, list[float]] | None:
        mp3, wav = self.window.folder / "reply.mp3", self.window.folder / "reply.wav"
        try:
            data = b"".join([chunk async for chunk in session.stream_tts(message_id)])
            mp3.write_bytes(data)
            done = await asyncio.to_thread(subprocess.run, [
                "/usr/bin/afconvert", "-f", "WAVE", "-d", "LEI16@16000", "-c", "1", str(mp3), str(wav)],
                capture_output=True)
            if done.returncode:
                raise ValueError("the audio couldn't be read")
            return wav, loudness(wav.read_bytes())
        except Exception as exc:  # noqa: BLE001 - shown without the voice
            print(f"(no voice for this reply: {type(exc).__name__}: {exc})")
            log.info("talk: no voice for the reply: %s", type(exc).__name__)
            return None

    async def _say(self, session, reply) -> None:
        speech = await self._speech(session, reply.message_id) if self._sound else None
        shown = pages(reply.text)
        length = sum(map(len, shown)) or 1
        seconds = len(speech[1]) * TICK_S if speech else max(2.5, length * READ_S_PER_CHAR)
        player = None
        if speech:
            player = await asyncio.create_subprocess_exec("/usr/bin/afplay", str(speech[0]))
        try:
            self.window.set(face="speaking")
            started, page = time.monotonic(), -1
            while (at := time.monotonic() - started) < seconds:
                said, now = at / seconds * length, 0
                while now < len(shown) - 1 and said >= sum(map(len, shown[:now + 1])):
                    now += 1
                if now != page:
                    page = now
                    self.window.set(caption=shown[page])
                if speech:
                    self.window.set(level=f"{speech[1][min(int(at / TICK_S), len(speech[1]) - 1)]:.2f}")
                await asyncio.sleep(TICK_S)
            if player:
                await player.wait()
        finally:
            if player and player.returncode is None:
                player.kill()


class WindowCommands:
    """The executor: Muse's commands go to the window, which runs the firmware's own. Nothing else can run."""

    def __init__(self) -> None:
        self.offered: dict = {}
        self.window, self.loop, self.changed = None, None, None
        self.ready = asyncio.Event()   # the window said what it offers
        self._waiting: dict[int, asyncio.Future] = {}
        self._last = 0

    def specs(self, **_) -> dict:
        return self.offered

    def run(self, name, params, timeout_ms=None) -> dict:
        """On a worker thread."""
        if name not in self.offered:
            log.info("command: one that isn't offered now")
            return {"ok": False, "error": "this device has no such command"}
        asked = asyncio.run_coroutine_threadsafe(self.ask(name, params), self.loop)
        try:
            result = asked.result((self.offered[name].get("timeout_ms") or 60000) / 1000 + COMMAND_MARGIN_S)
            error = result.get("error")
            log.info("command: %s: %s", name, "ok" if result.get("ok") else
                     (error.get("code") if isinstance(error, dict) else None) or "failed")
            return result
        except concurrent.futures.TimeoutError:
            asked.cancel()
            log.info("command: %s: the window didn't answer", name)
            return {"ok": False, "error": "the charm's window didn't answer"}

    async def ask(self, name: str, params) -> dict:
        self._last = number = self._last + 1
        self._waiting[number] = asyncio.get_running_loop().create_future()
        self.window.send("command", f"{number} {name} {json.dumps(params if isinstance(params, dict) else {})}")
        try:
            return await self._waiting[number]
        finally:
            del self._waiting[number]

    def answered(self, line: str) -> None:
        number, _, result = line.partition(" ")
        waiting = self._waiting.get(int(number))
        if waiting and not waiting.done():
            waiting.set_result(json.loads(result))

    def offer(self, line: str) -> None:
        offered = json.loads(line)
        changed, self.offered = self.ready.is_set() and offered != self.offered, offered
        self.ready.set()
        log.info("commands offered: %s", "cards and apps" if "app.run" in offered else "cards")
        if changed and self.changed:
            self.changed()   # Muse hears of them as the gadget connects


def apps_folder() -> Path:
    """What Muse installed, and the apps' own files: the simulator's apps and files partitions."""
    return config.state_dir() / "apps"


def apps_on() -> bool:
    """Run apps, as the owner left it in the window's Settings."""
    return (config.state_dir() / "apps-on").exists()


async def run_charm(window: Window, face: Path | None, as_device: bool = False) -> None:
    commands = WindowCommands()
    commands.window, commands.loop = window, asyncio.get_running_loop()
    charm = Charm(identity=identity.load_or_create(), executor=commands, sdk_token=config.sdk_token(),
                  display_name="Charm preview", model_id="charm-preview", model_name="Charm preview (Mac)",
                  guide=GUIDE)
    charm.window, charm.as_device = window, as_device
    commands.changed = charm.connect_again
    window.env.update(MUSE_SIM_APPS=str(apps_folder()), MUSE_SIM_APPS_ON=str(int(apps_on())),
                      MUSE_SIM_NODE=charm.identity.node_id)
    await window.open()
    window.set(date=time.strftime("%Y-%m-%d"), clock=time.strftime("%H:%M"), battery=100, usb=False, wifi="connected", ble="connected",
               paired=True, link="connecting", call="unavailable")
    if await charm.restore() or face:
        if charm._look is None:
            window.set(avatar_face=face)
        window.set(**{"avatar_face.pick": "avatar"})
    charm.restore_choices()
    charm.restore_care()
    await charm.restore_clips()
    loop = asyncio.get_running_loop()

    def typed() -> None:
        line = sys.stdin.readline()
        if not line:
            loop.remove_reader(sys.stdin)
        elif line.strip():
            charm.ask_text(line.strip())

    if sys.stdin.isatty() and not as_device:   # which has no keyboard
        loop.add_reader(sys.stdin, typed)

    async def clock() -> None:
        while True:
            await asyncio.sleep(20)
            window.set(date=time.strftime("%Y-%m-%d"), clock=time.strftime("%H:%M"))

    ticking, screen = asyncio.ensure_future(clock()), asyncio.ensure_future(charm.run_window())
    try:
        with contextlib.suppress(asyncio.TimeoutError):
            await asyncio.wait_for(commands.ready.wait(), 10)
        await charm.run()
    finally:
        for task in (ticking, screen, *charm.vm_requests.values()):
            task.cancel()
        await window.close()


def demo(simulator: Path, face: Path | None) -> int:
    """The window alone: nothing is sent anywhere."""
    with tempfile.TemporaryDirectory() as folder:
        scenario = Path(folder) / "home.txt"
        lines = [time.strftime("date=%Y-%m-%d"), time.strftime("clock=%H:%M"), "battery=82", "usb=false",
                 "wifi=connected", "ble=connected", "paired=true", "link=online"]
        if face:
            lines += [f"avatar_face={face}", "avatar_face.pick=avatar"]
        scenario.write_text("\n".join(lines) + "\n")
        print("Hold Space or the character to talk; a tap shows the clock and the controls. Esc quits.")
        env = {**os.environ, "MUSE_SIM_DEMO": "1", "MUSE_SIM_BOARD": "w175", "MUSE_SIM_UI": "charm"}
        return subprocess.run([str(simulator), "--scenario", str(scenario)], env=env).returncode


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--simulator", type=Path, default=REPO / "esp32/simulator/build/muse_simulator")
    parser.add_argument("--face", type=Path, help="a picture to show until your Muse's own arrives")
    parser.add_argument("--demo", action="store_true", help="just the window, with a pretend answer; no account")
    parser.add_argument("--as-device", action="store_true", help="only what a charm on a real board does: its smaller "
                        "animations and no typing")
    parser.add_argument("--forget", action="store_true", help="forget the pairing and the SDK token on this Mac")
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()
    logging.basicConfig(level=logging.INFO if args.verbose else logging.ERROR, format="%(name)s: %(message)s")
    # Each step, for when one hangs; the client logs no tokens and nothing said. Not in the state directory, which
    # pairing clears.
    LOG.parent.mkdir(parents=True, exist_ok=True)
    if LOG.exists():
        LOG.replace(LOG.with_suffix(".previous.log"))
    steps = logging.FileHandler(LOG, mode="w")
    steps.setFormatter(logging.Formatter("%(asctime)s %(name)s: %(message)s"))
    for handler in logging.getLogger().handlers:
        handler.setLevel(logging.getLogger().level)
    logging.getLogger().setLevel(logging.INFO)
    logging.getLogger().addHandler(steps)
    if args.forget:
        config.forget_owner()
        Kept().forget()
        for name in ("care", *(f"choice-{choice}" for choice in CHOICES)):
            (config.state_dir() / name).unlink(missing_ok=True)
        (config.state_dir() / "apps-on").unlink(missing_ok=True)
        shutil.rmtree(apps_folder(), ignore_errors=True)
        (config.state_dir() / config.SDK_TOKEN_FILE).unlink(missing_ok=True)
        print("Forgotten on this Mac. Remove the device in the Muse app too (Settings > Devices).")
        return 0
    signal.signal(signal.SIGTSTP, signal.default_int_handler)   # Ctrl-Z quits too: paused, it couldn't answer
    try:
        with tempfile.TemporaryDirectory() as folder:
            face = Path(folder) / "face.ppm" if args.face else None
            if face:
                write_face(args.face.read_bytes(), face)
            if args.demo:
                return demo(args.simulator, face)
            if not pair_if_needed():
                return 1
            asyncio.run(run_charm(Window([str(args.simulator)], Path(folder)), face, args.as_device))
    except (BluetoothUnavailable, tls.TrustStoreError) as exc:
        print(exc)
        return 1
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
