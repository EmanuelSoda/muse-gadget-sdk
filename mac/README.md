# The charm on a Mac

<p align="center">
  <img src="../.github/images/charm/charm.webp" width="280" alt="The charm: its character alone, then the clock and controls after a tap, listening, working and answering">
</p>

A round charm for your own Muse, in a window on your Mac: the
[M5Stack StopWatch](../esp32/devices/README.md) firmware's charm home, run in the
simulator. Hold the character to talk, and the answer is spoken and shown. You
can also call your Muse.

**It shows your own Muse, not someone else's.** Once connected, it downloads your
character's picture and animations from your Muse account, and follows the look
you pick in the Muse app. These pictures, and the demo, show
Meta's default Muse character instead.

![Five screens: home, after a tap, listening, answering, in a call](../.github/images/charm/screens.png)

<p align="center"><sub>
  The character in these pictures is Jollybot, the SDK's default Muse avatar. Copyright (c) Meta Platforms, Inc. and
  affiliates; <a href="../esp32/avatar">it</a> isn't covered by this repository's Apache License.
</sub></p>

This is a community project on Meta's Muse Gadget SDK, not a Meta product.

## Try it without an account

```sh
git clone https://github.com/EmanuelSoda/muse-gadget-sdk.git
```

```sh
muse-gadget-sdk/mac/run.sh --demo
```

It opens the window with the SDK's default character and a pretend answer; nothing
is sent anywhere. `--face picture.png` shows a character of your own: a picture
with a plain or transparent background works best.

You need a Mac with Python 3.9 or later and Apple's command line tools
(`xcode-select --install`). The first run installs everything else inside this
folder, in `mac/build` and `esp32/simulator/build`, and takes a few minutes.

## Connect your Muse

You need the Muse app on your phone, and your own SDK token from
[gadgets.muse.ai](https://gadgets.muse.ai/settings/sdk-tokens). A token is a
password: never put it in a file here, an issue or a screenshot.

```sh
muse-gadget-sdk/mac/run.sh
```

Run it from Terminal. The first run asks for the SDK token (hidden as you paste
it), then opens pairing for 10 minutes and prints the steps for the phone.
macOS asks to let Charm preview use Bluetooth, and later the terminal app the
microphone.

| Do this | For |
|---|---|
| Hold Space, or the character | Talking; let go to send |
| Click the character | A pat; on its body, a tickle; six quick ones make it dizzy |
| Press K, or shake the window by its title bar | Shaking the charm |
| Click the top of the screen | The clock, Talk, Speaker and Call, for a few seconds |
| Click the clock or the gear there, or drag Home to the left | Settings; drag right to go back |
| Click the pink heart there | Looking after it: Feed, Play and Nap, around its three needs |
| Hold the green Call button | A live call; End call finishes it |
| Press R | Turning the charm a quarter, as you would in your hand: the picture stays upright |
| Settings > Appearance | Dark, light, or light by day and dark at night |
| Type in the terminal | Sending a message as text |
| Esc | Quitting |

Change your character's look in the Muse app and it changes here too, within
about half a minute. Muse makes the videos of a new look after its picture, so
for a minute or two the picture moves by itself.

Food, fun and rest run down over the day. Below a quarter, the charm shows what it
would like beside its head; click that to open the same page. Nothing bad happens
if you leave it. A click wakes it from a nap, and so does talking to it.

When Muse can't be reached the screen says "Muse is away": open the Muse app on
your phone to wake it.

For a [charm on a real board](../esp32/docs/charm-waveshare-175c.md), the Mac also
makes small copies of the animations and saves them among your own Muse's files
(two files in `workspace/devices/charm/`, at most 384 KB each). The board fetches them
from there. They stay in your own Muse's files, and a new look replaces them.

To see it as that board shows it, before you have one, add `--as-device`: animations
of 240 px at 12 pictures a second, none while Muse speaks, and no typing. Talk,
spoken replies and calls work alike on both. It doesn't imitate the board's own
speed, memory or sound.

```sh
muse-gadget-sdk/mac/run.sh --as-device
```

Messages go to your main Muse chat. Muse gets no commands on the Mac: this
gadget registers only its usage guide, so Muse can't run anything or read files
here.

The pairing and the token are kept in `~/Library/Application Support/Muse Charm`,
readable only by you, never in this folder. `mac/run.sh --forget` removes them;
remove the device in the Muse app too. Your character's last
picture and videos stay in that folder too, so the charm opens with them even
while your Muse is asleep; `--forget` deletes them. A log of
the connection's steps, without the token or anything said, is in
`~/Library/Logs/Muse Charm.log`.

## How it works

`charm.py` pairs the Mac with the Muse app the way the
[Linux client](../linux/README.md) does, over the Mac's own Bluetooth
(`ble_peripheral.swift`), and drives the simulator's window. The screens are the
firmware's, in `esp32/components/muse/muse_charm.c` and `muse_home.c`.

## Limits

- macOS leaves 8 characters for the name beside the service id, so the Mac
  advertises as `MG-XXXXX`; the apps list gadgets by that prefix too. It can't
  advertise the manufacturer data other gadgets send, and the phone may show
  the Mac's own name.
- In a call the microphone is shut while Muse talks, so its voice isn't heard as
  yours: wait for it to finish. A call ends after a minute without speech, or
  after 30 minutes. It has no video.
- On the StopWatch itself the character is the still picture, leaning and
  bobbing: the animations play only on the Mac for now.

## Tests

```sh
mac/build/venv/bin/python3 -m pip install pytest
mac/build/venv/bin/python3 -m pytest mac/tests
```
