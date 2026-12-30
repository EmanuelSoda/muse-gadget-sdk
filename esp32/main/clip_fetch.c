/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "clip_fetch.h"

#include <string.h>

#include "muse_avatar_pack.h"

#define SOURCE_AT 28   /* the picture's key in a pack's header (tools/muse/avatar_clips.py, HEADER) */
#define TRIES     3

static bool read_some(const clip_fetch_ops_t *ops, size_t offset, uint8_t *out, size_t len)
{
    for (int i = 0; i < TRIES; i++) {
        if (ops->read(offset, out, len)) {
            return true;
        }
    }
    return false;
}

clip_fetch_t clip_fetch(const clip_fetch_ops_t *ops, const uint8_t key[32], const uint8_t *have, uint8_t *buf,
                        size_t room, uint8_t other[32])
{
    uint8_t head[MUSE_AVATAR_PACK_HEADER];
    if (room < sizeof(head) || !ops->read(0, head, sizeof(head)) || memcmp(head, "MAVPK01", 8)) {
        return CLIP_FETCH_NONE;
    }
    size_t size = head[8] | (size_t)head[9] << 8 | (size_t)head[10] << 16 | (size_t)head[11] << 24;
    if (size <= sizeof(head) || size > MUSE_AVATAR_PACK_MAX) {
        return CLIP_FETCH_NONE;
    }
    if (memcmp(head + SOURCE_AT, key, 32)) {
        memcpy(other, head + SOURCE_AT, 32);
        return CLIP_FETCH_OTHER;
    }
    if (have && !memcmp(have, head, sizeof(head))) {   /* its length, content CRC and picture */
        return CLIP_FETCH_SAME;
    }
    if (!ops->begin(size)) {
        return CLIP_FETCH_FAILED;
    }
    for (size_t at = 0; at < size;) {
        size_t n = size - at < room ? size - at : room;
        if (!read_some(ops, at, buf, n)) {
            ops->abort();
            return CLIP_FETCH_FAILED;
        }
        if (!ops->chunk(at, buf, n)) {
            return CLIP_FETCH_FAILED;   /* another picture or owner now, or an install over USB took its place */
        }
        at += n;
    }
    /* Checks every length and CRC first: a file replaced while it was read isn't installed. */
    return ops->commit() ? CLIP_FETCH_INSTALLED : CLIP_FETCH_FAILED;
}
