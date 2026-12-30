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

# WAMR as devices/sdkconfig.muse-apps has it, for the host. In a folder of its own: its scripts set directory-wide flags.
enable_language(ASM)
if(APPLE)
    set(WAMR_BUILD_PLATFORM darwin)
else()
    set(WAMR_BUILD_PLATFORM linux)
endif()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)")
    set(WAMR_BUILD_TARGET AARCH64)
else()
    set(WAMR_BUILD_TARGET X86_64)
endif()
set(WAMR_BUILD_INTERP 1)
set(WAMR_BUILD_FAST_INTERP 1)
set(WAMR_BUILD_INSTRUCTION_METERING 1)
foreach(off AOT JIT FAST_JIT LIBC_BUILTIN LIBC_WASI MULTI_MODULE LIB_PTHREAD MINI_LOADER SIMD SHARED_MEMORY)
    set(WAMR_BUILD_${off} 0)
endforeach()
set(WAMR_DISABLE_HW_BOUND_CHECK 1)
set(WAMR_ROOT_DIR "${wamr_SOURCE_DIR}")
include("${WAMR_ROOT_DIR}/build-scripts/runtime_lib.cmake")

# Linear memory from the app's budget, as in firmware.
list(FILTER WAMR_RUNTIME_LIB_SOURCE EXCLUDE REGEX "posix_memmap\\.c$|mremap\\.c$")
add_library(muse_wamr STATIC ${WAMR_RUNTIME_LIB_SOURCE}
    "${MUSE_COMPONENT_DIR}/../muse_apps/muse_apps_wamr_mem.c")
target_include_directories(muse_wamr PRIVATE "${MUSE_COMPONENT_DIR}/../muse_apps")
target_compile_options(muse_wamr PRIVATE -w)
