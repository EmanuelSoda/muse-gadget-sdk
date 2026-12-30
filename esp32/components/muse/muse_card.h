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
 * Answer cards for the charm home: Muse answers a question with a screen as well as with words (display.card). A
 * small colored tag, then a few words or a large value with its picture, then up to four columns or three lines, with
 * the character below. In rain it holds an umbrella.
 *
 * Firmware offers the command over Link (noise_control.cpp, app.c), the simulator over its bridge (mac/charm.py).
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "muse_charm.h"
#include "muse_state.h"
#if defined(ESP_PLATFORM)
#include "sdkconfig.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cJSON cJSON;

/* Offers display.card: its description and parameters, into link.register's commands. */
void muse_card_advertise(cJSON *commands);

/* display.card's parameters. NULL once the card is taken: it shows from the next frame. Else what is wrong with them,
 * in words for Muse. Any task. */
const char *muse_card_command(const cJSON *params);

#if MUSE_HOME_UI && (MUSE_TYPE_ALL || CONFIG_MUSE_UI_CHARM)
/* The rest on LVGL's task. */
void muse_card_build(lv_obj_t *face);
/* Every frame the face shows. free: nothing else has the screen (a call, the passcode). A new question ends the card. */
void muse_card_tick(muse_mode_t mode, bool free);
/* A card is on show: the reply is spoken without its page. */
bool muse_card_up(void);
/* Where the character stands under it. */
charm_place_t muse_card_place(void);
/* A tap. False: there was no card. */
bool muse_card_dismiss(void);
#else
static inline void muse_card_build(lv_obj_t *face) { (void)face; }
static inline void muse_card_tick(muse_mode_t mode, bool free) { (void)mode; (void)free; }
static inline bool muse_card_up(void) { return false; }
static inline charm_place_t muse_card_place(void) { return CHARM_AT_REST; }
static inline bool muse_card_dismiss(void) { return false; }
#endif

#ifdef __cplusplus
}
#endif
