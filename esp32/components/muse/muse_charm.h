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
 * StopWatch). At rest it is the character alone, large. A tap brings the clock
 * and thick colored controls that follow the rim beside the keys they stand
 * for, and it makes room for them. While it listens, a sound wave and a
 * microphone sit at the top right; a reply reads above it, under a small tag.
 * It answers a touch and a shake, and has needs to look after
 * (muse_charm_play.c, muse_care.h).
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
#define CHARM_LIVE   0xe5532d
#define CHARM_OFF    0x3a3a42
#define CHARM_INK    0x1a1204   /* icons on the controls */
#define CHARM_TEXT   0xffffff
#define CHARM_DIM    0xb9bac6
#define CHARM_PINK   0xff86ad
#define CHARM_NIGHT  0x9d86ff
#define CHARM_GRIP   0x5c5c68
#define CHARM_BUBBLE 0x26262e
#define CHARM_CARD   0x1f1f25   /* a row on the pages: Settings, the passcode, Status */
#define CHARM_PAPER  0xfbf3e4   /* the light look's ground, in place of black */
/* The charm home's color where it's on, else the page's own. */
#define CHARM_OR(charm, plain) (muse_charm_on() ? (charm) : (plain))

/* Rows on the 466 px panel. */
#define CHARM_FACE_W     340   /* the character's width */
#define CHARM_FACE_TOP   88    /* ...and its top, at rest */
#define CHARM_PIXEL_TOP  184   /* the built-in character's */
#define CHARM_REPLY_DROP 112   /* ...and how far it sinks while a reply shows */
#define CHARM_TAG_TOP    50
#define CHARM_PAGE_TOP   98    /* the reply's page */
#define CHARM_PAGE_BOTTOM 236
#define CHARM_PAGE_W     344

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
/* A control moved to `mid_deg`, and the character's own with the others: the screen turned. */
void muse_charm_rim_move(lv_obj_t *rim, int mid_deg);
void muse_charm_play_place(int talk_deg, int speaker_deg, int call_deg);
/* A free place for Call beside the other two. */
int muse_charm_call_deg(int talk, int speaker);

/* A rim control: a clickable arc with an icon. Only the arc takes touches. */
lv_obj_t *muse_charm_rim(lv_obj_t *parent, int mid_deg, int span_deg, muse_icon_t icon, uint32_t color);
void muse_charm_rim_set(lv_obj_t *rim, muse_icon_t icon, uint32_t color);
/* A hold's progress along the control, 0-1000. */
void muse_charm_rim_fill(lv_obj_t *rim, int permille);
/* Whether the screen point is on the control. */
bool muse_charm_rim_at(const lv_obj_t *rim, int x, int y);
/* Before a home is built: the last one's controls are gone with it. */
void muse_charm_rims_reset(void);

/* Small pictures drawn from shapes: on a control in place of its icon, and around the character. */
typedef enum {
    CHARM_SIGN_NONE, CHARM_SIGN_HEART, CHARM_SIGN_COOKIE, CHARM_SIGN_BALL, CHARM_SIGN_MOON, CHARM_SIGN_DONE,
    CHARM_SIGN_SWIRL, CHARM_SIGN_SPARK, CHARM_SIGN_Z,
} charm_sign_t;
/* r: half its size; ground: the color behind it (the moon's bite); turn: degrees (the swirl's). */
void muse_charm_sign_draw(lv_layer_t *layer, charm_sign_t sign, int cx, int cy, int r, uint32_t color, uint32_t ground,
                          int turn, lv_opa_t opa);
void muse_charm_rim_sign(lv_obj_t *rim, charm_sign_t sign);
/* The middle of the band at an angle, from the panel's top left. */
void muse_charm_rim_point(int deg, int *x, int *y);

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

/* The light look (Settings > Appearance): the colors above are the dark one's, and what stands for each on paper is
 * muse_theme_policy.c's. The character's pictures stay cut on black, which is drawn as the ground: anything of the
 * character's own is lighter than CHARM_EMPTY. */
#define CHARM_EMPTY(v) (((v) & 0xf79eu) == 0)   /* of RGB565; a video's black isn't quite */
uint32_t muse_charm_shade(uint32_t color);      /* a shape's, drawn without styles */
void muse_charm_theme_changed(uint16_t *rest);   /* LVGL's task, after the theme's tick; the still picture or NULL */
/* Automatic: light by day. Every frame. */
void muse_charm_daylight(void);

/* The color of the sound wave, the tag and the thinking arc. */
void muse_charm_accent_set(uint32_t rgb);
uint32_t muse_charm_accent(void);

/* The character's own animations, where the caller has them: n pictures of
 * w x h (RGB565), one after another, ms apart, black around the character,
 * their bottom at the panel's. Without one the still picture moves instead. */
typedef enum {
    CHARM_CLIP_IDLE,
    CHARM_CLIP_TALK,    /* listening and speaking (else idle's) */
    CHARM_CLIP_WORK,    /* thinking */
    CHARM_CLIP_WAVE,    /* once, for a tap */
    CHARM_CLIP_PLAY,    /* once, for a game */
    CHARM_CLIP_CHEER,   /* once, when it has all it needs */
    CHARM_CLIPS
} charm_clip_kind_t;
typedef struct {
    const uint16_t *px;
    int w, h, n, ms;
} charm_clip_t;
void muse_charm_clip_set(charm_clip_kind_t kind, const charm_clip_t *clip);   /* the pixels stay the caller's */
/* The same from a decoder, a picture at a time (the firmware's clips, muse_avatar_motion.h): w x h (RGB565), black
 * around the character, drawn as large as a clip whatever its size. rev changes with the picture. The pixels are
 * read by the next muse_charm_live_tick only; NULL: the still. */
void muse_charm_stream_set(const uint16_t *px, int w, int h, uint32_t rev);
/* The decoder plays the reaction under way: no drawing in its place. */
void muse_charm_stream_reacts(void);
#define CHARM_CLIP_PX 400   /* an animation's size on the panel, at rest */

/* Where the character stands. */
typedef enum {
    CHARM_AT_REST,      /* large, alone */
    CHARM_AT_TALK,      /* beside the sound wave */
    CHARM_AT_CONTROLS,  /* under the clock */
    CHARM_AT_REPLY,     /* under the reply's page */
    CHARM_AT_CARD       /* under a full card (muse_card.h) */
} charm_place_t;

/* The placed picture, moving (LVGL's task). muse_charm_live takes a copy to
 * draw from, NULL without the memory; the tick draws the pose for the mode,
 * the voice's level and what was done to it (muse_charm_react). */
uint16_t *muse_charm_live(uint16_t *rest, bool fresh);
void muse_charm_live_tick(lv_obj_t *img, const uint16_t *rest, muse_mode_t mode, charm_place_t place, float level);

/* What was done to it. Each plays once over whatever it is doing, but the nap, which lasts until CHARM_CALM. */
typedef enum {
    CHARM_CALM,
    CHARM_POKED,     /* touched on the head: squashes and springs back, with hearts */
    CHARM_TICKLED,   /* on the body: giggles */
    CHARM_DIZZY,     /* shaken: sways, swirls round its head */
    CHARM_EATING,
    CHARM_PLAYING,
    CHARM_CHEERING,
    CHARM_NAPPING,
} charm_react_t;
void muse_charm_react(charm_react_t what, int toward);   /* toward: the side, -1 to 1 */
charm_react_t muse_charm_reacting(uint32_t *ms);         /* ...and for how long already; LVGL's task */
bool muse_charm_reaction_clip(void);                     /* its own animation shows it */
/* Whether the character is at the screen point, as drawn now. */
bool muse_charm_at(int x, int y);
/* Its head: the middle, and the size of the character (1: at rest). */
void muse_charm_head(int *x, int *y, float *size);
/* How far to one side the reaction has the built-in character now, which has no pose() to bend. */
int muse_charm_sway(void);

/*
 * Playing with it (muse_charm_play.c): what a tap on the home does, the
 * drawings around the character, and the care page: three needs in the
 * clock's place, with Feed, Play, Nap and Done on the rim. LVGL's task, but
 * muse_charm_shaken().
 */
void muse_charm_play_build(lv_obj_t *home, int talk_deg, int speaker_deg, int call_deg);
/* A tap at the screen point, the home idle. True: the character's, or the care page's. */
bool muse_charm_play_tap(int x, int y);
/* Every frame the face shows; free: the home is idle and in view. */
void muse_charm_play_tick(bool free, bool controls_up);
bool muse_charm_care_on(void);
void muse_charm_care_open(bool on);
lv_obj_t *muse_charm_care_button(void);     /* the rim control that opens it, the home's to show */
const char *muse_charm_care_mood(void);
/* As kept (muse_care.h's line): a saved one, or a scenario's. */
bool muse_charm_care_set(const char *line);
/* The gadget was shaken. Any task. */
void muse_charm_shaken(void);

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
static inline void muse_charm_rim_move(lv_obj_t *rim, int mid_deg) { (void)rim; (void)mid_deg; }
static inline void muse_charm_play_place(int talk, int speaker, int call) { (void)talk; (void)speaker; (void)call; }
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
static inline uint16_t *muse_charm_live(uint16_t *r, bool f) { (void)r; (void)f; return NULL; }
typedef enum { CHARM_AT_REST, CHARM_AT_TALK, CHARM_AT_CONTROLS, CHARM_AT_REPLY, CHARM_AT_CARD } charm_place_t;
typedef enum { CHARM_CALM, CHARM_DIZZY, CHARM_NAPPING } charm_react_t;
static inline charm_react_t muse_charm_reacting(uint32_t *ms) { (void)ms; return CHARM_CALM; }
static inline int muse_charm_sway(void) { return 0; }
static inline void muse_charm_theme_changed(uint16_t *rest) { (void)rest; }
static inline void muse_charm_daylight(void) { }
static inline void muse_charm_rims_reset(void) { }
static inline void muse_charm_play_build(lv_obj_t *h, int t, int s, int c) { (void)h; (void)t; (void)s; (void)c; }
static inline bool muse_charm_play_tap(int x, int y) { (void)x; (void)y; return false; }
static inline void muse_charm_play_tick(bool f, bool c) { (void)f; (void)c; }
static inline bool muse_charm_care_on(void) { return false; }
static inline void muse_charm_care_open(bool on) { (void)on; }
static inline lv_obj_t *muse_charm_care_button(void) { return NULL; }
static inline const char *muse_charm_care_mood(void) { return ""; }
static inline bool muse_charm_care_set(const char *l) { (void)l; return false; }
static inline void muse_charm_shaken(void) { }
static inline void muse_charm_live_tick(lv_obj_t *i, const uint16_t *r, muse_mode_t m, charm_place_t p, float l)
{
    (void)i; (void)r; (void)m; (void)p; (void)l;
}
static inline void muse_charm_stream_set(const uint16_t *p, int w, int h, uint32_t r)
{
    (void)p; (void)w; (void)h; (void)r;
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
