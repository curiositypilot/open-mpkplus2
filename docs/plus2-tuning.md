# MPK mini Plus II: recovery, first flash and tuning

This page is for the Plus II port only (`--board plus2`, `make BOARD=plus2`). The Mini IV is not affected by anything
here.

**Status: built and tested on a computer only. Nothing in this port has run on a Plus II yet.** The pin map comes from
reading Akai's stock 1.14 image (`docs/hardware/plus2-hardware-map.md`); every entry marked GUESS there is unproven.
Both Plus II images do boot in an emulator (`tools/fw_smoke.py --board plus2`, and `--probe` for the probe image)
against a model of the unit built from that same map, with every flash access trapped. That shows the firmware does
what the map says and writes nowhere outside its own storage. It cannot show that the map is right.
Two things were checked by hand on a real unit running stock 1.14 (2026-12-19): the recovery combo below, and the
notes the keys and pads send.

## 1. Emergency recovery (read this first)

**Unplug the unit. Hold SHIFT + UNDO. Plug USB in while holding them.**

The screen shows:

```
AKAI Professional
MPK mini Plus II
Upgrade
v01.14
```

That is Akai's own bootloader in update mode. It runs before any firmware and this project never writes to it, so the
combo works whatever is installed, including an image that does not start. To leave update mode without flashing,
unplug.

From update mode, put Akai's firmware back:

```
python3 tools/mpk4_flash.py --board plus2 probe                # must print: bootloader 01.14 (or the installed version)
python3 tools/mpk4_flash.py --board plus2 flash stock --write  # asks once, then erases and writes Akai's image
```

Akai's own updater for the Plus II does the same job and is the second way back.

Two facts the tools rely on:

- In update mode the unit keeps the USB ID it has in normal use: `09E8:0003`, bcdDevice 1.14. The USB ID therefore
  says nothing about the mode. The flasher asks the unit with the HID command `C4` and takes only the reply `F4` for
  the bootloader. Any other reply, or none, and it writes nothing.
- Going by the stock image, a software reset also lands in update mode, and so does a crash of this firmware (every
  fault handler resets). A unit that shows "Upgrade" after a flash has not been harmed: flash again, or flash stock.

What would actually brick a unit is damage to the bootloader region (`0x0000–0xCFFF`). `mkimage.py` copies that region
from your own stock image byte for byte, and the flasher refuses any image where it differs from Akai's. The
bootloader itself only accepts writes from `0x7000` up.

## 2. Before the first flash

Do these in order. Stop at the first step that does not give the result written here.

1. **Save your presets.** Use Akai's MPK mini Plus II Program Editor and save every program you care about to files.
   `tools/mpk4_backup.py` speaks the Mini IV's program format only and does not see a Plus II. Flashing erases the
   presets in the unit. The bootloader keeps the unit's own header in the settings page.
2. **Get the stock image** (it is Akai's and is not shipped here). Take the `.bin` out of Akai's own Plus II firmware
   updater, version 1.14, then:
   ```
   python3 tools/fetch_stock.py --board plus2 --from-file AD43_..._Y1-14_....bin
   ```
   It is accepted only if its SHA-256 is the pinned one, and is stored as `MPKminiPlusII_v1.14_stock.bin`.
3. **Build and check everything offline** (no unit needed, nothing is sent anywhere):
   ```
   scripts/build-both.sh
   ```
   It must end with `ALL DONE`. With `pip install unicorn` it also boots each image in an emulator; do that before a
   first flash, and check that the three `emulated boot` steps are in the output and not skipped.
4. **Dry run.** Prints the write plan, sends nothing:
   ```
   python3 tools/mpk4_flash.py --board plus2 flash stock
   ```
5. **Enter update mode by hand** with SHIFT + UNDO (section 1), then ask the unit which mode it is in. This reads
   only:
   ```
   python3 tools/mpk4_flash.py --board plus2 probe
   ```
   Expected: `bootloader 01.14`. If it prints anything else, stop: the flasher's picture of this bootloader is wrong
   and nothing should be written.
6. **Restore test: flash Akai's own image over itself.** This proves the way back before anything of ours is on the
   unit.
   ```
   python3 tools/mpk4_flash.py --board plus2 flash stock --write
   ```
   Replug. The unit must start Akai's firmware as before. Load a preset back with Akai's editor.

For the first flashes, enter update mode by hand as in step 5. `flash --write` can also send the unit there itself
(SysEx `F0 47 00 03 74 00 00 F7`), but whether the stock Plus II app answers the flasher's question the way the Mini
IV's does is not known yet. If it does not, the flasher stops and asks for the combo; it writes nothing.

## 3. First image: the probe image

The first image to flash is not the looper. It is the probe image: the board layer plus a loop that sends what the
hardware reads. It does not decode keys, does not write to flash, and drives no CV or gate.

```
cd firmware && make BOARD=plus2 PROBE=always && cd ..
python3 tools/mpk4_flash.py --board plus2 flash firmware/build-plus2-probe/openmpk-plus2-probe_app_package.bin          # dry run
python3 tools/mpk4_flash.py --board plus2 flash firmware/build-plus2-probe/openmpk-plus2-probe_app_package.bin --write  # in update mode
```

Replug. What to expect, and what each outcome means:

| You see | Meaning | Do |
|---|---|---|
| Screen says `PROBE`, a MIDI port `OPEN MPK P2` appears | clock, USB and the screen wiring are right | go on to section 4 |
| Port appears, screen dark or garbled | USB is right, the screen pins or its init are not | section 4 still works: the data comes over USB |
| "Upgrade" screen | the image crashed and reset into the bootloader | flash stock, report what `probe` prints |
| Nothing: no screen, no port | the image hangs before USB | SHIFT + UNDO, flash stock |

The probe image runs without the watchdog, so a hang shows as a frozen screen or a silent port and not as a reset
loop. Unplug to leave, as always.

All LEDs should stay off in probe mode until you light one from the computer. If they are all lit instead, the
LED polarity guess is wrong: harmless, write it down.

## 4. Probe walk-through

```
pip install mido python-rtmidi
python3 tools/plus2_probe.py walk --log run.jsonl
```

It asks for one thing at a time and writes `plus2-probe-report.json`:

1. hands off for three seconds (what is noisy or stuck at rest)
2. all 37 keys, lowest to highest
3. the 8 pads, pad 1 to pad 8
4. pad 1 pressed slowly harder
5. the 8 knobs, each fully left then fully right
6. pitch wheel, then mod wheel
7. every button, then their names typed in the order pressed
8. encoder: four clicks right, then a push
9. sustain pedal, if one is plugged in

A step that does not see what it expects says so and offers to repeat. `s` skips a step.

Other commands: `listen` prints everything decoded as it arrives; `led N LEVEL` lights one LED (N 0–64, level 0–32)
so you can write down which LED each number is; `report run.jsonl` redoes the analysis from the log.

Leave probe mode by unplugging. The full firmware can also enter it without a reflash: hold any key or button while
plugging in (not SHIFT + UNDO together: that is the bootloader's), or `python3 tools/plus2_probe.py enter`.

Reference from a stock unit (1.14): the 37 keys send notes 48–84 on channel 1, lowest key first (velocities seen:
8–101). The 8 pads of bank A send notes 36–43 on channel 10. The host tests hold this firmware to the same notes
(with KEY MAP set to CHROMATIC). One difference is by design: this firmware sends pad notes on the track's channel
(channel 1 out of the box), as upstream does, where stock uses channel 10.

## 5. From the report to the drivers

| Report step | What it settles | Where it goes |
|---|---|---|
| `keys.mx_key`, `keys.first_contact` | which matrix position each key is on; which contact closes first | `MX_KEY()` in `firmware/src/board_plus2.h`; contact order in `firmware/src/inputs.c` |
| `keys.travel_us` | fastest and slowest key travel, for the velocity curve | `VEL_T` / `VEL_V` in `firmware/src/inputs.c` |
| `pads.pads[].ch/mux` | the analog slot of each panel pad | `PAD_SLOT` in `firmware/src/board.c` (slot = channel × 4 + mux) |
| `pads.pads[].rest/max`, `pad_pressure` | pad rest level, hit peak, pressure range | `PAD_ON_TH` / `PAD_OFF_TH` in `firmware/src/inputs.c` |
| `knobs.controls[]` | the mux position and direction of each knob | `KNOB_A_MUX` / `KNOB_B_MUX` in `firmware/src/board.c` |
| `pitch`, `mod` | wheel channel, centre, range, direction | `wheel_raw()` in `firmware/src/board.c`; centre and dead zone in `firmware/src/inputs.c` |
| `buttons.buttons[]` | the matrix index of each named button | the button enum in `firmware/src/inputs.h` (today it carries the stock-image guesses) |
| `encoder.count_change` | +4 = right counts up as it should, −4 = swap A and B | `ENC_AB_RAW()` in `firmware/src/board_plus2.h` |
| `pedal.pressed_level` | 0 = pedal closes to ground when pressed | pedal polarity in `firmware/src/inputs.c` |
| your notes from `led N LEVEL` | which chain bit is which LED, and the pad colours | `PAD_LEDS`, `BTN_LEDS` in `firmware/src/board.c` |

After the tables are corrected: `scripts/build-both.sh`, flash `firmware/build-plus2/openmpk-plus2_app_package.bin`
the same way, and test every control.

## 6. Not done yet

- CV pitch, CV mod and GATE out are not driven. The gate pin is held off and the DAC is left idle. Needs a
  multimeter and its own driver.
- Pad pressure (aftertouch) is read but not tuned.
- Everything in section 12 of `docs/hardware/plus2-hardware-map.md`.
