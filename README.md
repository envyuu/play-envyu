# play-envyu

[![More play in your Play: open the interactive guide and browser patcher](docs/img/banner.png)](https://envyuu.github.io/play-envyu/)

<p align="center"><b><a href="https://envyuu.github.io/play-envyu/">▶ Try every feature in your browser and patch your firmware</a></b> · <a href="https://youtu.be/hK6E5LrEFAU">Watch the 3-minute video</a></p>

> **Latest: 0.3.0-beta** (2026-12-21): envyu DS drum synth, 8 LFOs, Fixed sample tracks, Granular, Norns Mode. See the [changelog](CHANGELOG.md).

Unofficial, community-made extensions for the Polyend Play. This repository contains no Polyend firmware: you download the official firmware yourself, and a small script applies the mod to it on your computer.

> **Beta, at your own risk.** Flashing modified firmware can make your device unusable and may affect your warranty. So far it has been tested on one single Rev A device, and testing of this build is still in progress. It is not affiliated with or endorsed by Polyend. "Polyend" and "Play" are used only to say which hardware this is for.

**Website with interactive demos and a browser patcher: https://envyuu.github.io/play-envyu/**

<a href="https://youtu.be/hK6E5LrEFAU"><img src="docs/img/video03.jpg" width="480" alt="Video: overview of envyu 0.3 for the Polyend Play (opens YouTube)"></a>

## What it adds

**New in 0.3**

- **envyu DS drum synth:** drums synthesized live in 8 models (Kick, Kick 2, Snare, Snare 2, Hat, Clap, Cowbell, Tom). Copy the free DS kit to your SD card ([over USB from the website](https://envyuu.github.io/play-envyu/#kit) or as a [zip](https://github.com/envyuu/play-envyu/releases/download/v0.3.0-beta/envyu-DS-Kit.zip)) and load a *DS* sound like any sample. In *View* every sound parameter sits on the knobs. Mutate, undo, and save your own sounds into your own pack, sorted by type and loadable into any project. Changes are saved with the song by themselves. *Samples > Load My DS Sounds* and *Delete Unused DS Kit* keep the pool tidy. Kick, snare and hat models are derived from [Mutable Instruments Plaits](https://github.com/pichenettes/eurorack) (MIT), see [`fw/NOTICE_DS.md`](fw/NOTICE_DS.md).
- **8 LFOs:** hold <kbd>Shift</kbd> and turn a knob to modulate that parameter (Volume, Cutoff, Resonance, Overdrive, Bit Depth, Note, Microtune). Seven shapes, free or tempo-synced rate, restart on Play, bipolar or unipolar. The LFO page sits behind *Master FX* (<kbd>Shift</kbd> + <kbd>View</kbd>, then the lower left button) and shows the live curve and every depth as a moving bar. LFOs can be copied, and one LFO can modulate another one's rate. *Multi LFO* in the *envyu* menu decides which LFO is used when several tracks are selected; *Last LFO* uses the LFO picked last on the LFO page everywhere.
- **Fixed engine:** one sample per track. Change the sample on any step and all steps follow; new steps get it too.
- **Granular engine:** its own page in View (one knob, one parameter; tabs CLOUD and SOUND), grains drawn as dots. Density in grains per second, Jitter, Shape, Direction and a Length that lets the scan run across steps. Steps set position and note; sound settings apply to the whole track, and a held step can lock its own sound values. The sample loops seamlessly. Shift + turn a field to modulate it.
- **A new look for the knob pages** of audio tracks: each knob pair shows both parameters with a large value and a picture of what it does (stereo position, filter curve, room, echoes, waveform). Options are lists; Tempo, Master Volume, Track Length and Randomize use the same style.
- **Filter types per track:** Classic 12dB, Steep 24dB, Ladder, Band / Notch, MS-20 and Vowel, chosen with the encoder on the filter page.
- **Main menu in tabs:** Menu, Engines, USB and envyu, switched with the two buttons left of the display.
- **Norns Mode** (menu *envyu*): use the Play as grid and knobs for monome norns, with the mod [play-norns](https://github.com/envyuu/play-norns) on the norns.
- **Fix:** USB after a cold start.

**From 0.2**

- **Beat Slicer:** set a sample track to *Slicer* and its sample is cut into 4 to 32 slices, on an even grid or at the detected beats. The pads play the slices, steps choose them. Grid width, offset and beat sensitivity are adjustable, single slice starts can be moved by hand (hold a slice pad and turn *Sample Start*), and each step can shift its slice start a little (hold the step and turn *Sample Start*).
- **Waveform view** for sample tracks: start, end, attack and decay are drawn over the sample while you turn the knobs, also while browsing samples.
- **Tap tempo** in the menu: touch the tempo knob in rhythm; the tempo is set from the sixth tap on and stays steady.
- **Recording of incoming USB audio** with *Wait For Signal* and *Pause On Silence*, a REC display with level meter, and a clear message when the USB mode does not allow recording.
- **Randomize:** Swap Steps, Scatter Steps, Thin Out (with a visible preview on the pads), Melodic Walk, Accent, Call & Response, Humanize, Octave Jump, Note Length, for MIDI and sample tracks.
- **Perform:** the track selection survives switching between Perform and the pattern view (menu *Keep Selection*), and the mute pads flash on every step in the colour of the track's engine.
- **Color Mode** for red-green and blue-yellow colour blindness.
- **Audio In** page: delay and reverb send for the USB input.
- **Fix: USB audio on Windows.** 0.1 was not detected as an audio device on Windows. 0.2 uses the built-in Windows driver (seen working on Windows 11, stereo input); 0.2.1 adds Stereo as default and a dedicated *Stereo+Multi (Win)* mode. If it doesn't show up on your machine, see [Troubleshooting](https://envyuu.github.io/play-envyu/#help-windows) and report it in [issue #2](https://github.com/envyuu/play-envyu/issues/2).
- **Safety net:** the mod checks itself at every start and falls back to stock behaviour if its code is damaged (see below).

**From 0.1**

- **MIDI effects** including arpeggiator and echo, per selected track
- **USB audio:** stereo and multitrack output, and input from the computer
- **Randomize:** Note In Scale
- **USB file transfer** and firmware upload from a computer

## Supported devices

| Device | Status |
|---|---|
| Play, Rev A (Kinetis K66), firmware 1.6.0 | Target device, tested on one device, testing in progress |
| Play, Rev B (i.MX RT) | The Rev B part of the file stays stock, untested |
| Play+ | Not supported |

## Install

**Easiest:** use the [website](https://envyuu.github.io/play-envyu/#install). Choose the official firmware, and the page patches it in your browser (nothing is uploaded). Then either download the file for the SD card, or, if the mod is already installed (0.1 or later), **update over USB right from the page** in Chrome, Edge or Opera on a computer.

**Command line:** you need Python 3 and the official firmware 1.6.0 from Polyend's downloads page.

```
python3 patcher/play_patch.py PolyendPlay_v1.6.0.ppf -o PolyendPlay_v1.6.0_mod.ppf
```

The script refuses any input other than the exact stock file, and it only writes a result that matches the tested build byte for byte.

1. Back up your whole SD card.
2. Copy the new `.ppf` into the card's `Firmware` folder. Keep few files there: a device with 31 `.ppf` files stopped at "Preparing".
3. Install it from the device's firmware update menu.
4. **Leave it on for about a minute and a half after the first start.** It first looks like the original firmware; after about 20 seconds it installs the second part of the mod from the same `.ppf` on the card and restarts by itself. Then switch it off and on once to confirm a cold start works.
5. For the drum synth, copy the DS kit: [over USB from the website](https://envyuu.github.io/play-envyu/#kit), or unzip [envyu-DS-Kit.zip](https://github.com/envyuu/play-envyu/releases/download/v0.3.0-beta/envyu-DS-Kit.zip) and copy its folder `0_envyu DS` into `Sample Packs` on the card.

## Safety net

At every start, a small block at the beginning of the mod checks a CRC-32 over the mod's whole code. If only the second part is missing or damaged, the device starts like stock firmware and installs that part again from the `.ppf` on the card. If the check fails otherwise, for example because a firmware update stopped halfway, every patched place in the stock code jumps back to the stock routine instead of into the mod, and the effect names and the USB descriptor get their stock contents. The device then behaves like stock firmware, and you can install a working file from the update menu. Only if that first block itself is damaged does the device not start; then use the emergency flash described below.

## Going back

Put only the original `PolyendPlay_v1.6.0.ppf` in `/Firmware` and install it from the update menu. If the device hangs, a short press of the reset button while it runs started the emergency flash on our test device. Keep a copy of the original firmware on your computer.

## Building from source

You need `arm-none-eabi-gcc`, Python 3 and your own stock firmware at `stock/PolyendPlay_v1.6.0.ppf`.

```
python3 tools/hex2bin.py stock/PolyendPlay_v1.6.0.ppf stock/firmware.bin
pip install unicorn numpy pillow     # for the emulator tests, ideally in a venv
UNICORN_PY=path/to/venv/bin/python fw/test_all.sh
tools/release.sh VERSION             # builds and writes manifests/latest.json
python3 tools/test_patchers.py stock/PolyendPlay_v1.6.0.ppf manifests/latest.json fw/PolyendPlay_v1.6.0_mod.ppf   # Python and browser patcher == build
python3 tools/check_clean.py stock/firmware.bin
```

The 32-bit host tests run in a container on macOS (`tools/docker32/Dockerfile`, image `play-test32`). `stock/` is ignored by git. Never commit firmware files, decompiler output or SD card contents. Code comments are still mostly German.

## How it works

The mod's compiled code is appended directly behind the stock image at `0xB069C`. Small patches at 137 places in the stock image redirect to it. Every jump into the mod goes through a short gate in the first block (the "safety net" above), which decides between the mod and the stock routine. The update menu accepts no code above `0xC3000`, so most features travel as a second part at the end of the same `.ppf`, in lines the update menu ignores. After the first start, the mod checks that part, writes it to the flash above `0xC3000` and restarts. The file `manifests/latest.json` holds both parts and the replacement bytes.

## Credits and license

The code is MIT licensed, see [LICENSE](LICENSE). The license covers this project's own code only, not Polyend's firmware. The reverse engineering and much of the code were done with heavy use of AI assistance and tested on real hardware by the maintainer.

There is no support promise. Bug reports are welcome and handled when time allows.

## Support

If this mod is useful to you, you can support my work on [Ko-fi](https://ko-fi.com/envyu). It stays free either way.
