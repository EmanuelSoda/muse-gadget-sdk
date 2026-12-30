/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 * SPDX-License-Identifier: Apache-2.0
 */

/* Glasses of water today, in the charm's style (MUSE.md, Charm style): a tag, one large number, a few white words and
 * one thing at the bottom that moves. A tap drinks one, a long press takes it back, and the count is kept. */
#include "../gadget.h"

GADGET_MANIFEST("{\"api\":\"1.2\",\"name\":\"water\",\"title\":\"Water\",\"icon\":\"drop\",\"color\":\"blue\"}");

#define BLUE  0x5AAEFF
#define WHITE 0xFFFFFF
#define DIM   0xB9BAC6
#define GOAL  8

static int32_t number, words, water, inside, load_op, drunk, held;
static struct { int32_t day, count; } kept;

/* The tag: small spaced capitals in a pill of the same color, dark. */
static int32_t tag(const char *text, int32_t color, int32_t y)
{
    int32_t dark = (color >> 2 & 0x3F3F3F) + (color >> 4 & 0x0F0F0F);
    int32_t pill = ui_create(W_LABEL, UI_ROOT);
    ui_set_text(pill, P_TEXT, text);
    ui_set(pill, P_TEXT_FONT, FONT_16);
    ui_set(pill, P_TEXT_LETTER_SPACE, 2);
    ui_set(pill, P_TEXT_COLOR, color);
    ui_set(pill, P_BG_COLOR, dark);
    ui_set(pill, P_BG_OPA, 255);
    ui_set(pill, P_RADIUS, RADIUS_CIRCLE);
    ui_set(pill, P_PAD_LEFT, 14);
    ui_set(pill, P_PAD_RIGHT, 12);
    ui_set(pill, P_PAD_TOP, 5);
    ui_set(pill, P_PAD_BOTTOM, 5);
    ui_align(pill, ALIGN_TOP_MID, 0, y);
    return pill;
}

static int32_t plain(int32_t parent, int32_t w, int32_t h, int32_t color)
{
    int32_t box = ui_create(W_OBJ, parent);
    ui_set(box, P_WIDTH, w);
    ui_set(box, P_HEIGHT, h);
    ui_set(box, P_BG_COLOR, color);
    ui_set(box, P_BORDER_WIDTH, 0);
    ui_set(box, P_PAD_ALL, 0);
    ui_set(box, P_SCROLLABLE, 0);
    ui_set(box, P_CLICKABLE, 0);
    return box;
}

static int32_t today(void) { return (int32_t)(sys_time() / 86400000); }

static void show(void)
{
    char text[3] = { (char)('0' + kept.count / 10), (char)('0' + kept.count % 10), 0 };
    ui_set_text(number, P_TEXT, kept.count < 10 ? text + 1 : text);
    ui_set_text(words, P_TEXT, kept.count >= GOAL ? "That's all of them. Well done!" : kept.count ? "of 8 glasses today"
                                                                                                : "Tap when you drink one");
    ui_fit_text(words, ui_span(sys_info(INFO_SCREEN_HEIGHT) * 52 / 100, 16), FONT_20);
    int32_t level = kept.count > GOAL ? GOAL : kept.count;
    ui_animate(water, P_Y, inside - inside * level / GOAL, 500, EASE_OUT);
}

static void drink(int32_t by)
{
    if (kept.day != today()) {
        kept.day = today();
        kept.count = 0;
    }
    if (kept.count + by < 0 || kept.count + by > 99) return;
    kept.count += by;
    drunk = 1;
    show();
    state_save("water", &kept, sizeof kept);
}

GADGET_EXPORT(on_start) void on_start(void)
{
    int32_t w = sys_info(INFO_SCREEN_WIDTH), h = sys_info(INFO_SCREEN_HEIGHT), s = w < h ? w : h;
    ui_set(UI_ROOT, P_BG_COLOR, 0x000000);
    tag("WATER", BLUE, h / 9);

    number = ui_create(W_LABEL, UI_ROOT);
    ui_set(number, P_TEXT_FONT, FONT_48);
    ui_set(number, P_TEXT_COLOR, WHITE);
    ui_align(number, ALIGN_TOP_MID, 0, h * 28 / 100);

    words = ui_create(W_LABEL, UI_ROOT);
    ui_set(words, P_TEXT_COLOR, WHITE);
    ui_set(words, P_TEXT_ALIGN, TEXT_ALIGN_CENTER);
    ui_align(words, ALIGN_TOP_MID, 0, h * 43 / 100);

    /* The glass, where the character stands at home. */
    inside = s * 28 / 100;
    int32_t glass = plain(UI_ROOT, s * 24 / 100, inside + 12, 0x101418);
    ui_set(glass, P_BORDER_WIDTH, 6);
    ui_set(glass, P_BORDER_COLOR, DIM);
    ui_set(glass, P_RADIUS, s / 20);
    ui_set(glass, P_CLIP_CORNER, 1);
    ui_align(glass, ALIGN_BOTTOM_MID, 0, -h / 9);
    water = plain(glass, s * 24 / 100, inside, BLUE);
    ui_set(water, P_RADIUS, 0);
    ui_set(water, P_Y, inside);

    kept.day = today();
    show();
    ui_on(UI_ROOT, UI_CLICKED | UI_LONG_PRESSED);
    load_op = state_load("water", &kept, sizeof kept);
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    if (type == EV_DONE && a == load_op) {
        if (b != sizeof kept || kept.day != today()) {
            kept.day = today();
            if (!drunk) kept.count = 0;
        }
        show();
    } else if (type == EV_UI) {
        /* The lift after a long press clicks too: that one doesn't count. */
        if (b & UI_LONG_PRESSED) {
            held = 1;
            drink(-1);
        } else if (held) {
            held = 0;
        } else {
            drink(1);
        }
    } else if (type == EV_BUTTON && b == BTN_DOWN) {
        drink(1);
    }
}
