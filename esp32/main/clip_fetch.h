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
/* The charm home's animations from the Muse's own files: a computer on the same account (mac/charm.py) makes them
 * for the character's picture and saves them there, and the gadget installs them over its session. No ESP-IDF. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* For all the owner's charms (mac/board_clips.py writes them): the same animations for the picture's copy that covers
 * the panel, and for the next one down, which a board keeps when the first is too large for it (mg_face.c). A file's
 * header names the copy it's for. */
#define CLIP_FETCH_PATH       "/fs/raw/workspace/devices/charm/animations.mav"
#define CLIP_FETCH_PATH_SMALL "/fs/raw/workspace/devices/charm/animations-small.mav"
#define CLIP_FETCH_CHUNK 8192

typedef struct {
    /* Bytes [offset, offset + len) of the file: false unless all of them came. */
    bool (*read)(size_t offset, uint8_t *out, size_t len);
    bool (*begin)(size_t size);
    bool (*chunk)(size_t offset, const uint8_t *data, size_t len);
    bool (*commit)(void);
    void (*abort)(void);
} clip_fetch_ops_t;

typedef enum {
    CLIP_FETCH_NONE,        /* no file, no answer, or not a pack */
    CLIP_FETCH_SAME,        /* the installed one */
    CLIP_FETCH_OTHER,       /* for another picture: its source in *other */
    CLIP_FETCH_INSTALLED,
    CLIP_FETCH_FAILED,      /* it should have been installed */
} clip_fetch_t;

/* Installs the file when it's for the picture `key` and isn't the installed one, whose 64-byte header is `have`
 * (NULL: none). buf: `room` bytes (64 to CLIP_FETCH_CHUNK), what one read may carry. */
clip_fetch_t clip_fetch(const clip_fetch_ops_t *ops, const uint8_t key[32], const uint8_t *have, uint8_t *buf,
                        size_t room, uint8_t other[32]);
