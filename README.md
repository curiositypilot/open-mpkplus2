# OPEN MPK Plus II

**Open firmware for the Akai MPK mini Plus II.** A MIDI looper, a harmony engine and a playable screen, in the
keyboard you already own. It makes no sound itself: it plays your synths, DAW, sampler or modular over USB or the DIN
MIDI out. Akai's bootloader stays untouched: back to stock any time.

> **Built entirely on [OPEN MPK4](https://github.com/giusmarci/open-mpk4) by [Gius.Marci](https://github.com/giusmarci).**
> Every musical feature, the screen, the flasher and its safety gates are his work. This fork adds a board layer so
> the same firmware runs on the **MPK mini Plus II**: drivers for its 37-key keybed, pads, knobs, wheels and encoder,
> its flash layout, and a flasher that knows which board it is talking to. The Mini IV build stays byte-identical to
> upstream's. Upstream's LICENSE and NOTICE are unchanged.

[![Upstream OPEN MPK4](https://img.shields.io/badge/built%20on-OPEN%20MPK4-181717?logo=github&logoColor=white)](https://github.com/giusmarci/open-mpk4)
[![GitHub curiositypilot](https://img.shields.io/badge/GitHub-curiositypilot-181717?logo=github&logoColor=white)](https://github.com/curiositypilot)
[![License MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

> **Not affiliated with or endorsed by Akai Professional or inMusic.** MPK and MPK mini are trademarks of inMusic
> Brands, Inc., used here only to name the hardware. This is unofficial firmware: **use it at your own risk.**

![Boot](site/media/boot.gif)

## Status

**v2.1 runs on a real MPK mini Plus II** and passes the full hands-on check: keys, pads, pitch wheel, mod wheel,
knobs 1-8, encoder, buttons, screen and lights. **Tested on one unit only** (the author's), from commit `297cdcc`;
later commits are checked by the host tests, not yet on hardware. Every offline test, the emulated boots and the
flasher gates pass for both boards. Not done yet: the CV pitch, CV mod and GATE outputs are not driven.

**If something goes wrong:** unplug, hold **SHIFT + UNDO** while plugging in to reach update mode, then re-flash
Akai's stock 1.14 image (`python3 tools/mpk4_flash.py --board plus2 flash stock --write`). See [Safety](#safety).

**Next:** we are building firmware updates for more DAWless devices, so the same looper and harmony engine can run on
other hardware you already own.

## What it does

The same firmware as OPEN MPK4, on the Plus II's keys and pads:

| | |
|---|---|
| **Looper, 8 tracks** | Each track is an instrument: its own MIDI channel and output (USB, DIN or both). Record, overdub, undo every take. 8 patterns, switched on the loop, chained into a song. |
| **Harmony** | The keys play a scale, so nothing sounds wrong. The pads play its chords, or one of 53 styles, coloured by function. |
| **9 wheel effects** | Every track has its own mod-wheel effect: GLIDE, BLOOM, RISE, SHIMMER, SWELL, SPREAD, STRUM, DENSITY, STUTTER. SHIFT + wheel picks one. |
| **Step edit** | The pads are 8 steps; note, velocity, gate, probability, ratchet, accent. Polymeter up to 256 steps. |
| **Clock** | Internal or following USB clock, clock out on USB and DIN. With DIN synths it runs without a computer, powered from any USB power bank. |
| **Themes** | Seven screen themes, one dot-matrix type family, eased motion. |
| **Arp and effects** | Arpeggiator, octaver, shadow harmony, drift, echo, strum, trance gate, ratchet, per track. |

| Home | Track switch | Glide |
|---|---|---|
| ![Home](site/media/home.gif) | ![Track switch](site/media/track-switch.gif) | ![Glide](site/media/glide.gif) |
| **Wheel picker** | **Bloom** | **Stutter** |
| ![Wheel picker](site/media/wheel-picker.gif) | ![Bloom](site/media/bloom.gif) | ![Stutter](site/media/stutter.gif) |

Screens recorded by upstream on the Mini IV; the Plus II has the same screen.

## Safety

- **Akai's bootloader is never written.** Every image carries it byte for byte from your own stock image, checked by
  sha256 before anything is sent. The flasher refuses any image that fails a gate.
- **Board-locked packages.** A Plus II package will not flash onto a Mini IV, and the other way round.
- **Recovery is always there.** Unplug, hold **SHIFT + UNDO**, plug in: the screen shows "Upgrade" and the flasher
  works again.
- **Back to stock any time:** `python3 tools/mpk4_flash.py --board plus2 flash stock --write`.
- **Dry run first.** Without `--write` the flasher only checks the image and prints the plan.

## Install

You need Python 3.10+, `python3 -m pip install mido python-rtmidi hidapi`, and to build: the Arm GNU toolchain
(`arm-none-eabi-gcc`) and make.

```sh
git clone https://github.com/curiositypilot/open-mpkplus2.git && cd open-mpkplus2
```

1. **Stock image** (Akai's, never shipped here): take the `.bin` from Akai's own MPK mini Plus II 1.14 firmware
   updater, then `python3 tools/fetch_stock.py --board plus2 --from-file <that .bin>`. It is accepted only if its
   SHA-256 matches.
2. **Build and check offline:** `scripts/build-both.sh` (builds both boards, runs every test; no device is touched).
3. **Flash**, with the keyboard on Akai's firmware:

```sh
python3 tools/mpk4_flash.py --board plus2 flash firmware/build-plus2/openmpk-plus2_app_package.bin          # dry run: must say "image OK"
python3 tools/mpk4_flash.py --board plus2 flash firmware/build-plus2/openmpk-plus2_app_package.bin --write
```

The flasher puts the keyboard into update mode by itself. On macOS, click **Allow** if it asks "Allow accessory to
connect?". First flash, recovery and the probe walk-through: [docs/plus2-tuning.md](docs/plus2-tuning.md). The
[manual](docs/MANUAL.md) covers playing it.

## Docs

- [Plus II guide](docs/plus2-tuning.md): recovery, first flash, probe mode, tuning
- [Plus II hardware map](docs/hardware/plus2-hardware-map.md): pins and layout read from Akai's stock image
- [Manual](docs/MANUAL.md): every control, screen and setting
- [Architecture](docs/ARCHITECTURE.md): flash layout, firmware and tools
- [Update protocol](docs/hardware/update-protocol.md) and [Mini IV hardware map](docs/hardware/hardware-map.md)
- [Changelog](CHANGELOG.md)

## Credits

OPEN MPK4 is made by [@gius.marci](https://instagram.com/gius.marci) · GitHub [giusmarci](https://github.com/giusmarci) ·
Reverbose [giusmarci](https://reverbose.com/u/giusmarci). Go star [the original](https://github.com/giusmarci/open-mpk4).
Plus II port by [curiositypilot](https://github.com/curiositypilot).
Built on [TinyUSB](https://github.com/hathach/tinyusb), the
[Artery AT32F402/405 firmware library](https://github.com/ArteryTek/AT32F402_405_Firmware_Library) and Arm CMSIS.

## License

MIT ([LICENSE](LICENSE)). Third-party code keeps its own license ([NOTICE](NOTICE)): Artery's chip library is licensed by Artery for use with Artery microcontrollers, which is what this firmware runs on.

Not affiliated with or endorsed by Akai Professional or inMusic Brands, Inc. MPK is their trademark, used only to name
the hardware. Use at your own risk.
