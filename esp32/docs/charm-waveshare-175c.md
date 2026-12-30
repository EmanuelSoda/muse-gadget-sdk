# The charm on the Waveshare ESP32-S3-Touch-AMOLED-1.75C

The charm home (`esp32/components/muse/muse_charm.h`) on Waveshare's round 1.75C, SKU 33691 with a battery or 33692
without: your own Muse's character fills the screen, moving, and a tap at the top brings the clock, Talk, Speaker and Call.
It answers a tap on it and a shake, and the pink heart beside the controls opens its care page: Feed, Play and Nap.
A tap on the clock or the gear beside the date opens Settings, and so does a swipe to the left; a swipe to the right goes back.

> [!WARNING]
> **Not yet run on a real board.** The firmware builds and the screens are tested in the simulator at the board's
> 466 × 466. Speed, memory in use, sound, touch, battery life and calls have to be checked on the hardware.

## Install

Set up ESP-IDF v6.0.3 and put your SDK token in its own file, as in [the ESP32 README](../README.md) (Build). Never
paste the token anywhere else. An image built with it holds it, so don't share the image. Then, in `esp32/`, with the
board on USB:

```sh
MUSE_CHARM=1 tools/muse/board.sh build s3-gadget
MUSE_CHARM=1 tools/muse/board.sh flash s3-gadget
```

The first time, before `flash`, erase the board: Waveshare's demo or another Muse image leaves data where the charm keeps
its files, and the animations then never install. It removes all that was on the board, that firmware included:

```sh
python -m esptool --chip esp32s3 -p PORT erase-flash
```

The charm has its own partition table (`partitions_charm.csv`, 5 MB for the firmware). Later flashes keep what is there.

Pair it in the Muse app as any gadget. Your character's picture comes by itself a little after the first connection.

### Its animations

The app's videos are too large for the board to decode, so a computer makes small ones from them. With
[the charm on your Mac](../../mac/README.md) open and signed in to the same Muse, this happens by itself: the Mac
saves them among your own Muse's files (`workspace/devices/charm/`), and the board, which looks there
once a minute while it's awake, installs them over its own connection. After you change your character, that is a few
minutes in all: Muse makes the new videos after the new picture. If they're too large together, the
board goes without the cheer and the game first, then the working one, then the waking one.

With the Mac's charm closed, the board keeps to the new picture, which breathes, looks around and moves with the
voice, and gets the animations when the charm is next open.

Without the Mac's charm, install them over USB, again after each change of character. (Where the Mac saved its own for
the same picture, the board goes back to those.) They come through the board's own
connection to your Muse: no token is copied to the computer, and the videos are deleted from it afterwards. With the
board paired, online and on USB (`tools/muse/ports.py` lists its port):

```sh
python3 -m pip install imageio-ffmpeg     # unless you have ffmpeg
python3 tools/muse/avatar_clips.py charm --port /dev/cu.usbmodemXXXX
```

## Wi-Fi without the app or a cable

Settings > Wi-Fi offers a setup from a phone's camera and browser: [wifi-portal.md](wifi-portal.md).

A note you said while the network was away is kept and sent when it's back, up to two of them: a restart loses them,
and a third takes the oldest one's place.

## Light, dark and turned

Settings > Appearance has dark, light (warm paper in place of black), and Day and night: light from 7 to 19. Dark is the
start, and spends the least battery: on this panel black pixels are off.

Settings > Display > Orientation starts at Auto: held any way up, the picture turns upright, and Talk moves to stay
beside the top button's new place. It holds still while you touch it, talk, or read a reply. The four fixed angles leave
the sensor out of it. If upright is wrong, hold the charm as you like it for a second and tap Set upright.

## Buttons

| | |
|---|---|
| Top | hold to talk; in a call, press to hang up |
| Bottom, short press | sleep or wake |
| Bottom, 1.5 s | power off |
| Bottom, twice | Bluetooth setup |

In an app, holding the top button for 2 seconds or a short press of the bottom one leaves it.

## Answer cards and apps

Muse shows an answer on the screen with `display.card` (weather, a price, an agenda), in every charm build. For apps
that Muse writes, build with them:

```sh
MUSE_APPS=1 MUSE_CHARM=1 tools/muse/board.sh build s3-gadget
```

then turn on Run apps in Settings. The image takes 4 MB of its 5 MB slot. An app gets up to 2 MB of PSRAM, beyond 1 MB
kept for the rest. The character's animations need 1.4 MB, so they stop while an app is open and come back after it.
Muse reads how to make apps from a guide that the [Mac's charm](../../mac/README.md) saves among its files; without it,
send Muse `components/muse_apps/sdk/MUSE.md`.

## What differs from the charm on a Mac

- **Animations** are 240 px at 12 pictures a second, drawn at 400 px: softer and less fluid than the Mac's 400 px at
  24. `--fps` and `--edge` change them.
- **While you talk and while Muse answers** the last picture moves with the voice in place of a video: the board
  leaves its processor to the sound then, and in calls.
- **Typing**: the board has no keyboard.

Spoken replies and calls are as on the Mac. Over Wi-Fi the board needs no phone: with the speaker on, it plays each
reply in your Muse's voice, and Call (held a moment) calls your Muse itself. The microphone is shut while Muse talks in a
call, on both: there is no echo cancellation measured for this board ([software-aec.md](software-aec.md)). A tap in
a call brings the controls, End call among them. When the board can't reach your Muse over Wi-Fi, Call goes through the
Muse app on a phone nearby, over Bluetooth. Talk goes through that app whenever it is connected with push-to-talk on:
the reply is then the app's to speak.

`mac/run.sh --as-device` shows the charm on a Mac with the board's animations.

## Limits

- **If memory runs short**, the animations stop and the picture moves by itself instead. Playing needs about 1.4 MB of
  free PSRAM with a 384 KB pack at 240 px (the pack, the decoder and its pictures, and 512 KB kept for the rest), and
  56 KB of internal RAM. How much this board has left is not known yet. `avatar.motion` on the USB console says what is
  free and playing; `avatar_clips.py charm --edge 192 --max-kb 256` needs about 1.1 MB.

## To check on the first board

1. It starts, pairs, and shows the character. `face?` on the console: `src=avatar`, `last=` without an error.
2. The animations arrive by themselves with the Mac's charm open; `avatar.motion` says the pictures played and
   skipped.
3. Talk by the top button and on the screen, a long reply spoken aloud, then a call with no phone near, and one through
   the phone. In a call, the console's free internal memory: Wi-Fi, Bluetooth and the call share it.
4. Ask for the weather: the card shows, the character under it. With Run apps on, run an app twice: `app.status` says
   the memory it got, and `avatar.motion` that the animations came back.
5. Upright with both buttons on the right, then turned to each side: the picture follows, a tap lands where it's drawn,
   and Talk is beside the top button. In the light look, the
   animations' speed: each picture's black edge is made paper as it plays, which the board does itself.
6. An hour on battery with the screen on, and a night asleep.
