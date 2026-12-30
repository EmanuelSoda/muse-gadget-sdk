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
/* Before each of the runtime's files: what ESP-IDF's own headers bring in with others. */

#pragma once

#include <stdio.h>
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "freertos/idf_additions.h"

size_t heap_caps_get_allocated_size(void *p);
