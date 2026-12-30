# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# The gadget's apps in muse_simulator, run by the firmware's own runtime and interpreter (sim_apps.h). Included last:
# the tests that copy the simulator's sources stay without them.
FetchContent_Declare(
    wamr
    # components/muse_apps/idf_component.yml's commit
    URL https://github.com/bytecodealliance/wasm-micro-runtime/archive/25bd7eb63e828e4bd242cc9b38d260b4b31c6605.tar.gz
    URL_HASH SHA256=4ea552d9d979f3c3d5f9e298a1594150820d2b76e8328ad68779578edea7a873
    SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(wamr)
add_subdirectory(apps/wamr)

set(apps_dir "${MUSE_COMPONENT_DIR}/../muse_apps")
file(GLOB apps_sources "${apps_dir}/*.c")
list(REMOVE_ITEM apps_sources "${apps_dir}/muse_apps_wamr_mem.c")   # WAMR's (apps/wamr)

# The firmware's EMBED_TXTFILES.
set(embedded "")
foreach(file api/api.capabilities.json lvgl_app/lv_conf.h lvgl_app/lvgl.h lvgl_app/gadget_lvgl.c
             lvgl_app/gadget_lvgl_support.c)
    get_filename_component(name "${file}" NAME)
    string(MAKE_C_IDENTIFIER "${name}" name)
    string(APPEND embedded ".globl _binary_${name}_start\n_binary_${name}_start:\n.incbin \"${apps_dir}/sdk/${file}\"\n"
                           ".byte 0\n.globl _binary_${name}_end\n_binary_${name}_end:\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${apps_dir}/sdk/${file}")
endforeach()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/apps_embedded.S" CONTENT ".data\n${embedded}")
enable_language(ASM)

target_compile_definitions(muse_simulator PRIVATE CONFIG_MUSE_WASM_APPS=1 CONFIG_MUSE_APP_VIEW=1)
target_include_directories(muse_simulator BEFORE PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/apps/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/apps"
    "${apps_dir}/include"
    "${apps_dir}/../capabilities_registry/include"
)
target_sources(muse_simulator PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/apps_embedded.S" "${MUSE_COMPONENT_DIR}/muse_app_view.c")
target_include_directories(muse_simulator PRIVATE "${apps_dir}/../muse_restart/include")   # after compat: muse_restart.h is its

# Objects, so that the modules' imports override the weak stubs, as WHOLE_ARCHIVE does in firmware.
add_library(muse_sim_apps OBJECT
    ${apps_sources}
    apps/sim_apps.c
    apps/sim_apps_os.c
    "${apps_dir}/../capabilities_registry/capabilities_registry.c"
)
target_include_directories(muse_sim_apps PRIVATE
    $<TARGET_PROPERTY:muse_simulator,INCLUDE_DIRECTORIES>
    "${apps_dir}"
    "${wamr_SOURCE_DIR}/core/iwasm/include"
)
target_compile_definitions(muse_sim_apps PRIVATE
    $<TARGET_PROPERTY:muse_simulator,COMPILE_DEFINITIONS>
    CONFIG_HOMEHUB_BLE_NAME_PREFIX="Muse" CONFIG_HOMEHUB_BLE_NAME_SUFFIX="Charm"
    MUSE_APPS_ROOT="apps" MUSE_APPS_FILES_ROOT="files")
target_compile_options(muse_sim_apps PRIVATE -std=gnu11 -include sim_idf.h)
target_link_libraries(muse_sim_apps PRIVATE ${MUSE_SIM_LVGL_TARGET} ${MUSE_SIM_SDL_TARGET})
target_link_libraries(muse_simulator PRIVATE muse_sim_apps muse_wamr)
