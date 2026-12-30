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
/* What the apps' runtime needs of ESP-IDF and FreeRTOS, on the host (sim_apps.h). */

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#if defined(__APPLE__)
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

#include "esp_heap_caps.h"
#include "esp_littlefs.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "mbedtls/md.h"
#include "sim_apps_os.h"

/* ---- tasks ---------------------------------------------------------------- */

struct sim_task {
    TaskFunction_t fn;
    void *arg;
    pthread_mutex_t lock;
    pthread_cond_t given;
    uint32_t count;
};

static _Thread_local struct sim_task *s_self;

static struct sim_task *task_new(TaskFunction_t fn, void *arg)
{
    struct sim_task *t = calloc(1, sizeof(*t));
    if (t) {
        t->fn = fn;
        t->arg = arg;
        pthread_mutex_init(&t->lock, NULL);
        pthread_cond_init(&t->given, NULL);
    }
    return t;
}

static void *task_main(void *arg)
{
    s_self = arg;
    s_self->fn(s_self->arg);
    return NULL;
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t priority,
                       TaskHandle_t *out)
{
    (void)name; (void)stack; (void)priority;
    struct sim_task *t = task_new(fn, arg);
    pthread_t thread;
    if (!t || pthread_create(&thread, NULL, task_main, t)) {
        free(t);
        return pdFAIL;
    }
    pthread_detach(thread);
    if (out) *out = t;
    return pdPASS;
}

void vTaskDelete(TaskHandle_t task)
{
    if (!task) pthread_exit(NULL);   /* its handle stays: another thread may still give to it */
}

void vTaskDelay(TickType_t ticks)
{
    struct timespec t = { ticks / 1000, (long)(ticks % 1000) * 1000000L };
    while (nanosleep(&t, &t) && errno == EINTR) {}
}

TaskHandle_t xTaskGetCurrentTaskHandle(void)
{
    if (!s_self) s_self = task_new(NULL, NULL);   /* a pthread of its own */
    return s_self;
}

BaseType_t xTaskNotifyGive(TaskHandle_t t)
{
    pthread_mutex_lock(&t->lock);
    t->count++;
    pthread_cond_signal(&t->given);
    pthread_mutex_unlock(&t->lock);
    return pdPASS;
}

uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks)
{
    struct sim_task *t = xTaskGetCurrentTaskHandle();
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    uint64_t ns = (uint64_t)until.tv_nsec + (uint64_t)ticks * 1000000u;
    until.tv_sec += (time_t)(ns / 1000000000u);
    until.tv_nsec = (long)(ns % 1000000000u);
    pthread_mutex_lock(&t->lock);
    int err = 0;
    while (!t->count && ticks && !err) {
        err = ticks == portMAX_DELAY ? pthread_cond_wait(&t->given, &t->lock)
                                     : pthread_cond_timedwait(&t->given, &t->lock, &until);
    }
    uint32_t had = t->count;
    t->count = clear || !had ? 0 : had - 1;
    pthread_mutex_unlock(&t->lock);
    return had;
}

/* ---- timers --------------------------------------------------------------- */

struct sim_timer {
    esp_timer_create_args_t args;
    int64_t at;   /* 0: not running */
    struct sim_timer *next;
};

static pthread_mutex_t s_timers_lock = PTHREAD_MUTEX_INITIALIZER;
static struct sim_timer *s_timers;

esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out)
{
    struct sim_timer *t = calloc(1, sizeof(*t));
    if (!t) return ESP_ERR_NO_MEM;
    t->args = *args;
    pthread_mutex_lock(&s_timers_lock);
    t->next = s_timers;
    s_timers = t;
    pthread_mutex_unlock(&s_timers_lock);
    *out = t;
    return ESP_OK;
}

esp_err_t esp_timer_start_once(esp_timer_handle_t t, uint64_t us)
{
    pthread_mutex_lock(&s_timers_lock);
    bool idle = !t->at;
    if (idle) t->at = esp_timer_get_time() + (int64_t)us + 1;
    pthread_mutex_unlock(&s_timers_lock);
    return idle ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t esp_timer_stop(esp_timer_handle_t t)
{
    pthread_mutex_lock(&s_timers_lock);
    bool ran = t->at;
    t->at = 0;
    pthread_mutex_unlock(&s_timers_lock);
    return ran ? ESP_OK : ESP_ERR_INVALID_STATE;
}

void sim_timers_poll(void)
{
    int64_t now = esp_timer_get_time();
    pthread_mutex_lock(&s_timers_lock);
    for (struct sim_timer *t = s_timers; t; t = t->next) {   /* none is ever deleted */
        if (t->at && t->at <= now) {
            t->at = 0;
            pthread_mutex_unlock(&s_timers_lock);
            t->args.callback(t->args.arg);
            pthread_mutex_lock(&s_timers_lock);
        }
    }
    pthread_mutex_unlock(&s_timers_lock);
}

/* ---- memory and files ----------------------------------------------------- */

size_t heap_caps_get_allocated_size(void *p)
{
#if defined(__APPLE__)
    return malloc_size(p);
#else
    return malloc_usable_size(p);
#endif
}

esp_err_t esp_vfs_littlefs_register(const esp_vfs_littlefs_conf_t *conf)
{
    return mkdir(conf->base_path, 0700) == 0 || errno == EEXIST ? ESP_OK : ESP_FAIL;
}

static size_t size_of(const char *folder)
{
    size_t n = 0;
    DIR *d = opendir(folder);
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[PATH_MAX];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") ||
            snprintf(path, sizeof(path), "%s/%s", folder, e->d_name) >= (int)sizeof(path) || stat(path, &st)) {
            continue;
        }
        n += S_ISDIR(st.st_mode) ? size_of(path) : ((size_t)st.st_size + 4095) / 4096 * 4096;
    }
    if (d) closedir(d);
    return n;
}

esp_err_t esp_littlefs_info(const char *label, size_t *total, size_t *used)
{
    *total = (strcmp(label, "apps") ? 4u : 2u) << 20;
    *used = size_of(label);   /* the folder has the partition's name */
    return ESP_OK;
}

/* ---- SHA-256 -------------------------------------------------------------- */

static uint32_t ror(uint32_t v, int n) { return v >> n | v << (32 - n); }

static void sha_block(uint32_t h[8], const uint8_t *p)
{
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    };
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++) {
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (ror(a, 7) ^ ror(a, 18) ^ a >> 3) + w[i - 7] + (ror(b, 17) ^ ror(b, 19) ^ b >> 10);
    }
    memcpy(v, h, sizeof(v));
    for (int i = 0; i < 64; i++) {
        uint32_t e = v[4], a = v[0];
        uint32_t t1 = v[7] + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & v[5]) ^ (~e & v[6])) + K[i] + w[i];
        uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
        memmove(v + 1, v, 7 * sizeof(v[0]));
        v[4] += t1;
        v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) h[i] += v[i];
}

const mbedtls_md_info_t *mbedtls_md_info_from_type(mbedtls_md_type_t type)
{
    static const mbedtls_md_info_t sha256;
    return type == MBEDTLS_MD_SHA256 ? &sha256 : NULL;
}

void mbedtls_md_init(mbedtls_md_context_t *c) { memset(c, 0, sizeof(*c)); }
void mbedtls_md_free(mbedtls_md_context_t *c) { (void)c; }
int mbedtls_md_setup(mbedtls_md_context_t *c, const mbedtls_md_info_t *info, int hmac)
{
    (void)c;
    return info && !hmac ? 0 : -1;
}

int mbedtls_md_starts(mbedtls_md_context_t *c)
{
    static const uint32_t H[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(c->h, H, sizeof(H));
    c->len = 0;
    return 0;
}

int mbedtls_md_update(mbedtls_md_context_t *c, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        c->block[c->len++ % 64] = data[i];
        if (c->len % 64 == 0) sha_block(c->h, c->block);
    }
    return 0;
}

int mbedtls_md_finish(mbedtls_md_context_t *c, uint8_t *out)
{
    uint64_t bits = c->len * 8;
    uint8_t pad = 0x80, size[8];
    do {
        mbedtls_md_update(c, &pad, 1);
        pad = 0;
    } while (c->len % 64 != 56);
    for (int i = 0; i < 8; i++) size[i] = (uint8_t)(bits >> (56 - 8 * i));
    mbedtls_md_update(c, size, 8);
    for (int i = 0; i < 32; i++) out[i] = (uint8_t)(c->h[i / 4] >> (24 - 8 * (i % 4)));
    return 0;
}

int mbedtls_md(const mbedtls_md_info_t *info, const uint8_t *data, size_t len, uint8_t *out)
{
    mbedtls_md_context_t c;
    if (mbedtls_md_setup(&c, info, 0)) return -1;
    mbedtls_md_starts(&c);
    mbedtls_md_update(&c, data, len);
    return mbedtls_md_finish(&c, out);
}
