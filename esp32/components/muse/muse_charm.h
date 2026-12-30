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
 * The charm home: another look for the v1.0 home on a 466 px round panel (the
 * StopWatch). Text at the top, the character at the bottom, and thick colored
 * controls that follow the rim beside the keys they stand for. During a turn
 * the Talk control grows into a level meter (listening), a short arc runs
 * round the rim (thinking), and the reply reads above the character.
 *
 * CONFIG_MUSE_UI_CHARM in firmware; MUSE_SIM_UI=charm in the simulator, which
 * has every board in one program. muse_home.c and muse_ui.c ask
 * muse_charm_on() and use the pieces here. LVGL's task only, except
 * muse_charm_on() and muse_charm_place().
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "muse_icons.h"
#include "muse_state.h"
#if defined(ESP_PLATFORM)
#include "sdkconfig.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* The palette. Yellow and blue are the StopWatch's own key colors. */
#define CHARM_YELLOW 0xffc83d
#define CHARM_BLUE   0x5aaeff
#define CHARM_GREEN  0x35c77b
#define CHARM_RED    0xf0525a
#define CHARM_OFF    0x3a3a42
#define CHARM_INK    0x1a1204   /* icons on the controls */
#define CHARM_TEXT   0xffffff
#define CHARM_DIM    0xb9bac6

/* Rows on the 466 px panel. */
#define CHARM_FACE_W     250   /* the character's width */
#define CHARM_FACE_TOP   184   /* ...and its top, at rest */
#define CHARM_REPLY_DROP 112   /* how far it sinks while a reply shows */
#define CHARM_PAGE_TOP   92    /* the reply's page */
#define CHARM_PAGE_BOTTOM 288
#define CHARM_PAGE_W     316

#if MUSE_HOME_UI && (MUSE_TYPE_ALL || CONFIG_MUSE_UI_CHARM)
#if MUSE_TYPE_ALL
bool muse_charm_on(void);
void muse_charm_set(bool on);   /* before the UI is built */
#else
static inline bool muse_charm_on(void) { return true; }
#endif

/* Where a control goes for a key hint at (x, y) from the panel's center: its
 * middle, in degrees clockwise from 3 o'clock, kept clear of the clock. */
int muse_charm_key_deg(int x, int y);
/* A free place for Call beside the other two. */
int muse_charm_call_deg(int talk, int speaker);

/* A rim control: a clickable arc with an icon. Only the arc takes touches. */
lv_obj_t *muse_charm_rim(lv_obj_t *parent, int mid_deg, int span_deg, muse_icon_t icon, uint32_t color);
void muse_charm_rim_set(lv_obj_t *rim, muse_icon_t icon, uint32_t color);
/* A hold's progress along the control, 0-1000. */
void muse_charm_rim_fill(lv_obj_t *rim, int permille);
/* Whether the screen point is on the control. */
bool muse_charm_rim_at(const lv_obj_t *rim, int x, int y);

/* The turn's layer, over the home. */
void muse_charm_turn_build(lv_obj_t *face);
/* Every frame the face shows. mode: MUSE_MODE_IDLE to clear it; text: the
 * page has words (else "Thinking" stands in); name: the Muse's, over a reply. */
void muse_charm_turn_tick(muse_mode_t mode, float level, bool text, const char *name);
/* The listening meter shows: it says the mic is on, so the red ring needn't. */
bool muse_charm_listening(void);

/*
 * The account's picture, as decoded for the whole w x h panel (RGB565, native
 * order), placed on the charm home: its plain background cut away, the
 * character CHARM_FACE_W wide with its top at CHARM_FACE_TOP, black around it.
 * A picture with no plain background is shown in a disc instead. Changes src
 * (the background turns black); mask is w x h bytes of work.
 */
void muse_charm_place(uint16_t *src, uint8_t *mask, uint16_t *dst, int w, int h);

/* The placed picture, moving (LVGL's task). muse_charm_live takes a copy to
 * draw from, NULL without the memory; the tick bends it for the mode, the
 * voice's level and a tap (happy, 0-1), redrawing only the character. */
uint16_t *muse_charm_live(const uint16_t *rest);
void muse_charm_live_tick(lv_obj_t *img, const uint16_t *rest, muse_mode_t mode, float level, float happy);

/* Settings > Character's two discs: the Muse's (its picture small, from the
 * last placed one shown, muse_charm_thumb_set) and the built-in one's. */
void muse_charm_thumb_set(const uint16_t *face);
/* The account's picture is forgotten: its small one goes too. Any task; done by
 * the next muse_charm_thumb_sync (LVGL's, every frame). */
void muse_charm_thumb_forget(void);
void muse_charm_thumb_sync(void);
int muse_charm_thumb_count(void);   /* pictures so far: another means the discs are due again */
lv_obj_t *muse_charm_pick(lv_obj_t *parent, bool builtin);
/* Picked: larger, in a yellow ring. Centered on the panel's (cx, cy). */
void muse_charm_pick_set(lv_obj_t *pick, bool picked, int cx, int cy);
#else
static inline bool muse_charm_on(void) { return false; }
static inline int muse_charm_key_deg(int x, int y) { (void)x; (void)y; return 0; }
static inline int muse_charm_call_deg(int t, int s) { (void)t; (void)s; return 0; }
static inline lv_obj_t *muse_charm_rim(lv_obj_t *p, int m, int s, muse_icon_t i, uint32_t c)
{
    (void)p; (void)m; (void)s; (void)i; (void)c;
    return NULL;
}
static inline void muse_charm_rim_set(lv_obj_t *r, muse_icon_t i, uint32_t c) { (void)r; (void)i; (void)c; }
static inline void muse_charm_rim_fill(lv_obj_t *r, int p) { (void)r; (void)p; }
static inline bool muse_charm_rim_at(const lv_obj_t *r, int x, int y) { (void)r; (void)x; (void)y; return false; }
static inline void muse_charm_turn_build(lv_obj_t *f) { (void)f; }
static inline void muse_charm_turn_tick(muse_mode_t m, float l, bool t, const char *n)
{
    (void)m; (void)l; (void)t; (void)n;
}
static inline bool muse_charm_listening(void) { return false; }
static inline void muse_charm_place(uint16_t *s, uint8_t *m, uint16_t *d, int w, int h)
{
    (void)s; (void)m; (void)d; (void)w; (void)h;
}
static inline uint16_t *muse_charm_live(const uint16_t *r) { (void)r; return NULL; }
static inline void muse_charm_live_tick(lv_obj_t *i, const uint16_t *r, muse_mode_t m, float l, float h)
{
    (void)i; (void)r; (void)m; (void)l; (void)h;
}
static inline void muse_charm_thumb_set(const uint16_t *f) { (void)f; }
static inline void muse_charm_thumb_forget(void) { }
static inline void muse_charm_thumb_sync(void) { }
static inline int muse_charm_thumb_count(void) { return 0; }
static inline lv_obj_t *muse_charm_pick(lv_obj_t *p, bool b) { (void)p; (void)b; return NULL; }
static inline void muse_charm_pick_set(lv_obj_t *o, bool p, int x, int y) { (void)o; (void)p; (void)x; (void)y; }
#endif

#ifdef __cplusplus
}
#endif
