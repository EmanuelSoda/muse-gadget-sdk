#!/bin/zsh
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

# Installs and builds what the Mac charm needs, all inside this repository, and starts it (README.md).
# Arguments go to charm.py: --demo opens it without an account.
set -e
here=${0:A:h}
sim=$here/../esp32/simulator
if ! xcode-select -p >/dev/null 2>&1; then
    echo "This needs Apple's command line tools. Run: xcode-select --install"
    exit 1
fi
venv=$here/build/venv
if [[ ! -f $venv/ready || $here/requirements.txt -nt $venv/ready ]]; then
    echo "Setting up. The first time takes a few minutes."
    python3 -m venv $venv
    $venv/bin/python3 -m pip install --quiet --upgrade pip
    $venv/bin/python3 -m pip install --quiet -r $here/requirements.txt
    touch $venv/ready
fi
export PATH=$venv/bin:$PATH
app="$here/build/Charm Bluetooth.app/Contents"
helper=$app/MacOS/ble_peripheral
if [[ ! -x $helper || $here/ble_peripheral.swift -nt $helper || $here/Info.plist -nt $helper ]]; then
    mkdir -p $app/MacOS
    cp $here/Info.plist $app/Info.plist
    swiftc -O $here/ble_peripheral.swift -o $helper
    codesign --force --sign - ${app:h}
fi
# An older build directory may be an unoptimized one, which lags.
build() {
    if [[ ! -f $sim/build/build.ninja ]] || ! grep -q "^CMAKE_BUILD_TYPE:STRING=." $sim/build/CMakeCache.txt; then
        cmake -S $sim -B $sim/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo || return 1
    fi
    cmake --build $sim/build --target muse_simulator
}
log=$here/build/build.log
last=$here/build/muse_simulator   # the last one that built: what opens
[[ -f $sim/build/build.ninja ]] || echo "Building the charm. The first time takes a few minutes."
if build >$log 2>&1; then
    cp $sim/build/muse_simulator $last.new && mv $last.new $last
else
    echo "The charm didn't build:"
    grep -E "error:|CMake Error|No space left" $log | head -5 || tail -5 $log
    echo "Everything it said is in $log"
    [[ -x $last ]] || exit 1
    echo "Opening the last version that worked."
fi
exec python3 $here/charm.py --simulator $last "$@"
