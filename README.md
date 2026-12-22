<p align="center"><img src="docs/icon.svg" width="112" alt="App icon: an ear and a sound wave"></p>

# Oma: an old phone as a hearing amp

Turns a spare Android phone and wired headphones into a simple hearing amplifier for someone who is hard of hearing. The phone listens, makes voices clearer and louder, and plays them in the headphones.

- **Starts by itself** when headphones are plugged in and stops when they are unplugged.
- **One screen** with big buttons, in German or English, following the phone's language.
- **Makes voices clearer:** less rumble and steady noise, more of the range where s, f and t are, and near and far voices about equally loud.
- **Limits loud sounds**, such as clattering dishes.
- **Turns down the wearer's own voice** (OnePlus 6 only, see step 2).
- **Private:** the app has no internet permission and saves no sound in normal use.

<p align="center">
  <img src="docs/screen-en.png" width="240" alt="The app in English while it is listening">
  &nbsp;&nbsp;
  <img src="docs/screen-de.png" width="240" alt="The app in German while it is listening">
</p>

> [!WARNING]
> **This is a hobby project, not a medical device.** It is not fitted to anyone's hearing, and the real loudness at the ear has not been measured. It depends on the phone and headphones.
> - Always try it on yourself first, starting with the volume low.
> - Don't wear it while the phone is charging from a wall socket.
> - See a doctor about hearing loss. If it comes on suddenly or in one ear only, go right away.

## What you need

- **An Android phone** with Android 11 or newer and a 64-bit ARM processor. Only a OnePlus 6 with LineageOS 22.2 has been tested.
- **Wired headphones.** Bluetooth is too slow. For step 2 they need a **mic in the cable**.
- **A Mac or Linux computer** and a USB cable. Only the Mac has been tested.
- **[Android Studio](https://developer.android.com/studio)**. In its SDK Manager, install *Build-Tools*, an *SDK Platform* (35 or newer) and *NDK (Side by side)*. You also need a JDK, version 17 or newer.

## Set it up

On the phone, open **Settings > About phone** and tap **Build number** seven times. Then turn on **USB debugging** in **System > Developer options**, connect the cable and tap **Allow**.

```sh
git clone https://github.com/MaximilianMauroner/oma.git
cd oma
./setup.sh check      # shows what is set up and what is missing
./setup.sh install    # step 1
```

| Step | What it does | Needed? |
|---|---|---|
| **1.** `./setup.sh install` | Builds and installs the app | Yes. Try this first |
| **2.** `./setup.sh oneplus6` | Shortens the delay and lets the app use the cable mic to recognise the wearer's voice | OnePlus 6 with LineageOS only. Turn on **Rooted debugging** first |
| **3.** `./setup.sh dedicate` | Makes the phone a hearing amp only: opens the app after a restart, turns off all wireless and unneeded apps | Optional. Saves a lot of battery, but **the phone can't make calls** |

Steps 2 and 3 explain what they will change and ask first. `./setup.sh undo` puts it all back, using the state saved in `local/`. Keep that folder: it also holds the key you need to install updates.

## Use it

1. **Unplug the charger** and plug in the headphones. The screen says **Listening**.
2. Turn the volume down, put the headphones on, then turn it up slowly.
3. Put the phone **near the person who is talking**, and at least 20 cm further from the wearer's mouth than the cable mic. Closer to the voice helps more than turning up the volume.

The screen can be off while it listens.

| Problem | What to do |
|---|---|
| No sound | Check that the dot is green. If it's amber, push the plug in fully. If it's red, tap **Allow microphone** |
| Whistling | Turn it down and move the phone away from the headphones |
| The other person gets quieter | Tap **My own voice** so it says **normal** |
| The wearer hears themselves loudly | Do step 2, use headphones with a mic in the cable, and keep the phone further away |
| Echo | Do step 2 if you can. Other phones may simply have too much delay |
| Own voice is loud again after a LineageOS update | Run step 2 again |

## What to expect

Measured on one OnePlus 6:

| | |
|---|---|
| Delay from sound to ear | about 29 ms with step 2, about 52–60 ms without (the second figure is the phone's own estimate) |
| Battery, listening non-stop | about 40 hours after step 3, about 20 hours before; worked out from short measurements |

It can't pick out one voice among several, and a loud TV can confuse the own-voice detection. Across a room, voices get lost in the noise.

## How it works

```
phone mic ─► noise reduction ─► tone, compression, limiter ─► own voice down ─► headphones
     └──────► who is talking? ◄────── cable mic                     ▲
                    └────────────────────────────────────────────────┘
```

The cable mic hangs near the wearer's mouth, so it hears the wearer about 1 ms before the phone does. Other voices reach both mics at nearly the same time. The app compares the two and turns the sound down only while the wearer is talking.

| File | |
|---|---|
| [`cpp/settings.h`](cpp/settings.h) | Everything worth tuning, including tone per ear |
| [`cpp/dsp.h`](cpp/dsp.h) | Tone, compression and the hard volume limit |
| [`cpp/noise_cut.h`](cpp/noise_cut.h) | Noise reduction |
| [`cpp/cable_gate.h`](cpp/cable_gate.h) | Recognises the wearer's voice |
| [`cpp/engine.cpp`](cpp/engine.cpp) | Low-delay sound in and out |
| [`java/at/hearing/amp`](java/at/hearing/amp) | The screen and the background service |

After changing the sound, run `test/run.sh`. It needs no phone and checks, among other things, that the volume limit holds. **Don't raise `ceiling`** without measuring the loudness at the ear.

For tuning, `./setup.sh record` saves 12 seconds of sound to your computer. It only works over USB debugging. Tell the people in the room first.

## Licence

[MIT](LICENSE)
