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

#include "muse_letters.h"

#if CONFIG_MUSE_CHARM_LETTERS
LV_FONT_DECLARE(muse_font_accents_16)
LV_FONT_DECLARE(muse_font_accents_20)
LV_FONT_DECLARE(muse_font_accents_28)
LV_FONT_DECLARE(muse_font_accents_39)

const lv_font_t *muse_letters(const lv_font_t *base)
{
    static struct {
        const lv_font_t *base;
        lv_font_t font;
    } made[10];
    static const struct {
        int line;   /* the tallest line it goes with */
        const lv_font_t *font;
    } ACCENTS[] = {
        { 19, &muse_font_accents_16 }, { 26, &muse_font_accents_20 }, { 35, &muse_font_accents_28 },
        { LV_COORD_MAX, &muse_font_accents_39 },
    };
    for (size_t i = 0; i < sizeof(made) / sizeof(made[0]); i++) {
        if (made[i].base == base || base == &made[i].font) {
            return &made[i].font;
        }
        if (!made[i].base) {
            size_t a = 0;
            while (lv_font_get_line_height(base) > ACCENTS[a].line) {
                a++;
            }
            made[i].font = *base;
            made[i].font.fallback = ACCENTS[a].font;
            made[i].base = base;
            return &made[i].font;
        }
    }
    return base;
}
#endif
