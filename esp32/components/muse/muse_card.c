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

#if MUSE_HOME_UI && (MUSE_TYPE_ALL || CONFIG_MUSE_UI_CHARM)

#include "muse_card.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "src/misc/lv_area_private.h"   /* lv_area_intersect */
#include "muse_letters.h"
#include "muse_text.h"
#include "muse_type.h"

#define PANEL 466
#define MID   (PANEL / 2)

#define COLUMNS 4
#define LINES   3
#define STAY_S  20     /* after the answer, unless Muse says */
#define STAY_MAX_S 600
#define ANIM_MS 80     /* the drops and flakes move this often */

typedef enum { SKY_NONE, SKY_SUN, SKY_MOON, SKY_PARTLY, SKY_CLOUD, SKY_RAIN, SKY_STORM, SKY_SNOW, SKY_FOG, SKY_WIND, SKIES } sky_t;
static const char *const SKY_NAMES[SKIES] = { "", "sun", "moon", "partly", "cloud", "rain", "storm", "snow", "fog", "wind" };
/* The tag's color when Muse gives none; 0: the Muse's own. */
static const uint32_t SKY_COLORS[SKIES] = { 0, 0xffc83d, 0x9fa8ff, 0xffc83d, 0x9fb4d0, 0xf0527a, 0xb58cff, 0x8fd8ff, 0xb9bac6, 0x7fe0d0 };

typedef struct {
    char tag[32], text[121], number[12], unit[12];
    struct { char label[25], value[25]; uint8_t sky; } rows[COLUMNS];
    uint8_t sky, n;
    bool columns;
    uint32_t color;
    int seconds;
} card_t;

/* ---- the command ---------------------------------------------------------- */

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static card_t s_next;       /* the last one Muse sent */
static uint32_t s_next_at;
static unsigned s_sent;     /* how many so far */

#define DEGREE '\x01'   /* stands for the degree sign, which the fonts have and captions don't keep */

/* The text as captions show it: accented letters and emoji kept where the charm has them. False: longer than fits. */
static bool clean(char *out, size_t cap, const char *in)
{
    char text[256];
    size_t n = 0;
    out[0] = '\0';
    for (; *in; in++) {
        if (n + 1 >= sizeof(text)) return false;
        bool degree = (uint8_t)in[0] == 0xC2 && (uint8_t)in[1] == 0xB0;
        text[n++] = degree ? DEGREE : (uint8_t)*in < ' ' ? ' ' : *in;
        in += degree;
    }
    text[n] = '\0';
    muse_text_to_caption(text, sizeof(text));
    n = 0;
    for (const char *p = text; *p; p++) {
        if (n + (*p == DEGREE ? 2 : 1) >= cap) {
            out[0] = '\0';
            return false;
        }
        if (*p == DEGREE) out[n++] = '\xC2';
        out[n++] = *p == DEGREE ? '\xB0' : *p;
    }
    out[n] = '\0';
    return true;
}

/* params[key] as text into out: true if it is absent or fits. */
static bool take(const cJSON *params, const char *key, char *out, size_t cap)
{
    const cJSON *v = cJSON_GetObjectItem(params, key);
    out[0] = '\0';
    if (!v || cJSON_IsNull(v)) return true;
    char number[24];
    if (cJSON_IsNumber(v)) {
        snprintf(number, sizeof(number), "%.10g", v->valuedouble);
        return clean(out, cap, number);
    }
    return cJSON_IsString(v) && v->valuestring && clean(out, cap, v->valuestring);
}

static bool take_sky(const cJSON *params, uint8_t *out)
{
    char name[12];
    *out = SKY_NONE;
    if (!take(params, "icon", name, sizeof(name))) return false;
    for (int i = 0; i < SKIES; i++) {
        if (!strcmp(name, SKY_NAMES[i])) {
            *out = (uint8_t)i;
            return true;
        }
    }
    return false;
}

static const char *parse(const cJSON *params, card_t *c)
{
    static const char ICONS[] = "icon must be sun, moon, partly, cloud, rain, storm, snow, fog or wind";
    memset(c, 0, sizeof(*c));
    c->seconds = STAY_S;
    if (!cJSON_IsObject(params)) return "text or value is required";
    char value[24];
    if (!take(params, "tag", c->tag, sizeof(c->tag)) || strlen(c->tag) > 18) return "tag must be text, 18 letters at most";
    if (!take(params, "text", c->text, sizeof(c->text))) return "text must be text, 120 letters at most";
    if (!take(params, "value", value, sizeof(value)) || strlen(value) > 11) return "value must be short, such as 18°C or 7,5 km";
    if (!take_sky(params, &c->sky)) return ICONS;
    for (char *p = c->tag; *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p -= 32;
        if ((uint8_t)*p == 0xC3 && (uint8_t)p[1] >= 0xA0 && (uint8_t)p[1] <= 0xBE && (uint8_t)p[1] != 0xB7) *++p -= 32;
    }
    /* The number large, its unit small beside it. */
    size_t digits = strspn(value, "-0123456789:.,");
    snprintf(c->number, sizeof(c->number), "%.*s", (int)digits, value);
    snprintf(c->unit, sizeof(c->unit), "%s", value + digits);
    const cJSON *rows = cJSON_GetObjectItem(params, "rows"), *row;
    if (rows && !cJSON_IsNull(rows)) {
        if (!cJSON_IsArray(rows) || cJSON_GetArraySize(rows) > COLUMNS) return "rows must be a list of 4 at most";
        cJSON_ArrayForEach(row, rows) {
            if (!cJSON_IsObject(row) || !take(row, "label", c->rows[c->n].label, sizeof(c->rows[0].label)) ||
                !take(row, "value", c->rows[c->n].value, sizeof(c->rows[0].value))) {
                return "each row needs a label and a value, 24 letters at most";
            }
            if (!take_sky(row, &c->rows[c->n].sky)) return ICONS;
            c->columns = c->columns || c->rows[c->n].sky;
            c->n++;
        }
        if (!c->columns && c->n > LINES) return "rows without an icon: 3 at most";
        if (c->columns && !value[0] && !c->text[0]) return "text or value is required";
    }
    if (!c->text[0] && !value[0] && !c->n) return "text or value is required";
    char color[12];
    if (!take(params, "color", color, sizeof(color))) return "color must be RRGGBB";
    if (color[0]) {
        char *hex = color[0] == '#' ? color + 1 : color, *end;
        c->color = (uint32_t)strtoul(hex, &end, 16);
        if (*end || end - hex != 6) return "color must be RRGGBB";
        c->color |= 0xff000000u;   /* given, black too */
    }
    const cJSON *stay = cJSON_GetObjectItem(params, "seconds");
    if (stay && !cJSON_IsNull(stay)) {
        if (!cJSON_IsNumber(stay) || stay->valuedouble < 1 || stay->valuedouble > STAY_MAX_S) return "seconds must be 1 to 600";
        c->seconds = stay->valueint;
    }
    return NULL;
}

const char *muse_card_command(const cJSON *params)
{
    card_t card;
    const char *wrong = parse(params, &card);
    if (wrong) return wrong;
    if (!muse_charm_on()) return "this screen has no cards";
    portENTER_CRITICAL(&s_mux);
    s_next = card;
    s_next_at = lv_tick_get();
    s_sent++;
    portEXIT_CRITICAL(&s_mux);
    muse_state_set_asleep(false);
    muse_state_poke();
    return NULL;
}

static cJSON *param(cJSON *of, const char *name, const char *type, const char *what)
{
    cJSON *p = cJSON_AddObjectToObject(of, name);
    cJSON_AddStringToObject(p, "type", type);
    if (what) cJSON_AddStringToObject(p, "description", what);
    return p;
}

void muse_card_advertise(cJSON *commands)
{
    cJSON *command = cJSON_AddObjectToObject(commands, "display.card");
    /* Terse: link.register has 8 KB in all, apps included. The board's guide has examples. */
    cJSON_AddStringToObject(command, "description",
        "Show an answer seen at a glance (weather, price, time, agenda): call it before you say it. Examples: "
        "device.guide. Needs text, value or rows.");
    cJSON_AddObjectToObject(command, "required");
    cJSON *o = cJSON_AddObjectToObject(command, "optional");
    param(o, "tag", "string", "Topic, 18 letters at most.");
    param(o, "text", "string", "A few words, 120 letters at most.");
    param(o, "value", "string", "Shown large: 18\u00b0, 7.5 km.");
    param(o, "icon", "string", "sun, moon, partly, cloud, rain, storm, snow, fog or wind.");
    param(o, "rows", "array", "Up to 4 of {label, value, icon}, very short; 3 without icons.");
    param(o, "color", "string", "The tag's, RRGGBB.");
    param(o, "seconds", "integer", "Its stay after the reply, else 20.");
}

/* ---- the screen ----------------------------------------------------------- */

#define TAG_TOP     50
#define TOP         94     /* under the tag */
#define FACE_TOP    292    /* the character's head at CHARM_AT_CARD */
#define CANOPY_W    200    /* the umbrella */
#define CANOPY_TOP  (FACE_TOP - 26)
#define CANOPY_H    56
#define DROPS       14

LV_FONT_DECLARE(muse_font_tag_18)

static card_t s_card;
static unsigned s_seen;        /* the last card taken */
static bool s_up;
static uint32_t s_quiet_at;    /* when the answer ended: the card's stay runs from here */
static lv_obj_t *s_root, *s_pill, *s_pill_lbl, *s_number, *s_unit, *s_text;
static lv_obj_t *s_label[COLUMNS], *s_value[COLUMNS];
static lv_font_t s_tag_font, s_number_font;
static lv_area_t s_big;        /* the large picture's square, from the root's corner */
static int s_rows_y;
static bool s_large;           /* the card leaves the character its usual room under words */
static uint32_t s_anim_at, s_anim;
static uint32_t s_pill_on;     /* the ground the pill was colored for */

/* What is drawn for a color: the light look's paper would swallow the pale ones. */
static uint32_t drawn(uint32_t color)
{
    if (!muse_theme_background()) return color;
    switch (color) {
    case 0xf2f4fa: return 0xb9c2d6;   /* a cloud, the wind, snow */
    case 0xdfe3ff: return 0x8e98dc;   /* the moon */
    case 0xc9ccd6: return 0x8a8f9e;   /* the umbrella's handle */
    default: return muse_charm_shade(color);
    }
}

static void disc(lv_layer_t *layer, int x, int y, int r, uint32_t color)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(drawn(color));
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = { x - r, y - r, x + r, y + r };
    lv_draw_rect(layer, &d, &a);
}

static void bar(lv_layer_t *layer, int x1, int y1, int x2, int y2, int r, uint32_t color)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(drawn(color));
    d.radius = r;
    lv_area_t a = { x1, y1, x2, y2 };
    lv_draw_rect(layer, &d, &a);
}

static void stroke(lv_layer_t *layer, float x1, float y1, float x2, float y2, int w, uint32_t color)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(drawn(color));
    d.width = w;
    d.round_start = d.round_end = 1;
    d.p1.x = lroundf(x1);
    d.p1.y = lroundf(y1);
    d.p2.x = lroundf(x2);
    d.p2.y = lroundf(y2);
    lv_draw_line(layer, &d);
}

static void cloud(lv_layer_t *layer, float x, float y, float u, uint32_t color)
{
    /* u: a sixteenth of the picture's side. Flat below, three bumps above. */
    bar(layer, (int)(x - 6 * u), (int)(y - 1 * u), (int)(x + 6 * u), (int)(y + 3 * u), LV_RADIUS_CIRCLE, color);
    disc(layer, (int)(x - 2.6f * u), (int)(y - 0.6f * u), (int)(2.6f * u), color);
    disc(layer, (int)(x + 1.6f * u), (int)(y - 1.4f * u), (int)(3.4f * u), color);
}

static void sun(lv_layer_t *layer, float x, float y, float r, int rays)
{
    disc(layer, (int)x, (int)y, (int)r, CHARM_YELLOW);
    int w = r > 9 ? 4 : 2;
    for (int i = 0; i < rays; i++) {
        float a = i * 2 * (float)M_PI / rays, c = cosf(a), s = sinf(a);
        stroke(layer, x + c * r * 1.45f, y + s * r * 1.45f, x + c * r * 1.8f, y + s * r * 1.8f, w, CHARM_YELLOW);
    }
}

static void draw_sky(lv_layer_t *layer, sky_t sky, int x, int y, int side)
{
    float u = side / 16.0f, cx = x + side / 2.0f, cy = y + side / 2.0f;
    int w = side > 40 ? 4 : 2;
    const uint32_t WHITE = 0xf2f4fa, GRAY = 0x9aa3b8, BLUE = CHARM_BLUE;
    switch (sky) {
    case SKY_SUN:
        sun(layer, cx, cy, 4.2f * u, 8);
        break;
    case SKY_MOON:
        disc(layer, (int)cx, (int)cy, (int)(5.6f * u), 0xdfe3ff);
        disc(layer, (int)(cx + 2.8f * u), (int)(cy - 1.8f * u), (int)(4.8f * u), 0x000000);
        break;
    case SKY_PARTLY:
        sun(layer, cx + 2.6f * u, cy - 2.8f * u, 3 * u, 8);
        cloud(layer, cx - 0.8f * u, cy + 3 * u, 0.95f * u, WHITE);
        break;
    case SKY_CLOUD:
        cloud(layer, cx + 1.6f * u, cy - 1.6f * u, 0.9f * u, GRAY);
        cloud(layer, cx - 0.8f * u, cy + 1.6f * u, 1.05f * u, WHITE);
        break;
    case SKY_RAIN:
    case SKY_STORM:
    case SKY_SNOW:
        cloud(layer, cx, cy - 2 * u, 1.1f * u, sky == SKY_STORM ? GRAY : WHITE);
        for (int i = -1; i <= 1; i++) {
            float dx = cx + i * 4 * u;
            if (sky == SKY_SNOW) {
                disc(layer, (int)dx, (int)(cy + (i ? 4 : 6) * u), side > 40 ? 4 : 2, WHITE);
            } else if (sky == SKY_RAIN || i) {
                stroke(layer, dx + 0.7f * u, cy + 3 * u, dx - 0.7f * u, cy + 6 * u, w, BLUE);
            }
        }
        if (sky == SKY_STORM) {
            stroke(layer, cx + 1.2f * u, cy + 1.6f * u, cx - 1 * u, cy + 4.4f * u, w, CHARM_YELLOW);
            stroke(layer, cx - 1 * u, cy + 4.4f * u, cx + 1.2f * u, cy + 4.4f * u, w, CHARM_YELLOW);
            stroke(layer, cx + 1.2f * u, cy + 4.4f * u, cx - 0.8f * u, cy + 7.2f * u, w, CHARM_YELLOW);
        }
        break;
    case SKY_FOG:
        for (int i = 0; i < 4; i++) {
            float dx = (i & 1) * 1.6f * u, dy = cy + (i * 3 - 4.5f) * u;
            stroke(layer, cx - 5.6f * u + dx, dy, cx + 4 * u + dx, dy, w, i & 1 ? GRAY : WHITE);
        }
        break;
    case SKY_WIND:
        for (int i = 0; i < 3; i++) {
            float dy = cy + (i * 3.6f - 3) * u, end = cx + (i == 1 ? 5.4f : 2.6f) * u;
            stroke(layer, cx - 5.6f * u, dy, end, dy, w, i == 1 ? WHITE : GRAY);
            lv_draw_arc_dsc_t d;
            lv_draw_arc_dsc_init(&d);
            int r = (int)(1.7f * u);
            bool down = i == 2;
            d.center.x = (int)end;
            d.center.y = (int)dy + (down ? r : -r);
            d.radius = (uint16_t)(r + w / 2);
            d.width = w;
            d.start_angle = down ? 270 : 180;
            d.end_angle = down ? 180 : 90;
            d.color = lv_color_hex(drawn(i == 1 ? WHITE : GRAY));
            d.rounded = 1;
            lv_draw_arc(layer, &d);
        }
        break;
    default:
        break;
    }
}

static uint32_t card_color(void)
{
    uint32_t c = s_card.color ? s_card.color : SKY_COLORS[s_card.sky];
    return c ? c & 0xffffff : muse_charm_accent();
}

static uint32_t darker(uint32_t color, int of256)
{
    return ((color >> 16 & 255) * of256 >> 8) << 16 | ((color >> 8 & 255) * of256 >> 8) << 8 | (color & 255) * of256 >> 8;
}

static bool wet(void) { return s_card.sky == SKY_RAIN || s_card.sky == SKY_STORM; }
static bool umbrella(void) { return wet() && !s_card.n; }   /* rows need its room */

/* Over the character's head: the canopy is the top of a large disc, with a scalloped hem. */
static void draw_umbrella(lv_layer_t *layer, int x0, int y0)
{
    uint32_t color = card_color(), rib = darker(color, 190);
    int cx = x0 + MID, top = y0 + CANOPY_TOP, hem = top + CANOPY_H;
    int r = (CANOPY_W * CANOPY_W / 4 + CANOPY_H * CANOPY_H) / (2 * CANOPY_H);
    int hold = cx + 78;   /* the stick, beside the character */
    stroke(layer, (float)hold, (float)hem, (float)hold, (float)(y0 + PANEL - 74), 6, 0xc9ccd6);
    bar(layer, cx - 3, top - 10, cx + 3, top + 6, 3, rib);
    lv_area_t clip = layer->_clip_area, dome = { cx - r, top, cx + r, hem };
    if (lv_area_intersect(&layer->_clip_area, &clip, &dome)) {
        disc(layer, cx, top + r, r, color);
    }
    layer->_clip_area = clip;
    enum { HEMS = 5 };
    int w = CANOPY_W / HEMS;
    dome = (lv_area_t){ cx - r, hem - 1, cx + r, hem + 12 };
    if (lv_area_intersect(&layer->_clip_area, &clip, &dome)) {
        for (int i = 0; i < HEMS; i++) {
            disc(layer, cx - CANOPY_W / 2 + w / 2 + i * w, hem - 9, w / 2, color);
        }
    }
    layer->_clip_area = clip;
    for (int i = 1; i < HEMS; i++) {
        float hx = (float)(cx - CANOPY_W / 2 + i * w), k = (hx - cx) * 0.62f;
        stroke(layer, (float)cx, (float)top + 3, cx + k, top + CANOPY_H * 0.45f, 2, rib);
        stroke(layer, cx + k, top + CANOPY_H * 0.45f, hx, (float)hem - 2, 2, rib);
    }
}

/* Where a drop or a flake is, from the root's corner: beside the character, down each side. */
static void drop_at(int i, uint32_t step, int *x, int *y)
{
    int side = i & 1 ? 1 : -1, fall = s_card.sky == SKY_SNOW ? 3 : 11, from = CANOPY_TOP + 4, span = PANEL - from;
    *y = from + (int)((uint32_t)(i * 61) + step * (uint32_t)(fall + i % 3)) % span;
    *x = MID + side * (114 + i / 2 * 3 % 7 * 15 + side * 4) + (s_card.sky == SKY_SNOW ? (int)(4 * sinf(step * 0.12f + i)) : 0);
}

static bool falls(void) { return wet() || s_card.sky == SKY_SNOW; }

static void on_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(s_root, &c);
    if (s_card.sky && lv_area_get_width(&s_big) > 1) {
        draw_sky(layer, s_card.sky, c.x1 + s_big.x1, c.y1 + s_big.y1, lv_area_get_width(&s_big));
    }
    if (s_card.columns) {
        for (int i = 0; i < s_card.n; i++) {
            int mid = MID + (2 * i - s_card.n + 1) * 40;
            draw_sky(layer, s_card.rows[i].sky, c.x1 + mid - 16, c.y1 + s_rows_y + 22, 32);
        }
    }
    if (falls()) {
        for (int i = 0; i < DROPS; i++) {
            int x, y;
            drop_at(i, s_anim, &x, &y);
            if (s_card.sky == SKY_SNOW) disc(layer, c.x1 + x, c.y1 + y, 2 + i % 3, 0xf2f4fa);
            else stroke(layer, (float)(c.x1 + x), (float)(c.y1 + y), (float)(c.x1 + x - 4), (float)(c.y1 + y + 14), 3, CHARM_BLUE);
        }
    }
    if (umbrella()) draw_umbrella(layer, c.x1, c.y1);
}

static lv_obj_t *label(const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(s_root);
    lv_obj_set_style_text_font(l, font, 0);
    muse_theme_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

void muse_card_build(lv_obj_t *face)
{
    const muse_type_t *type = muse_type(PANEL);
    s_up = false;
    s_root = lv_obj_create(face);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, PANEL, PANEL);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_root, on_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_tag_font = muse_font_tag_18;
    s_tag_font.fallback = muse_letters(type->value);
    s_number_font = *type->time;
    s_number_font.fallback = muse_letters(type->date);
    s_pill = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_pill);
    lv_obj_set_size(s_pill, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_radius(s_pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(s_pill, 14, 0);
    lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_pill, LV_ALIGN_TOP_MID, 0, TAG_TOP);
    s_pill_lbl = lv_label_create(s_pill);
    lv_obj_set_style_text_font(s_pill_lbl, &s_tag_font, 0);
    lv_obj_set_style_text_letter_space(s_pill_lbl, 2, 0);
    lv_obj_center(s_pill_lbl);
    s_number = label(&s_number_font, CHARM_TEXT);
    s_unit = label(muse_letters(type->conn), CHARM_TEXT);
    s_text = label(muse_letters(type->conn), CHARM_TEXT);
    for (int i = 0; i < COLUMNS; i++) {
        s_label[i] = label(muse_letters(type->value), CHARM_DIM);
        s_value[i] = label(muse_letters(type->row), CHARM_TEXT);
        lv_label_set_long_mode(s_label[i], LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_long_mode(s_value[i], LV_LABEL_LONG_MODE_DOTS);
    }
}

/* The text at y, in the largest type that fits w x h; its height. */
static int set_text(int y, int w, int h)
{
    const muse_type_t *type = muse_type(PANEL);
    const lv_font_t *const fonts[] = { muse_letters(type->conn), muse_letters(type->label), muse_letters(type->value) };
    lv_point_t size = { 0, 0 };
    lv_obj_set_flag(s_text, LV_OBJ_FLAG_HIDDEN, !s_card.text[0]);
    if (!s_card.text[0]) return 0;
    for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
        lv_text_get_size(&size, s_card.text, fonts[i], 0, 5, w, LV_TEXT_FLAG_NONE);
        lv_obj_set_style_text_font(s_text, fonts[i], 0);
        if (size.y <= h) break;
    }
    int tall = size.y < h ? size.y : h;
    lv_obj_set_style_text_line_space(s_text, 5, 0);
    lv_label_set_long_mode(s_text, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(s_text, w, tall);
    lv_label_set_text(s_text, s_card.text);
    lv_obj_align(s_text, LV_ALIGN_TOP_MID, 0, y);
    return tall;
}

/* As local styles: Muse gives any color, and the theme keeps an entry for each it has styled. */
static void color_pill(void)
{
    lv_color_t color = lv_color_hex(card_color());
    uint32_t fill = lv_color_to_u32(lv_color_mix(color, lv_color_black(), 80)) & 0xffffff;
    uint32_t text = lv_color_to_u32(lv_color_mix(color, lv_color_white(), 215)) & 0xffffff;
    lv_obj_set_style_bg_color(s_pill, lv_color_hex(muse_theme_color(fill, false)), 0);
    lv_obj_set_style_text_color(s_pill_lbl, lv_color_hex(muse_theme_color(text, true)), 0);
    s_pill_on = muse_theme_background();
}

static void lay_out(void)
{
    color_pill();
    lv_label_set_text(s_pill_lbl, s_card.tag);
    lv_obj_set_flag(s_pill, LV_OBJ_FLAG_HIDDEN, !s_card.tag[0]);
    /* How far down there is room: to the umbrella, or to the character's head. */
    int bottom = umbrella() ? CANOPY_TOP - 16 : FACE_TOP - 10, y = TOP;
    bool value = s_card.number[0] || s_card.unit[0];
    s_big = (lv_area_t){ 0, 0, 0, 0 };
    lv_obj_set_flag(s_number, LV_OBJ_FLAG_HIDDEN, !value);
    lv_obj_set_flag(s_unit, LV_OBJ_FLAG_HIDDEN, !value);
    if (value) {
        enum { SIDE = 68, GAP = 14 };
        lv_label_set_text(s_number, s_card.number);
        lv_label_set_text(s_unit, s_card.unit);
        lv_obj_update_layout(s_root);
        int icon = s_card.sky ? SIDE + GAP : 0, nw = lv_obj_get_width(s_number), uw = lv_obj_get_width(s_unit);
        int x = MID - (icon + nw + (uw ? uw + 4 : 0)) / 2;
        if (s_card.sky) s_big = (lv_area_t){ x, y - 4, x + SIDE - 1, y + SIDE - 5 };
        lv_obj_set_pos(s_number, x + icon, y + 8);
        lv_obj_set_pos(s_unit, x + icon + nw + 4, y + 6);
        y += 68;
    } else if (s_card.sky && !s_card.columns && !umbrella()) {
        s_big = (lv_area_t){ MID - 34, y - 4, MID + 33, y + 63 };
        y += 70;
    }
    int rows_h = !s_card.n ? 0 : s_card.columns ? 80 : 28 * s_card.n;
    int tall = set_text(y, y < 130 ? 300 : 350, bottom - rows_h - y);
    s_large = !s_card.n && !umbrella() && y + tall <= CHARM_PAGE_BOTTOM;
    s_rows_y = y + tall + (tall ? 8 : 4);
    if (s_card.n && s_rows_y + rows_h < bottom) s_rows_y += (bottom - s_rows_y - rows_h) / 2;
    for (int i = 0; i < COLUMNS; i++) {
        bool on = i < s_card.n;
        lv_obj_set_flag(s_label[i], LV_OBJ_FLAG_HIDDEN, !on);
        lv_obj_set_flag(s_value[i], LV_OBJ_FLAG_HIDDEN, !on);
        if (!on) continue;
        lv_label_set_text(s_label[i], s_card.rows[i].label);
        lv_label_set_text(s_value[i], s_card.rows[i].value);
        if (s_card.columns) {
            int mid = MID + (2 * i - s_card.n + 1) * 40;
            lv_obj_set_size(s_label[i], 78, 20);
            lv_obj_set_size(s_value[i], 78, 23);
            lv_obj_set_style_text_align(s_label[i], LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_align(s_value[i], LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(s_label[i], mid - 39, s_rows_y);
            lv_obj_set_pos(s_value[i], mid - 39, s_rows_y + 57);
        } else {
            lv_obj_set_size(s_label[i], 108, 23);
            lv_obj_set_size(s_value[i], 236, 23);
            lv_obj_set_style_text_align(s_label[i], LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_style_text_align(s_value[i], s_card.rows[i].label[0] ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(s_label[i], 58, s_rows_y + 28 * i + 2);
            lv_obj_set_pos(s_value[i], s_card.rows[i].label[0] ? 172 : MID - 118, s_rows_y + 28 * i);
        }
    }
    lv_obj_invalidate(s_root);
}

static void hide(void)
{
    s_up = false;
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

bool muse_card_up(void) { return s_up; }

charm_place_t muse_card_place(void) { return s_large ? CHARM_AT_REPLY : CHARM_AT_CARD; }

bool muse_card_dismiss(void)
{
    if (!s_up) return false;
    hide();
    return true;
}

void muse_card_tick(muse_mode_t mode, bool free)
{
    if (!s_root) return;
    uint32_t now = lv_tick_get();
    portENTER_CRITICAL(&s_mux);
    bool fresh = s_sent != s_seen;
    if (fresh) {
        s_seen = s_sent;
        s_card = s_next;
    }
    if (fresh && now - s_next_at > 5000) fresh = false;   /* an app or a menu hid the face: it is old now */
    portEXIT_CRITICAL(&s_mux);
    if (mode == MUSE_MODE_LISTENING || !free) {
        if (s_up) hide();   /* one that came meanwhile is gone too: it answered something else */
        return;
    }
    if (fresh) {
        lay_out();
        s_up = true;
        s_quiet_at = now;
        lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
    if (!s_up) return;
    if (s_pill_on != muse_theme_background()) color_pill();
    if (mode == MUSE_MODE_THINKING || mode == MUSE_MODE_SPEAKING) {
        s_quiet_at = now;
    } else if (now - s_quiet_at >= (uint32_t)s_card.seconds * 1000) {
        hide();
        return;
    }
    muse_state_poke();   /* the screen stays on for it */
    if (falls() && now - s_anim_at >= ANIM_MS) {
        s_anim_at = now;
        lv_area_t c;
        lv_obj_get_coords(s_root, &c);
        for (int k = 0; k < 2; k++) {   /* where each was, and where it is */
            for (int i = 0; i < DROPS; i++) {
                int x, y;
                drop_at(i, s_anim, &x, &y);
                lv_area_t a = { c.x1 + x - 8, c.y1 + y - 6, c.x1 + x + 6, c.y1 + y + 18 };
                lv_obj_invalidate_area(s_root, &a);
            }
            if (!k) s_anim++;
        }
    }
}

#endif
