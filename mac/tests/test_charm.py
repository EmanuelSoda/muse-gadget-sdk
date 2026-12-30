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

"""The Mac charm against a fake Muse VM, with the real window where the simulator is built."""

import asyncio
import io
import json
import math
import re
import struct
import sys
import wave
from email.utils import formatdate
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(REPO / "mac"), str(REPO / "linux/src"), str(REPO / "linux/tests")]

import charm  # noqa: E402
from musegadget import identity  # noqa: E402
from musegadget.link_client import LinkSession  # noqa: E402
from musegadget.noise import ApplicationResponse, BodyChunk, Header, ServiceFrame, ServiceType  # noqa: E402
from test_link_client import FakeVm, Pipe  # noqa: E402
from test_send_and_wait import ANSWER  # noqa: E402
from test_streaming import chunk, connected  # noqa: E402
from test_voice_call import TONE, admit, cavd, hangup, line  # noqa: E402

SIMULATOR = REPO / "esp32/simulator/build/muse_simulator"
IDENTITY = {"ok": True, "result": {"name": "Juniper", "avatar": {
    "image": {"dark": "/api/gadget/avatar?v=1", "light": "/api/gadget/avatar?v=2"},
    "still_renditions": {"sizes": [256, 512, 1024], "formats": ["jpeg", "webp"]},
    "chat_theme_color": "#FDBADF",
    "video_variants": {"idle": {"dark": "/api/gadget/avatar?clip=idle"}, "working": {"dark": "https://else.example/"}},
    "call_idle_videos": {"dark": "/api/gadget/avatar?clip=call"}}}}


def tone(seconds=0.4, rate=16000) -> bytes:
    out = io.BytesIO()
    with wave.open(out, "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(rate)
        w.writeframes(b"".join(struct.pack("<h", int(9000 * math.sin(i / 6))) for i in range(int(seconds * rate))))
    return out.getvalue()


def picture(color=(200, 60, 60), size=512) -> bytes:
    from PIL import Image
    out = io.BytesIO()
    Image.new("RGB", (size, size), color).save(out, format="JPEG")
    return out.getvalue()


def video(width, height) -> bytes:
    """Half a second of a green picture."""
    import subprocess
    import tempfile

    import imageio_ffmpeg
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder) / "v.mp4"
        subprocess.run([imageio_ffmpeg.get_ffmpeg_exe(), "-v", "error", "-f", "lavfi", "-i",
                        f"color=0x00ff00:s={width}x{height}:r=24:d=0.5", "-pix_fmt", "yuv420p", str(out)], check=True)
        return out.read_bytes()


def answer(text):
    """The events Muse sends for one answered message, as linux/tests/test_send_and_wait.py has them."""
    events = json.loads(json.dumps(ANSWER))
    for event in events:
        payload = event["payload"]
        if event["event"] == "delta.text_append":
            payload["text"] = text if payload["text"] == "Four" else ""
        payload.update({"display_text": text} if "display_text" in payload else {})
    return events


class Screen:
    """A window that only remembers what it was told."""

    def __init__(self, folder):
        self.folder, self.told = folder, []

    def set(self, **settings):
        self.told += settings.items()


class Muse(FakeVm):
    """A VM that answers the charm: the picture, one question, and its speech."""

    def __init__(self, ws, answer="Hello there. The sky is clear."):
        super().__init__(ws)
        self.answer, self.asked, self.paths, self.registered = answer, [], [], None
        self.events, self.chat = None, None   # what it sends for a question, if not one answer; and where
        self.files = {}   # what was sent whole, by path
        self.disk, self.uploads = {}, 0   # the Muse's own files
        self.made = {"picture": 1000, "idle": 1100, "call": 1100}   # when each was made; its ETag too

    async def reply(self, stream, body=b"", status=200, end=True, headers=()):
        await self.send_frame(ServiceFrame.response(stream, ApplicationResponse(
            status=status, headers=headers, body=body, end_body=end)))

    async def send_file(self, frame, name, make):
        """As the Gadget API serves the character: an ETag, the time it was made, and 304 for one already had."""
        made = self.made[name]
        tag = f'"{name}-{made}"'
        if any(h.key.lower() == "if-none-match" and h.value == tag for h in frame.value.headers):
            return await self.reply(frame.stream_id, status=304)
        self.files[name] = self.files.get(name, 0) + 1
        await self.reply(frame.stream_id, make(), headers=[
            Header("etag", tag), Header("last-modified", formatdate(made, usegmt=True)),
            Header("date", formatdate(1200, usegmt=True))])

    async def serve(self):
        await self.handshake()
        chat, bodies, streams = None, {}, {}
        while True:
            service, frame = await self.next_request()
            if frame.kind == "body_chunk" and frame.stream_id == self.stream_id:
                for message in self.messages.feed(frame.value.data):
                    if message.get("method") == "link.register":
                        self.registered = message["params"]
                        await self.send_message({"type": "res", "id": message["id"], "ok": True})
                continue
            if frame.kind == "body_chunk":
                bodies[frame.stream_id] += frame.value.data
                if not frame.value.end_body:
                    continue
                path, body = streams.pop(frame.stream_id), bodies.pop(frame.stream_id)
            elif frame.kind == "request":
                path, body = frame.value.path, frame.value.body or b""
                self.paths.append((service, path))
                if path in ("/chat/stream", "/fs/upload") and not frame.value.end_body:
                    bodies[frame.stream_id], streams[frame.stream_id] = bytearray(body), path
                    continue
            else:
                continue
            if path == "/api/gadget/me":
                await self.answer_me(frame)
            elif path == "/api/gadget/identity":
                await self.reply(frame.stream_id, json.dumps(IDENTITY).encode())
            elif path.startswith("/fs/raw/"):
                have = self.disk.get(path.removeprefix("/fs/raw/"))
                first, last = re.fullmatch(r"bytes=(\d+)-(\d+)", next(
                    h.value for h in frame.value.headers if h.key.lower() == "range")).groups()
                await self.reply(frame.stream_id, (have or b"")[int(first):int(last) + 1], status=206 if have else 404)
            elif path == "/fs/upload":
                fields = [p.partition(b"\r\n\r\n") for p in bytes(body).split(bytes(body).partition(b"\r\n")[0])[1:-1]]
                sent = {re.search(rb'name="(\w+)"', head)[1].decode(): value[:-2] for head, _, value in fields}
                assert sent["overwrite"] == b"true"
                self.disk[sent["path"].decode()] = sent["file"]
                self.uploads += 1
                await self.reply(frame.stream_id, b'{"ok":true}')
            elif "clip=" in path:
                name = path.rpartition("=")[2]
                await self.send_file(frame, name, lambda: video(448, 768) if name == "call" else video(480, 480))
            elif "size=256" in path:   # what a board keeps when the first is too large for it
                await self.send_file(frame, "picture", lambda: picture(size=256))
            elif path.startswith("/api/gadget/avatar"):
                await self.send_file(frame, "picture", picture)
            elif path == "/chat/subscribe":
                chat = self.chat = frame.stream_id
                await self.reply(chat, end=False)
            elif path == "/chat/stream":
                self.asked.append(json.loads(bytes(body)))
                await self.reply(frame.stream_id, json.dumps(
                    {"ok": True, "message_id": "u1", "session_id": "main"}).encode())
                for event in self.events or answer(self.answer):
                    await self.send_frame(ServiceFrame.body_chunk(chat, BodyChunk(
                        data=json.dumps(event).encode() + b"\n")))
            elif "/voice/tts-stream" in path:
                await self.reply(frame.stream_id, tone())
            else:   # the control stream
                self.stream_id = frame.stream_id
                await self.reply(frame.stream_id, end=False)


def make(window, tmp_path, monkeypatch):
    monkeypatch.setenv("MUSEGADGET_STATE_DIR", str(tmp_path / "state"))
    gadget = charm.Charm(identity=identity.load_or_create(), executor=charm.WindowCommands(), guide=charm.GUIDE,
                         display_name="Charm preview", model_id="charm-preview", model_name="Charm preview (Mac)")
    gadget.window = window
    to_device, to_vm = asyncio.Queue(), asyncio.Queue()

    async def connect(url, headers):
        return Pipe(to_device, to_vm)

    session = LinkSession(noise_host="gw.example", vm_id="vm", vm_auth_token="tok", device=gadget.describe(),
                          run_command=gadget.run_command, connect=connect)
    gadget._current = session
    return gadget, session, Muse(Pipe(to_vm, to_device))


async def until(true, seconds=15):
    for _ in range(int(seconds / 0.02)):
        if true():
            return
        await asyncio.sleep(0.02)
    raise AssertionError("it never happened")


@pytest.fixture(autouse=True)
def quiet_player(monkeypatch):
    """No sound from a test: afplay becomes a program that ends at once."""
    real = asyncio.create_subprocess_exec

    async def run(program, *args, **options):
        return await real("/usr/bin/true" if program == "/usr/bin/afplay" else program, *args, **options)
    monkeypatch.setattr(asyncio, "create_subprocess_exec", run)


def test_a_question_is_answered_with_the_muses_picture_voice_and_words(tmp_path, monkeypatch):
    async def scenario():
        window = Screen(tmp_path)
        gadget, session, muse = make(window, tmp_path, monkeypatch)
        stop = asyncio.Event()
        vm = asyncio.ensure_future(muse.serve())
        served = asyncio.ensure_future(gadget.serve(session, {}, stop))
        await until(lambda: ("avatar_face", tmp_path / "muse.ppm") in window.told)
        assert (ServiceType.SERVICE_GADGET, "/api/gadget/avatar?v=1&size=512&format=jpeg") in muse.paths
        assert (tmp_path / "muse.ppm").read_bytes().startswith(b"P6\n466 466\n")
        await until(lambda: any(k == "clip.talk" for k, _ in window.told))
        told = dict(window.told)
        assert re.fullmatch("[0-9a-f]{6}", told["accent"]) and "clip.work" not in told   # off the Gadget API
        for name in ("idle", "talk"):
            w, h, count, ms, path = told[f"clip.{name}"].split(" ", 4)
            assert (w, h, count, ms) == ("400", "400", "12", "42")
            raw = Path(path).read_bytes()
            assert len(raw) == 400 * 400 * 2 * 12
            middle = int.from_bytes(raw[2 * (200 * 400 + 200):][:2], "little")
            assert middle >> 5 & 63 > 55 and middle >> 11 < 8   # green
        assert set(muse.registered["commands_v2"]) == {"device.guide"}

        wav = tone(3)   # more than one request frame
        gadget.ask(lambda s: s.send_voice(wav, output_modality=gadget._modality(), device="mcu-wearable"))
        await until(lambda: window.told[-1] == ("face", "idle") and ("face", "speaking") in window.told)
        assert muse.asked[0]["items"][0]["mime_type"] == "audio/wav"
        assert muse.asked[0]["output_modality"] == "voice"
        shown = [v for k, v in window.told if k == "caption" and v]
        assert " ".join(shown) == muse.answer
        stop.set()
        await served
        vm.cancel()
        assert ("ready", False) in window.told
    asyncio.run(asyncio.wait_for(scenario(), 40))


def test_a_long_job_says_its_first_word_and_is_waited_for(tmp_path, monkeypatch):
    """Muse says it's making an app, then works for longer than the first word takes: both messages are shown."""
    monkeypatch.setattr(charm, "STILL_AT_IT_S", 1.5)

    async def scenario():
        window = Screen(tmp_path)
        gadget, session, muse = make(window, tmp_path, monkeypatch)
        gadget._sound = False
        first, ready = answer("On it."), answer("It's on the screen.")
        muse.events = [e for e in first if e["event"] != "task.status" and
                       e["payload"].get("activity_code") != "idle"]
        muse.events.append(first[1])   # still thinking
        vm = asyncio.ensure_future(muse.serve())
        served = asyncio.ensure_future(gadget.serve(session, {}, asyncio.Event()))
        await asyncio.wait_for(session.wait_registered(20), 20)
        gadget.ask(lambda s: s.send_chat("a water counter", device="mcu-wearable"))
        await until(lambda: ("caption", "Still working on it") in window.told)
        assert ("caption", "On it.") in window.told and window.told[-1] != ("face", "idle")
        for event in json.loads(json.dumps(ready).replace('"r1"', '"r2"')):
            await muse.send_frame(ServiceFrame.body_chunk(muse.chat, BodyChunk(data=json.dumps(event).encode() + b"\n")))
        await until(lambda: window.told[-1] == ("face", "idle"))
        captions = [v for k, v in window.told if k == "caption" and v]
        assert captions == ["On it.", "Still working on it", "It's on the screen."]
        for task in (served, vm):
            task.cancel()
        await asyncio.gather(served, vm, return_exceptions=True)
    asyncio.run(asyncio.wait_for(scenario(), 40))


def test_a_look_changed_elsewhere_shows_here_and_never_mixes_with_the_last(tmp_path, monkeypatch):
    monkeypatch.setattr(charm, "LOOK_S", 0.05)

    async def scenario():
        window = Screen(tmp_path)
        gadget, session, muse = make(window, tmp_path, monkeypatch)
        stop, vm = asyncio.Event(), asyncio.ensure_future(muse.serve())
        served = asyncio.ensure_future(gadget.serve(session, {}, stop))

        def looks():
            return muse.paths.count((ServiceType.SERVICE_GADGET, "/api/gadget/identity"))

        async def more_looks(n=3):
            seen = looks()
            await until(lambda: looks() >= seen + n)
        await until(lambda: any(k == "clip.talk" for k, _ in window.told))
        await more_looks()
        sent, told = dict(muse.files), [t for t in window.told if "clip" in t[0] or "avatar" in t[0]]
        await more_looks()
        assert muse.files == sent, "an unchanged character was read again"
        assert told == [t for t in window.told if "clip" in t[0] or "avatar" in t[0]]

        window.told.clear()
        muse.made["picture"] = 1150   # the new picture; its videos are still being made
        await more_looks()
        assert [t[0] if t[0] == "avatar_face" else t for t in window.told] == [
            ("clip.idle", "none"), ("clip.talk", "none"), "avatar_face"]
        muse.made["idle"] = 1180
        await until(lambda: window.told[-1][0] == "clip.idle")
        await more_looks()
        assert window.told[-1][0] == "clip.idle", "the last look's call video beside the new look"
        muse.made["call"] = 1190
        await until(lambda: window.told[-1][0] == "clip.talk")
        assert len(list(tmp_path.glob("*.rgb565"))) == 2   # the old ones are gone

        window.told.clear()
        muse.made["picture"] = -90000   # a look from days ago, picked again, before its videos are back
        await more_looks()
        assert window.told[-1][0] == "avatar_face"
        muse.made["idle"] = -89000
        await until(lambda: window.told[-1][0] == "clip.idle")
        await more_looks()
        assert window.told[-1][0] == "clip.idle"
        stop.set()
        await served
        vm.cancel()
    asyncio.run(asyncio.wait_for(scenario(), 40))


def test_a_board_gets_small_animations_of_the_same_picture(tmp_path, monkeypatch):
    monkeypatch.setattr(charm, "LOOK_S", 0.05)

    async def scenario():
        gadget, session, muse = make(Screen(tmp_path), tmp_path, monkeypatch)
        stop, vm = asyncio.Event(), asyncio.ensure_future(muse.serve())
        served = asyncio.ensure_future(gadget.serve(session, {}, stop))
        await until(lambda: muse.uploads == 2)
        pack, small = (muse.disk[path] for path in charm.board_clips.PATHS)
        # As the board reads it: the key it makes of the same picture, 240 px at 12 a second, one clip.
        assert pack[:8] == b"MAVPK01\0" and pack[28:60] == charm.board_clips.picture_key(picture())
        assert small[28:60] == charm.board_clips.picture_key(picture(size=256)) and small[64:] == pack[64:]
        assert struct.unpack_from("<IHHHH", pack, 8) == (len(pack), 240, 240, 12, 1)
        seen = len(muse.paths)
        await until(lambda: len(muse.paths) > seen + 12)
        assert muse.uploads == 2, "the same animations were saved again"
        gadget._board_done = None   # as after a restart
        seen = len(muse.paths)
        await until(lambda: gadget._board_done)
        assert muse.uploads == 2, "a restart saved the same animations again"
        blue = {size: picture((60, 60, 200), size) for size in (512, 256)}
        monkeypatch.setitem(globals(), "picture", lambda size=512: blue[size])
        muse.made["picture"], muse.made["idle"], muse.made["call"] = 1150, 1180, 1190
        await until(lambda: muse.uploads == 4)
        assert [muse.disk[path][28:60] for path in charm.board_clips.PATHS] == [
            charm.board_clips.picture_key(blue[size]) for size in (512, 256)]
        stop.set()
        await served
        vm.cancel()
    asyncio.run(asyncio.wait_for(scenario(), 60))


def test_as_the_device_the_animations_are_a_boards(tmp_path, monkeypatch):
    async def scenario():
        window = Screen(tmp_path)
        gadget, _, _ = make(window, tmp_path, monkeypatch)
        gadget.as_device = True
        await gadget._play("talk", video(480, 480), None, "crop=480:480:0:0")
        assert not window.told, "a board plays none while Muse speaks"
        await gadget._play("idle", video(480, 480), None, "crop=480:480:0:0")
        (name, value), = window.told
        width, height, count, ms, path = str(value).split(" ", 4)
        assert name == "clip.idle" and (width, height, ms) == ("400", "400", "83")
        assert Path(path).stat().st_size == int(count) * 400 * 400 * 2
    asyncio.run(asyncio.wait_for(scenario(), 40))


def test_as_the_device_a_video_no_board_plays_is_not_fetched(tmp_path, monkeypatch):
    monkeypatch.setattr(charm, "LOOK_S", 0.05)

    async def scenario():
        window = Screen(tmp_path)
        gadget, session, muse = make(window, tmp_path, monkeypatch)
        gadget.as_device = True
        stop, vm = asyncio.Event(), asyncio.ensure_future(muse.serve())
        served = asyncio.ensure_future(gadget.serve(session, {}, stop))
        await until(lambda: muse.uploads == 2)
        assert any(name == "clip.idle" for name, _ in window.told)
        assert not any("call" in path for path in muse.files), "Muse's speaking video was downloaded"
        stop.set()
        await served
        vm.cancel()
    asyncio.run(asyncio.wait_for(scenario(), 60))


def test_a_boards_animations_fit_or_are_given_up(tmp_path, monkeypatch):
    clip = video(480, 480)
    three = {"idle": clip, "wave": clip, "work": clip}
    whole = len(charm.board_clips.make([bytes(32)], three)[0])
    monkeypatch.setattr(charm.board_clips, "MAX_BYTES", whole - 1)
    fewer, = charm.board_clips.make([bytes(32)], three)
    assert struct.unpack_from("<I", fewer, 8)[0] == len(fewer) < whole
    monkeypatch.setattr(charm.board_clips, "MAX_BYTES", 10)
    with pytest.raises(ValueError):
        charm.board_clips.make([bytes(32)], three)
    # The reactions go first: with no room for all, the ones before them stay.
    monkeypatch.setattr(charm.board_clips, "MAX_BYTES", whole)
    fit, = charm.board_clips.make([bytes(32)], {**three, "play": clip, "cheer": clip})
    assert struct.unpack_from("<H", fit, 18)[0] == 3


class CallAudio:
    """A microphone that hears a tone, and a speaker that keeps what it's given."""

    def __init__(self):
        self.played, self.closed = bytearray(), False

    async def frames(self):
        while True:
            yield TONE
            await asyncio.sleep(0.04)

    def write(self, pcm):
        self.played += pcm

    def flush(self):
        pass

    def close(self):
        self.closed = True


async def hang_up(vm, media, start):
    """hangup(), after the microphone's own frames."""
    next_frame = vm.next_frame

    async def skipping():
        while True:
            frame = await next_frame()
            if frame.kind != "body_chunk" or b"input_audio_buffer.append" not in (frame.value.data or b""):
                return frame
    vm.next_frame = skipping
    await hangup(vm, media, start)


@pytest.mark.parametrize("by", ["person", "nothing to call with"])
def test_the_call_button_makes_a_live_call(by, tmp_path, monkeypatch):
    async def scenario():
        window, audio = Screen(tmp_path), CallAudio()
        gadget, session, _ = make(window, tmp_path, monkeypatch)
        monkeypatch.setattr(gadget, "_open_audio", lambda: audio)
        if by != "person":   # pressed before the charm is connected
            gadget._call_button(True)
            await gadget._call_task
            assert window.told == [("call", "failed")]
            return
        session.registered.set()
        async with connected(register_device=False) as (call_session, vm, _):
            ran = asyncio.Event()

            async def already_running(stop):
                await stop.wait()
                ran.set()
            monkeypatch.setattr(call_session, "run", already_running)
            monkeypatch.setattr(gadget, "_call_session", lambda: call_session)
            gadget._call_button(True)
            media, start = await admit(vm, device_id=gadget.identity.node_id)
            await until(lambda: ("call", "live") in window.told)
            await chunk(vm, media, line(cavd()))
            await until(lambda: bytes(audio.played) == TONE)
            gadget._call_button(False)
            await hang_up(vm, media, start)
            await asyncio.gather(gadget._call_task, return_exceptions=True)
            assert window.told == [("call", "connecting"), ("call", "live"), ("call", "ended")]
            assert audio.closed and ran.is_set()
    asyncio.run(asyncio.wait_for(scenario(), 20))


def test_the_apps_list_the_name_and_it_goes_out_whole():
    from test_identity import _app_gadget_id   # how the Muse apps read a name
    ident = identity.Identity("02:00:00:ab:cd:ef")
    name = charm.ble_name(ident.ble_name)
    assert _app_gadget_id(name) == "BCDEF"
    assert len(name) <= 8


def test_a_call_says_which_app_it_is(tmp_path, monkeypatch):
    gadget, _, _ = make(Screen(tmp_path), tmp_path, monkeypatch)
    gadget._vm = {"vm_id": "vm", "vm_auth_token": "tok"}
    assert "app_id=hatch-web" in gadget._call_session()._url   # else Muse answers 400, voice_app_id_required


def test_muse_runs_only_what_the_window_offers():
    async def run():   # Python 3.9 makes an Event only inside a loop
        commands = charm.WindowCommands()
        commands.offer('{"display.card": {}}')
        for name in ("system.run", "file.read", "display.card 1\nface"):
            assert commands.run(name, {"command": "id"})["ok"] is False
    asyncio.run(run())


def test_the_guide_is_the_boards_and_fits():
    from musegadget import device_guide
    device_guide.check(charm.GUIDE)
    for word in ("display.card", "app.install", charm.APP_GUIDE_PATH, "## Limits"):
        assert word in charm.GUIDE


@pytest.mark.skipif(not SIMULATOR.exists(), reason="the simulator isn't built")
def test_muse_shows_a_card_and_apps_wait_for_the_owner(tmp_path, monkeypatch):
    """The real window, asked over the real link: a card, an app's file from the VM, and what Run apps changes."""
    async def run():
        monkeypatch.setenv("SDL_VIDEODRIVER", "dummy")
        monkeypatch.setenv("SDL_AUDIODRIVER", "dummy")
        window = charm.Window([str(SIMULATOR)], tmp_path)
        gadget, session, muse = make(window, tmp_path, monkeypatch)
        commands = gadget.executor
        commands.window, commands.loop, commands.changed = window, asyncio.get_running_loop(), gadget.connect_again
        window.env.update(MUSE_SIM_APPS=str(charm.apps_folder()), MUSE_SIM_APPS_ON="1")
        await window.open()
        screen = asyncio.ensure_future(gadget.run_window())
        await asyncio.wait_for(commands.ready.wait(), 20)
        assert {"display.card", "app.run", "app.install"} <= set(gadget.describe().commands)
        served = asyncio.ensure_future(muse.serve())
        living = asyncio.ensure_future(gadget.serve(session, {}, asyncio.Event()))
        await session.wait_registered(20)
        try:
            card = await asyncio.to_thread(gadget.run_command, "display.card", {"tag": "Milan", "value": "18\u00b0"})
            assert card["ok"], card
            wrong = await asyncio.to_thread(gadget.run_command, "display.card", {})
            assert not wrong["ok"]
            muse.disk["workspace/gadgets/apps/none/app.wasm"] = b"no app" * 5000
            await asyncio.sleep(0.5)   # the window hears it is online
            ran = await asyncio.to_thread(gadget.run_command, "app.run", {"path": "workspace/gadgets/apps/none"})
            assert ran["error"]["code"] in ("refused", "invalid_app"), ran   # read whole, over the link
            await until(lambda: charm.APP_GUIDE_PATH in muse.disk)
            assert muse.disk[charm.APP_GUIDE_PATH] == charm.APP_GUIDE.read_bytes()
            commands.offer('{"display.card": {}}')   # turned off in Settings
            assert (await asyncio.wait_for(living, 10)) is charm.Outcome.CLOSED   # and connects again
        finally:
            for task in (screen, served, living):
                task.cancel()
            await window.close()
    asyncio.run(run())


def test_run_apps_is_kept_and_forgotten_with_the_pairing(tmp_path, monkeypatch):
    monkeypatch.setenv("MUSEGADGET_STATE_DIR", str(tmp_path))

    async def events():
        yield "apps", "1"
    async def run():
        gadget = charm.Charm(identity=identity.load_or_create(), executor=charm.WindowCommands(), guide=charm.GUIDE,
                             display_name="Charm preview", model_id="charm-preview", model_name="Charm preview (Mac)")
        gadget.window = type("W", (), {"events": staticmethod(events)})()
        await gadget.run_window()
    assert not charm.apps_on()
    asyncio.run(run())
    assert charm.apps_on()


@pytest.mark.parametrize("url", ["https://elsewhere.example/a.png", "//elsewhere.example/a", "/api/other/a", 5])
def test_a_picture_off_the_gadget_api_is_refused(url):
    assert charm.picture_path({"ok": True, "result": {"avatar": {"image": {"dark": url}}}}) is None


def test_only_a_color_becomes_the_accent():
    assert charm.accent("#808080") is None and charm.accent("red") is None and charm.accent(None) is None
    red, green, blue = bytes.fromhex(charm.accent("#FDBADF"))
    assert red > 200 and green < 100 < blue


def test_pages_keep_every_word_and_fit():
    text = "One short sentence. " + "word " * 60 + "End."
    cut = charm.pages(text)
    assert " ".join(cut) == " ".join(text.split())
    assert max(map(len, cut)) <= charm.PAGE_CHARS


@pytest.mark.skipif(not SIMULATOR.exists(), reason="the simulator isn't built")
def test_the_real_window_records_a_held_talk(tmp_path):
    async def scenario():
        window = charm.Window([str(SIMULATOR)], tmp_path,
                              {"SDL_VIDEODRIVER": "dummy", "SDL_AUDIODRIVER": "dummy"})
        await window.open()
        heard = []

        async def listen():
            async for event in window.events():
                heard.append(event)
        listener = asyncio.ensure_future(listen())
        talk = "233,360"   # the character: a hold anywhere on the home talks
        window.set(clock="10:09", battery=80, wifi="connected", ble="connected", paired=True, link="online")
        await asyncio.sleep(1)
        window.set(stroke=talk)
        await asyncio.sleep(0.6)
        window.set(stroke="up")
        await asyncio.sleep(0.6)
        assert [e for e in heard if e[0] != "commands"] == [("away", "")], "Talk before the charm is connected: only a word on the screen"
        window.set(ready=True)
        window.set(stroke=talk)
        await until(lambda: ("talk", "1") in heard)
        await asyncio.sleep(0.8)
        window.set(stroke="up")
        await until(lambda: any(name == "voice" for name, _ in heard))
        path, _, loudest = heard[-1][1].rpartition(" ")
        with wave.open(path) as w:
            assert (w.getframerate(), w.getnchannels(), w.getsampwidth()) == (16000, 1, 2)
            assert w.getnframes() > 4800
        assert int(loudest) < 40   # the dummy microphone's silence

        window.set(face="idle")
        await asyncio.sleep(1)
        window.set(stroke="233,30;up")   # a tap brings the controls back after the turn
        await asyncio.sleep(0.5)
        window.set(stroke="405,305")   # the green Call button, held
        await until(lambda: ("call", "1") in heard)
        window.set(stroke="up")
        window.set(call="connecting")
        window.set(call="live")
        await asyncio.sleep(0.5)
        window.set(call="ended")
        await until(lambda: ("call", "0") in heard)
        await window.close()
        await listener
    asyncio.run(asyncio.wait_for(scenario(), 40))


def test_the_last_look_shows_before_the_muse_answers(tmp_path, monkeypatch):
    async def scenario():
        window = Screen(tmp_path)
        gadget, session, muse = make(window, tmp_path, monkeypatch)
        assert not await gadget.restore()   # none yet
        stop, vm = asyncio.Event(), asyncio.ensure_future(muse.serve())
        served = asyncio.ensure_future(gadget.serve(session, {}, stop))
        await until(lambda: any(k == "clip.talk" for k, _ in window.told))
        stop.set()
        await served
        vm.cancel()

        # Opened again, with the Muse asleep.
        (tmp_path / "again").mkdir()
        window = Screen(tmp_path / "again")
        gadget, session, muse = make(window, tmp_path, monkeypatch)
        assert await gadget.restore()
        await gadget.restore_clips()
        assert gadget._key == charm.board_clips.picture_key(picture()) and set(gadget._videos) == {"idle"}
        told = [k for k, _ in window.told]
        assert "avatar_face" in told and "accent" in told and "clip.idle" in told and "clip.talk" in told
        # Then it answers: nothing has changed, so nothing is read again.
        window.told.clear()
        stop, vm = asyncio.Event(), asyncio.ensure_future(muse.serve())
        served = asyncio.ensure_future(gadget.serve(session, {}, stop))
        await until(lambda: muse.paths.count((ServiceType.SERVICE_GADGET, "/api/gadget/identity")) >= 1)
        await asyncio.sleep(0.5)
        assert not muse.files
        assert not [k for k, _ in window.told if "clip" in k or "avatar" in k]
        stop.set()
        await served
        vm.cancel()
        charm.Kept().forget()
        assert not await gadget.restore()
    asyncio.run(asyncio.wait_for(scenario(), 40))


def test_the_charms_needs_are_kept_for_next_time(tmp_path, monkeypatch):
    window = Screen(tmp_path)
    gadget, _, _ = make(window, tmp_path, monkeypatch)
    gadget.restore_care()
    assert not window.told   # none yet

    async def events():
        yield "care", "1 850 480 820 0 1 1798639200"
        yield "care", "2 what is this"
    window.events = events
    monkeypatch.setattr(gadget, "stop", lambda: None)
    asyncio.run(gadget.run_window())
    gadget.restore_care()
    assert window.told == [("care", "1 850 480 820 0 1 1798639200")]


def test_the_look_and_the_orientation_are_kept_for_next_time(tmp_path, monkeypatch):
    window = Screen(tmp_path)
    gadget, _, _ = make(window, tmp_path, monkeypatch)
    gadget.restore_choices()
    assert not window.told   # none yet

    async def events():
        yield "look", "dark"
        yield "look", "light"
        yield "look", "purple"
        yield "orientation", "2"
        yield "orientation", "9"
    window.events = events
    monkeypatch.setattr(gadget, "stop", lambda: None)
    asyncio.run(gadget.run_window())
    gadget.restore_choices()
    assert window.told == [("look", "light"), ("orientation", "2")]
