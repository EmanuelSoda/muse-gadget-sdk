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
"""The charm home (MUSE_SIM_UI=charm) as the StopWatch and the Waveshare 1.75C show it: the character
alone, the rim controls for a while after a tap, the account's picture cut from
its background, its animations, and the red mic ring wherever the sound wave
isn't on show."""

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
TALK, SPEAKER, CALL, WAVE, MIC = (50, 155), (416, 155), (400, 341), (420, 108), (438, 178)
ALONE = "advance=7000\n"   # the controls are gone
RING = (233, 463)
HEART, WHITE = (0xFF, 0x86, 0xAD), (0xFF, 0xFF, 0xFF)
NAP, FOOD = (400, 341), (171, 106)   # Nap in Call's place; the bottom of food's ring


def picture(path, background):
    """A figure 200 wide from y=100 to the bottom, on background(x, y)."""
    data = bytearray()
    for y in range(SIZE):
        for x in range(SIZE):
            data += bytes(FIGURE if 133 <= x < 333 and y >= 100 else background(x, y))
    path.write_bytes(b"P6\n%d %d\n255\n" % (SIZE, SIZE) + data)


def render(folder, scenario, board="stopwatch"):
    text, shot = folder / "scenario.txt", folder / "shot.ppm"
    text.write_text(BASE + scenario)
    env = dict(os.environ, MUSE_SIM_BOARD=board, MUSE_SIM_UI="charm", SDL_VIDEODRIVER="dummy")
    subprocess.run([SIMULATOR, "--headless", "--scenario", text, "--run-ms", "700", "--screenshot", shot],
                   env=env, check=True, capture_output=True, timeout=60)
    raw = shot.read_bytes()
    pixels = raw[-SIZE * SIZE * 3:]
    return lambda at: tuple(pixels[(at[1] * SIZE + at[0]) * 3:][:3])


def near(got, want, what, by=14):
    assert all(abs(a - b) <= by for a, b in zip(got, want)), f"{what}: {got}, not {want}"


def found(at, color, by=8):
    """The color, around the character's head."""
    return any(all(abs(a - b) <= by for a, b in zip(at((x, y)), color)) for x in range(80, 390, 2) for y in range(50, 200, 2))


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
            near(at((233, 400)), FIGURE, "the character")
            near(at((60, 400)), (0, 0, 0), "its background")
            at = render(folder, face + ALONE)
            for what, place in (("Talk", TALK), ("Speaker", SPEAKER), ("Call", (425, 290))):
                near(at(place), (0, 0, 0), f"{what} at rest")
            near(at((233, 130)), FIGURE, "the character's top, at rest")
            idle = face + "face=idle\n" + ALONE
            at = render(folder, idle + "tap=233,30\nadvance=600\n")
            near(at(TALK), YELLOW, "Talk after a tap beside the character")
            for x, y in ((230, 462), (234, 462), (150, 440), (316, 440)):   # smaller, it still ends at the round edge
                near(at((x, y)), FIGURE, f"the character at {x},{y}, smaller")
            # On the character, a tap is for it: it squashes, and nothing else comes up.
            at = render(folder, idle + "tap=233,200\n")
            near(at(TALK), (0, 0, 0), "Talk after a tap on the character")
            assert found(at, HEART), "no hearts for a tap"
            at = render(folder, idle + "shake=1\n")
            assert found(at, WHITE, 70), "no swirls for a shake"
            # The care page: Feed fills its ring; a nap dims the character; Done goes back.
            care = idle + "care=1 300 480 820 0 1 0\n"
            opened = care + "tap=233,30\nadvance=600\ntap=22,300\nadvance=700\n"
            at = render(folder, opened)
            near(at(NAP), (0x9D, 0x86, 0xFF), "Nap")
            near(at(FOOD), (0x2A, 0x2A, 0x32), "food, not half", 40)
            near(render(folder, opened + "tap=50,130\nadvance=300\n")(FOOD), YELLOW, "food after a meal", 40)
            near(render(folder, opened + "tap=444,300\nadvance=1500\n")((233, 420)), tuple(v * 120 // 255 for v in FIGURE),
                 "the character, asleep")
            near(render(folder, opened + "tap=22,300\nadvance=500\n")(CALL), GREEN, "Call after Done")
            # Hungry, it asks: a tap on that opens the page too.
            near(render(folder, idle + "care=1 100 480 820 0 1 0\nadvance=300\ntap=351,104\nadvance=700\n")(NAP),
                 (0x9D, 0x86, 0xFF), "Nap, by what it asks for")
        at = render(folder, face + "face=thinking\nadvance=600\n")
        near(at(CALL), (0, 0, 0), "Call while it works")
        at = render(folder, face + "advance=500\nspeaker=false\n")
        near(at(SPEAKER), RED, "Speaker, muted")
        at = render(folder, face + "face=speaking\ncaption=Rain until four.\n")
        near(at(TALK), (0, 0, 0), "Talk under a reply")
        near(at((233, 400)), FIGURE, "the character under a reply")
        near(at((233, 200)), (0, 0, 0), "the reply's page, under its last line")
        at = render(folder, face + "face=listening\nlevel=0\nring=true\n")
        near(at(WAVE), BLUE, "the sound wave")
        near(at(MIC), BLUE, "the microphone")
        near(at(TALK), (0, 0, 0), "Talk while listening")
        at = render(folder, face + ALONE + "accent=20c040\ncall=asked\ncall=live\nadvance=1500\n")
        near(at(WAVE), (0x20, 0xC0, 0x40), "the sound wave in a call, in the Muse's color")
        ring = at(RING)
        assert not (ring[0] > 180 and ring[1] < 90), f"the meter and the red ring both: {ring}"
        # Muse's words take the screen in a call over Wi-Fi: a tap on them, or on the character, brings End call.
        words = face + ALONE + "call=true\nface=speaking\ncaption=Rain until four.\nadvance=400\n"
        for tap, want in (("", (0, 0, 0)), ("tap=233,170\n", RED), ("tap=233,380\n", RED)):
            near(render(folder, words + tap)(CALL), want, f"End call over Muse's words, after {tap or 'nothing'}")
        # Accented letters and emoji are the reply's own: neither dropped nor made plain.
        page = [(x, y) for y in range(98, 236) for x in range(60, 406)]
        shown = {}
        for text in ("Perche", "Perch\u00e9", "Perche \U0001f60a"):
            at = render(folder, face + ALONE + f"face=speaking\ncaption={text}\n")
            shown[text] = [at(p) for p in page]
        plain_text, accent, smile = shown.values()
        assert plain_text != accent, "the accent is shown"
        assert any(r > 200 and 150 < g < 230 and b < 110 for r, g, b in smile), "the emoji is yellow"
        # The Waveshare 1.75C: Talk by its upper key, on the right, and Speaker, which has no key, across from it.
        at = render(folder, face + "advance=500\n", "w175")
        near(at((416, 155)), YELLOW, "the 1.75C's Talk")
        near(at((50, 155)), BLUE, "the 1.75C's Speaker")
        near(at((233, 400)), FIGURE, "the 1.75C's character")
        near(render(folder, face + ALONE, "w175")((416, 155)), (0, 0, 0), "the 1.75C's Talk at rest")
        # The light look: paper for black, behind the character too, and around a video's; the controls keep their colors.
        paper, ink = (0xFB, 0xF3, 0xE4), (0x1D, 0x1A, 0x2B)
        light = face + "look=light\nface=idle\n"
        at = render(folder, light, "w175")
        near(at((416, 155)), YELLOW, "Talk on paper")
        for place in ((233, 12), (60, 400), (233, 166)):
            near(at(place), paper, f"paper at {place}")
        near(at((233, 400)), FIGURE, "the character on paper")
        for turned in ("look=dark\nadvance=300\n", "look=auto\nclock=23:10\nadvance=11000\n"):   # and back
            near(render(folder, light + "advance=300\n" + turned, "w175")((60, 400)), (0, 0, 0), "black again")
        near(render(folder, face + "look=auto\nclock=10:24\nface=idle\nadvance=11000\n", "w175")((60, 400)), paper,
             "light by day")
        # An animation's black: paper around the character, still black in its eyes.
        eyes = folder / "eyes.rgb565"
        eyes.write_bytes(b"".join(b"\x00\x00" if y < 20 or not 20 <= x < 80 or 50 <= y < 70 and 40 <= x < 60 else b"\x00\xf8"
                                  for y in range(100) for x in range(100)))
        at = render(folder, light + f"clip.idle=100 100 1 1000 {eyes}\nadvance=900\n", "w175")
        near(at((233, 440)), (255, 0, 0), "the animated character")
        near(at((233, 460)), (0x10, 0x10, 0x10), "its eye")
        near(at((290, 450)), paper, "paper around the animated character")
        # Its outline, mixed with the black, is mixed with paper; dark that is the character's own stays: a hat, a frame.
        edge = folder / "edge.rgb565"
        gray = lambda v: (v >> 3 << 11 | v >> 2 << 5 | v >> 3).to_bytes(2, "little")
        edge.write_bytes(b"".join(gray(0 if x < 100 or x >= 300 or y < 100 else 110 if x in (100, 299) else 40 if y < 200 else 0 if 190 <= x < 210 and 290 <= y < 310 else
                                       0 if y >= 360 and (120 <= x < 190 or 240 <= x < 270) else 230)
                                  for y in range(400) for x in range(400)))
        at = render(folder, light + ALONE + f"clip.idle=400 400 1 1000 {edge}\nadvance=1500\n", "w175")
        for y, what in ((210, "beside its hat"), (400, "beside it")):
            near(at((125, y)), paper, f"paper {what}")
        assert min(min(at((x, 400))) for x in range(125, 145)) > 150, "a dark outline on paper"
        near(at((233, 210)), (40, 40, 40), "its dark hat")
        near(at((188, 455)), (0x10, 0x10, 0x10), "its black trousers")
        near(at((288, 455)), paper, "paper between its legs")
        assert max(max(at((x, 366))) for x in range(227, 239)) < 40, "its eye has holes"
        near(at((145, 210)), (40, 40, 40), "its dark hat near the edge")
        near(render(folder, light + "page=settings\nadvance=900\n", "w175")((233, 90)), WHITE, "a row on paper")
        # Turned: the picture stays upright, and Talk goes where its key is now.
        for tilt, talk, other in ((1, (381, 381), (50, 155)), (2, (85, 381), (416, 155)), (3, (50, 155), (416, 155))):
            at = render(folder, face + "face=idle\n" + ALONE + f"tilt={tilt}\nadvance=600\ntap=233,30\nadvance=600\n", "w175")
            near(at(talk), YELLOW, f"Talk, turned {tilt}")
            assert at(other) != at(talk), f"Talk is in two places, turned {tilt}"
            near(at((233, 300)), FIGURE, f"the character, turned {tilt}")
        # A fixed angle: the picture lies on its side, and a tap lands where it is drawn.
        at = render(folder, face + "face=idle\n" + ALONE + "orientation=1\nadvance=600\ntap=436,233\nadvance=600\n", "w175")
        near(at((60, 233)), FIGURE, "the character's feet at the left")
        near(at((311, 50)), YELLOW, "Talk, beside its key")
        # Two pictures, a second each: the character plays them, and works in its own.
        clip, work = folder / "clip.rgb565", folder / "work.rgb565"
        clip.write_bytes(b"\x00\xf8" * 10000 + b"\xe0\x07" * 10000)
        work.write_bytes(b"\x1f\x00" * 10000)
        clips = f"clip.idle=100 100 2 1000 {clip}\nclip.work=100 100 1 1000 {work}\n"
        seen = {render(folder, face + clips + f"advance={ms}\n")((233, 440)) for ms in (100, 600, 1100, 1600)}
        assert len(seen) > 1 and FIGURE not in seen, f"the animation doesn't play: {seen}"
        near(render(folder, face + clips + "clip.idle=none\nclip.work=none\nadvance=600\n")((233, 440)), FIGURE, "no animation")
        near(render(folder, face + clips + "face=thinking\nadvance=600\n")((233, 440)), (0, 0, 255), "at work")
        # The pages in the home's colors: Live call's round button and a pill; an answer to Muse's question.
        at = render(folder, face + "page=settings\nadvance=900\n")
        near(at((85, 120)), GREEN, "Live call's button")
        near(at((85, 201)), BLUE, "Sound's button")
        near(at((233, 90)), (0x1F, 0x1F, 0x25), "a row")
        near(render(folder, face + "options=Pizza|Salad\nadvance=900\n")((130, 154)), YELLOW, "an answer")
        near(render(folder, "tap=233,60\nadvance=900\ntap=233,145\nadvance=900\n")((85, 120)), GREEN,
             "Settings by the date, over the built-in character")
        # The clock opens Settings, and so does a drag to the left; a drag to the right goes back Home.
        up, left, right = "tap=233,60\nadvance=900\n", "stroke=400,300;300,300;200,300;60,300;up\nadvance=1200\n", \
            "stroke=60,300;160,300;260,300;400,300;up\nadvance=1200\n"
        for what, way in (("the clock", up + "tap=233,100\nadvance=900\n"), ("the gear", up + "tap=300,136\nadvance=900\n"),
                          ("a drag", left)):
            near(render(folder, face + way)((85, 120)), GREEN, f"Settings by {what}")
            near(render(folder, face + way + right)((233, 400)), FIGURE, f"back from Settings by {what}")
        # No meter on these: the ring says the mic is on.
        for what, scenario in (("locked", "passcode=1234\npasslock=true\nadvance=900\nface=listening\nring=true\n"),
                               ("idle", "ring=true\n"),
                               ("Settings", "page=settings\nadvance=600\nring=true\n")):
            ring = render(folder, face + scenario)(RING)
            assert ring[0] > 180 and ring[1] < 90, f"{what}: no red ring with the mic on: {ring}"


if __name__ == "__main__":
    main()
