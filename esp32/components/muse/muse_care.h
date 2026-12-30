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

/*
 * The charm's little needs: food, fun and rest, each 0-1000, that run down over
 * hours and come back when it is fed, played with or put to bed. Nothing bad
 * happens at 0: it only asks. Pure code, no clock of its own: the caller gives
 * the time in seconds, 0 while it doesn't know it (nothing ages then).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { MUSE_CARE_FOOD, MUSE_CARE_FUN, MUSE_CARE_REST, MUSE_CARE_NEEDS } muse_care_need_t;

typedef struct {
    int16_t need[MUSE_CARE_NEEDS];
    bool napping;
    bool known;      /* the person has looked after it once: it may ask */
    int64_t at;      /* when the needs were this, 0: not known */
} muse_care_t;

#define MUSE_CARE_LOW 250   /* under this it asks */

void muse_care_init(muse_care_t *c);
/* The needs as they are now. A nap fills rest and ends when it's full. */
void muse_care_age(muse_care_t *c, int64_t now);
void muse_care_feed(muse_care_t *c);
void muse_care_play(muse_care_t *c);
void muse_care_pet(muse_care_t *c);
/* The need that is lowest, and whether it is low enough to ask for. */
muse_care_need_t muse_care_lowest(const muse_care_t *c, bool *asks);
/* "Hungry", "Bored", "Sleepy", "Napping", "Happy", "Doing fine". */
const char *muse_care_mood(const muse_care_t *c);
/* As one short line to keep, and back. False: not such a line, c unchanged. */
void muse_care_write(const muse_care_t *c, char *out, size_t size);
bool muse_care_read(muse_care_t *c, const char *line);
