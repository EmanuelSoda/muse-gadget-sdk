# The charm on a Mac

Opens the simulator's charm window as a gadget of your own Muse, so you can
talk to it before flashing a board. `charm.py` pairs the Mac with the Muse app
the way the [Linux client](../linux/README.md) does, over the Mac's own
Bluetooth, and shows your Muse's picture, hears you while you hold Talk, and
plays the answer.

Muse gets no commands on the Mac: this gadget registers only its usage guide,
so Muse can't run anything or read files here.

## What you need

- macOS with Xcode's command line tools, CMake and Ninja.
- Python 3.9 or later with `cryptography`, `Pillow` and the packages in
  `linux/src/musegadget/data/requirements.lock`.
- An SDK token from [gadgets.muse.ai](https://gadgets.muse.ai/settings/sdk-tokens)
  and the Muse app on your phone.

## Run it

```sh
mac/run.sh
```

Run it from Terminal. The first run asks for the SDK token (hidden as you paste
it), then opens pairing for 10 minutes and prints the steps for the phone.
macOS asks to let Charm preview use Bluetooth, and later the terminal app the
microphone.

In the window, hold Space or the character to talk. Hold the green Call button
for a live call, and press End call to finish; calls need `sounddevice`
(`pip install "sounddevice>=0.5,<1"`). Text typed in the terminal
is sent as a message. Messages go to your main Muse chat.

The pairing and the token are kept in `~/Library/Application Support/Muse Charm`,
readable only by you. `mac/run.sh --forget` removes them; remove the device in
the Muse app too.

## Limits

- macOS leaves 8 characters for the name beside the service id, so the Mac
  advertises as `MG-XXXXX`; the apps list gadgets by that prefix too. It can't
  advertise the manufacturer data other gadgets send, and the phone may show
  the Mac's own name.
- In a call the microphone is shut while Muse talks, so its voice isn't heard as
  yours: wait for it to finish. A call ends after a minute without speech, or
  after 30 minutes. It has no video.

## Tests

```sh
python3 -m pytest mac/tests
```
