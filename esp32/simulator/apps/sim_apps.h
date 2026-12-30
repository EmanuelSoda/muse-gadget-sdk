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
 * The gadget's apps in the simulator (MUSE_SIM_APPS=DIR, the folder they are kept in): the firmware's own runtime
 * (components/muse_apps) and WAMR, over the host's threads and files. Commands from Muse and requests to its VM go
 * over the bridge to mac/charm.py.
 */

#pragma once

#include <stdbool.h>

/* LVGL's lock, which the firmware's display task and the app's own share: the main thread holds it but for waits. */
void sim_apps_lock(void);
void sim_apps_unlock(void);
/* Main thread, its lock held: lets another thread have it. */
void sim_apps_yield(void);

/* Before the UI. on: Run apps, as kept. */
void sim_apps_start(const char *dir, bool on);
void sim_apps_poll(void);
/* A bridge line that is apps' own. ID NAME JSON, answered by "@result ID JSON"; ID STATUS END BASE64, a reply to
 * "@vm ID VERB PATH HEADERS BASE64" (-: no body). */
bool sim_apps_line(const char *key, char *value);
/* The commands on offer now: "@commands JSON". */
void sim_apps_offer(void);
/* Space: true when an app has it. */
bool sim_apps_button(bool down);
