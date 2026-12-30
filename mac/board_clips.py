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

"""The character's animations for a charm on a real board (esp32/docs/charm-waveshare-175c.md).

A board can't play the account's videos, so the Mac makes small ones and saves them among the Muse's own files. The
board looks there once a minute and installs those made for the picture it has (esp32/main/clip_fetch.h). A board
keeps the picture's copy that covers its panel, or the next one down when that's too large for it, and knows it by its
bytes: so there are two files, the same animations for either copy."""

from __future__ import annotations

import hashlib
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "esp32/tools/muse"))
import avatar_clips  # noqa: E402

PATHS = ("workspace/devices/charm/animations.mav", "workspace/devices/charm/animations-small.mav")
KINDS = {"idle": "idle", "wave": "waking", "work": "working", "play": "making_something",
         "cheer": "milestone_level_up"}   # charm.py's names, and a pack's
EDGE, FPS = 240, 12          # what the board decodes in time
MAX_BYTES = 384 * 1024       # and has room for
HEADER = 64


def picture_key(jpeg: bytes) -> bytes:
    """The board's own name for the picture (esp32/main/mg_face.c, face_pixel_key): it downloads the same one."""
    return hashlib.sha256(b"muse-pixel-face-v1\0" + jpeg).digest()


def make(keys: list[bytes], videos: dict[str, bytes]) -> list[bytes]:
    """The pack of these videos for each of those pictures, at the best quality that fits. Rather than
    look rough, or none, it goes without some: the cheer, the game, the working animation, then the waking one. Takes a few seconds; ValueError when nothing fits."""
    import imageio_ffmpeg
    ffmpeg = imageio_ffmpeg.get_ffmpeg_exe()
    without = [set(), {"cheer"}, {"cheer", "play"}, {"cheer", "play", "work"}, {"cheer", "play", "work", "wave"}]
    sets = []
    for out in without:
        some = {n: v for n, v in videos.items() if n not in out}
        if some not in sets:
            sets.append(some)
    with tempfile.TemporaryDirectory(prefix="muse-charm-") as folder:
        for name, video in videos.items():
            (Path(folder) / f"{name}.mp4").write_bytes(video)
        made = {}
        for some in sets:
            for crf in (20, 23, 26) if {"play", "cheer"} & set(some) else (20, 23, 26, 29, 32):
                for name in some:
                    if (name, crf) not in made:
                        made[name, crf] = avatar_clips.convert_clip(Path(folder) / f"{name}.mp4", ffmpeg, EDGE, FPS, crf)
                clips = {KINDS[name]: made[name, crf] for name in some}
                try:
                    packs = [avatar_clips.make_pack(key, clips, EDGE, FPS) for key in keys]
                except ValueError:   # past a pack's own limit
                    continue
                if len(packs[0]) <= MAX_BYTES:
                    return packs
    raise ValueError("the animations are too large for a board")


async def save(session, path: str, pack: bytes) -> bool:
    """Puts the pack among the Muse's files, at this path; False when it's there already."""
    from musegadget.noise import Header
    async with session.stream_http("GET", f"/fs/raw/{path}", headers=[Header("Range", f"bytes=0-{HEADER - 1}")],
                                   max_buffer_bytes=2 * 1024 * 1024) as stream:
        have = b""
        if stream.status in (200, 206):
            async for chunk in stream:
                have += chunk
                if len(have) >= HEADER:
                    break
    if have[:HEADER] == pack[:HEADER]:   # its length, content CRC and picture
        return False
    await upload(session, path, pack)
    return True


async def save_file(session, path: str, data: bytes) -> bool:
    """Puts a small file among the Muse's own, at this path; False when it's there already, the same."""
    from musegadget.noise import Header
    async with session.stream_http("GET", f"/fs/raw/{path}", headers=[Header("Range", f"bytes=0-{len(data)}")],
                                   max_buffer_bytes=2 * 1024 * 1024) as stream:
        have = b"".join([chunk async for chunk in stream]) if stream.status in (200, 206) else None
    if have == data:
        return False
    await upload(session, path, data)
    return True


async def upload(session, path: str, pack: bytes) -> None:
    from musegadget.noise import Header
    mark = "muse-charm-" + hashlib.sha256(pack).hexdigest()[:32]   # one is at most 70 characters
    fields = "".join(f'--{mark}\r\nContent-Disposition: form-data; name="{name}"\r\n\r\n{value}\r\n'
                     for name, value in (("path", path), ("overwrite", "true"), ("create_parent", "true")))
    body = (fields + f'--{mark}\r\nContent-Disposition: form-data; name="file"; filename="{path.rpartition("/")[2]}"\r\n'
            "Content-Type: application/octet-stream\r\n\r\n").encode() + pack + f"\r\n--{mark}--\r\n".encode()
    reply = await session.request("POST", "/fs/upload", body, timeout=120,
                                  headers=session._http_headers([Header(
                                      "content-type", f"multipart/form-data; boundary={mark}")]))
    if not reply["ok"]:
        raise ConnectionError(f"HTTP {reply['status']}")
