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

#include "muse_charm.h"
#include "muse_theme_lvgl.h"
#include "muse_clock.h"
#include <time.h>
#include "muse_letters.h"

#if MUSE_HOME_UI && (MUSE_TYPE_ALL || CONFIG_MUSE_UI_CHARM)

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "muse_type.h"
#include "src/core/lv_obj_event_private.h"   /* lv_hit_test_info_t */
#include "src/misc/cache/instance/lv_image_cache.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define PANEL 466
#define MID   (PANEL / 2)

/* The controls' band. */
#define RIM_R     199   /* its middle */
#define RIM_THICK 58
#define RIM_OUT   (RIM_R + RIM_THICK / 2)
#define RIM_IN    (RIM_R - RIM_THICK / 2)
#define RIM_CAP   9     /* degrees a rounded end adds */
#define RIM_ICON  32

#if MUSE_TYPE_ALL
static bool s_on;
bool muse_charm_on(void) { return s_on; }
void muse_charm_set(bool on) { s_on = on; }
#endif

static int norm(int deg)
{
    return ((deg % 360) + 360) % 360;
}

/* The smaller angle between two directions. */
static int apart(int a, int b)
{
    int d = norm(a - b);
    return d > 180 ? 360 - d : d;
}

static int px(float r, float deg)
{
    return (int)lroundf(r * cosf(deg * (float)M_PI / 180));
}

static int py(float r, float deg)
{
    return (int)lroundf(r * sinf(deg * (float)M_PI / 180));
}

int muse_charm_key_deg(int x, int y)
{
    int deg = norm((int)lroundf(atan2f((float)y, (float)x) * 180 / (float)M_PI));
    /* The clock has the top: a turned screen can put a key there. */
    if (deg > 218 && deg < 322) {
        deg = deg < 270 ? 218 : 322;
    } else if (deg > 40 && deg < 140) {   /* and the character the bottom */
        deg = deg < 90 ? 40 : 140;
    }
    return deg;
}

int muse_charm_call_deg(int talk, int speaker)
{
    static const int TRY[] = { 22, 322, 218, 158 };
    for (size_t i = 0; i < sizeof(TRY) / sizeof(TRY[0]); i++) {
        if (apart(TRY[i], talk) >= 52 && apart(TRY[i], speaker) >= 52) {
            return TRY[i];
        }
    }
    return TRY[0];
}

/* The box, from the panel's top left, around the band r0-r1 over a0-a1 degrees. */
static lv_area_t arc_box(int a0, int a1, int r0, int r1, int pad)
{
    lv_area_t b = { PANEL, PANEL, 0, 0 };
    for (int a = a0;; a += 3) {
        if (a > a1) a = a1;
        for (int k = 0; k < 2; k++) {
            int r = k ? r1 : r0, x = MID + px((float)r, (float)a), y = MID + py((float)r, (float)a);
            if (x < b.x1) b.x1 = x;
            if (x > b.x2) b.x2 = x;
            if (y < b.y1) b.y1 = y;
            if (y > b.y2) b.y2 = y;
        }
        if (a == a1) break;
    }
    b.x1 -= pad;
    b.y1 -= pad;
    b.x2 += pad;
    b.y2 += pad;
    return b;
}

static void draw_band(lv_layer_t *layer, int cx, int cy, int a0, int a1, int out, int thick, uint32_t color, lv_opa_t opa)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx;
    d.center.y = cy;
    d.radius = (uint16_t)out;
    d.width = thick;
    d.start_angle = a0;
    d.end_angle = a1;
    d.color = lv_color_hex(muse_charm_shade(color));
    d.opa = opa;
    d.rounded = 1;
    lv_draw_arc(layer, &d);
}

/* ---- the rim controls ---------------------------------------------------- */

typedef struct {
    lv_obj_t *obj, *icon;
    int a0, a1;        /* the arc, without its rounded ends */
    int cx, cy;        /* the panel's center from the object's top left */
    uint32_t color;
    int fill;          /* 0-1000 */
    charm_sign_t sign; /* in place of the icon */
} rim_t;

static rim_t s_rims[8];
static size_t s_rim_n;

void muse_charm_rims_reset(void)
{
    memset(s_rims, 0, sizeof(s_rims));
    s_rim_n = 0;
}

void muse_charm_rim_point(int deg, int *x, int *y)
{
    *x = MID + px(RIM_R, (float)deg);
    *y = MID + py(RIM_R, (float)deg);
}

uint32_t muse_charm_shade(uint32_t color)
{
    switch (color) {
    case 0:
    case CHARM_DIM:
    case CHARM_OFF:
    case CHARM_CARD:
    case CHARM_GRIP:
    case CHARM_BUBBLE:
        return muse_theme_color(color, false);
    case CHARM_TEXT:
        return muse_theme_color(color, true);
    default:
        return color;
    }
}

static void draw_disc(lv_layer_t *layer, float cx, float cy, float r, uint32_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(muse_charm_shade(color));
    d.bg_opa = opa;
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = { (int)lroundf(cx - r), (int)lroundf(cy - r), (int)lroundf(cx + r), (int)lroundf(cy + r) };
    lv_draw_rect(layer, &d, &a);
}

static void draw_stroke(lv_layer_t *layer, float x0, float y0, float x1, float y1, int width, uint32_t color, lv_opa_t opa)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(muse_charm_shade(color));
    d.opa = opa;
    d.width = width;
    d.round_start = d.round_end = 1;
    d.p1 = (lv_point_precise_t){ (lv_value_precise_t)lroundf(x0), (lv_value_precise_t)lroundf(y0) };
    d.p2 = (lv_point_precise_t){ (lv_value_precise_t)lroundf(x1), (lv_value_precise_t)lroundf(y1) };
    lv_draw_line(layer, &d);
}

void muse_charm_sign_draw(lv_layer_t *layer, charm_sign_t sign, int cx, int cy, int r, uint32_t color, uint32_t ground,
                          int turn, lv_opa_t opa)
{
    float s = (float)r;
    int line = r / 4 > 2 ? r / 4 : 2;
    switch (sign) {
    case CHARM_SIGN_HEART: {
        draw_disc(layer, cx - 0.46f * s, cy - 0.32f * s, 0.5f * s, color, opa);
        draw_disc(layer, cx + 0.46f * s, cy - 0.32f * s, 0.5f * s, color, opa);
        lv_draw_triangle_dsc_t t;
        lv_draw_triangle_dsc_init(&t);
        t.color = lv_color_hex(muse_charm_shade(color));
        t.opa = opa;
        t.p[0] = (lv_point_precise_t){ (lv_value_precise_t)lroundf(cx - 0.9f * s), (lv_value_precise_t)lroundf(cy - 0.08f * s) };
        t.p[1] = (lv_point_precise_t){ (lv_value_precise_t)lroundf(cx + 0.9f * s), (lv_value_precise_t)lroundf(cy - 0.08f * s) };
        t.p[2] = (lv_point_precise_t){ cx, (lv_value_precise_t)lroundf(cy + 0.95f * s) };
        lv_draw_triangle(layer, &t);
        break;
    }
    case CHARM_SIGN_COOKIE: {
        static const float CHIP[][2] = { { -0.4f, -0.35f }, { 0.35f, -0.42f }, { 0.05f, 0.08f }, { -0.42f, 0.42f }, { 0.48f, 0.4f } };
        draw_disc(layer, cx, cy, s, color, opa);
        for (size_t i = 0; i < sizeof(CHIP) / sizeof(CHIP[0]); i++) {
            draw_disc(layer, cx + CHIP[i][0] * s, cy + CHIP[i][1] * s, 0.15f * s, ground, opa);
        }
        break;
    }
    case CHARM_SIGN_BALL:
        draw_disc(layer, cx, cy, s, color, opa);
        for (int k = 0; k < 3; k++) {   /* seams from its middle */
            float a = (turn + k * 120) * (float)M_PI / 180;
            draw_stroke(layer, cx, cy, cx + 0.8f * s * cosf(a), cy + 0.8f * s * sinf(a), line, ground, opa);
        }
        break;
    case CHARM_SIGN_MOON:
        draw_disc(layer, cx - 0.1f * s, cy, 0.95f * s, color, opa);
        draw_disc(layer, cx + 0.38f * s, cy - 0.28f * s, 0.76f * s, ground, opa);
        break;
    case CHARM_SIGN_DONE:
        draw_stroke(layer, cx - 0.7f * s, cy + 0.05f * s, cx - 0.2f * s, cy + 0.55f * s, line + 1, color, opa);
        draw_stroke(layer, cx - 0.2f * s, cy + 0.55f * s, cx + 0.75f * s, cy - 0.5f * s, line + 1, color, opa);
        break;
    case CHARM_SIGN_SWIRL: {
        float x = (float)cx, y = (float)cy, a = turn * (float)M_PI / 180;
        for (int k = 1; k <= 4; k++) {   /* half circles, each wider, their middles taking turns */
            lv_draw_arc_dsc_t d;
            lv_draw_arc_dsc_init(&d);
            float off = k % 2 ? 0 : 0.25f * s;
            d.center.x = (int)lroundf(x + off * cosf(a));
            d.center.y = (int)lroundf(y + off * sinf(a));
            d.radius = (uint16_t)lroundf(k * s / 4 + line / 2.0f);
            d.width = line;
            d.start_angle = norm(turn + (k % 2 ? 0 : 180));
            d.end_angle = norm(turn + (k % 2 ? 180 : 360));
            d.color = lv_color_hex(muse_charm_shade(color));
            d.opa = opa;
            d.rounded = 1;
            lv_draw_arc(layer, &d);
        }
        break;
    }
    case CHARM_SIGN_SPARK:
        draw_stroke(layer, cx - s, cy, cx + s, cy, line, color, opa);
        draw_stroke(layer, cx, cy - s, cx, cy + s, line, color, opa);
        break;
    case CHARM_SIGN_Z:
        draw_stroke(layer, cx - 0.6f * s, cy - 0.7f * s, cx + 0.6f * s, cy - 0.7f * s, line, color, opa);
        draw_stroke(layer, cx + 0.6f * s, cy - 0.7f * s, cx - 0.6f * s, cy + 0.7f * s, line, color, opa);
        draw_stroke(layer, cx - 0.6f * s, cy + 0.7f * s, cx + 0.6f * s, cy + 0.7f * s, line, color, opa);
        break;
    default:
        break;
    }
}

static bool rim_hit(const rim_t *r, int x, int y)
{
    lv_area_t c;
    lv_obj_get_coords(r->obj, &c);
    float dx = (float)(x - c.x1 - r->cx), dy = (float)(y - c.y1 - r->cy);
    float d = sqrtf(dx * dx + dy * dy);
    if (d < RIM_IN - 8) {
        return false;   /* out to the bezel: a finger lands past the edge */
    }
    int mid = (r->a0 + r->a1) / 2, half = (r->a1 - r->a0) / 2 + RIM_CAP;
    return apart((int)lroundf(atan2f(dy, dx) * 180 / (float)M_PI), mid) <= half;
}

static void on_rim(lv_event_t *e)
{
    rim_t *r = lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_HIT_TEST) {
        lv_hit_test_info_t *info = lv_event_get_hit_test_info(e);
        info->res = rim_hit(r, info->point->x, info->point->y);
        return;
    }
    if (lv_obj_get_style_opa(r->obj, 0) == LV_OPA_TRANSP) {
        return;   /* clear while the listening meter shows */
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(r->obj, &c);
    int cx = c.x1 + r->cx, cy = c.y1 + r->cy;
    draw_band(layer, cx, cy, r->a0, r->a1, RIM_OUT, RIM_THICK, r->color, LV_OPA_COVER);
    if (r->fill > 0) {
        draw_band(layer, cx, cy, r->a0, r->a0 + 1 + (r->a1 - r->a0 - 1) * r->fill / 1000, RIM_OUT, RIM_THICK, 0xffffff,
                  LV_OPA_50);
    }
    if (r->sign) {
        int mid = (r->a0 + r->a1) / 2;
        muse_charm_sign_draw(layer, r->sign, cx + px(RIM_R, (float)mid), cy + py(RIM_R, (float)mid), RIM_ICON / 2 - 2,
                             CHARM_INK, r->color, 270, LV_OPA_COVER);
    }
}

static void rim_place(rim_t *r, int mid_deg, int span_deg)
{
    r->a0 = mid_deg - span_deg / 2;
    r->a1 = mid_deg + span_deg / 2;
    lv_area_t box = arc_box(r->a0, r->a1, RIM_R, RIM_R, RIM_THICK / 2 + 2);
    lv_area_t outer = arc_box(r->a0, r->a1, RIM_IN, RIM_OUT, 2);
    if (outer.x1 < box.x1) box.x1 = outer.x1;
    if (outer.y1 < box.y1) box.y1 = outer.y1;
    if (outer.x2 > box.x2) box.x2 = outer.x2;
    if (outer.y2 > box.y2) box.y2 = outer.y2;
    r->cx = MID - box.x1;
    r->cy = MID - box.y1;
    lv_obj_set_size(r->obj, lv_area_get_width(&box), lv_area_get_height(&box));
    lv_obj_set_pos(r->obj, box.x1, box.y1);
    lv_obj_set_pos(r->icon, r->cx + px(RIM_R, (float)mid_deg) - RIM_ICON / 2,
                   r->cy + py(RIM_R, (float)mid_deg) - RIM_ICON / 2);
    lv_obj_invalidate(r->obj);
}

lv_obj_t *muse_charm_rim(lv_obj_t *parent, int mid_deg, int span_deg, muse_icon_t icon, uint32_t color)
{
    if (s_rim_n >= sizeof(s_rims) / sizeof(s_rims[0])) {
        s_rim_n = 0;   /* the home built again: its old controls went with it */
    }
    rim_t *r = &s_rims[s_rim_n++];
    r->color = color;
    r->fill = 0;
    r->sign = CHARM_SIGN_NONE;
    r->obj = lv_obj_create(parent);
    lv_obj_remove_style_all(r->obj);
    lv_obj_remove_flag(r->obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(r->obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_ADV_HITTEST | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(r->obj, on_rim, LV_EVENT_HIT_TEST, r);
    lv_obj_add_event_cb(r->obj, on_rim, LV_EVENT_DRAW_MAIN, r);
    r->icon = muse_icon_create(r->obj, icon, RIM_ICON, CHARM_INK);
    lv_obj_set_align(r->icon, LV_ALIGN_TOP_LEFT);
    rim_place(r, mid_deg, span_deg);
    return r->obj;
}

static rim_t *rim_of(const lv_obj_t *obj)
{
    for (size_t i = 0; obj && i < sizeof(s_rims) / sizeof(s_rims[0]); i++) {
        if (s_rims[i].obj == obj) return &s_rims[i];
    }
    return NULL;
}

void muse_charm_rim_move(lv_obj_t *rim, int mid_deg)
{
    rim_t *r = rim_of(rim);
    if (r) {
        rim_place(r, mid_deg, r->a1 - r->a0);
    }
}

void muse_charm_rim_sign(lv_obj_t *rim, charm_sign_t sign)
{
    rim_t *r = rim_of(rim);
    if (r) {
        r->sign = sign;
        lv_obj_set_flag(r->icon, LV_OBJ_FLAG_HIDDEN, sign != CHARM_SIGN_NONE);
        lv_obj_invalidate(r->obj);
    }
}

void muse_charm_rim_set(lv_obj_t *rim, muse_icon_t icon, uint32_t color)
{
    rim_t *r = rim_of(rim);
    if (!r) {
        return;
    }
    if (lv_image_get_src(r->icon) != muse_icon(icon, RIM_ICON)) {
        muse_icon_set(r->icon, icon, RIM_ICON, CHARM_INK);
    }
    if (color != r->color) {   /* called every tick: redraw only on a change */
        r->color = color;
        lv_obj_invalidate(r->obj);
    }
}

void muse_charm_rim_fill(lv_obj_t *rim, int permille)
{
    rim_t *r = rim_of(rim);
    if (r && permille != r->fill) {
        r->fill = permille;
        lv_obj_invalidate(r->obj);
    }
}

bool muse_charm_rim_at(const lv_obj_t *rim, int x, int y)
{
    const rim_t *r = rim_of(rim);
    return r && !lv_obj_has_flag(r->obj, LV_OBJ_FLAG_HIDDEN) && rim_hit(r, x, y);
}

/* ---- the turn ------------------------------------------------------------ */

#define WAVE_A0   (-60)    /* the sound wave: a band at the top right, */
#define WAVE_A1   (-31)
#define WAVE_THICK 50
#define WAVE_OUT  (RIM_R + 4 + WAVE_THICK / 2)
#define WAVE_R    (RIM_R + 4)
#define MIC_A     (-11)    /* and the microphone's disc under it */
#define MIC_R     21
#define MIC_ICON  24
#define BARS      8
#define BAR_A0    (-60)
#define BAR_STEP  4.1f
#define BAR_MS    70    /* a new bar this often: the voice runs along the band */
#define SPIN_R    222
#define SPIN_W    10
#define SPIN_SPAN 70
#define SPIN_MS   1800  /* one turn */

LV_FONT_DECLARE(muse_font_tag_18);

static uint32_t s_accent = CHARM_BLUE;

static lv_obj_t *s_turn, *s_mic, *s_pill, *s_pill_lbl;
static lv_font_t s_tag_font;      /* the tag's, then the type set's for other letters */
static charm_clip_t s_clips[CHARM_CLIPS];
static muse_mode_t s_mode = MUSE_MODE_IDLE;
static uint8_t s_bars[BARS];
static uint32_t s_bar_at, s_spin_t0;
static int s_spin;

static void on_turn_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(s_turn, &c);
    int cx = c.x1 + MID, cy = c.y1 + MID;
    if (s_mode == MUSE_MODE_THINKING) {
        if (s_clips[CHARM_CLIP_WORK].px) return;
        draw_band(layer, cx, cy, s_spin, s_spin + SPIN_SPAN, SPIN_R + SPIN_W / 2, SPIN_W, s_accent, LV_OPA_COVER);
        return;
    }
    if (s_mode != MUSE_MODE_LISTENING) {
        return;
    }
    draw_band(layer, cx, cy, 360 + WAVE_A0, 360 + WAVE_A1, WAVE_OUT, WAVE_THICK, s_accent, LV_OPA_COVER);
    lv_draw_rect_dsc_t disc;
    lv_draw_rect_dsc_init(&disc);
    disc.bg_color = lv_color_hex(muse_charm_shade(s_accent));
    disc.radius = LV_RADIUS_CIRCLE;
    int mx = cx + px(WAVE_R, MIC_A), my = cy + py(WAVE_R, MIC_A);
    lv_area_t round = { mx - MIC_R, my - MIC_R, mx + MIC_R, my + MIC_R };
    lv_draw_rect(layer, &disc, &round);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(CHARM_TEXT);   /* on the accent, in either look */
    d.width = 5;
    d.round_start = d.round_end = 1;
    for (int i = 0; i < BARS; i++) {
        float a = (float)(BAR_A0 + i * BAR_STEP), half = 1 + s_bars[i] * 13 / 255.0f;
        d.p1.x = cx + px(WAVE_R - half, a);
        d.p1.y = cy + py(WAVE_R - half, a);
        d.p2.x = cx + px(WAVE_R + half, a);
        d.p2.y = cy + py(WAVE_R + half, a);
        lv_draw_line(layer, &d);
    }
}

void muse_charm_turn_build(lv_obj_t *face)
{
    const muse_type_t *type = muse_type(PANEL);
    s_mode = MUSE_MODE_IDLE;
    s_turn = lv_obj_create(face);
    lv_obj_remove_style_all(s_turn);
    lv_obj_set_size(s_turn, PANEL, PANEL);
    lv_obj_remove_flag(s_turn, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_turn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_turn, on_turn_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_mic = muse_icon_create(s_turn, MUSE_ICON_MIC, MIC_ICON, CHARM_TEXT);
    lv_obj_set_style_image_recolor(s_mic, lv_color_hex(CHARM_TEXT), 0);   /* white in either look, as the bars */
    lv_obj_set_align(s_mic, LV_ALIGN_TOP_LEFT);
    int icon = lv_image_get_src(s_mic) ? muse_icon(MUSE_ICON_MIC, MIC_ICON)->header.w : MIC_ICON;
    lv_obj_set_pos(s_mic, MID + px(WAVE_R, MIC_A) - icon / 2, MID + py(WAVE_R, MIC_A) - icon / 2);
    s_tag_font = muse_font_tag_18;
    s_tag_font.fallback = muse_letters(type->value);
    s_pill = lv_obj_create(s_turn);
    lv_obj_remove_style_all(s_pill);
    lv_obj_set_size(s_pill, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_radius(s_pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(s_pill, 14, 0);
    lv_obj_set_style_max_width(s_pill, 230, 0);   /* the panel's chord up there */
    lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_pill, LV_ALIGN_TOP_MID, 0, CHARM_TAG_TOP);
    s_pill_lbl = lv_label_create(s_pill);
    lv_obj_set_style_text_font(s_pill_lbl, &s_tag_font, 0);
    lv_obj_set_style_text_letter_space(s_pill_lbl, 2, 0);
    lv_obj_set_style_max_width(s_pill_lbl, 198, 0);
    lv_obj_set_height(s_pill_lbl, lv_font_get_line_height(&s_tag_font));
    lv_label_set_long_mode(s_pill_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(s_pill_lbl, LV_ALIGN_CENTER, 0, 0);
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t) != 0) {
        lv_label_set_text(l, t);
    }
}

static void invalidate_band(int a0, int a1, int r0, int r1, int pad)
{
    lv_area_t c, b = arc_box(a0, a1, r0, r1, pad);
    lv_obj_get_coords(s_turn, &c);
    lv_area_move(&b, c.x1, c.y1);
    lv_obj_invalidate_area(s_turn, &b);
}

void muse_charm_turn_tick(muse_mode_t mode, float level, bool page_text, const char *name)
{
    if (!s_turn) {
        return;
    }
    bool listening = mode == MUSE_MODE_LISTENING, thinking = mode == MUSE_MODE_THINKING;
    bool speaking = mode == MUSE_MODE_SPEAKING;
    if (!listening && !thinking && !speaking) {
        mode = MUSE_MODE_IDLE;
    }
    uint32_t now = lv_tick_get();
    if (mode != s_mode) {
        s_mode = mode;
        s_bar_at = s_spin_t0 = now;
        s_spin = 215;
        memset(s_bars, 0, sizeof(s_bars));
        lv_obj_set_flag(s_turn, LV_OBJ_FLAG_HIDDEN, mode == MUSE_MODE_IDLE);
        lv_obj_set_flag(s_mic, LV_OBJ_FLAG_HIDDEN, !listening);
        lv_obj_add_flag(s_pill, LV_OBJ_FLAG_HIDDEN);
        lv_color_t accent = lv_color_hex(s_accent);
        muse_theme_set_style_bg_color(s_pill, lv_color_mix(accent, lv_color_black(), 80), 0);
        muse_theme_set_style_text_color(s_pill_lbl, lv_color_mix(accent, lv_color_white(), 215), 0);
        lv_obj_invalidate(s_turn);
    }
    if (mode == MUSE_MODE_IDLE) {
        return;
    }
    bool tag = page_text && !listening;
    if (tag == lv_obj_has_flag(s_pill, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(s_pill, LV_OBJ_FLAG_HIDDEN, !tag);
    }
    if (tag) {
        char caps[48];
        size_t n = 0;
        for (const char *c = thinking ? "Working" : name && name[0] ? name : "Muse"; *c && n < sizeof(caps) - 1; c++) {
            caps[n++] = *c >= 'a' && *c <= 'z' ? *c - 32 : *c;
        }
        caps[n] = '\0';
        set_text(s_pill_lbl, caps);
    }
    if (listening && now - s_bar_at >= BAR_MS) {
        s_bar_at = now;
        memmove(s_bars, s_bars + 1, BARS - 1);
        level = level < 0 ? 0 : level > 1 ? 1 : level;
        /* Neighbors differ a little, so a steady voice doesn't draw a solid block. */
        static const uint8_t SHAPE[] = { 100, 62, 86, 48, 94, 70, 56 };
        static size_t k;
        k = (k + 1) % sizeof(SHAPE);
        s_bars[BARS - 1] = (uint8_t)(level * 255 * SHAPE[k] / 100);
        invalidate_band(WAVE_A0, WAVE_A1, WAVE_R - 16, WAVE_R + 16, 5);
    }
    if (thinking && !s_clips[CHARM_CLIP_WORK].px) {   /* else the character is seen at work */
        int at = norm(215 + (int)((uint64_t)(now - s_spin_t0) % SPIN_MS * 360 / SPIN_MS));
        int step = norm(at - s_spin);
        if (step) {
            /* What it leaves and what it reaches, not the whole arc. */
            invalidate_band(s_spin, s_spin + step, SPIN_R, SPIN_R, SPIN_W);
            invalidate_band(s_spin + SPIN_SPAN, s_spin + SPIN_SPAN + step, SPIN_R, SPIN_R, SPIN_W);
            s_spin = at;
        }
    }
}

bool muse_charm_listening(void)
{
    return s_turn && s_mode == MUSE_MODE_LISTENING;
}

/* ---- the account's picture ----------------------------------------------- */

#define CUT_NEAR   20   /* off the background by up to this (of 255 a channel, summed / 3) is background */
#define SIDE_STEP  7    /* a soft gradient's most change from one row to the next: an RGB565 step in every channel */
#define SCALE_MAX  1.25f
#define INK_565    0x1082   /* the character's own black: the darkest that CHARM_EMPTY doesn't take for the ground */

static inline void rgb(uint16_t v, int *r, int *g, int *b)
{
    *r = (v >> 11) * 255 / 31;
    *g = ((v >> 5) & 63) * 255 / 63;
    *b = (v & 31) * 255 / 31;
}

/* Whether both top corners are plain: there may be a background to cut. */
static bool plain_corners(const uint16_t *src, int w)
{
    enum { N = 12 };
    for (int k = 0; k < 2; k++) {
        int lo[3] = { 255, 255, 255 }, hi[3] = { 0 };
        for (int y = 0; y < N; y++) {
            for (int x = 0; x < N; x++) {
                int c[3];
                rgb(src[y * w + (k ? w - 1 - x : x)], &c[0], &c[1], &c[2]);
                for (int i = 0; i < 3; i++) {
                    if (c[i] < lo[i]) lo[i] = c[i];
                    if (c[i] > hi[i]) hi[i] = c[i];
                }
            }
        }
        for (int i = 0; i < 3; i++) {
            if (hi[i] - lo[i] > 40) return false;
        }
    }
    return true;
}

/* Marks (1) the pixels near the background, 0 the rest. The background is each
 * row's own, from its left end's color to its right end's, so a soft gradient
 * goes too. An end that jumps from the row above is the character running off
 * the side, and so is one that has come further than a gradient would by then:
 * the last color before it stays. */
static void mark_background(const uint16_t *src, uint8_t *mask, int w, int h)
{
    enum { END = 4 };
    int side[2][3] = { { 0 } }, first[2][3] = { { 0 } };
    bool held[2] = { false, false };
    for (int y = 0; y < h; y++) {
        const uint16_t *row = src + y * w;
        for (int k = 0; k < 2; k++) {
            int c[3] = { 0 };
            for (int x = 0; x < END; x++) {
                int p[3];
                rgb(row[k ? w - 1 - x : x], &p[0], &p[1], &p[2]);
                for (int i = 0; i < 3; i++) c[i] += p[i];
            }
            int off = 0, come = 0;
            for (int i = 0; i < 3; i++) {
                c[i] /= END;
                off += abs(c[i] - side[k][i]);
                come += abs(c[i] - first[k][i]);
            }
            if (!y) {
                memcpy(first[k], c, sizeof(c));
            } else if (off > 3 * SIDE_STEP || come > 3 * SIDE_STEP + 2 * y) {
                held[k] = true;
            }
            if (!held[k]) {
                memcpy(side[k], c, sizeof(c));
            }
        }
        for (int x = 0; x < w; x++) {
            int p[3], off = 0;
            rgb(row[x], &p[0], &p[1], &p[2]);
            for (int i = 0; i < 3; i++) {
                off += abs(p[i] - side[0][i] - (side[1][i] - side[0][i]) * x / (w - 1));
            }
            mask[y * w + x] = off <= 3 * CUT_NEAR;
        }
    }
}

/* Marks (2) the near-background pixels (1) joined to the picture's edge, so a
 * pale belly inside the character stays. Sweeps instead of a queue: no stack,
 * no memory past the mask. */
static void spread_from_edge(uint8_t *m, int w, int h)
{
    for (int x = 0; x < w; x++) {
        if (m[x]) m[x] = 2;   /* the top; the sides below. Not the bottom: the character runs off it */
    }
    for (int y = 0; y < h; y++) {
        if (m[y * w]) m[y * w] = 2;
        if (m[y * w + w - 1]) m[y * w + w - 1] = 2;
    }
    for (int pass = 0; pass < 24; pass++) {
        bool changed = false;
        for (int i = 0; i < w * h; i++) {
            if (m[i] == 1 && ((i % w && m[i - 1] == 2) || (i >= w && m[i - w] == 2))) {
                m[i] = 2;
                changed = true;
            }
        }
        for (int i = w * h - 1; i >= 0; i--) {
            if (m[i] == 1 && (((i + 1) % w && m[i + 1] == 2) || (i < w * (h - 1) && m[i + w] == 2))) {
                m[i] = 2;
                changed = true;
            }
        }
        if (!changed) break;
    }
}

/* What the pictures' black is drawn as: black, or the light look's paper. */
static uint16_t ground_now(void)
{
#if CONFIG_MUSE_UI_THEME
    return muse_theme_rgb565(muse_theme_background());
#else
    return 0;
#endif
}

/* The mean of the source pixels under a step x step square at (sx, sy): `empty` for its black, and past the picture. */
static uint16_t sample(const uint16_t *src, int w, int h, float sx, float sy, float step, uint16_t empty)
{
    int ax = (int)floorf(sx), bx = (int)ceilf(sx + step) - 1, ay = (int)floorf(sy), by = (int)ceilf(sy + step) - 1;
    int r = 0, g = 0, b = 0, n = 0;
    for (int j = ay; j <= by; j++) {
        for (int i = ax; i <= bx; i++, n++) {
            uint16_t v = i < 0 || j < 0 || i >= w || j >= h ? 0 : src[j * w + i];
            if (!v) v = empty;
            r += v >> 11;
            g += (v >> 5) & 63;
            b += v & 31;
        }
    }
    return n ? (uint16_t)((r + n / 2) / n << 11 | (g + n / 2) / n << 5 | (b + n / 2) / n) : empty;
}

static int s_face_high = PANEL - CHARM_FACE_TOP;   /* the still character's height, at rest */

void muse_charm_place(uint16_t *src, uint8_t *mask, uint16_t *dst, int w, int h)
{
    int x0 = 0, x1 = w - 1, y0 = 0, y1 = h - 1;
    bool cut = plain_corners(src, w);
    if (cut) {
        mark_background(src, mask, w, h);
        spread_from_edge(mask, w, h);
        int top = 0;
        for (int x = 0; x < w; x++) top += mask[x] == 2;
        /* The character's box: rows and columns with more than specks left. */
        int most = w / 100 + 2;
        x0 = w;
        x1 = -1;
        y0 = -1;
        for (int y = 0; y < h; y++) {
            int n = 0;
            for (int x = 0; x < w; x++) n += mask[y * w + x] != 2;
            if (n > most) {
                y0 = y;
                break;
            }
        }
        for (int y = h - 1; y > y0; y--) {
            int n = 0;
            for (int x = 0; x < w; x++) n += mask[y * w + x] != 2;
            if (n > most) {
                y1 = y;
                break;
            }
        }
        for (int x = 0; x < w; x++) {
            int n = 0;
            for (int y = 0; y < h; y++) n += mask[y * w + x] != 2;
            if (n > most) {
                if (x0 == w) x0 = x;
                x1 = x;
            }
        }
        /* Else hardly any of the top went, or nothing much is left: not a character on a plain ground. */
        cut = top >= w / 2 && y0 >= 0 && x1 - x0 >= w / 6;
        if (cut) {
            /* What's left runs from side to side for long: a scene under a plain sky. */
            int across = 0;
            for (int y = y0; y < h; y++) across += mask[y * w] != 2 && mask[y * w + w - 1] != 2;
            cut = across <= (h - y0) / 2;
        }
    }
    if (cut) {
        for (int i = 0; i < w * h; i++) {
            src[i] = mask[i] == 2 ? 0 : CHARM_EMPTY(src[i]) ? INK_565 : src[i];
        }
    } else {
        for (int i = 0; i < w * h; i++) {
            if (CHARM_EMPTY(src[i])) src[i] = INK_565;
        }
        x0 = y0 = 0;
        x1 = w - 1;
        y1 = h - 1;
    }
    float scale = (float)CHARM_FACE_W / (x1 - x0 + 1);
    if (scale > SCALE_MAX) scale = SCALE_MAX;
    float step = 1 / scale, mid = (x0 + x1 + 1) / 2.0f, disc = w * w / 4.0f, edge = (float)w * w / 4;
    /* One shorter than the room for it stands on the panel's bottom, not above it. */
    float top = cut ? h - (y1 - y0 + 1) * scale : CHARM_FACE_TOP;
    if (top < CHARM_FACE_TOP) top = CHARM_FACE_TOP;
    s_face_high = h - (int)top;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint16_t *o = &dst[y * w + x];
            *o = 0;
            float dx = x + 0.5f - w / 2.0f, dy = y + 0.5f - h / 2.0f;
            /* Not cut to the round panel here: drawn smaller, its lower corners come into view (pose). */
            if (y < top || (!cut && dx * dx + dy * dy > edge)) {
                continue;
            }
            float sx = mid + (x - w / 2.0f) * step, sy = y0 + (y - top) * step;
            if (!cut) {
                float ex = sx + step / 2 - w / 2.0f, ey = sy + step / 2 - h / 2.0f;
                if (ex * ex + ey * ey > disc) continue;
            }
            *o = sample(src, w, h, sx, sy, step, 0);
        }
    }
}

/* ---- the character, moving ----------------------------------------------- */

/* One still picture, alive: each frame draws it again bent and stretched from
 * its foot, so it breathes, leans, sways and bobs with the voice. The feet stay
 * put. A bend moves whole rows sideways, more the higher they are. */

#define LIVE_MS   66    /* the still's poses come this often, at most */
#define STREAM_MS 350   /* a decoder with no new picture this long has stopped */
#define STREAM_GONE_MS 1000   /* ...and this long, from one animation to the next too, isn't playing any */
#define FADE_MS   240   /* one animation into the next */

static uint16_t *s_live, *s_from;     /* drawn; what the fade started from */
static uint16_t s_ground;              /* drawn for the pictures' black */
static uint32_t s_live_at, s_fade_at;
static bool s_fading;
static float s_lean, s_tall;          /* eased towards the mode's */
static float s_zoom = 1, s_aside, s_drop;   /* ...and the place's */
static int s_live_key;                /* the pose drawn */
static lv_area_t s_drawn;             /* the box the last pose filled */
static charm_clip_kind_t s_clip = CHARM_CLIPS;   /* playing; CHARM_CLIPS: the still */
static uint32_t s_clip_at;
static int s_clip_i;
static uint32_t s_stream_at;      /* its last new picture */
static uint32_t s_stream_react;   /* when the reaction began that the decoder has an animation for */
static struct { const uint16_t *px; int w, h; uint32_t rev; } s_stream;   /* a decoder's picture, for one tick */

void muse_charm_accent_set(uint32_t rgb)
{
    s_accent = rgb;
    if (s_turn) {
        s_mode = MUSE_MODE_IDLE;   /* the next tick colors the layer again */
        lv_obj_invalidate(s_turn);
    }
}

uint32_t muse_charm_accent(void) { return s_accent; }

static struct {
    uint16_t *px;          /* the animation's picture as it goes on paper, then a byte of work for each pixel */
    const uint16_t *of;
    uint32_t rev;
    int w, h;
} s_inked;
typedef struct { uint32_t at; uint16_t was; } edge_t;
static struct {            /* the still's pixels that are drawn otherwise on paper: changed in place, and put back */
    uint16_t *of;
    edge_t *px;
    int n;
} s_still;

void muse_charm_clip_set(charm_clip_kind_t kind, const charm_clip_t *clip)
{
    s_clips[kind] = clip ? *clip : (charm_clip_t){ 0 };
    s_inked.of = NULL;   /* another file can be at the same address */
    if (s_clip == kind) {
        s_clip = CHARM_CLIPS;
    }
    s_live_key = -1;
}

void muse_charm_stream_set(const uint16_t *px, int w, int h, uint32_t rev)
{
    s_stream.px = px;
    s_stream.w = w;
    s_stream.h = h;
    s_stream.rev = px ? rev : 0;
}

static void still_on(uint16_t *px, uint16_t ground);

uint16_t *muse_charm_live(uint16_t *rest, bool fresh)
{
    if (fresh) s_still.of = NULL;   /* another picture can be at the same address */
    if (!s_live) {
        s_live = heap_caps_malloc(PANEL * PANEL * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
        if (!s_live) {
            return NULL;   /* the picture stays still */
        }
    }
    s_ground = ground_now();
    still_on(rest, s_ground);
    for (int i = 0; i < PANEL * PANEL; i++) s_live[i] = rest[i] ? rest[i] : s_ground;
    for (int y = 0; y < PANEL; y++) {   /* pose() leaves what's off the round panel */
        int dy = y - MID, chord = (int)sqrtf((float)(MID * MID - dy * dy));
        for (int x = 0; x < MID - chord; x++) s_live[y * PANEL + x] = s_live[y * PANEL + PANEL - 1 - x] = s_ground;
    }
    s_drawn = (lv_area_t){ 0, 0, PANEL - 1, PANEL - 1 };
    s_live_key = -1;
    return s_live;
}

/* Both halves of an RGB565 mix in one multiply; w of 32. */
static inline uint32_t spread(uint16_t v) { return (v | (uint32_t)v << 16) & 0x07e0f81f; }
static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t w)
{
    return (a + ((b - a) * w >> 5)) & 0x07e0f81f;
}
static inline uint16_t pack(uint32_t v) { return (uint16_t)(v | v >> 16); }
/* A picture's pixel, spread, its black as the ground. */
static inline uint32_t on_ground(uint16_t v, uint32_t ground)
{
    return ground && CHARM_EMPTY(v) ? ground : spread(v);
}

/* ---- a picture cut on black, on paper ---- */

#define GRID 52   /* the panel's 9 px squares; a smaller picture's are as much of it */
#define GLOWS 5   /* rounds */
#define EDGE 3    /* a character's outline mixes with the black this deep */
enum { SOLID = 0, DIM = 254, OUTSIDE = 255 };   /* between: how far in it is, to EDGE + 1 */

typedef struct {
    int cell, across, down;
    uint8_t most[GRID * GRID];    /* the brightest nearby */
    uint8_t empty[GRID * GRID];   /* how much of what is near is outside, of 255 */
    uint8_t grown[GRID * GRID];   /* that is more than it was */
} near_t;

static inline int bright(uint16_t v)
{
    int r = v >> 11 << 3, g = (v >> 5 & 63) << 2, b = (v & 31) << 3;
    return r > g ? (r > b ? r : b) : g > b ? g : b;
}

/* Between the middles of the squares, so that they don't show. */
static int smooth(const near_t *n, const uint8_t *of, int x, int y)
{
    int c = n->cell, gx = x - c / 2, gy = y - c / 2;
    gx = gx < 0 ? 0 : gx;
    gy = gy < 0 ? 0 : gy;
    int i = gx / c, j = gy / c, fx = gx % c, fy = gy % c;
    int i2 = i + 1 < n->across ? i + 1 : i, j2 = j + 1 < n->down ? j + 1 : j;
    int a = of[j * GRID + i] * (c - fx) + of[j * GRID + i2] * fx, b = of[j2 * GRID + i] * (c - fx) + of[j2 * GRID + i2] * fx;
    return (a * (c - fy) + b * fy) / (c * c);
}

/* The black and the dim joined to the picture's sides and top become OUTSIDE. From the bottom not: the character
 * runs off it. Only in `in`, where there is some new. */
static void outside_in(uint8_t *m, int w, int h, lv_area_t in)
{
    bool changed = true;
    for (int pass = 0; pass < 8 && (changed || pass < 2); pass++) {
        bool up = pass & 1;
        changed = false;
        for (int n = in.y1; n <= in.y2; n++) {   /* down, then up; each row both ways */
            int y = up ? in.y1 + in.y2 - n : n;
            uint8_t *row = m + y * w;
            const uint8_t *next = up ? (y < h - 1 ? row + w : NULL) : y ? row - w : NULL;
            bool open = !in.x1 || row[in.x1 - 1] == OUTSIDE;
            for (int x = in.x1; x <= in.x2; x++) {
                if (row[x] == DIM && (open || (next ? next[x] == OUTSIDE : !up))) {
                    row[x] = OUTSIDE;
                    changed = true;
                }
                open = row[x] == OUTSIDE;
            }
            open = in.x2 == w - 1 || row[in.x2 + 1] == OUTSIDE;
            for (int x = in.x2; x >= in.x1; x--) {
                if (row[x] == DIM && open) {
                    row[x] = OUTSIDE;
                    changed = true;
                }
                open = row[x] == OUTSIDE;
            }
        }
    }
}

/* How much the brightness changes here: a glow's does everywhere, a dark hat's hardly. */
static int slope(const uint16_t *src, int w, int h, int x, int y)
{
    const uint16_t *p = src + y * w;
    int l = x > 1 ? x - 2 : 0, r = x < w - 2 ? x + 2 : w - 1, u = y > 1 ? -2 * w : 0, d = y < h - 2 ? 2 * w : 0;
    return abs(bright(p[r]) - bright(p[l])) + abs(bright(p[x + d]) - bright(p[x + u]));
}

/* After a change in `in`: `once` has how many of a square's pixels are outside. */
static void how_empty(near_t *n, uint8_t *once, const uint8_t *m, int w, int h, lv_area_t in)
{
    int c = n->cell, full = c * c < 255 ? c * c : 255;
    for (int j = in.y1 / c; j <= in.y2 / c; j++) {
        for (int i = in.x1 / c; i <= in.x2 / c; i++) {
            int right = (i + 1) * c < w ? (i + 1) * c : w, down = (j + 1) * c < h ? (j + 1) * c : h, sum = 0;
            for (int y = j * c; y < down; y++) {
                for (int x = i * c; x < right; x++) sum += m[y * w + x] == OUTSIDE;
            }
            once[j * GRID + i] = sum < 255 ? sum : 255;
        }
    }
    for (int j = 0; j < n->down; j++) {
        for (int i = 0; i < n->across; i++) {
            int sum = 0, of = 0;
            for (int b = j ? j - 1 : 0; b <= j + 1 && b < n->down; b++) {
                for (int a = i ? i - 1 : 0; a <= i + 1 && a < n->across; a++, of++) sum += once[b * GRID + a];
            }
            sum = (sum * 255 + of * full - 1) / (of * full);   /* 0: none at all */
            if (sum > 255) sum = 255;
            n->grown[j * GRID + i] = sum > n->empty[j * GRID + i] + 4;
            n->empty[j * GRID + i] = sum;
        }
    }
}

static inline int further(int d) { return d == OUTSIDE ? 1 : d == SOLID || d > EDGE ? EDGE + 1 : d + 1; }

static bool thick_near(const near_t *n, const uint8_t *thick, int x, int y)
{
    int i = x / n->cell, j = y / n->cell;
    for (int b = j ? j - 1 : 0; b <= j + 1 && b < n->down; b++) {
        for (int a = i ? i - 1 : 0; a <= i + 1 && a < n->across; a++) {
            if (thick[b * GRID + a]) return true;
        }
    }
    return false;
}

/* What the picture is on paper, where that isn't just its black left out: `src` to `dst`, with a byte
 * of work for each pixel in `m`. A pixel at the outline is the character's color mixed with black, and a sparkler's glow is
 * light on black: as much of the black as is in them becomes paper. How much is told from the brightest nearby, so a dark hat
 * or a dark frame, dark all through, stays. Black inside the character stays black.
 * `cut`: its outside is 0 and nothing else is (muse_charm_place). False: no memory. */
static bool on_paper(const uint16_t *src, uint16_t *dst, uint8_t *m, int w, int h, uint16_t paper, bool cut)
{
    near_t *n = heap_caps_calloc(1, sizeof(*n), MALLOC_CAP_SPIRAM);
    uint8_t *once = heap_caps_calloc(1, GRID * GRID, MALLOC_CAP_SPIRAM);
    if (!n || !once) {
        heap_caps_free(n);
        heap_caps_free(once);
        return false;
    }
    int c = n->cell = ((w > h ? w : h) + GRID - 1) / GRID;
    int full = c * c < 255 ? c * c : 255;
    n->across = (w + c - 1) / c;
    n->down = (h + c - 1) / c;
    for (int y = 0; y < h; y++) {
        uint8_t *to = once + y / c * GRID;
        for (int x = 0; x < w; x++) {
            int v = bright(src[y * w + x]);
            if (v > to[x / c]) to[x / c] = v;
        }
    }
    for (int j = 0; j < n->down; j++) {
        for (int i = 0; i < n->across; i++) {
            int most = 0;
            for (int b = j ? j - 1 : 0; b <= j + 1 && b < n->down; b++) {
                for (int a = i ? i - 1 : 0; a <= i + 1 && a < n->across; a++) {
                    if (once[b * GRID + a] > most) most = once[b * GRID + a];
                }
            }
            n->most[j * GRID + i] = most;
        }
    }
    for (int i = 0; i < w * h; i++) m[i] = cut ? src[i] ? SOLID : OUTSIDE : CHARM_EMPTY(src[i]) ? DIM : SOLID;
    if (!cut) {   /* the gap between its legs is open to the bottom only; wider there, it's dark clothes */
        uint8_t *row = m + (h - 1) * w;
        for (int x = 0, end; x < w; x = end + 1) {
            for (end = x; end < w && row[end] == DIM; end++) { }
            if (end - x <= w / 8) memset(row + x, OUTSIDE, end - x);
        }
        outside_in(m, w, h, (lv_area_t){ 0, 0, w - 1, h - 1 });
    }
    how_empty(n, once, m, w, h, (lv_area_t){ 0, 0, w - 1, h - 1 });
    /* A glow's dim part, into which the outside goes on. It has no color to speak of, unlike a red mitten's shade, and little
     * but the outside around, unlike the shade under a laptop. Inward from round to round. */
    for (int round = 0; round < GLOWS; round++) {
        lv_area_t in = { w, h, -1, -1 };
        for (int y = 0; y < h; y++) {
            for (int i = 0; i < n->across; i++) {
                int at = y / c * GRID + i, most = n->most[at], end = (i + 1) * c < w ? (i + 1) * c : w;
                if (!n->grown[at] || n->empty[at] < 40 || once[at] == full || most < 32) continue;
                for (int x = i * c; x < end; x++) {
                    uint8_t *p = &m[y * w + x];
                    if (*p != SOLID) continue;
                    uint16_t v = src[y * w + x];
                    int r = v >> 11 << 3, g = (v >> 5 & 63) << 2, b = (v & 31) << 3, top = bright(v);
                    int low = r < g ? (r < b ? r : b) : g < b ? g : b;
                    if (top < 200 && (top - low) * 2 < top + 16 && top * 5 < most * 4 && slope(src, w, h, x, y) * 6 > top &&
                        smooth(n, n->empty, x, y) >= 64) {
                        *p = DIM;
                        if (x < in.x1) in.x1 = x;
                        if (x > in.x2) in.x2 = x;
                        if (y < in.y1) in.y1 = y;
                        in.y2 = y;
                    }
                }
            }
        }
        if (in.x2 < 0) break;
        outside_in(m, w, h, in);
        how_empty(n, once, m, w, h, in);
    }
    /* How far in from the outside, as far as it matters, and where something is thicker than its outline: what isn't is a
     * spark on its own. Squares with no outside near are the picture as it is. */
    memset(once, 0, GRID * GRID);
    for (int y = 0; y < h; y++) {
        for (int i = 0; i < n->across; i++) {
            int end = (i + 1) * c < w ? (i + 1) * c : w;
            if (!n->empty[y / c * GRID + i]) continue;
            for (int x = i * c; x < end; x++) {
                uint8_t *p = &m[y * w + x];
                if (*p == OUTSIDE) continue;
                int up = y ? further(p[-w]) : EDGE + 1, left = x ? further(p[-1]) : EDGE + 1;
                *p = up < left ? up : left;
            }
        }
    }
    for (int y = h - 1; y >= 0; y--) {
        for (int i = n->across - 1; i >= 0; i--) {
            int at = y / c * GRID + i, end = (i + 1) * c < w ? (i + 1) * c : w;
            if (!n->empty[at]) {
                once[at] = 1;
                continue;
            }
            for (int x = end - 1; x >= i * c; x--) {
                uint8_t *p = &m[y * w + x];
                if (*p == OUTSIDE) continue;
                int d = *p, down = y < h - 1 ? further(p[w]) : d, right = x < w - 1 ? further(p[1]) : d;
                d = down < d ? down : d;
                *p = d = right < d ? right : d;
                if (d == EDGE + 1) once[at] = 1;
            }
        }
    }
    int pr = paper >> 11, pg = paper >> 5 & 63, pb = paper & 31;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint16_t v = src[y * w + x];
            int in = m[y * w + x];
            uint16_t *o = &dst[y * w + x];
            if (in == OUTSIDE && CHARM_EMPTY(v)) {
                *o = 0;
                continue;
            }
            if (in == SOLID || (in > EDGE && in != OUTSIDE)) {
                *o = CHARM_EMPTY(v) ? INK_565 : v;
                continue;
            }
            /* What would be all of it: the brightest nearby, and for a spark on its own no less than a light's. */
            int whole = smooth(n, n->most, x, y), top = bright(v);
            if (whole < 200 && !thick_near(n, once, x, y)) whole = 200;
            int black = whole > top ? 256 - top * 256 / whole : 0;   /* of 256 */
            if (in == EDGE) black /= 2;
            int r = (v >> 11) + (pr * black >> 8), g = (v >> 5 & 63) + (pg * black >> 8), b = (v & 31) + (pb * black >> 8);
            v = (r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b);
            *o = CHARM_EMPTY(v) ? INK_565 : v;
        }
    }
    heap_caps_free(n);
    heap_caps_free(once);
    return true;
}

/* An animation's picture for the ground: itself on black, else a copy kept until the picture changes. */
static const uint16_t *inked(const uint16_t *src, int w, int h, uint32_t rev)
{
    if (!s_ground) {
        heap_caps_free(s_inked.px);
        s_inked.px = NULL;
        return src;
    }
    if (s_inked.px && s_inked.of == src && s_inked.rev == rev && s_inked.w == w && s_inked.h == h) return s_inked.px;
    if (!s_inked.px || s_inked.w * s_inked.h != w * h) {
        heap_caps_free(s_inked.px);
        s_inked.px = heap_caps_malloc((size_t)w * h * 3, MALLOC_CAP_SPIRAM);
    }
    if (!s_inked.px) return src;   /* with its dark edge, for now */
    s_inked.w = w;
    s_inked.h = h;
    s_inked.of = NULL;
    if (!on_paper(src, s_inked.px, (uint8_t *)(s_inked.px + w * h), w, h, s_ground, false)) return src;
    s_inked.of = src;
    s_inked.rev = rev;
    return s_inked.px;
}

/* The still picture for the ground, in place: a second one of its size would keep the animations out of memory. */
static void still_on(uint16_t *px, uint16_t ground)
{
    if (s_still.of == px) {
        for (int i = 0; i < s_still.n; i++) px[s_still.px[i].at] = s_still.px[i].was;
    }
    heap_caps_free(s_still.px);
    memset(&s_still, 0, sizeof(s_still));
    if (!ground) return;
    const int all = PANEL * PANEL;
    uint16_t *to = heap_caps_malloc((size_t)all * 3, MALLOC_CAP_SPIRAM);
    if (to && on_paper(px, to, (uint8_t *)(to + all), PANEL, PANEL, ground, true)) {
        int n = 0;
        for (int i = 0; i < all; i++) n += to[i] != px[i];
        s_still.px = n ? heap_caps_malloc(n * sizeof(edge_t), MALLOC_CAP_SPIRAM) : NULL;
        if (s_still.px) {
            for (int i = 0; i < all; i++) {
                if (to[i] == px[i]) continue;
                s_still.px[s_still.n++] = (edge_t){ i, px[i] };
                px[i] = to[i];
            }
            s_still.of = px;
        }
    }
    heap_caps_free(to);
}

#define PAGE_ROOM 215   /* what shows of it under a reply */

/* The w x h picture drawn with its bottom s_drop px under the panel's: `zoom` times its size, `aside` px from the middle, its top
 * `lean` px further, `tall` times as high and a little thinner for it. `fade` of 32 of what the fade started from.
 * Returns the box to redraw. */
static lv_area_t pose(const uint16_t *src, int w, int h, float zoom, float aside, float lean, float tall, uint32_t fade)
{
    float kx = zoom * (1 - (tall - 1) * 0.5f), ky = zoom * tall, high = h * zoom;
    int half = (int)(w * kx / 2 + fabsf(lean)) + 2;
    lv_area_t box = { MID + (int)aside - half, PANEL + (int)s_drop - (int)(h * ky) - 1, MID + (int)aside + half, PANEL - 1 };
    if (box.x1 < 0) box.x1 = 0;
    if (box.y1 < 0) box.y1 = 0;
    if (box.x2 > PANEL - 1) box.x2 = PANEL - 1;
    lv_area_t all = box;
    if (fade || s_fading) {
        all = (lv_area_t){ 0, 0, PANEL - 1, PANEL - 1 };
    } else {
        if (s_drawn.x1 < all.x1) all.x1 = s_drawn.x1;
        if (s_drawn.y1 < all.y1) all.y1 = s_drawn.y1;
        if (s_drawn.x2 > all.x2) all.x2 = s_drawn.x2;
    }
    s_drawn = box;
    const uint32_t ground = spread(s_ground);
    int32_t step = (int32_t)(65536 / kx), last = (int32_t)(w - 1) << 16;
    for (int y = all.y1; y < PANEL; y++) {
        uint16_t *out = s_live + y * PANEL;
        const uint16_t *was = s_from ? s_from + y * PANEL : out;
        float sy = h - 1 - (PANEL - 1 + s_drop - y) / ky;
        int dy = y - MID, y0 = (int)floorf(sy);
        int chord = (int)sqrtf((float)(MID * MID - dy * dy));   /* the round panel's: nothing past it shows */
        int x1 = MID - chord > all.x1 ? MID - chord : all.x1, x2 = MID + chord < all.x2 ? MID + chord : all.x2;
        bool off = y0 < 0 || y0 >= h;
        const uint16_t *a = off ? src : src + y0 * w, *b = y0 + 1 < h ? a + w : a;
        uint32_t fy = off ? 0 : (uint32_t)((sy - y0) * 32);
        float up = (PANEL - 1 + s_drop - y) / high;
        int32_t sx = (int32_t)((w / 2.0f + (x1 - MID - aside - lean * up * up) / kx) * 65536);
        for (int x = x1; x <= x2; x++, sx += step) {
            uint32_t v = ground;
            if (!off && sx >= 0 && sx < last) {
                int x0 = sx >> 16;
                if (a[x0] | a[x0 + 1] | b[x0] | b[x0 + 1]) {
                    uint32_t fx = (uint32_t)(sx >> 11) & 31;
                    v = mix(mix(on_ground(a[x0], ground), on_ground(a[x0 + 1], ground), fx),
                            mix(on_ground(b[x0], ground), on_ground(b[x0 + 1], ground), fx), fy);
                }
            }
            out[x] = pack(fade ? mix(v, spread(was[x]), fade) : v);
        }
    }
    return all;
}

static float wave(uint32_t now, uint32_t period_ms)
{
    return sinf((float)(now % period_ms) / period_ms * 2 * (float)M_PI);
}

static void fade_start(uint32_t now)
{
    if (!s_from) {
        s_from = heap_caps_malloc(PANEL * PANEL * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (s_from) {   /* else it cuts */
        memcpy(s_from, s_live, PANEL * PANEL * sizeof(uint16_t));
        s_fading = true;
        s_fade_at = now;
    }
}

/* ---- what was done to it */

static charm_react_t s_react;
static uint32_t s_react_at;
static float s_toward;

static charm_clip_kind_t react_clip(charm_react_t r)
{
    return r == CHARM_POKED ? CHARM_CLIP_WAVE : r == CHARM_PLAYING ? CHARM_CLIP_PLAY : r == CHARM_CHEERING ? CHARM_CLIP_CHEER
                                                                                                            : CHARM_CLIPS;
}

static uint32_t react_ms(charm_react_t r)
{
    static const uint16_t MS[] = { [CHARM_POKED] = 1400, [CHARM_TICKLED] = 1300, [CHARM_DIZZY] = 3000,
                                   [CHARM_EATING] = 2400, [CHARM_PLAYING] = 3200, [CHARM_CHEERING] = 2400 };
    charm_clip_kind_t k = react_clip(r);
    if ((r == CHARM_PLAYING || r == CHARM_CHEERING) && s_clips[k].px) {
        return (uint32_t)(s_clips[k].n * s_clips[k].ms);
    }
    return r == CHARM_NAPPING ? UINT32_MAX : MS[r];
}

void muse_charm_react(charm_react_t what, int toward)
{
    s_react = what;
    s_react_at = lv_tick_get();
    s_toward = (float)toward;
}

charm_react_t muse_charm_reacting(uint32_t *ms)
{
    uint32_t t = lv_tick_elaps(s_react_at);
    if (s_react != CHARM_CALM && t >= react_ms(s_react)) {
        s_react = CHARM_CALM;
    }
    if (ms) *ms = t;
    return s_react;
}

void muse_charm_stream_reacts(void)
{
    s_stream_react = s_react_at;
}

bool muse_charm_reaction_clip(void)
{
    /* Asked between the decoder's ticks too, when s_stream is empty. One that has stopped shows nothing. */
    if (s_react != CHARM_CALM && s_stream_react == s_react_at && lv_tick_elaps(s_stream_at) < STREAM_GONE_MS) {
        return true;
    }
    charm_clip_kind_t k = react_clip(s_react);
    return k != CHARM_CLIPS && s_clips[k].px;
}

/* What the reaction adds to the pose. */
static void react_pose(float *lean, float *tall)
{
    uint32_t ms;
    charm_react_t r = muse_charm_reacting(&ms);
    if (r == CHARM_CALM) {
        return;
    }
    float t = ms / 1000.0f, left = 1 - (float)ms / react_ms(r), turn = 2 * (float)M_PI * t;
    switch (r) {
    case CHARM_POKED: {   /* pressed down, then a spring */
        float q = expf(-3.6f * t);
        *tall -= 0.22f * q * cosf(15 * t);
        *lean += 22 * s_toward * q;
        break;
    }
    case CHARM_TICKLED:
        *lean += 19 * sinf(turn / 0.24f) * left;
        *tall += 0.035f * fabsf(sinf(turn / 0.24f)) * left;
        break;
    case CHARM_DIZZY:
        *lean += 66 * sinf(turn / 0.95f) * sqrtf(left);
        *tall += 0.05f * sinf(turn / 0.5f) * left;
        break;
    case CHARM_EATING:
        if (t < 0.7f) {   /* reaches for it, then chews */
            *lean += 14 * s_toward * sinf(t / 0.7f * (float)M_PI);
            *tall += 0.05f * t / 0.7f;
        } else {
            *tall -= 0.06f * fabsf(sinf((t - 0.7f) * 9)) * (left > 0.15f ? 1 : left / 0.15f);
        }
        break;
    case CHARM_PLAYING:
    case CHARM_CHEERING:
        if (!muse_charm_reaction_clip()) {
            *tall += 0.11f * fabsf(sinf((float)M_PI * t / 0.4f)) - 0.04f;
            *lean += 15 * sinf(turn / 1.6f) * (left > 0.1f ? 1 : left / 0.1f);
        }
        break;
    default:   /* asleep: slow breaths, its head to one side */
        *lean += 12;
        *tall += 0.022f * sinf(turn / 4.6f) - 0.05f;
        break;
    }
}

int muse_charm_sway(void)
{
    uint32_t ms;
    charm_react_t r = muse_charm_reacting(&ms);
    float lean = 0, tall = 0;
    if (r == CHARM_DIZZY || r == CHARM_TICKLED) {
        react_pose(&lean, &tall);
    }
    return (int)lroundf(lean / 2);
}

/* The account's picture is what shows: it was drawn just now. */
static bool live_shown(void)
{
    return s_live && s_live_at && lv_tick_elaps(s_live_at) < 700;
}

void muse_charm_head(int *x, int *y, float *size)
{
    if (live_shown()) {
        *x = MID + (int)(s_aside + s_lean * 0.7f);
        *y = PANEL + (int)(s_drop - (s_clip == CHARM_CLIPS ? s_face_high * 0.75f : 282) * s_zoom * (1 + s_tall));
        *size = s_zoom;
    } else {   /* the built-in one */
        *x = MID + muse_charm_sway();
        *y = CHARM_PIXEL_TOP + 62;
        *size = 0.5f;
    }
}

bool muse_charm_at(int x, int y)
{
    if (!live_shown()) {
        return abs(x - MID) < 84 && y >= CHARM_PIXEL_TOP && y < CHARM_PIXEL_TOP + 226;
    }
    enum { NEAR = 14 };   /* a finger is wide, and black eyes are the character too */
    int hit = 0;
    for (int dy = -NEAR; dy <= NEAR; dy += 4) {
        for (int dx = -NEAR; dx <= NEAR; dx += 4) {
            int px_x = x + dx, px_y = y + dy;
            if (px_x >= 0 && px_y >= 0 && px_x < PANEL && px_y < PANEL) hit += s_live[px_y * PANEL + px_x] != s_ground;
        }
    }
    return hit >= 12;
}

/* The animation for the mode, and its picture now. */
static const uint16_t *clip_now(muse_mode_t mode, uint32_t now)
{
    static uint32_t begun;   /* the reaction whose animation started last */
    charm_clip_kind_t want = mode == MUSE_MODE_THINKING ? CHARM_CLIP_WORK
                             : mode == MUSE_MODE_LISTENING || mode == MUSE_MODE_SPEAKING ? CHARM_CLIP_TALK : CHARM_CLIP_IDLE;
    if (want == CHARM_CLIP_IDLE) {
        charm_react_t r = muse_charm_reacting(NULL);
        charm_clip_kind_t own = react_clip(r);
        bool once = s_clip >= CHARM_CLIP_WAVE && s_clip < CHARM_CLIPS &&
                    (int)((now - s_clip_at) / s_clips[s_clip].ms) < s_clips[s_clip].n;
        if (once && r != CHARM_DIZZY && r != CHARM_EATING) want = s_clip;   /* to its end */
        if (own != CHARM_CLIPS && s_clips[own].px && s_react_at != begun) {
            begun = s_react_at;
            want = own;
        }
    }
    if (!s_clips[want].px) want = CHARM_CLIP_IDLE;
    if (!s_clips[want].px || muse_charm_reacting(NULL) == CHARM_NAPPING) want = CHARM_CLIPS;
    if (want != s_clip) {
        fade_start(now);
        s_clip = want;
        s_clip_at = now;
        s_clip_i = 0;
    }
    if (want == CHARM_CLIPS) {
        return NULL;
    }
    const charm_clip_t *c = &s_clips[want];
    int i = (int)((now - s_clip_at) / c->ms % c->n);
    if (i < s_clip_i) {
        fade_start(now);   /* round again: its end needn't match its start */
    }
    s_clip_i = i;
    return c->px + (size_t)i * c->w * c->h;
}

void muse_charm_live_tick(lv_obj_t *img, const uint16_t *rest, muse_mode_t mode, charm_place_t place, float level)
{
    /* Smaller to make room, it also sinks: its body keeps running off the round edge, whatever its shape. */
    static const struct { float zoom, aside, drop; } PLACES[] = {
        [CHARM_AT_REST] = { 1, 0, 0 }, [CHARM_AT_TALK] = { 0.93f, -20, 6 },
        [CHARM_AT_CONTROLS] = { 0.84f, 0, 28 }, [CHARM_AT_REPLY] = { 0.84f, 0, 102 },
        [CHARM_AT_CARD] = { 0.43f, 0, 8 },
    };
    /* Its laptop reaches the animation's edge: that goes past the panel's. */
    static const float WORK_ZOOM = 1.1f, WORK_ASIDE = 15;
    uint32_t now = lv_tick_get(), since = now - s_live_at;
    if (!s_live) {
        return;
    }
    const uint16_t *frame = s_stream.px ? s_stream.px : clip_now(mode, now);
    /* The decoder rests while there's voice to hear or play, and stops when memory is short: its last picture then
     * moves as the still does. */
    static uint32_t stream_rev;
    if (s_stream.rev != stream_rev) {
        stream_rev = s_stream.rev;
        s_stream_at = now;
    }
    bool rests = s_stream.px && (mode == MUSE_MODE_LISTENING || mode == MUSE_MODE_SPEAKING || now - s_stream_at > STREAM_MS);
    charm_react_t react = muse_charm_reacting(NULL);
    if (react == CHARM_NAPPING) {
        frame = NULL;
    }
    if ((!frame || rests) && since < (react != CHARM_CALM && react != CHARM_NAPPING ? LIVE_MS / 2 : LIVE_MS)) {
        return;
    }
    s_live_at = now;
    float zoom = PLACES[place].zoom, aside = PLACES[place].aside, drop = PLACES[place].drop;
    if (!frame && drop > 0) {   /* a short one is out of the way already */
        drop = LV_CLAMP(0, s_face_high * zoom - PAGE_ROOM, drop);
    }
    if (s_clip == CHARM_CLIP_WORK && place == CHARM_AT_REST) {
        zoom = WORK_ZOOM;
        aside = WORK_ASIDE;
    }
    float near = 1 - expf(-(float)(since > 200 ? 200 : since) / 110);
    s_zoom += (zoom - s_zoom) * near;
    s_aside += (aside - s_aside) * near;
    s_drop += (drop - s_drop) * near;
    if (fabsf(zoom - s_zoom) < 0.002f) s_zoom = zoom;
    if (fabsf(drop - s_drop) < 0.3f) s_drop = drop;
    if (fabsf(aside - s_aside) < 0.3f) s_aside = aside;
    level = level < 0 ? 0 : level > 1 ? 1 : level;
    float lean = 0, tall = 1 + 0.012f * wave(now, 3800);   /* breathing */
    float ease = 0.25f;
    if (frame && !rests) {   /* it moves by itself: only the voice adds to it */
        tall = 1 + (mode == MUSE_MODE_SPEAKING ? 0.035f * level : 0);
        ease = 0.5f;
    } else {
        switch (mode) {
        case MUSE_MODE_LISTENING:   /* leans in, head to one side, up a little with the voice */
            lean = 13 + 2 * wave(now, 2900);
            tall += 0.03f + 0.03f * level;
            break;
        case MUSE_MODE_THINKING:    /* rocks from side to side */
            lean = 14 * wave(now, 2600);
            break;
        case MUSE_MODE_SPEAKING:    /* bobs with its voice */
            lean = 7 * wave(now, 1700);
            tall += 0.075f * level - 0.02f + 0.012f * wave(now, 700);
            ease = 0.5f;
            break;
        default: {
            /* Mostly still; now and then a look to one side, then the other. */
            uint32_t t = now % 11000;
            lean = 3 * wave(now, 7300);
            if (t < 1500) lean += 11;
            else if (t >= 5500 && t < 6700) lean -= 11;
            break;
        }
        }
    }
    if (react != CHARM_CALM) {
        react_pose(&lean, &tall);
        ease = react == CHARM_NAPPING ? 0.2f : 0.75f;
    }
    s_lean += (lean - s_lean) * ease;
    s_tall += ((tall - 1) - s_tall) * ease;
    uint32_t fade = 0;
    if (s_fading && now - s_fade_at < FADE_MS) {
        fade = 32 - (now - s_fade_at) * 32 / FADE_MS;
    }
    int key = (int)((((uint32_t)(lroundf(s_lean * 4) + 128) & 255) << 23) ^ ((uint32_t)lroundf(s_tall * 1000 + 100) << 14) ^
                    ((uint32_t)lroundf(s_zoom * 500) << 5) ^ (uint32_t)lroundf(s_aside + 64) ^ ((uint32_t)lroundf(s_drop) << 9) ^
                    ((s_stream.px && frame ? s_stream.rev : (uint32_t)(frame ? s_clip_i + 1 : 0)) * 2654435761u >> 1));
    if (key == s_live_key && !s_fading) {
        return;
    }
    s_live_key = key;
    if (frame) {
        frame = s_stream.px ? inked(frame, s_stream.w, s_stream.h, s_stream.rev)
                            : inked(frame, s_clips[s_clip].w, s_clips[s_clip].h, 0);
    }
    lv_area_t c, box = s_stream.px && frame ? pose(frame, s_stream.w, s_stream.h, s_zoom * CHARM_CLIP_PX / s_stream.w, s_aside, s_lean,
                                          1 + s_tall, fade)
                       : frame ? pose(frame, s_clips[s_clip].w, s_clips[s_clip].h, s_zoom, s_aside, s_lean, 1 + s_tall, fade)
                             : pose(rest, PANEL, PANEL, s_zoom, s_aside, s_lean, 1 + s_tall, fade);
    if (!fade) {
        s_fading = false;
    }
    lv_obj_get_coords(img, &c);
    lv_area_move(&box, c.x1, c.y1);
    lv_obj_invalidate_area(img, &box);
}

/* ---- Settings > Character ------------------------------------------------ */

#define THUMB      188   /* the picked one's picture, inside its ring */
#define THUMB_CROP 366   /* of the placed picture: the character and a margin */
#define PICK_BIG   204
#define PICK_SMALL 128

/* Kept while the built-in character shows, when the picture itself is gone. */
static uint16_t *s_thumb;
static lv_image_dsc_t s_thumb_dsc;
static bool s_thumb_ok;   /* it holds a picture */
static uint16_t s_thumb_ground;
static int s_thumb_n;
static atomic_bool s_thumb_forget;

int muse_charm_thumb_count(void) { return s_thumb_n; }

void muse_charm_thumb_forget(void)
{
    atomic_store(&s_thumb_forget, true);
}

void muse_charm_thumb_sync(void)
{
    if (atomic_exchange(&s_thumb_forget, false) && s_thumb_ok) {
        for (int i = 0; i < THUMB * THUMB; i++) s_thumb[i] = s_ground;   /* not freed: an image may still point at it */
        lv_image_cache_drop(&s_thumb_dsc);
        s_thumb_ok = false;
        s_thumb_n++;
    }
}

void muse_charm_thumb_set(const uint16_t *face)
{
    if (!s_thumb) {
        s_thumb = heap_caps_malloc(THUMB * THUMB * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
        if (!s_thumb) {
            return;   /* the page shows an icon */
        }
        s_thumb_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s_thumb_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        s_thumb_dsc.header.w = THUMB;
        s_thumb_dsc.header.h = THUMB;
        s_thumb_dsc.header.stride = THUMB * sizeof(uint16_t);
        s_thumb_dsc.data_size = THUMB * THUMB * sizeof(uint16_t);
        s_thumb_dsc.data = (const uint8_t *)s_thumb;
    }
    const float step = (float)THUMB_CROP / THUMB, mid = THUMB / 2.0f;
    s_thumb_ground = ground_now();
    for (int y = 0; y < THUMB; y++) {
        for (int x = 0; x < THUMB; x++) {
            float dx = x + 0.5f - mid, dy = y + 0.5f - mid;
            s_thumb[y * THUMB + x] = dx * dx + dy * dy > mid * mid ? s_thumb_ground
                : sample(face, PANEL, PANEL, (PANEL - THUMB_CROP) / 2.0f + x * step, CHARM_FACE_TOP - 12 + y * step, step,
                         s_thumb_ground);
        }
    }
    lv_image_cache_drop(&s_thumb_dsc);
    s_thumb_ok = true;
    s_thumb_n++;
}

/* The disc's ring, and in the built-in character's a pixel smile. */
static void on_pick_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_current_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    bool builtin = lv_event_get_user_data(e) != NULL, picked = lv_obj_has_state(obj, LV_STATE_CHECKED);
    lv_area_t c;
    lv_obj_get_coords(obj, &c);
    int d = lv_area_get_width(&c), cx = c.x1 + d / 2, cy = c.y1 + d / 2;
    if (builtin) {
        lv_draw_rect_dsc_t disc;
        lv_draw_rect_dsc_init(&disc);
        disc.bg_color = lv_color_hex(muse_charm_shade(CHARM_CARD));
        disc.radius = LV_RADIUS_CIRCLE;
        lv_draw_rect(layer, &disc, &c);
        /* In cells from the middle: eyes, the mouth's corners, the mouth. */
        static const int8_t CELLS[][4] = { { -3, -2, 1, 1 }, { 2, -2, 1, 1 }, { -4, 0, 1, 1 }, { 3, 0, 1, 1 }, { -3, 1, 6, 1 } };
        lv_draw_rect_dsc_t ink;
        lv_draw_rect_dsc_init(&ink);
        ink.bg_color = lv_color_hex(muse_charm_shade(picked ? CHARM_TEXT : CHARM_DIM));
        int u = d / 13;
        for (size_t i = 0; i < sizeof(CELLS) / sizeof(CELLS[0]); i++) {
            int x = cx + CELLS[i][0] * u, y = cy + CELLS[i][1] * u;
            lv_area_t a = { x, y, x + CELLS[i][2] * u - 1, y + CELLS[i][3] * u - 1 };
            lv_draw_rect(layer, &ink, &a);
        }
    }
    lv_draw_arc_dsc_t ring;
    lv_draw_arc_dsc_init(&ring);
    ring.center.x = cx;
    ring.center.y = cy;
    ring.radius = (uint16_t)(d / 2);
    ring.width = picked ? 6 : 2;
    ring.start_angle = 0;
    ring.end_angle = 360;
    ring.color = lv_color_hex(muse_charm_shade(picked ? CHARM_YELLOW : CHARM_OFF));
    lv_draw_arc(layer, &ring);
}

lv_obj_t *muse_charm_pick(lv_obj_t *parent, bool builtin)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(obj, on_pick_draw, LV_EVENT_DRAW_POST, builtin ? obj : NULL);
    if (!builtin) {
        lv_obj_t *img = lv_image_create(obj);
        lv_obj_center(img);
        lv_obj_t *icon = muse_icon_create(obj, MUSE_ICON_HOME, 48, CHARM_DIM);
        lv_obj_center(icon);
    }
    return obj;
}

void muse_charm_pick_set(lv_obj_t *pick, bool picked, int cx, int cy)
{
    int d = picked ? PICK_BIG : PICK_SMALL;
    lv_obj_set_state(pick, LV_STATE_CHECKED, picked);
    lv_obj_set_size(pick, d, d);
    lv_obj_align(pick, LV_ALIGN_CENTER, cx - MID, cy - MID);
    if (lv_obj_get_child_count(pick)) {
        lv_obj_t *img = lv_obj_get_child(pick, 0);
        if (s_thumb_ok) {
            lv_image_set_src(img, &s_thumb_dsc);
            lv_image_set_scale(img, picked ? LV_SCALE_NONE : LV_SCALE_NONE * (PICK_SMALL - 8) / THUMB);
        }
        lv_obj_set_flag(img, LV_OBJ_FLAG_HIDDEN, !s_thumb_ok);
        lv_obj_set_flag(lv_obj_get_child(pick, 1), LV_OBJ_FLAG_HIDDEN, s_thumb_ok);
    }
    lv_obj_invalidate(pick);
}

/* ---- the light look ------------------------------------------------------ */

void muse_charm_theme_changed(uint16_t *rest)
{
    uint16_t ground = ground_now();
    if (s_live && ground != s_ground) {
        s_ground = ground;
        /* The tick draws it as it stands; this is for the panel's corners, and for sliding home before a tick. */
        if (rest) {
            muse_charm_live(rest, false);
        } else {
            for (int i = 0; i < PANEL * PANEL; i++) s_live[i] = ground;
            s_drawn = (lv_area_t){ 0, 0, PANEL - 1, PANEL - 1 };
            s_live_key = -1;
        }
        s_fading = false;
        s_live_at -= LIVE_MS;
    }
    s_ground = ground;
    if (s_thumb && ground != s_thumb_ground) {
        if (rest && s_thumb_ok) {
            muse_charm_thumb_set(rest);
        } else {
            for (int i = 0; i < THUMB * THUMB; i++) {
                if (s_thumb[i] == s_thumb_ground) s_thumb[i] = ground;
            }
            s_thumb_ground = ground;
            lv_image_cache_drop(&s_thumb_dsc);
        }
    }
    if (s_turn) {
        s_mode = MUSE_MODE_IDLE;   /* the next tick colors the layer again */
    }
    lv_obj_invalidate(lv_screen_active());
}

#if CONFIG_MUSE_UI_THEME
void muse_charm_daylight(void)
{
    static uint32_t at;
    uint32_t now = lv_tick_get();
    if (at && now - at < 10000) {
        return;
    }
    at = now | 1;
    struct tm day;   /* the phone's time zone; not set yet: dark */
    muse_theme_set_hint(true, muse_clock_local(&day) && day.tm_hour >= 7 && day.tm_hour < 19 ? CHARM_PAPER : 0);
}
#endif

#endif
