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

/* The motion sensor of a board that has one (the Waveshare 1.75C) and its settings, for the window: the charm in your
 * hand, turned a quarter at a time (sim_motion_tilt), and the picture as you would see it then. */
#include "lvgl.h"
#include "muse_board.h"
#include "muse_motion.h"
#include "muse_rotation.h"
#include "muse_settings.h"
#include "sim_services.h"

static unsigned s_tilt;   /* clockwise quarter turns of the charm */
static unsigned s_turn;
static int s_mode = MUSE_ROTATE_AUTO, s_upright = MUSE_DEFAULT_UPRIGHT;
static bool s_lift, s_quiet;

/* The window stays put: the picture shows turned by the panel's turn and the charm's together. */
static void show(void)
{
    static const lv_display_rotation_t TURNS[] = { LV_DISPLAY_ROTATION_0, LV_DISPLAY_ROTATION_270,
                                                   LV_DISPLAY_ROTATION_180, LV_DISPLAY_ROTATION_90 };
    lv_display_set_rotation(lv_display_get_default(), TURNS[(s_turn + s_tilt) & 3]);
    lv_obj_invalidate(lv_screen_active());
}

bool sim_motion_tilt(int quarters)
{
    if (!muse_board->motion_read) {
        return false;
    }
    s_tilt = (unsigned)quarters & 3;
    show();
    return true;
}

unsigned sim_motion_tilted(void) { return s_tilt; }

int muse_motion_edge(void) { return (int)((MUSE_DEFAULT_UPRIGHT + 4 - s_tilt) & 3); }
unsigned muse_display_turn(void) { return s_turn; }
void muse_display_set_turn(unsigned turn)
{
    s_turn = turn & 3;
    show();
}

int muse_settings_orientation(void) { return s_mode; }
void muse_settings_set_orientation(int mode)
{
    if (mode >= 0 && mode <= MUSE_ROTATE_AUTO) s_mode = mode;
}
int muse_settings_upright(void) { return s_upright; }
void muse_settings_set_upright(int edge)
{
    if (edge >= 0 && edge < 4) s_upright = edge;
}
bool muse_settings_lift_wake(void) { return s_lift; }
bool muse_settings_face_down_quiet(void) { return s_quiet; }
void muse_settings_set_lift_wake(bool on) { s_lift = on; }
void muse_settings_set_face_down_quiet(bool on) { s_quiet = on; }
