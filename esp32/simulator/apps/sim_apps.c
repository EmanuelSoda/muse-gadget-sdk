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
#include "sim_apps.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL.h>

#include "cJSON.h"
#include "mbedtls/base64.h"
#include "muse_app_view.h"
#include "muse_apps.h"
#include "muse_board.h"
#include "muse_card.h"
#include "muse_chat_priv.h"
#include "muse_link.h"
#include "muse_local_press.h"
#include "muse_settings.h"
#include "muse_voice.h"
#include "sim_apps_os.h"

/* ---- LVGL's lock ---------------------------------------------------------- */

static pthread_mutex_t s_lvgl;

static void make_lock(void)
{
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&s_lvgl, &a);
}

void sim_apps_lock(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, make_lock);
    pthread_mutex_lock(&s_lvgl);
}

void sim_apps_unlock(void) { pthread_mutex_unlock(&s_lvgl); }

static bool s_started, s_on, s_folder;   /* s_folder: we are in the apps' own folder */

void sim_apps_yield(void)
{
    if (!s_started) return;
    sim_apps_unlock();
    usleep(1000);   /* a plain unlock and lock would keep it: the lock isn't fair */
    sim_apps_lock();
}

/* ---- commands ------------------------------------------------------------- */

static void say(const char *what, const char *id, cJSON *json)
{
    char *text = cJSON_PrintUnformatted(json);
    if (text) printf("@%s%s%s %s\n", what, id ? " " : "", id ? id : "", text);
    cJSON_free(text);
    cJSON_Delete(json);
}

static void later(uint64_t session, const char *id, cJSON *result)   /* an app thread's */
{
    (void)session;
    say("result", id, result);
}

static cJSON *failed(const char *code, const char *message)
{
    cJSON *result = cJSON_CreateObject();
    cJSON_AddBoolToObject(result, "ok", false);
    cJSON *error = cJSON_AddObjectToObject(result, "error");
    cJSON_AddStringToObject(error, "code", code);
    cJSON_AddStringToObject(error, "message", message);
    return result;
}

static void command(char *line)
{
    char *id = strsep(&line, " "), *name = strsep(&line, " ");
    if (!name || !line) return;
    cJSON *params = cJSON_Parse(line), *result;
    if (!strcmp(name, "display.card")) {
        const char *wrong = muse_card_command(params);
        result = wrong ? failed("invalid_params", wrong) : cJSON_CreateObject();
        if (!wrong) cJSON_AddBoolToObject(result, "ok", true);
    } else if (!strcmp(name, "device.guide")) {   /* what Link adds to the guide: the board and its apps */
        result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "ok", true);
        cJSON *payload = cJSON_AddObjectToObject(result, "payload");
        if (s_on) muse_apps_add_capabilities(payload);
    } else if (muse_apps_handles(name)) {
        result = muse_apps_command(name, params, id, 1);
    } else {
        result = failed("unknown_command", "no such command");
    }
    cJSON_Delete(params);
    if (cJSON_GetObjectItem(result, "_async")) cJSON_Delete(result);   /* later() answers */
    else say("result", id, result);
}

void sim_apps_offer(void)
{
    cJSON *commands = cJSON_CreateObject();
    muse_card_advertise(commands);
    muse_apps_advertise(commands);
    say("commands", NULL, commands);
}

/* ---- Run apps ------------------------------------------------------------- */

static void start_once(void)
{
    if (s_started || !s_on) return;
    s_started = true;
    muse_apps_start(later);
}

bool muse_settings_apps_on(void) { return s_on; }

/* A gadget restarts for it. */
void muse_settings_set_apps_on(bool on)
{
    on = on && s_folder;   /* elsewhere the store would tidy up someone else's files */
    s_on = on;
    if (!on) muse_app_view_power();
    start_once();
    printf("@apps %d\n", on);
    sim_apps_offer();
}

void sim_apps_start(const char *dir, bool on)
{
    /* The store's folders are relative: go there even while off, as Run apps may come on later. */
    s_folder = (!mkdir(dir, 0700) || !access(dir, W_OK)) && !chdir(dir);
    s_on = on && s_folder;
    start_once();
}

/* ---- requests to the VM ---------------------------------------------------- */

#define REQS 8
#define BODY_MAX_BYTES (16 * 1024)   /* as a board with PSRAM asks at most */

typedef struct {
    int64_t id;   /* 0: free */
    muse_link_req_cb cb;
    void *ctx;
    char *head, *headers;   /* VERB PATH; JSON, which may have spaces: it goes last */
    uint8_t *body;
    size_t len;
} req_t;

static pthread_mutex_t s_reqs_lock = PTHREAD_MUTEX_INITIALIZER;
static req_t s_reqs[REQS];

static req_t *req_find(int64_t id)
{
    for (int i = 0; i < REQS; i++) {
        if (s_reqs[i].id == id) return &s_reqs[i];
    }
    return NULL;
}

static void req_free(req_t *r)
{
    free(r->head);
    free(r->headers);
    free(r->body);
    memset(r, 0, sizeof(*r));
}

static void req_go(req_t *r)
{
    size_t cap = r->len / 3 * 4 + 8, n = 0;
    unsigned char *text = malloc(cap);
    if (text && r->len) mbedtls_base64_encode(text, cap, &n, r->body, r->len);
    printf("@vm %lld %s %.*s %s\n", (long long)r->id, r->head, n ? (int)n : 1, n ? (char *)text : "-", r->headers);
    free(text);
    free(r->body);
    r->body = NULL;
    r->len = 0;
}

bool muse_link_req_ready(void) { return muse_link_state() == MUSE_LINK_ONLINE; }
size_t muse_link_req_max_body(void) { return BODY_MAX_BYTES; }

int64_t muse_link_req_open(const char *verb, const char *path, const char *const *headers, bool end_body,
                           muse_link_req_cb cb, void *ctx)
{
    static int64_t last;
    if (!muse_link_req_ready()) return 0;
    cJSON *list = cJSON_CreateArray();
    for (; headers && *headers; headers++) cJSON_AddItemToArray(list, cJSON_CreateString(*headers));
    char *text = cJSON_PrintUnformatted(list);
    cJSON_Delete(list);
    pthread_mutex_lock(&s_reqs_lock);
    req_t *r = text ? req_find(0) : NULL;
    int64_t id = 0;
    if (r) {
        size_t cap = strlen(verb) + strlen(path) + 2;
        r->head = malloc(cap);
        r->headers = strdup(text);
        if (!r->head || !r->headers) {
            req_free(r);
        } else {
            snprintf(r->head, cap, "%s %s", verb, path);
            r->id = id = ++last;
            r->cb = cb;
            r->ctx = ctx;
            if (end_body) req_go(r);
        }
    }
    pthread_mutex_unlock(&s_reqs_lock);
    cJSON_free(text);
    return id;
}

bool muse_link_req_send(int64_t id, const void *data, size_t len, bool end_body, int wait_ms)
{
    (void)wait_ms;
    pthread_mutex_lock(&s_reqs_lock);
    req_t *r = id ? req_find(id) : NULL;
    uint8_t *more = r ? realloc(r->body, r->len + len + 1) : NULL;
    if (more) {
        memcpy(more + r->len, data, len);
        r->body = more;
        r->len += len;
        if (end_body) req_go(r);
    }
    pthread_mutex_unlock(&s_reqs_lock);
    return more != NULL;
}

void muse_link_req_cancel(int64_t id)
{
    pthread_mutex_lock(&s_reqs_lock);
    req_t *r = id ? req_find(id) : NULL;
    if (r) {
        req_free(r);
        printf("@vmcancel %lld\n", (long long)id);
    }
    pthread_mutex_unlock(&s_reqs_lock);
}

static size_t decode(char *text)   /* base64, in place */
{
    static const char ABC[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint32_t bits = 0;
    int have = 0;
    size_t n = 0;
    for (const char *p = text, *at; *p && (at = strchr(ABC, *p)); p++) {
        bits = bits << 6 | (uint32_t)(at - ABC);
        have += 6;
        if (have >= 8) {
            have -= 8;
            text[n++] = (char)(bits >> have);
        }
    }
    return n;
}

static void reply(char *line)
{
    char *id = strsep(&line, " "), *status = strsep(&line, " "), *end = strsep(&line, " ");
    if (!end) return;
    int code = atoi(status);
    bool last = *end == '1' || code < 0;
    size_t len = line && *line != '-' ? decode(line) : 0;
    pthread_mutex_lock(&s_reqs_lock);
    req_t *r = atoll(id) > 0 ? req_find(atoll(id)) : NULL;
    req_t was = r ? *r : (req_t){ 0 };
    if (r && last) req_free(r);
    pthread_mutex_unlock(&s_reqs_lock);
    if (r) was.cb(was.ctx, code, (const uint8_t *)line, len, last);
}

/* ---- the bridge ------------------------------------------------------------ */

bool sim_apps_line(const char *key, char *value)
{
    void (*take)(char *) = !strcmp(key, "command") ? command : !strcmp(key, "vmreply") ? reply : NULL;
    bool console = !strcmp(key, "app");   /* muse_apps_console's lines, for tests */
    if (!take && !console) return false;
    sim_apps_unlock();   /* Link's part, which never holds it */
    if (take) take(value);
    else muse_apps_console(value);
    sim_apps_lock();
    return true;
}

bool sim_apps_button(bool down)
{
    unsigned ev = down ? MUSE_BTN_TALK_PRESS : MUSE_BTN_TALK_RELEASE;
    return !(muse_app_view_buttons(ev) & ev);
}

/* ---- sound: snd_play's samples through the Mac ------------------------------ */

typedef struct {
    size_t frames;
    muse_voice_sound_done_t done;
    void *ctx;
} sound_t;

static pthread_mutex_t s_sound_lock = PTHREAD_MUTEX_INITIALIZER;
static SDL_AudioDeviceID s_audio;
static sound_t s_sounds[2];
static int s_sounds_n;

int muse_voice_play_sound(const int16_t *pcm, size_t frames, muse_voice_sound_done_t done, void *ctx)
{
    if (muse_voice_in_call() || muse_state_mode(NULL) != MUSE_MODE_IDLE) return 0;
    pthread_mutex_lock(&s_sound_lock);
    int n = 0;
    if (!s_audio && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        const SDL_AudioSpec want = { .freq = 16000, .format = AUDIO_S16SYS, .channels = 1, .samples = 512 };
        s_audio = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
        if (s_audio) SDL_PauseAudioDevice(s_audio, 0);
    }
    if (s_audio && s_sounds_n < 2) {
        int volume = muse_settings_speaker_on() ? muse_settings_volume() : 0;
        int16_t *loud = malloc(frames * sizeof(*loud));
        for (size_t i = 0; loud && i < frames; i++) loud[i] = (int16_t)(pcm[i] * volume / 100);
        if (loud && !SDL_QueueAudio(s_audio, loud, (Uint32)(frames * sizeof(*loud)))) {
            s_sounds[s_sounds_n++] = (sound_t){ frames, done, ctx };
            n = s_sounds_n;
        }
        free(loud);
    }
    pthread_mutex_unlock(&s_sound_lock);
    return n;
}

/* Ends the first sound if cut, or if no more than the next one is left to play. */
static bool sound_end(bool cut)
{
    pthread_mutex_lock(&s_sound_lock);
    sound_t first = s_sounds[0];
    bool ends = s_sounds_n &&
                (cut || SDL_GetQueuedAudioSize(s_audio) <= (s_sounds_n > 1 ? s_sounds[1].frames * 2 : 0));
    if (ends) {
        if (cut) SDL_ClearQueuedAudio(s_audio);
        s_sounds[0] = s_sounds[1];
        s_sounds_n--;
    }
    int left = s_sounds_n;
    if (ends) first.done(first.ctx, !cut, left);   /* under the lock: done before stop_sound returns */
    pthread_mutex_unlock(&s_sound_lock);
    return ends;
}

void muse_voice_stop_sound(void) { while (sound_end(true)) {} }
void muse_voice_stop_tone(void) { }

/* ---- the rest --------------------------------------------------------------- */

bool muse_local_press_prompting(void) { return false; }

const char *muse_chat_node_id(void)
{
    const char *node = getenv("MUSE_SIM_NODE");
    return node ? node : "";
}

void sim_apps_poll(void)
{
    sim_timers_poll();
    while (sound_end(false)) {}
}
