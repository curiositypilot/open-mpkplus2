# MPK mini Plus II: recovery, first flash and tuning

This page is for the Plus II port only (`--board plus2`, `make BOARD=plus2`). The Mini IV is not affected by anything
here.

**Status: v2.1, tuned from probe run `20261219-223831` on MB's unit (section 6; v2.1 images in section 7).** v1
booted on the unit, showed the probe screen and streamed; v2 is the first build whose control map comes from
measurements; v2.1 adds the mod wheel's bottom dead zone and the pad replay tests. The pin map comes from
reading Akai's stock 1.14 image (`docs/hardware/plus2-hardware-map.md`); entries marked [P] there were measured on the
unit, entries still marked GUESS are unproven.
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
| `pads.pads[].ch/mux` | the analog slot of each panel pad (each pad reads on two: mux and mux + 4) | `PAD_SLOT` in `firmware/src/board.c` (slot = channel × 4 + mux) |
| `pads.pads[].rest/max`, `pad_pressure` | pad rest level, hit peak, pressure range | `PAD_ON_TH` / `PAD_OFF_TH` in `firmware/src/inputs.c` |
| `knobs.controls[]` | the mux position and direction of each knob | `KNOB_A_MUX` / `KNOB_B_MUX` in `firmware/src/board.c` |
| `pitch`, `mod` | wheel channel, centre, range, direction | `wheel_raw()` in `firmware/src/board.c`; centre and dead zone in `firmware/src/inputs.c` |
| `buttons.buttons[]` | the matrix index of each named button | the button enum in `firmware/src/inputs.h` (today it carries the stock-image guesses) |
| `encoder.count_change` | +4 = right counts up as it should, −4 = swap A and B | `ENC_AB_RAW()` in `firmware/src/board_plus2.h` |
| `pedal.pressed_level` | 0 = pedal closes to ground when pressed | pedal polarity in `firmware/src/inputs.c` |
| your notes from `led N LEVEL` | which chain bit is which LED, and the pad colours | `PAD_LEDS`, `BTN_LEDS` in `firmware/src/board.c` |

After the tables are corrected: `scripts/build-both.sh`, flash `firmware/build-plus2/openmpk-plus2_app_package.bin`
the same way, and test every control.

Read the raw log too, not only the report: the walk's summaries can be wrong when the unit dropped messages
(HELLO `dropped` above 0), and they log one slot per pad and per knob where the Plus II has two.

## 6. What probe run 20261219-223831 settled (v2)

Hand analysis of the raw log: `~/music/mpk-backups/probe-runs/20261219-223831-notes.md`. Mark [P] in the hardware map.

- **Keys**: k = 0–36 lowest to highest, no reversal, both contacts on every key. At the default octave they play
  notes 48–84 with KEY MAP on CHROMATIC, as a stock unit does (host test `test_app`, "note map").
- **Buttons**: all 18 and the encoder push measured; the table is in hardware map section 3. Eight of the earlier
  guesses were wrong (PLUGIN/DAW is idx 9, TAP 10, PAD BANK 12, BANK - / + 20 / 21, CHORDS / SCALES 4 / 5, NOTE
  REPEAT 8). The LED table is indexed by idx from Akai's factory-test table, so the LEDs follow: the two bicolour
  LEDs land on PLUGIN/DAW and PAD BANK, as on the panel.
- **Pads**: the stock slot table is in panel order; each pad also reads on the mux position 4 on, and the driver
  takes the larger of the two.
- **Knobs**: the stock knob tables are in panel order and the dual-wiper decode turns each knob the right way;
  replaying the run through it, every knob went down when turned left and up when turned right.
- **Wheels**: measured ends built into the Plus II build (below).
- **Encoder**: one count per detent, right is up, push is idx 14.

### Pad velocity

The FSR reaches the ADC's top at medium force and stays there: in step 3 every normal hit read 4086–4095 within
20 ms, so the stock-style curve (peak over 20 ms, linear) gave 113–127 to every hit. In step 4 a slow press climbs
from the trigger threshold to the top in about 1.5 s. What does differ between hits is how fast they rise: in their first 4 ms the step-3
hits reached 3130–4090 (of 4095), the slow presses 880–1100.

So on the Plus II the velocity reads the peak of the first 4 ms (`PAD_PEAK_MS` 4) through a piecewise-linear curve
on the 10-bit peak (`PADV_P` / `PADV_V` in `firmware/src/inputs.c`):

| 10-bit peak in the first 4 ms | 209 (trigger) | 520 | 780 | 900 | 1020 and up |
|---|---|---|---|---|---|
| velocity | 1 | 32 | 64 | 96 | 127 |

Replaying the run through the same logic (pads 1–8 in order): the step-3 hits give 118, 127, 92, 111, 64, 127,
106, 127 (the old curve gave 112–126 to all eight), the two slow presses 2 and 7. The probe log samples each slot
every 2 ms at best, so the real unit sees a little more detail than this replay. The note also starts 16 ms sooner. Tune by
playing: lower the last two `PADV_P` points if hard hits rarely reach 127, raise them if everything is loud.

`make BOARD=plus2 test` replays those eight hits (`firmware/test/inputs/pad_hits.h`): through the input layer
(`test_pads.c`: one note-on per hit at the velocities above, one note-off, no other pad) and then through the app
(`t_pad_replay` in `test/app/test_app.c`: each pad's chord on the active track's channel at the hit's velocity, ended
on release; from a fresh boot, on another track, back from bank B and after a power cycle).

**Silent pads in the v2 hands-on check (2026-12-19).** Pads 1–8 sent nothing at 41–59 s and 254 s of the check log
while keys played on channel 8. The recorded hits still trigger (above), the app still sends their chords on USB, and
the emulated normal image played them. The most likely cause is a UI mode that takes pad hits without sending MIDI:
TRACKS (entered by an encoder push; pads mute tracks there), BANK B or STEP EDIT. None of these is stored, so a
power cycle clears it. With LATCH on, key note 100 stayed latched from 41.35 s to 89 s. Any CHORDS pad hit on HOME
would have ended it, so no pad hit reached the note path. At 254.636 s pad 1 moved the bend from the channel-10
track to channel 1 and reset the old channel to 0. Only encoder push held + pad 1 does that. The parent's own sweep
found no stored setting that silences pads without sending CC or program changes. If it comes back, read the screen
header first.

**The stray notes 88 and 100 (velocity 73, channel 8) at 89 s, and the bend on channel 10 from 87.6 s** came from
another path: latched key voices, not pads. With LATCH on, a key chord latched on track 8 (channel 8) keeps sounding on
channel 8 when the active track changes (BANK − / +); the wheels follow the new track at once (bend on channel 10 from
87.6 s, a track on channel 10), and the next OCT − / OCT + re-voices the latched notes on their own channel, an
octave apart. The host harness reproduces it: latched keys on track 8, BANK +, OCT − / OCT + give note-ons on
channel 8 an octave apart while the bend moves to the new track's channel.

**Fix (MB's call, 2026-12-21: drop, not move).** On the Plus II a track change ends what LATCH holds: `track_set()`
in `firmware/src/app.c` sends the note-offs of every latched key and pad voice on the channel it started on
(`voice_unlatch_all()`, Plus II only, so the Mini IV image is unchanged) before the new track becomes active. LATCH
stays on and the next chord latches on the new track; a key still down at the change sounds on and ends on its own
channel. Both track changes (BANK − / +, encoder push held + pad) go through `track_set()`.
`t_latch_track_change` in `test/app/test_app.c` (`make BOARD=plus2 test`) replays it: LATCH on, keys held and
released on track 8, BANK + (and encoder push + pad 1): note-offs on channel 8 at the change, then OCT + / OCT −
send no note-on on any channel. Without the fix it fails with four note-ons on channel 8.

### Wheels

The settings page of the 1.14 image carries the Mini IV numbers (1300 / 2048 / 3095), which reach full bend and
CC 127 well before the ends of the Plus II's travel. The Plus II build uses `PLUS2_CAL` instead (min / centre /
max, 12-bit), each end a little inside the measured one:

| | measured | built in |
|---|---|---|
| pitch | down 849, rest 2049–2054 (about 2176 for a few seconds after some releases), up 3358–3371 | 900 / 2115 / 3320, dead zone ±200 |
| mod | bottom 873 (905–909 just after landing, settling over a few seconds), top 3513–3516 | 900 / – / 3490, 0 up to 980 |

Full bend down and up and CC 0–127 over the whole travel; the pitch dead zone covers both resting points. The mod
wheel reads 0 up to raw 980 (`WHEEL_MOD_DEAD`, about 3 % of the travel), so its effect is off at the stop even while
the reading settles or on a unit whose stop reads a little higher. `make BOARD=plus2 test` replays the measured wheel
traces through the input layer (`firmware/test/inputs/test_wheels.c`): 0 on the mod stop, full scale and 0 at rest on
the pitch wheel.

If the mod wheel's effect stays on with the wheel at its stop, read the wheel: the STATUS line of the debug stream says
`wheel GLIDE at N/127`. 62 is raw 2170, about half-way; the probe run measured the stop at 873. A reading that high
means the wheel is not at its stop, or the stop reads differently on that unit: re-run the probe's `mod` step.

### Probe stream

HELLO reported 531 dropped messages, all during step 1 (idle), none while knobs streamed thousands of messages: the
walk sat at a prompt and nothing read the port, the unit's 4 KB send ring filled with its periodic snapshots, and
every later snapshot counted as dropped. Two fixes, so a second run is clean:

- firmware: the periodic HELLO and snapshots are skipped while half the ring is waiting (the next one repeats them),
  and `dropped` counts only events. Host test: `make BOARD=plus2 test-probe` also runs a 30 s session with the host
  not reading for 24 s; the old code dropped 53, the new one 0.
- `tools/plus2_probe.py`: the port is read by the MIDI backend's thread through a callback, all the time, not only
  when the walk asks.

## 7. v2.1 images

v2.1 = v2 plus the mod wheel's bottom dead zone (`WHEEL_MOD_DEAD`, section 6, Wheels). That is the only firmware
change since v2: keys, knobs (CC 24–31), screen, lights, encoder and buttons build from the same code, and the Mini IV
images are byte-identical to upstream (`build-both.sh --baseline`). The pads needed no change (section 6, Pad velocity).
The firmware version is still 40.07, as in v2, because one `VERSION` serves both boards and the Mini IV must not change:
tell v2.1 from v2 by the SHA-256, not by the version the bootloader shows.

Built from commit `5b521d9` with xPack arm-none-eabi-gcc 15.2.1; two clean builds gave the same bytes. Flash the
`_app_package.bin` files (`tools/mpk4_flash.py --board plus2 flash <file> --write`).

| image | file | SHA-256 |
|---|---|---|
| Plus II, normal | `firmware/build-plus2/openmpk-plus2_app_package.bin` | `b275cfe402b531bbfc415b620684fe961d9edde529683046641531fdba989d21` |
| | `firmware/build-plus2/openmpk-plus2.bin` (full) | `7ce65f3a0d2dd7226724f80f4cb8de67da9d4c90f669ebb28e91bb40d3210fe0` |
| Plus II, probe always | `firmware/build-plus2-probe/openmpk-plus2-probe_app_package.bin` | `69a007eede6ef320928122fca8f2ccf122bcf237e1fdd294a8a34fd2089ab3df` |
| | `firmware/build-plus2-probe/openmpk-plus2-probe.bin` (full) | `f51ca2bd2da793204c18b61210cb524f9efb04785f64abe022f4418211854a85` |
| Mini IV | `firmware/build/openmpk4_app_package.bin` | `291ecd4796b602db4fb99b75629eec41bd02de7da9b6cf583d43093a0af1e605` |
| | `firmware/build/openmpk4.bin` (full) | `8faef4a1a13b6e777b71660ac89575bca0d9769d82f7977b4c4f8e75b51eaab7` |

## 8. Not done yet

- CV pitch, CV mod and GATE out are not driven. The gate pin is held off and the DAC is left idle. Needs a
  multimeter and its own driver.
- Pad pressure (aftertouch) is read but not tuned.
- CHORDS and SCALES are named and lit but do nothing in the app yet.
- The LED map (which RGB object is which pad, the colours) is still from the stock image: a run of `led N LEVEL`
  settles it.
- Everything in section 12 of `docs/hardware/plus2-hardware-map.md`.
