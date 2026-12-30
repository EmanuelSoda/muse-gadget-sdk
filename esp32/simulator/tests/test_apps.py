#!/usr/bin/env python3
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
"""Commands and apps over the simulator's bridge, as mac/charm.py uses it, with a folder as the VM: what's offered,
display.card, and an app run, left, installed, opened from the launcher and removed. Needs a wasm compiler
(components/muse_apps/sdk/zig.txt) for the apps; without one only the commands are tested."""

import base64
import json
import os
import queue
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
from urllib.parse import unquote

SIMULATOR, SDK = sys.argv[1], Path(__file__).resolve().parents[2] / "components/muse_apps/sdk"
SIZE = 466


class Bridge:
    def __init__(self, folder, apps_on=True, cwd=None, **more):
        self.folder, self.vm = Path(folder), Path(folder) / "vm"
        self.vm.mkdir(exist_ok=True)
        env = dict(os.environ, MUSE_SIM_BOARD="w175", MUSE_SIM_UI="charm", MUSE_SIM_BRIDGE=str(folder),
                   SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", MUSE_SIM_APPS=str(Path(folder) / "apps"),
                   MUSE_SIM_APPS_ON="01"[apps_on])
        env.update(more)
        self.log = open(self.folder / "log", "w")
        self.proc = subprocess.Popen([SIMULATOR], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log,
                                     env=env, text=True, cwd=cwd)
        self.results, self.offers, self.said, self.last = {}, queue.Queue(), queue.Queue(), 0
        self.silent, self.held = False, []
        threading.Thread(target=self._read, daemon=True).start()
        self.set(clock="10:24", battery=82, usb="false", wifi="connected", ble="connected", paired="true",
                 link="online", ready="true", face="idle")

    def set(self, **settings):
        for key, value in settings.items():
            self.proc.stdin.write(f"{key}={value}\n")
        self.proc.stdin.flush()

    def _read(self):
        for line in self.proc.stdout:
            word, _, rest = line.strip().partition(" ")
            if word == "@result":
                number, _, body = rest.partition(" ")
                self.results[int(number)].put(json.loads(body))
            elif word == "@commands":
                self.offers.put(json.loads(rest))
            elif word == "@vm":
                self._vm(*rest.split(" ", 4))
            else:
                self.said.put(line.strip())

    def _vm(self, number, verb, path, body, headers):
        if self.silent:
            return self.held.append((number, verb, path, body, headers))
        head = json.loads(headers)
        head = dict(zip(head[::2], head[1::2]))
        file = self.vm / unquote(path.removeprefix("/fs/raw/"))
        if path == "/fs/upload":   # an app's saved state
            parts = base64.b64decode(body).split(b"\r\n--")
            fields = {p.partition(b'name="')[2].partition(b'"')[0].decode(): p.partition(b"\r\n\r\n")[2] for p in parts}
            file = self.vm / fields["path"].decode()
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(fields["file"])
            return self.set(vmreply=f"{number} 200 1 {base64.b64encode(b'{}').decode()}")
        if verb != "GET" or not file.is_file():
            return self.set(vmreply=f"{number} 404 1 -")
        first, last = map(int, head["Range"].removeprefix("bytes=").split("-"))
        data = file.read_bytes()
        if first >= len(data):
            return self.set(vmreply=f"{number} 416 1 -")
        part = data[first:last + 1]
        self.set(vmreply=f"{number} 206 0 {base64.b64encode(part[:100]).decode()}")
        self.set(vmreply=f"{number} 0 1 {base64.b64encode(part[100:]).decode() or '-'}")

    def run(self, name, /, **params):
        self.last += 1
        self.results[self.last] = queue.Queue()
        self.set(command=f"{self.last} {name} {json.dumps(params, ensure_ascii=False)}")
        return self.results[self.last].get(timeout=15)

    def ok(self, name, /, **params):
        result = self.run(name, **params)
        assert result["ok"], (name, result)
        return result.get("payload", {})

    def shot(self, name="shot"):
        file = self.folder / f"{name}.ppm"
        file.unlink(missing_ok=True)
        self.set(screenshot=file)
        until(lambda: file.exists() and file.stat().st_size > SIZE * SIZE * 3, "a screenshot")
        return file.read_bytes()[-SIZE * SIZE * 3:]

    def close(self):
        self.proc.terminate()
        self.proc.wait(10)


def until(true, what, seconds=10):
    end = time.monotonic() + seconds
    while not (got := true()):
        assert time.monotonic() < end, f"no {what}"
        time.sleep(0.05)
    return got


def build(folder, example, name):
    app = folder / "vm" / "workspace/gadgets/apps" / name
    app.mkdir(parents=True)
    done = subprocess.run([sys.executable, SDK / "build.py", SDK / "examples" / f"{example}.c", "-o", app / "app.wasm"],
                          capture_output=True, text=True)
    assert done.returncode == 0, done.stderr + done.stdout
    return f"workspace/gadgets/apps/{name}"


def commands(folder):
    bridge = Bridge(folder, apps_on=False)
    try:
        offer = bridge.offers.get(timeout=20)
        assert list(offer) == ["display.card"], list(offer)
        assert len(json.dumps(offer)) < 1700, "link.register has 8 KB for every command"
        home = bridge.shot()
        bridge.ok("display.card", tag="Milan", value="18°C", icon="partly", text="Light breeze",
                  rows=[{"label": "Thu", "value": "17°", "icon": "rain"}])
        time.sleep(0.5)
        assert bridge.shot() != home, "the card doesn't show"
        for wrong in ({}, {"text": "x" * 200}, {"text": "a", "icon": "hail"}, {"text": "a", "color": "red"},
                      {"text": "a", "rows": [1]}, {"text": "a", "rows": [{"label": "a"}] * 5}, {"text": 3.5, "tag": "y" * 30}):
            result = bridge.run("display.card", **wrong)
            assert not result["ok"] and result["error"]["message"], wrong
        assert bridge.run("app.run", path="x")["error"]["code"] == "apps_off"
    finally:
        bridge.close()


def apps(folder):
    timer = build(folder, "timer", "timer")
    build(folder, "stopwatch_lvgl", "watch")
    build(folder, "water", "water")
    bridge = Bridge(folder)
    try:
        assert {"display.card", "app.run", "app.install"} <= set(bridge.offers.get(timeout=20))
        assert bridge.ok("device.guide")
        home = bridge.shot()
        for app in ("timer", "watch"):
            bridge.ok("app.run", path=f"workspace/gadgets/apps/{app}")
            assert bridge.ok("app.status")["state"] == "running"
            time.sleep(0.5)
            assert bridge.shot(app) != home, f"{app} doesn't show"
        bridge.ok("app.run", path="workspace/gadgets/apps/water")   # the charm's style: a tap drinks a glass
        time.sleep(0.5)
        for _ in range(3):
            bridge.set(tap="233,200")
            time.sleep(0.3)
        time.sleep(0.6)
        bridge.shot("water")
        state = until(lambda: list(bridge.vm.rglob("state/water/water")), "saved state")[0]
        until(lambda: state.read_bytes()[4] == 3, "third glass")
        bridge.ok("app.stop")
        assert bridge.ok("app.status")["state"] == "idle"
        bridge.ok("app.install", path=timer, id="timer", name="Tea timer")
        assert [a["id"] for a in bridge.ok("app.list")["apps"]] == ["timer"]
        bridge.set(app="app.launcher")
        until(lambda: bridge.ok("app.status")["state"] == "launcher", "launcher")
        time.sleep(0.5)
        bridge.shot("launcher")
        bridge.set(app="app.key")   # the power key
        until(lambda: bridge.ok("app.status")["state"] == "idle", "way out of the launcher")
        bridge.ok("app.run", id="timer")
        assert bridge.ok("app.status")["id"] == "timer"
        bridge.set(call="connecting")
        until(lambda: bridge.ok("app.status")["state"] == "idle", "room for a call")
        bridge.set(call="ended")
        assert not bridge.run("app.run", path="workspace/none")["ok"]
    finally:
        bridge.close()
    bridge = Bridge(folder)   # kept over a restart
    try:
        until(lambda: [a["id"] for a in bridge.ok("app.list")["apps"]] == ["timer"], "installed app")
        bridge.ok("app.remove", id="timer")
        assert not bridge.ok("app.list")["apps"]
    finally:
        bridge.close()


def switch(folder):
    """Run apps turned on by hand, in a window started in a folder with someone's own apps and files folders."""
    theirs = folder / "theirs"
    mine = [theirs / name for name in ("apps/notes.txt", "apps/a.wasm", "apps/deep/b.txt", "files/c.part", "files/d.txt")]
    for file in mine:
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text("mine")
    (theirs / "apps/empty").mkdir(exist_ok=True)

    def intact():
        assert all(file.read_text() == "mine" for file in mine) and (theirs / "apps/empty").is_dir()
        assert sum(1 for _ in theirs.rglob("*")) == len(mine) + 4, "something was written there"

    bridge = Bridge(folder, apps_on=False, cwd=theirs)
    try:
        assert list(bridge.offers.get(timeout=20)) == ["display.card"]
        for at in ("233,60", "300,136"):   # as the guides say: the top, then the gear
            bridge.set(tap=at)
            time.sleep(1.2)
        bridge.set(press="apps")   # no Apps row yet
        until(lambda: "@press apps: not on the screen now" in list(bridge.said.queue), "answer about the hidden row")
        bridge.set(press="apps.on")
        assert "app.run" in bridge.offers.get(timeout=10)
        bridge.ok("files.list")
        assert bridge.ok("app.list")["apps"] == []
        intact()
        bridge.shot("settings")
        bridge.set(press="apps")
        until(lambda: bridge.ok("app.status")["state"] == "launcher", "launcher from the new row")
        bridge.set(app="app.key")
        until(lambda: bridge.ok("app.status")["state"] == "idle", "way out")
        bridge.silent = True   # a download under way as the switch goes off
        bridge.results[99], bridge.results[98] = queue.Queue(), queue.Queue()
        module = bridge.vm / "workspace/x/app.wasm"
        module.parent.mkdir(parents=True, exist_ok=True)
        module.write_bytes(b"\0asm\1\0\0\0")
        bridge.set(command='99 app.run {"path": "workspace/x"}')
        bridge.set(command='98 app.install {"path": "workspace/x", "id": "x"}')
        until(lambda: bridge.held, "download")   # the other waits for it
        bridge.set(press="apps.on")
        assert list(bridge.offers.get(timeout=10)) == ["display.card"]
        bridge.silent = False
        for held in bridge.held:
            bridge._vm(*held)
        for number in (98, 99):
            assert bridge.results[number].get(timeout=15)["error"]["code"] == "refused"
        intact()
    finally:
        bridge.close()
    # Without a folder of its own, or one that can't be made, there are no apps to turn on.
    bridge = Bridge(folder, apps_on=False, cwd=theirs, MUSE_SIM_APPS=str(theirs / "apps/notes.txt/no"))
    try:
        bridge.offers.get(timeout=20)
        bridge.set(page="settings")
        time.sleep(1)
        bridge.set(press="apps.on")
        assert list(bridge.offers.get(timeout=10)) == ["display.card"]
        intact()
    finally:
        bridge.close()


def main():
    sys.path.insert(0, str(SDK.parents[2] / "tests"))
    from test_wasm_apps import have_wasm_compiler
    keep = os.environ.get("MUSE_TEST_KEEP")
    for test in (commands, switch, apps):
        if test is apps and not have_wasm_compiler():
            print("no wasm compiler: apps not tested")
            continue
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(keep or tmp) / test.__name__
            folder.mkdir(parents=True, exist_ok=True)
            try:
                test(folder)
            except BaseException:
                print((folder / "log").read_text()[-3000:])
                raise
    print("ok")


main()
