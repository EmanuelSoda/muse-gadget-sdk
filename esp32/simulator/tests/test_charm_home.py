#!/usr/bin/env python3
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
"""The charm home (MUSE_SIM_UI=charm) as the StopWatch shows it: the rim
controls, the account's picture cut from its background, and the red mic ring
wherever the listening meter isn't on show."""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

SIMULATOR = sys.argv[1]
SIZE = 466
YELLOW, BLUE, RED, GREEN = (0xFF, 0xC8, 0x3D), (0x5A, 0xAE, 0xFF), (0xF0, 0x52, 0x5A), (0x35, 0xC7, 0x7B)
FIGURE = (150, 60, 200)
BASE = "clock=10:24\nbattery=82\nusb=false\nwifi=connected\nble=connected\npaired=true\nlink=online\n"
# On the bands, beside their icons.
TALK, SPEAKER, CALL, TOP = (50, 155), (416, 155), (400, 341), (233, 9)
RING = (233, 463)


def picture(path, background):
    """A figure 200 wide from y=100 to the bottom, on background(x, y)."""
    data = bytearray()
    for y in range(SIZE):
        for x in range(SIZE):
            data += bytes(FIGURE if 133 <= x < 333 and y >= 100 else background(x, y))
    path.write_bytes(b"P6\n%d %d\n255\n" % (SIZE, SIZE) + data)


def render(folder, scenario):
    text, shot = folder / "scenario.txt", folder / "shot.ppm"
    text.write_text(BASE + scenario)
    env = dict(os.environ, MUSE_SIM_BOARD="stopwatch", MUSE_SIM_UI="charm", SDL_VIDEODRIVER="dummy")
    subprocess.run([SIMULATOR, "--headless", "--scenario", text, "--run-ms", "700", "--screenshot", shot],
                   env=env, check=True, capture_output=True, timeout=60)
    raw = shot.read_bytes()
    pixels = raw[-SIZE * SIZE * 3:]
    return lambda at: tuple(pixels[(at[1] * SIZE + at[0]) * 3:][:3])


def near(got, want, what, by=14):
    assert all(abs(a - b) <= by for a, b in zip(got, want)), f"{what}: {got}, not {want}"


def main():
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        plain, soft = folder / "plain.ppm", folder / "soft.ppm"
        picture(plain, lambda x, y: (240, 240, 240))
        picture(soft, lambda x, y: (200 + y // 12, 215, 225 + x // 20))
        for name in (plain, soft):
            face = f"avatar_face={name}\navatar_face.pick=avatar\n"
            at = render(folder, face)
            near(at(TALK), YELLOW, "Talk")
            near(at(SPEAKER), BLUE, "Speaker")
            near(at(CALL), GREEN, "Call")
            near(at((233, 300)), FIGURE, "the character")
            near(at((233, 190)), FIGURE, "the character's top")
            near(at((90, 300)), (0, 0, 0), "its background")
        at = render(folder, face + "advance=500\nspeaker=false\n")
        near(at(SPEAKER), RED, "Speaker, muted")
        at = render(folder, face + "face=speaking\ncaption=Rain until four.\n")
        near(at(TALK), (0, 0, 0), "Talk under a reply")
        near(at((233, 330)), FIGURE, "the character under a reply")
        at = render(folder, face + "face=listening\nlevel=0\nring=true\n")
        near(at(TOP), YELLOW, "the listening meter")
        ring = at(RING)
        assert not (ring[0] > 180 and ring[1] < 90), f"the meter and the red ring both: {ring}"
        # No meter on these: the ring says the mic is on.
        for what, scenario in (("locked", "passcode=1234\npasslock=true\nadvance=900\nface=listening\nring=true\n"),
                               ("idle", "ring=true\n"),
                               ("Settings", "page=settings\nadvance=600\nring=true\n")):
            ring = render(folder, face + scenario)(RING)
            assert ring[0] > 180 and ring[1] < 90, f"{what}: no red ring with the mic on: {ring}"


if __name__ == "__main__":
    main()
