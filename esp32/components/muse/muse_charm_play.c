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

/* Playing with the character, and looking after it (muse_charm.h). */

#include "muse_charm.h"
#include "muse_theme_lvgl.h"

#if MUSE_HOME_UI && (MUSE_TYPE_ALL || CONFIG_MUSE_UI_CHARM)

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "muse_care.h"
#include "muse_home.h"
#include "muse_settings.h"
#include "muse_type.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define PANEL 466
#define MID   (PANEL / 2)

#define CARE_MS     30000   /* the care page goes by itself after this long untouched */
#define SAVE_MS     3000    /* saved this long after the last change: a burst of taps is one write */
#define POKES       6       /* this many touches in a row and it's dizzy */
#define POKES_MS    700     /* ...each within this of the last */
#define METER_Y     84      /* the needs' row, in the clock's place */
#define METER_STEP  62
#define METER_R     24
#define ASK_X       (MID + 118)   /* what it asks for, beside its head */
#define ASK_Y       104
#define ASK_R       26
#define COOKIE      0xd9a066
#define COOKIE_CHIP 0x5b3a1e
#define BUBBLE      CHARM_BUBBLE
#define HINT_MS     3500
#define NIGHT_OPA   135     /* the light, out for a nap */

static const struct { charm_sign_t sign; uint32_t color; } NEEDS[MUSE_CARE_NEEDS] = {
    { CHARM_SIGN_COOKIE, CHARM_YELLOW }, { CHARM_SIGN_BALL, CHARM_BLUE }, { CHARM_SIGN_MOON, CHARM_NIGHT },
};

static muse_care_t s_care;
static bool s_loaded, s_open, s_asks, s_dark, s_grip;
static uint32_t s_used_at, s_change_at;
static bool s_unsaved;
static lv_obj_t *s_layer, *s_button, *s_rim[4];   /* Feed, Play, Nap, Done */
static int s_feed_deg;
static atomic_bool s_shake;
static int s_pokes;
static uint32_t s_poke_at;
static lv_obj_t *s_hint;   /* where the controls are, until they were found once */
static uint32_t s_hint_at;
static bool s_found;
static bool s_cheer;   /* once the reaction going now is over */

/* What is drawn around the character now. */
typedef struct {
    charm_sign_t sign;
    int x, y, r, turn;
    uint32_t color, ground;
    lv_opa_t opa;
} mark_t;
#define MARKS 8
static mark_t s_marks[MARKS];
static size_t s_mark_n;

static int64_t clock_s(void)
{
    time_t t = time(NULL);
    return t > 1600000000 ? (int64_t)t : 0;   /* a gadget that hasn't been told the time counts from 1970 */
}

static void changed(void)
{
    s_unsaved = true;
    s_change_at = lv_tick_get();
    lv_obj_invalidate(s_layer);
}

bool muse_charm_care_set(const char *line)
{
    bool ok = muse_care_read(&s_care, line);
    if (ok) {
        s_loaded = true;
        if (s_layer) lv_obj_invalidate(s_layer);
    }
    return ok;
}

bool muse_charm_care_on(void) { return s_open; }
lv_obj_t *muse_charm_care_button(void) { return s_button; }
const char *muse_charm_care_mood(void) { return s_care.known ? muse_care_mood(&s_care) : "Feed, play or nap"; }
void muse_charm_shaken(void) { atomic_store(&s_shake, true); }

/* ---- drawing ------------------------------------------------------------- */

static void draw_ring(lv_layer_t *layer, int cx, int cy, int r, int a0, int a1, int width, uint32_t color)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx;
    d.center.y = cy;
    d.radius = (uint16_t)r;
    d.width = width;
    d.start_angle = a0;
    d.end_angle = a1;
    d.color = lv_color_hex(muse_charm_shade(color));
    d.rounded = 1;
    lv_draw_arc(layer, &d);
}

static void draw_box(lv_layer_t *layer, int x0, int y0, int x1, int y1, uint32_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(muse_charm_shade(color));
    d.bg_opa = opa;
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = { x0, y0, x1, y1 };
    lv_draw_rect(layer, &d, &a);
}

static void on_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(s_layer, &c);
    if (s_dark) {
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_color = lv_color_black();
        d.bg_opa = NIGHT_OPA;
        lv_draw_rect(layer, &d, &c);
    }
    if (s_open) {
        for (int i = 0; i < MUSE_CARE_NEEDS; i++) {
            int x = c.x1 + MID + (i - 1) * METER_STEP, y = c.y1 + METER_Y, v = s_care.need[i];
            draw_ring(layer, x, y, METER_R, 0, 360, 5, CHARM_OFF);
            if (v > 0) {
                draw_ring(layer, x, y, METER_R, 270, 270 + (v < 20 ? 7 : v * 360 / 1000), 5,
                          v < MUSE_CARE_LOW ? CHARM_RED : NEEDS[i].color);
            }
            muse_charm_sign_draw(layer, NEEDS[i].sign, x, y, 10, CHARM_TEXT, 0, 270, LV_OPA_COVER);
        }
    }
    if (s_grip) {   /* a tap up here, beside the character, brings the clock and the controls */
        draw_box(layer, c.x1 + MID - 20, c.y1 + 34, c.x1 + MID + 20, c.y1 + 39, CHARM_GRIP, LV_OPA_COVER);
    }
    if (s_asks) {
        muse_care_need_t low = muse_care_lowest(&s_care, NULL);
        draw_box(layer, c.x1 + ASK_X - ASK_R, c.y1 + ASK_Y - ASK_R, c.x1 + ASK_X + ASK_R, c.y1 + ASK_Y + ASK_R, BUBBLE, LV_OPA_COVER);
        draw_box(layer, c.x1 + ASK_X - 31, c.y1 + ASK_Y + 21, c.x1 + ASK_X - 21, c.y1 + ASK_Y + 31, BUBBLE, LV_OPA_COVER);
        muse_charm_sign_draw(layer, NEEDS[low].sign, c.x1 + ASK_X, c.y1 + ASK_Y, 13, NEEDS[low].color, BUBBLE, 270, LV_OPA_COVER);
    }
    for (size_t i = 0; i < s_mark_n; i++) {
        const mark_t *m = &s_marks[i];
        muse_charm_sign_draw(layer, m->sign, c.x1 + m->x, c.y1 + m->y, m->r, m->color, m->ground, m->turn, m->opa);
    }
}

static void mark(charm_sign_t sign, float x, float y, float r, uint32_t color, uint32_t ground, int turn, float opa)
{
    if (s_mark_n < MARKS && r >= 2 && opa > 0.03f) {
        s_marks[s_mark_n++] = (mark_t){ sign, (int)x, (int)y, (int)r, turn, color, ground,
                                        (lv_opa_t)(255 * (opa > 1 ? 1 : opa)) };
    }
}

static void invalidate_marks(void)
{
    lv_area_t c;
    lv_obj_get_coords(s_layer, &c);
    for (size_t i = 0; i < s_mark_n; i++) {
        const mark_t *m = &s_marks[i];
        int r = m->r + m->r / 4 + 5;
        lv_area_t a = { c.x1 + m->x - r, c.y1 + m->y - r, c.x1 + m->x + r, c.y1 + m->y + r };
        lv_obj_invalidate_area(s_layer, &a);
    }
}

/* Rising and shrinking away (a heart is three shapes: fading would show them), n of them, each starting a little after the last. */
static void rising(charm_sign_t sign, int n, float t, float x, float y, float size, uint32_t color)
{
    static const float SIDE[] = { -1, 0.95f, -0.45f, 0.55f, 0 };
    for (int i = 0; i < n; i++) {
        float u = (t - 0.14f * i) / 1.05f;
        if (u <= 0 || u >= 1) continue;
        mark(sign, x + SIDE[i % 5] * 112 * size + 7 * sinf(8 * u + i), y - 34 * size - 74 * u,
             (sign == CHARM_SIGN_SPARK ? 12 : 17) * (u < 0.2f ? u / 0.2f : u > 0.65f ? (1 - u) / 0.35f : 1), color, 0, 0, 1);
    }
}

static void place_marks(charm_react_t react, uint32_t ms)
{
    float t = ms / 1000.0f, size;
    int x, y;
    muse_charm_head(&x, &y, &size);
    s_mark_n = 0;
    switch (react) {
    case CHARM_POKED:
        rising(CHARM_SIGN_HEART, 3, t, (float)x, (float)y, size, CHARM_PINK);
        break;
    case CHARM_TICKLED:
        rising(CHARM_SIGN_SPARK, 4, t, (float)x, (float)y + 70 * size, size, CHARM_YELLOW);
        break;
    case CHARM_DIZZY:
        for (int i = 0; i < 3; i++) {   /* round its head: larger in front */
            float a = 4.4f * t + i * 2.0944f, front = sinf(a);
            mark(CHARM_SIGN_SWIRL, x + 122 * size * cosf(a), y - 62 * size + 26 * size * front, 18 + 5 * front, CHARM_TEXT, 0,
                 (int)(t * 420) % 360, t > 2.6f ? (3 - t) / 0.4f : 0.8f + 0.2f * front);
        }
        break;
    case CHARM_EATING:
        if (t < 0.7f) {
            int fx, fy;
            float u = t / 0.7f;
            u = u * u * (3 - 2 * u);
            muse_charm_rim_point(s_feed_deg, &fx, &fy);
            mark(CHARM_SIGN_COOKIE, fx + (x - fx) * u, fy + (y + 74 * size - fy) * u - 40 * sinf(u * (float)M_PI), 24, COOKIE,
                 COOKIE_CHIP, 0, 1);
        } else if (t < 1.75f) {   /* a bite smaller each time */
            int bite = (int)((t - 0.7f) / 0.35f);
            mark(CHARM_SIGN_COOKIE, (float)x, y + 74 * size, 24 - 6 * bite, COOKIE, COOKIE_CHIP, 0, 1);
            float u = fmodf(t - 0.7f, 0.35f) / 0.35f;
            for (int i = 0; i < 3; i++) {
                mark(CHARM_SIGN_COOKIE, x + (i - 1) * (14 + 26 * u), y + 74 * size + 16 + 60 * u * u, 4, COOKIE, COOKIE, 0, 1 - u);
            }
        } else {
            rising(CHARM_SIGN_HEART, 2, t - 1.75f, (float)x, (float)y, size, CHARM_PINK);
        }
        break;
    case CHARM_PLAYING:
        if (!muse_charm_reaction_clip()) {   /* else it has its own toy */
            float swing = sinf(2 * (float)M_PI * t / 1.6f), end = t > 2.9f ? (3.2f - t) / 0.3f : 1;
            mark(CHARM_SIGN_BALL, MID + 128 * swing, 300 - 96 * fabsf(cosf(2 * (float)M_PI * t / 1.6f)), 22, CHARM_BLUE, 0xfefefe,   /* white in either look */
                 (int)(swing * 200) + 360, end);
        }
        break;
    case CHARM_CHEERING:
        rising(CHARM_SIGN_HEART, 5, fmodf(t, 1.8f), (float)x, (float)y, size, CHARM_PINK);
        break;
    case CHARM_NAPPING:
        for (int i = 0; i < 3; i++) {
            float u = fmodf(t / 3.6f + i / 3.0f, 1);
            mark(CHARM_SIGN_Z, x + (84 + 46 * u) * (0.4f + 0.6f * size), y - 40 * size - 70 * u, 8 + 9 * u, CHARM_NIGHT, 0, 0,
                 u < 0.2f ? u / 0.2f : (1 - u) / 0.8f);
        }
        break;
    default:
        break;
    }
}

/* ---- looking after it ---------------------------------------------------- */

static void act(int what)
{
    muse_care_age(&s_care, clock_s());
    bool full = true;
    int side = cosf(s_feed_deg * (float)M_PI / 180) < 0 ? -1 : 1;
    switch (what) {
    case 0:
        muse_care_feed(&s_care);
        muse_charm_react(CHARM_EATING, side);
        break;
    case 1:
        muse_care_play(&s_care);
        if (muse_charm_reacting(NULL) != CHARM_PLAYING) {   /* the game under way goes on */
            muse_charm_react(CHARM_PLAYING, 0);
        }
        break;
    default:
        s_care.known = true;
        s_care.napping = !s_care.napping;
        muse_charm_react(s_care.napping ? CHARM_NAPPING : CHARM_POKED, 0);
        break;
    }
    for (int i = 0; i < MUSE_CARE_NEEDS; i++) full = full && s_care.need[i] >= 850;
    s_cheer = full && what < 2;
    s_used_at = lv_tick_get();
    changed();
}

void muse_charm_care_open(bool on)
{
    if (on) {
        muse_care_age(&s_care, clock_s());
        s_used_at = lv_tick_get();
    }
    if (on != s_open) {
        s_open = on;
        lv_obj_invalidate(s_layer);
    }
}

static void on_button(lv_event_t *e)
{
    int what = (int)(intptr_t)lv_event_get_user_data(e);
    if (what == 3) {
        muse_charm_care_open(false);
    } else if (what == 4) {
        muse_charm_care_open(true);
    } else {
        act(what);
    }
}

static lv_obj_t *button(lv_obj_t *home, int deg, int span, charm_sign_t sign, uint32_t color, int what)
{
    lv_obj_t *o = muse_charm_rim(home, deg, span, MUSE_ICON_MIC, color);
    muse_charm_rim_sign(o, sign);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(o, on_button, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)what);
    return o;
}

void muse_charm_play_build(lv_obj_t *home, int talk_deg, int speaker_deg, int call_deg)
{
    if (!s_loaded) {
        char line[80];
        s_loaded = true;
        muse_care_init(&s_care);
        muse_settings_care(line, sizeof(line));
        (void)muse_care_read(&s_care, line);
    }
    s_open = s_asks = s_dark = s_grip = false;
    s_mark_n = 0;
    s_layer = lv_obj_create(home);
    lv_obj_remove_style_all(s_layer);
    lv_obj_set_size(s_layer, PANEL, PANEL);
    lv_obj_remove_flag(s_layer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(s_layer, 0);   /* under the words and the controls: they stay lit for a nap */
    lv_obj_add_event_cb(s_layer, on_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_hint = lv_label_create(home);
    lv_label_set_text(s_hint, "Tap here for more");
    lv_obj_set_style_text_font(s_hint, muse_type(PANEL)->conn, 0);
    muse_theme_set_style_text_color(s_hint, lv_color_hex(CHARM_DIM), 0);
    lv_obj_align(s_hint, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    s_button = button(home, 0, 20, CHARM_SIGN_HEART, CHARM_PINK, 4);
    s_rim[0] = button(home, 0, 30, CHARM_SIGN_COOKIE, CHARM_YELLOW, 0);
    s_rim[1] = button(home, 0, 30, CHARM_SIGN_BALL, CHARM_BLUE, 1);
    s_rim[2] = button(home, 0, 20, CHARM_SIGN_MOON, CHARM_NIGHT, 2);
    s_rim[3] = button(home, 0, 20, CHARM_SIGN_DONE, 0xd5d6de, 3);
    muse_charm_play_place(talk_deg, speaker_deg, call_deg);
}

void muse_charm_play_place(int talk_deg, int speaker_deg, int call_deg)
{
    /* Across from Call; and on its page a control in each one's place. */
    int care = ((180 - call_deg) % 360 + 360) % 360;
    s_feed_deg = cosf(talk_deg * (float)M_PI / 180) < 0 ? talk_deg : speaker_deg;   /* Feed at the left either way */
    muse_charm_rim_move(s_button, care);
    muse_charm_rim_move(s_rim[0], s_feed_deg);
    muse_charm_rim_move(s_rim[1], s_feed_deg == talk_deg ? speaker_deg : talk_deg);
    muse_charm_rim_move(s_rim[2], call_deg);
    muse_charm_rim_move(s_rim[3], care);
}

static void wake(void)
{
    s_care.napping = false;
    muse_charm_react(CHARM_POKED, 0);
    changed();
}

bool muse_charm_play_tap(int x, int y)
{
    if (!s_layer) {
        return false;
    }
    if (s_asks && abs(x - ASK_X) < ASK_R + 12 && abs(y - ASK_Y) < ASK_R + 12) {
        muse_charm_care_open(true);
        return true;
    }
    if (!muse_charm_at(x, y)) {
        s_found = s_found || !s_open;
        return s_open;   /* the care page has its own way out */
    }
    if (s_care.napping) {
        wake();
        return true;
    }
    uint32_t now = lv_tick_get();
    s_pokes = now - s_poke_at < POKES_MS ? s_pokes + 1 : 1;
    s_poke_at = now;
    s_used_at = now;
    charm_react_t busy = muse_charm_reacting(NULL);
    if (busy == CHARM_DIZZY || busy == CHARM_EATING || busy == CHARM_PLAYING) {
        return true;   /* let it finish */
    }
    int hx, hy;
    float size;
    muse_charm_head(&hx, &hy, &size);
    if (!s_open) s_hint_at = now | 1;
    int toward = x < hx - 25 ? -1 : x > hx + 25 ? 1 : 0;
    if (s_pokes >= POKES) {
        s_pokes = 0;
        muse_charm_react(CHARM_DIZZY, 0);
    } else {
        muse_charm_react(y < hy + 78 * size ? CHARM_POKED : CHARM_TICKLED, toward);
    }
    if (s_care.known) {
        muse_care_pet(&s_care);
        changed();
    }
    return true;
}

static void show(lv_obj_t *o, bool on)
{
    if (o && on == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !on);
    }
}

void muse_charm_play_tick(bool free, bool controls_up)
{
    if (!s_layer) {
        return;
    }
    uint32_t now = lv_tick_get();
    static uint32_t aged_at;
    if (now - aged_at >= 5000) {
        aged_at = now;
        muse_care_t was = s_care;
        muse_care_age(&s_care, clock_s());
        if (memcmp(was.need, s_care.need, sizeof(was.need)) != 0 && s_open) lv_obj_invalidate(s_layer);
        if (was.napping != s_care.napping) changed();
    }
    if (atomic_exchange(&s_shake, false) && free) {
        if (s_care.napping) {
            s_care.napping = false;
            changed();
        }
        muse_charm_react(CHARM_DIZZY, 0);
        s_used_at = now;
    }
    if (!free) {
        muse_charm_care_open(false);
        if (s_care.napping) {   /* spoken to */
            s_care.napping = false;
            changed();
        }
        muse_charm_react(CHARM_CALM, 0);
        s_cheer = false;
    } else if (s_open && now - s_used_at >= CARE_MS) {
        muse_charm_care_open(false);
    }
    uint32_t ms;
    charm_react_t react = muse_charm_reacting(&ms);
    if (react == CHARM_CALM && s_cheer) {
        s_cheer = false;
        muse_charm_react(CHARM_CHEERING, 0);
        react = muse_charm_reacting(&ms);
    }
    if (s_care.napping && react == CHARM_CALM) {
        muse_charm_react(CHARM_NAPPING, 0);
        react = muse_charm_reacting(&ms);
    } else if (!s_care.napping && react == CHARM_NAPPING) {
        muse_charm_react(CHARM_CALM, 0);
        react = CHARM_CALM;
    }
    for (int i = 0; i < 4; i++) show(s_rim[i], s_open);
    show(s_hint, free && !s_open && !controls_up && !s_found && s_hint_at && now - s_hint_at < HINT_MS);
    bool asks, dark = react == CHARM_NAPPING, grip = free && !s_open && !controls_up;
    bool bar = grip && !muse_home_charm_top();   /* the battery's place when it's low */
    muse_care_lowest(&s_care, &asks);
    asks = asks && grip && react == CHARM_CALM;
    if (asks != s_asks || dark != s_dark || bar != s_grip) {
        s_asks = asks;
        s_dark = dark;
        s_grip = bar;
        lv_obj_invalidate(s_layer);
    }
    invalidate_marks();   /* where they were, */
    place_marks(react, ms);
    invalidate_marks();   /* and where they are */
    if (s_unsaved && now - s_change_at >= SAVE_MS) {
        char line[80];
        s_unsaved = false;
        muse_care_write(&s_care, line, sizeof(line));
        muse_settings_set_care(line);
    }
}

#endif
