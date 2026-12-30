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
 * once, and the still, which moves by itself, shows until a new one is installed: over the gadget's session, from the
 * Muse's own files (clip_fetch.h), or over USB (tools/muse/avatar_clips.py).
 */
#include "face_motion.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "avatar_request.h"
#include "avatar_sync.h"
#include "clip_fetch.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mg_face.h"
#include "muse_avatar_pack.h"
#include "muse_call.h"
#include "muse_stack.h"
#include "muse_state.h"
#include "muse_voice.h"
#include "noise_control.h"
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

/* ---- The animations from the Muse's files ---------------------------------- */

#define LOOK_US     (60LL * 1000 * 1000)        /* one small request a minute, awake and connected */
#define LOOK_MAX_US (30 * LOOK_US)              /* after installs that failed: doubling to this */

static const char *TAG = "face_motion";
static atomic_bool s_looking;
static atomic_int_fast64_t s_next;
static uint32_t s_session;                      /* the look's: it ends with it, and never asks for another */
static bool s_small;                            /* the file last found for this board's picture: asked for first */
static muse_task_slot_t s_slot;

static bool busy(void)
{
    muse_mode_t mode = muse_state_mode(NULL);
    return muse_state_asleep() || muse_voice_in_call() || muse_call_active() || mode == MUSE_MODE_LISTENING ||
           mode == MUSE_MODE_SPEAKING || mode == MUSE_MODE_THINKING;
}

static bool stop(uintptr_t unused)
{
    (void)unused;
    return busy() || noise_ctrl_session_live() != s_session;
}

static int64_t open_file(const char *verb, const char *path, const char *const *headers, bool end, avatar_request_cb cb,
                         void *ctx)
{
    return noise_ctrl_req_open_bound_hdr(s_session, false, verb, path, headers, end, cb, NULL, ctx);
}

static void *big(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void nap(void)
{
    vTaskDelay(pdMS_TO_TICKS(20));
}

static bool read_file(size_t offset, uint8_t *out, size_t len)
{
    static const avatar_request_ops_t OPS = { open_file, noise_ctrl_req_cancel, big, heap_caps_free,
                                              esp_timer_get_time, nap, stop, NULL };
    char range[48];
    snprintf(range, sizeof(range), "bytes=%u-%u", (unsigned)offset, (unsigned)(offset + len - 1));
    const char *headers[] = { "Range", range, NULL };
    avatar_response_t *r = avatar_request_get_status(s_small ? CLIP_FETCH_PATH_SMALL : CLIP_FETCH_PATH, headers,
                                                     len, 0, &OPS);
    bool ok = r && r->status == 206 && r->len == len;
    if (ok) {
        memcpy(out, r->body, len);
    }
    avatar_request_release(r);
    return ok;
}

/* An install over USB that began meanwhile goes first. */
static bool begin(size_t size)
{
    return !muse_avatar_motion_installing() && muse_avatar_motion_install_begin(size);
}

static void look(void *unused)
{
    (void)unused;
    static const clip_fetch_ops_t OPS = { read_file, begin, muse_avatar_motion_install_chunk,
                                          muse_avatar_motion_install_commit, muse_avatar_motion_install_abort };
    static uint8_t asked[32], last[32];   /* the other picture a look at the avatar was asked for (once each), and ours */
    static unsigned failed;
    uint8_t key[32], binding[32], have[MUSE_AVATAR_PACK_HEADER], other[32], new_look[32];
    size_t room = noise_ctrl_req_max_body();
    room = room < CLIP_FETCH_CHUNK ? room : CLIP_FETCH_CHUNK;
    uint8_t *buf = big(CLIP_FETCH_CHUNK);
    clip_fetch_t got = CLIP_FETCH_NONE;
    bool changed = false;
    if (buf && avatar_sync_motion_keys(key, binding)) {
        if (memcmp(key, last, sizeof(last))) {
            memcpy(last, key, sizeof(last));
            failed = 0;
        }
        const uint8_t *installed = muse_avatar_motion_installed(have) ? have : NULL;
        for (int i = 0; i < 2 && !stop(0); i++) {
            got = clip_fetch(&OPS, key, installed, buf, room, other);
            if (got != CLIP_FETCH_OTHER && got != CLIP_FETCH_NONE) {
                break;
            }
            if (got == CLIP_FETCH_OTHER && !s_small) {
                changed = memcmp(other, asked, sizeof(asked)) != 0;
                memcpy(new_look, other, sizeof(new_look));
            }
            s_small = !s_small;
        }
    }
    heap_caps_free(buf);
    if (got == CLIP_FETCH_INSTALLED) {
        ESP_LOGI(TAG, "new animations installed");
    } else if (got == CLIP_FETCH_FAILED && stop(0)) {
        ESP_LOGI(TAG, "the new animations were interrupted");
        failed = 0;
    } else if (got == CLIP_FETCH_FAILED) {
        ESP_LOGW(TAG, "the new animations weren't installed: tried again later");
        failed++;
    } else {
        failed = 0;
        if (changed && got != CLIP_FETCH_SAME) {
            memcpy(asked, new_look, sizeof(asked));
            mg_face_look_soon();   /* the character may have changed: its picture comes first */
        }
    }
    int64_t wait = LOOK_US << (failed > 5 ? 5 : failed);
    atomic_store(&s_next, esp_timer_get_time() + (wait < LOOK_MAX_US ? wait : LOOK_MAX_US));
    atomic_store(&s_looking, false);
    MUSE_TASK_END();
}

void face_motion_tick(void)
{
    if (atomic_load(&s_looking) || esp_timer_get_time() < atomic_load(&s_next) || !muse_avatar_personal_allowed() ||
        muse_avatar_motion_installing() || busy()) {
        return;
    }
    uint32_t session = noise_ctrl_session_live();
    if (!session) {
        return;
    }
    s_session = session;
    atomic_store(&s_looking, true);
    if (muse_task_slot_run(&s_slot, look, "clip_fetch", 8192, NULL, 2, NULL, tskNO_AFFINITY) != pdPASS) {
        atomic_store(&s_looking, false);
        atomic_store(&s_next, esp_timer_get_time() + LOOK_US);
    }
}
