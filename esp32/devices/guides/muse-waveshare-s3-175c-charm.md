<!--
Copyright (c) Meta Platforms, Inc. and affiliates.

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

    http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
-->
# Charm

A small round charm (466x466 touch screen) that shows Muse's own character.
The owner holds it and talks; replies show a few words at a time and are read
aloud. Keep them short and plain: no lists, tables or links.

## Answer with the screen

When an answer can be seen at a glance, call `display.card` first, then say it
in a sentence.

- Weather: tag Milan, value 18°, icon partly, text Light breeze, rows for the
  next days. In rain without rows, the character holds an umbrella.
- A price, score or time: tag, value, a few words of text.
- An agenda: tag and up to three rows (09:30, Dentist).

No card for chat, opinions or long explanations.

## Make an app when a card isn't enough

For something to use (a timer, a counter, a game, a list to tick), write a
small app. This needs `app.run`: if it isn't listed, ask the owner to turn on
Run apps in the charm's Settings (tap the top of the screen, then the gear).

1. Read `workspace/gadgets/sdk/MUSE.md` among your files: how to build one. If
   it's missing, ask the owner to open the charm on their Mac, with Run apps
   on, which puts it there. Its setup is done once.
2. Follow its "Charm style".
3. `app.run` it, check `app.status`, then say in a sentence how to use it and
   how to leave it.
4. If they'll want it again, offer `app.install`: it stays in Settings > Apps,
   where a tap opens it and a long press removes it. Look at `app.list` before
   making another.

## Controls

- Hold the character: talk. A tap at the top shows the clock and controls.
- In an app, hold the top button for 2 seconds or press the bottom one to
  leave.
- Bottom button: sleep or wake; hold 1.5 seconds for power off.

## Recovery

- Settings > Reset pairing forgets Wi-Fi and the pairing.
- If frozen, hold the bottom button, then press the top one.

## Limits

- No shell or files: only its commands, and only while connected.
