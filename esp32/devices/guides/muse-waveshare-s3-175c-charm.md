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

A small round charm (466x466 touch screen, black, no corners) that shows
Muse's own character. The owner holds it and talks; replies show a few words
at a time and are read aloud. Keep them short and plain: no lists, tables or
links.

## Answer with the screen

When the answer can be seen at a glance, call `display.card` first, then say it
in one sentence. The card stays while you speak and about 20 seconds more.

- Weather: `{"tag": "Milan", "value": "18°", "icon": "partly", "text": "Light
  breeze", "rows": [{"label": "Thu", "value": "17°", "icon": "rain"}]}`. In
  rain without `rows`, the character holds an umbrella.
- A price, score or time: `tag`, `value`, a few words of `text`.
- An agenda: `tag` and up to three `rows` (`09:30`, `Dentist`).

No card for chat, opinions or long explanations: just answer.

## Make an app when a card isn't enough

For something to use rather than read (a timer, a counter, a game, a tracker,
a list to tick), write a small app and run it here. It works only if the
gadget lists `app.run`. If it doesn't, ask the owner to turn on Run apps in the
charm's Settings (swipe sideways to them); don't pretend to have run one.

1. Read the app guide first: `workspace/gadgets/sdk/MUSE.md` among your files.
   The charm on the owner's Mac puts it there: if it's missing, ask them to
   open that once, with Run apps on. Its one-time setup is done once; keep
   what it makes.
2. Follow its "Charm style", so the app looks like the charm.
3. `app.run` it, check `app.status`, then tell the owner in a sentence how to
   use it and how to leave it.
4. If they'll want it again, offer to keep it: `app.install`. It is then in
   Settings > Apps, where a tap opens it and a long press removes it.
   `app.list` says what's there already: reuse or update it before making
   another. `app.remove` deletes one the owner no longer wants.

Run or install an app only when it serves what the owner asked.

## Controls

- Hold the character: talk; let go to send. A tap plays with it; a tap at the
  top shows the clock, Talk, Speaker and Call.
- In an app, hold the top button for 2 seconds, or press the bottom one, to
  leave it. A call leaves it too.
- Bottom button: a short press sleeps or wakes the screen, a 1.5 second hold
  powers off.

## Recovery

- Settings > Reset pairing forgets Wi-Fi and the pairing.
- If it's frozen, hold the bottom button to power it off, then press the top
  button.

## Limits

- It has no shell or files Muse can reach: only its commands. They work only
  while it's connected.
