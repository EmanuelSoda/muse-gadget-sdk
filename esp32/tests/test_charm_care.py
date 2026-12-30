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
"""The charm's needs (muse_care.c) and the shake it feels (muse_shake_update), on the host."""
import math
import os
import shlex
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components/muse"
HARNESS = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "muse_care.h"
#include "muse_motion_core.h"

static void care(void)
{
    muse_care_t c, d;
    bool asks;
    const int64_t T = 1798639200;
    muse_care_init(&c);
    muse_care_age(&c, 0);
    assert(!c.at);                                   /* no clock: nothing ages */
    muse_care_age(&c, T);
    assert(c.need[0] == 650 && c.at == T);           /* the first time known */
    muse_care_age(&c, T + 2 * 3600);
    assert(c.need[0] == 450 && c.need[1] == 350 && c.need[2] == 675);
    for (int s = 1; s < 60; s++) muse_care_age(&c, c.at + 1);
    assert(c.at == T + 2 * 3600);                    /* seconds gather into minutes, or they'd round away */
    muse_care_age(&c, T + 30 * 3600);
    assert(!c.need[0] && !c.need[1] && !c.need[2]);  /* never under nothing */
    muse_care_lowest(&c, &asks);
    assert(!asks);                                   /* it doesn't ask a stranger */
    muse_care_feed(&c);
    assert(c.need[0] == 250 && muse_care_lowest(&c, &asks) == MUSE_CARE_FUN && asks);
    assert(!strcmp(muse_care_mood(&c), "Bored"));
    c.napping = true;
    muse_care_age(&c, T + 30 * 3600 + 600);
    assert(c.napping && c.need[2] == 500);
    muse_care_age(&c, T + 30 * 3600 + 1200);
    assert(!c.napping && c.need[2] == 1000);         /* rested, it wakes */
    muse_care_age(&c, T);
    assert(c.at == T && c.need[2] == 1000);          /* the clock set back */
    for (int i = 0; i < 9; i++) muse_care_play(&c), muse_care_feed(&c);
    assert(c.need[0] == 1000 && c.need[1] == 1000);
    char line[80];
    muse_care_write(&c, line, sizeof(line));
    memset(&d, 0, sizeof(d));
    assert(muse_care_read(&d, line) && !memcmp(c.need, d.need, sizeof(c.need)) && d.at == c.at && d.known);
    assert(!muse_care_read(&d, "") && !muse_care_read(&d, "1 5000 0 0 0 0 0") && !muse_care_read(&d, "9 1 1 1 0 0 0"));
    assert(d.at == c.at);
}

int main(int argc, char **argv)
{
    (void)argv;
    if (argc > 1) {
        care();
        return 0;
    }
    muse_shake_t s = { 0 };
    int ms, x, y, z, n = 0;
    while (scanf("%d %d %d %d", &ms, &x, &y, &z) == 4) {
        n += muse_shake_update(&s, (muse_motion_sample_t){ (int16_t)x, (int16_t)y, (int16_t)z }, (uint32_t)ms);
    }
    printf("%d\n", n);
    return 0;
}
"""


class CareTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        source, cls.binary = Path(cls.tmp.name) / "care.c", Path(cls.tmp.name) / "care"
        source.write_text(HARNESS)
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(MUSE),
                        str(source), str(MUSE / "muse_care.c"), str(MUSE / "muse_motion_core.c"), "-lm", "-o", str(cls.binary)],
                       check=True)

    def shakes(self, at, seconds=3.0, step=50):
        rows = "".join("%d %d %d %d\n" % (ms, *map(round, at(ms / 1000))) for ms in range(0, int(seconds * 1000), step))
        return int(subprocess.run([self.binary], input=rows, text=True, check=True, stdout=subprocess.PIPE).stdout)

    def test_needs_run_down_and_come_back(self):
        subprocess.run([self.binary, "care"], check=True)

    def test_a_shake_is_felt_from_any_side(self):
        for hz in (2.5, 4, 5.5):
            swing = lambda t, hz=hz: 1800 * math.sin(2 * math.pi * hz * t) if t > 0.5 else 0
            self.assertGreaterEqual(self.shakes(lambda t: (swing(t), 0, 1000)), 1, f"{hz} Hz, sideways")
            self.assertGreaterEqual(self.shakes(lambda t: (300, swing(t) * 0.7, 900 + swing(t) * 0.7)), 1, f"{hz} Hz, slanted")
        self.assertLessEqual(self.shakes(lambda t: (1800 * math.sin(2 * math.pi * 4 * t), 0, 1000)), 2)   # one at a time

    def test_ordinary_moves_are_not_shakes(self):
        self.assertEqual(self.shakes(lambda t: (20 * math.sin(90 * t), 0, 1000)), 0)                 # lying still
        self.assertEqual(self.shakes(lambda t: (350 * math.sin(2 * math.pi * 2 * t), 0, 1000 + 350 * math.sin(12 * t)), 20), 0)   # walking
        self.assertEqual(self.shakes(lambda t: (0, 1000 * math.sin(min(t, 1.5)), 1000 * math.cos(min(t, 1.5)))), 0)   # picked up
        self.assertEqual(self.shakes(lambda t: (0, 0, 3000 if 1 <= t < 1.05 else -500 if 1.05 <= t < 1.1 else 1000)), 0)   # put down hard


if __name__ == "__main__":
    unittest.main()
