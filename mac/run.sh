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

# Builds what the Mac charm needs and starts it (README.md). Arguments go to charm.py.
set -e
here=${0:A:h}
sim=$here/../esp32/simulator
app="$here/build/Charm Bluetooth.app/Contents"
helper=$app/MacOS/ble_peripheral
if [[ ! -x $helper || $here/ble_peripheral.swift -nt $helper || $here/Info.plist -nt $helper ]]; then
    mkdir -p $app/MacOS
    cp $here/Info.plist $app/Info.plist
    swiftc -O $here/ble_peripheral.swift -o $helper
    codesign --force --sign - ${app:h}
fi
[[ -f $sim/build/build.ninja ]] || cmake -S $sim -B $sim/build -G Ninja
cmake --build $sim/build --target muse_simulator | tail -1
exec python3 $here/charm.py "$@"
