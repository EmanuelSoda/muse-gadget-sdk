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
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/* The host's threads need no settings. */
typedef struct {
    size_t stack_size;
    size_t prio;
    const char *thread_name;
    uint32_t stack_alloc_caps;
    int pin_to_core;
} esp_pthread_cfg_t;

static inline esp_pthread_cfg_t esp_pthread_get_default_config(void) { return (esp_pthread_cfg_t){ 0 }; }
static inline esp_err_t esp_pthread_set_cfg(const esp_pthread_cfg_t *cfg) { (void)cfg; return ESP_OK; }
static inline esp_err_t esp_pthread_get_cfg(esp_pthread_cfg_t *cfg) { (void)cfg; return ESP_ERR_NOT_FOUND; }
