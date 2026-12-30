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

#pragma once

/*
 * The charm home's accented letters and emoji (CONFIG_MUSE_CHARM_LETTERS), in
 * its own type: Montserrat's Latin-1 letters at the size of the text around
 * them, then the emoji at 24 px. muse_text.c keeps those letters in captions
 * and shows others, such as Vietnamese, as their plain ones. Every screen of
 * the charm that shows a reply's words takes its font through here.
 */

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#if CONFIG_MUSE_CHARM_LETTERS
/* base, falling back to them. The same font for the same base, for good. LVGL's task. */
const lv_font_t *muse_letters(const lv_font_t *base);
#else
static inline const lv_font_t *muse_letters(const lv_font_t *base) { return base; }
#endif

#ifdef __cplusplus
}
#endif
