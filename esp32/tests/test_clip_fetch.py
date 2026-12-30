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

"""The charm home's animations from the Muse's files (main/clip_fetch.c), with a pack the real tool makes."""
import importlib.util
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("avatar_clips", ROOT / "tools/muse/avatar_clips.py")
clips = importlib.util.module_from_spec(spec)
spec.loader.exec_module(clips)

HARNESS = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clip_fetch.h"
#include "muse_avatar_pack.h"
static uint8_t file[300000], staged[300000], key[32];
static size_t file_len, staged_len;
static int reads, fails, begun, aborted, committed, swap_at = -1, refuse_chunk;
static bool rd(size_t off, uint8_t *out, size_t len)
{
    reads++;
    if (fails) { fails--; return false; }
    if (reads == swap_at) file[file_len - 1] ^= 1;   /* replaced while it's read */
    if (off + len > file_len) return false;
    memcpy(out, file + off, len);
    return true;
}
static bool bg(size_t n) { begun++; staged_len = 0; return n == file_len; }
static bool ch(size_t off, const uint8_t *d, size_t n)
{
    if (refuse_chunk) return false;
    assert(off == staged_len);
    memcpy(staged + off, d, n); staged_len += n;
    return true;
}
static bool cm(void)
{
    muse_avatar_pack_t p;
    bool ok = staged_len == file_len && muse_avatar_pack_parse(staged, staged_len, key, &p);
    committed += ok;
    return ok;
}
static void ab(void) { aborted++; }
int main(int argc, char **argv)
{
    static const clip_fetch_ops_t ops = { rd, bg, ch, cm, ab };
    uint8_t *buf = malloc(1000), other[32] = {0}, have[64];
    assert(argc == 2);
    assert(clip_fetch(&ops, key, NULL, buf, 1000, other) == CLIP_FETCH_NONE && !begun);   /* no file */
    FILE *f = fopen(argv[1], "rb");
    assert(f); file_len = fread(file, 1, sizeof(file), f); fclose(f);
    memset(key, 7, 32);
    assert(clip_fetch(&ops, key, NULL, buf, 63, other) == CLIP_FETCH_NONE);
    memcpy(have, file, 64);
    assert(clip_fetch(&ops, key, have, buf, 1000, other) == CLIP_FETCH_SAME && !begun);
    have[60] ^= 1;
    reads = 0;
    assert(clip_fetch(&ops, key, have, buf, 1000, other) == CLIP_FETCH_INSTALLED);
    assert(committed == 1 && !memcmp(staged, file, file_len) && reads == 1 + (int)((file_len + 999) / 1000));
    key[0] = 8;   /* another picture on the board */
    begun = 0;
    assert(clip_fetch(&ops, key, NULL, buf, 1000, other) == CLIP_FETCH_OTHER && !begun && other[0] == 7 && other[31] == 7);
    key[0] = 7;
    reads = 0; swap_at = 3;
    assert(clip_fetch(&ops, key, NULL, buf, 1000, other) == CLIP_FETCH_FAILED && committed == 1);
    file[file_len - 1] ^= 1; swap_at = -1;
    refuse_chunk = 1; aborted = 0;
    assert(clip_fetch(&ops, key, NULL, buf, 1000, other) == CLIP_FETCH_FAILED && !aborted);
    refuse_chunk = 0;
    size_t whole = file_len; file_len -= 10;   /* cut short: every try of the last piece fails */
    file[8] = (uint8_t)whole;
    static clip_fetch_ops_t any; any = ops;
    assert(clip_fetch(&any, key, NULL, buf, 1000, other) == CLIP_FETCH_FAILED);
    file_len = whole;
    uint8_t size3 = file[11]; file[11] = 0x7f;   /* an absurd size */
    assert(clip_fetch(&ops, key, NULL, buf, 1000, other) == CLIP_FETCH_NONE);
    file[11] = size3;
    file[0] = 'X';
    assert(clip_fetch(&ops, key, NULL, buf, 1000, other) == CLIP_FETCH_NONE);
    free(buf);
    puts("PASS");
}
'''


class ClipFetch(unittest.TestCase):
    def test_a_pack_is_installed_once_whole_and_only_for_its_picture(self):
        unit = b"\x00\x00\x00\x01\x09\x10\x00\x00\x01\x65" + bytes(range(1, 200)) * 6
        pack = clips.make_pack(bytes([7]) * 32, {"idle": [unit] * 8, "waking": [unit] * 4}, 240, 12)
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp)
            (stage / "t.c").write_text(HARNESS)
            (stage / "pack").write_bytes(pack)
            subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                            *sanitizer_flags(), "-I", ROOT / "main", "-I", ROOT / "components/muse", stage / "t.c",
                            ROOT / "main/clip_fetch.c", ROOT / "components/muse/muse_avatar_pack.c", "-o", stage / "t"],
                           check=True)
            self.assertIn("PASS", subprocess.run([stage / "t", stage / "pack"], check=True, capture_output=True,
                                                 text=True).stdout)


if __name__ == "__main__":
    unittest.main()
