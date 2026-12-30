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
 * The avatar face's animations without avatar sync (the charm home, muse_charm.h): what muse_avatar_motion.c asks
 * of avatar sync, from the avatar face instead. A pack is bound to the stored picture's own digest, which mg_face.c
 * publishes only for the owner the picture was stored for: a new look, another owner or a Forget hides the pack at
 * once, and the still, which moves by itself, shows until a new one is installed (tools/muse/avatar_clips.py).
 */
#include "face_motion.h"

#include <string.h>

#include "avatar_sync.h"
#include "freertos/FreeRTOS.h"
#include "muse_avatar.h"
#include "muse_avatar_motion.h"

static portMUX_TYPE s_guard = portMUX_INITIALIZER_UNLOCKED;
static uint8_t s_key[32];
static bool s_have;
static const uint8_t BINDING[32];   /* the key alone binds a pack: it is the owner's already */

void face_motion_source(const uint8_t key[32])
{
    taskENTER_CRITICAL(&s_guard);
    s_have = key != NULL;
    if (key) {
        memcpy(s_key, key, sizeof(s_key));
    }
    taskEXIT_CRITICAL(&s_guard);
    muse_avatar_motion_bind(key, key ? BINDING : NULL);
}

bool avatar_sync_motion_keys(uint8_t source[32], uint8_t binding[32])
{
    taskENTER_CRITICAL(&s_guard);
    bool ok = s_have;
    if (ok) {
        memcpy(source, s_key, sizeof(s_key));
        memcpy(binding, BINDING, sizeof(BINDING));
    }
    taskEXIT_CRITICAL(&s_guard);
    return ok;
}

muse_avatar_source_t muse_avatar_source(void)
{
    return MUSE_AVATAR_PERSONAL;   /* the face's pick decides whether any of it shows */
}

bool muse_avatar_personal_allowed(void)
{
    taskENTER_CRITICAL(&s_guard);
    bool ok = s_have;
    taskEXIT_CRITICAL(&s_guard);
    return ok;
}

void muse_avatar_release(const muse_avatar_image_t *image)
{
    if (image && image->release) {
        image->release(image);
    }
}
