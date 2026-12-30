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

#include "muse_care.h"

#include <inttypes.h>
#include <stdio.h>

#define FULL 1000

/* Seconds from full to nothing: a meal, a game, a night. */
static const int32_t LASTS_S[MUSE_CARE_NEEDS] = { 10 * 3600, 8 * 3600, 16 * 3600 };
#define NAP_S (20 * 60)   /* and from nothing to rested */

static void add(int16_t *v, int32_t by)
{
    int32_t n = *v + by;
    *v = (int16_t)(n < 0 ? 0 : n > FULL ? FULL : n);
}

void muse_care_init(muse_care_t *c)
{
    *c = (muse_care_t){ .need = { 650, 600, 800 } };
}

void muse_care_age(muse_care_t *c, int64_t now)
{
    if (!now) {
        return;
    }
    int64_t gone = c->at ? now - c->at : 0;
    if (!c->at || gone < 0) {
        c->at = now;   /* the clock was just set, or set back */
        return;
    }
    if (gone < 60) {
        return;   /* whole minutes, or the small steps round to nothing */
    }
    if (gone > 7 * 24 * 3600) {
        gone = 7 * 24 * 3600;
    }
    c->at = now;
    int32_t s = (int32_t)gone;
    for (int i = 0; i < MUSE_CARE_NEEDS; i++) {
        if (i == MUSE_CARE_REST && c->napping) {
            int32_t need_s = (int32_t)((int64_t)(FULL - c->need[i]) * NAP_S / FULL);
            if (s < need_s) {
                add(&c->need[i], (int32_t)((int64_t)s * FULL / NAP_S));
            } else {
                c->need[i] = FULL;
                c->napping = false;
                add(&c->need[i], -(int32_t)((int64_t)(s - need_s) * FULL / LASTS_S[i]));
            }
        } else {
            add(&c->need[i], -(int32_t)((int64_t)s * FULL / LASTS_S[i]));
        }
    }
}

void muse_care_feed(muse_care_t *c)
{
    c->known = true;
    c->napping = false;
    add(&c->need[MUSE_CARE_FOOD], 250);
}

void muse_care_play(muse_care_t *c)
{
    c->known = true;
    c->napping = false;
    add(&c->need[MUSE_CARE_FUN], 250);
    add(&c->need[MUSE_CARE_REST], -40);
}

void muse_care_pet(muse_care_t *c)
{
    add(&c->need[MUSE_CARE_FUN], 20);
}

muse_care_need_t muse_care_lowest(const muse_care_t *c, bool *asks)
{
    int low = 0;
    for (int i = 1; i < MUSE_CARE_NEEDS; i++) {
        if (c->need[i] < c->need[low]) low = i;
    }
    if (asks) {
        *asks = c->known && !c->napping && c->need[low] < MUSE_CARE_LOW;
    }
    return (muse_care_need_t)low;
}

const char *muse_care_mood(const muse_care_t *c)
{
    static const char *const ASKS[MUSE_CARE_NEEDS] = { "Hungry", "Bored", "Sleepy" };
    if (c->napping) {
        return "Napping";
    }
    muse_care_need_t low = muse_care_lowest(c, NULL);
    return c->need[low] < MUSE_CARE_LOW ? ASKS[low] : c->need[low] >= 700 ? "Happy" : "Doing fine";
}

void muse_care_write(const muse_care_t *c, char *out, size_t size)
{
    snprintf(out, size, "1 %d %d %d %d %d %" PRId64, c->need[0], c->need[1], c->need[2], c->napping, c->known, c->at);
}

bool muse_care_read(muse_care_t *c, const char *line)
{
    int v, need[MUSE_CARE_NEEDS], napping, known;
    int64_t at;
    if (!line || sscanf(line, "%d %d %d %d %d %d %" SCNd64, &v, &need[0], &need[1], &need[2], &napping, &known, &at) != 7 ||
        v != 1 || at < 0) {
        return false;
    }
    for (int i = 0; i < MUSE_CARE_NEEDS; i++) {
        if (need[i] < 0 || need[i] > FULL) return false;
    }
    for (int i = 0; i < MUSE_CARE_NEEDS; i++) {
        c->need[i] = (int16_t)need[i];
    }
    c->napping = napping != 0;
    c->known = known != 0;
    c->at = at;
    return true;
}
