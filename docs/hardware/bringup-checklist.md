# OPEN MPK4 bring-up build 40.01: what to check on the unit

From 40.02 the readout pages below are the **hardware test** of the real firmware: SHIFT + LOOP opens the global
menu, HARDWARE TEST (push) opens them; turn the encoder for the page, push to go back, SHIFT + push for the LED test.
The input events stream to `tools/mpk4_inputs.py` while the page is open. The storage region is 0x2C000-0x387FF
(25 sectors) from 40.02, so the storage check below reports 25 sectors.

The bring-up firmware (`firmware/`, `make` → `firmware/build/openmpk4_bringup.bin`) exists to confirm or refute every
hardware assumption the hardware map marks **[M]** or **[L]**. This page says what to look at or press for each one
and what each result means. Run the listener on the computer while you test:

```
python3 tools/mpk4_inputs.py            # read-only; prints every control and every debug event in plain words
```

## Image notes

| | |
|---|---|
| Version | **40.01** (BCD bytes `40 01`): trailer 0x3FFF6/7, USB bcdDevice 0x4001, identity reply `40 00 01 00`. Akai's own firmware is 01.xx, so the bootloader screen ("v40.01") and `mpk4_flash.py probe` tell at once which one is installed. OPEN MPK4 builds use major 40 from here on |
| Layout | Stock bootloader + staged copy 0x0000-0xBFFF byte-identical; app at 0x0C000 (29.4 KiB); erased (0xFF) up to 0x38FF0; stock app-valid packet; erased data pages; stock settings pages with our version and checksum. The flasher writes about 3 500 packets instead of 14 720 |
| Flash writes | 40.01: none. From phase 3: only `storage.c`, only inside 0x39000-0x3EFFF (stock app-data pages, erased by every update), and in the bring-up build only when you send the storage check (below). Serials, wheel calibration and the settings pages are never written. `tools/fw_smoke.py` fails on any erase/program outside that region |
| USB | 09E8:005D like stock, product "OPEN MPK4", serial = the unit's own serial. IF0 vendor HID (answers the flasher's C4 probe with E4, like the stock app), IF1/IF2 USB-MIDI with one port, "OPEN MPK4 MIDI Port" |
| Back to the bootloader | `python3 tools/mpk4_flash.py enter-update --send` (SysEx `F0 47 00 5D 74 00 00 F7`) and the automatic entry of `flash --write` both work: the firmware answers that SysEx with a software reset, which the bootloader treats as "stay in update mode" |
| Crash | Every fault handler and every unexpected interrupt does the same software reset, so a crash lands in update mode ("Upgrade" on screen), never in a dead unit. From phase 3 a hang (main loop or 50 kHz tick stuck) trips the watchdog after 0.25-0.45 s and the unit boots straight back into the firmware |
| Always there | **SHIFT + UNDO held while plugging in** still enters update mode: the stock bootloader checks those two buttons before it ever jumps to our code, so nothing in this firmware can disable it |
| Back to stock | `python3 tools/mpk4_flash.py flash stock --write` |

## Screen

Five pages; **push the encoder** for the next page, **SHIFT + push** reruns the LED test. Header: firmware version,
page, frames per second. Bottom line: the last event (or the LED test step while it runs).

| Page | Shows |
|---|---|
| 1 MATRIX | 11 x 8 grid of the raw key/button matrix (column = drive line L0-L10, row = sense bit 0-7, lit = closed); encoder count and A/B pins; push and SHIFT; pedal pin; keys down; the button held |
| 2 KNOBS | K1-K8 step counters and the CC value sent; pitch and mod wheel filtered raw value and output; the wheel calibration in use |
| 3 PADS | 8 bars with the 10-bit pad value (pressure) and the number; a bar turns orange while the pad is "down" |
| 4 ADC | every ADC input IN0-IN5 (PA0-PA5) at every mux position Y0-Y7, raw 12-bit; ADC blocks per second |
| 5 SYSTEM | MCU IDCODE, flash size register, crystal status, reset flags, USB state, serial, uptime, fps, drop counters |

## Checklist

Tick each line; what you see decides the right-hand column. "Listener" = `tools/mpk4_inputs.py` output.

### Power-up, clocks, MCU

| # | Assumption (hardware map) | Do / look | Expected | If not |
|---|---|---|---|---|
| 1 | MCU is AT32F405 in a 64-pin package, 256 KiB (§1, M/L) | Page 5: IDCODE and FLASH; listener HELLO | Flash 256K; note the IDCODE (DEV_ID) for the map | Another DEV_ID or size: F402 or another flash size. Record it |
| 2 | 12 MHz crystal, 216 MHz, PLLU 48 MHz (§1, M) | Page 5 "HEXT OK"; the unit enumerates on USB; uptime counts real seconds | HEXT OK, USB MOUNTED, uptime matches a clock | HEXT FAIL: no crystal, running on 8 MHz HICK (no USB). Uptime fast/slow: crystal not 12 MHz |
| 3 | Bootloader → app hand-off (update-protocol §3) | Plug in normally | Screen comes up with "OPEN MPK4 BRINGUP 40.01" | "Upgrade" screen: app-valid bytes or the jump failed; reflash stock |

### Screen (§7)

| # | Assumption | Do / look | Expected | If not |
|---|---|---|---|---|
| 4 | ST7735S-class controller, stock init (M) | Look at the screen | Clean image, correct colours: dark background, orange frame, light text | Garbage or noise: other controller |
| 5 | Panel at row offset 24, 160 x 80 (H, but proven only by the stock dump) | The orange 1-pixel frame | All four edges visible, no gap, no wrap | Missing/doubled edge: window or offset wrong; note which edge |
| 6 | RGB565 big-endian, BGR panel (H) | Header text should be near white, the frame orange-red | As described | Orange shows blue: colour order (MADCTL) |
| 7 | Backlight on PB10 (M) | Screen lit | Lit | Image faintly visible but dark: backlight pin or polarity |
| 8 | SPI2 at 13.5 MHz (M) | FPS in the header | about 55-65 | Much lower: SPI clock lower than assumed |

### LEDs (§6)

The LED test runs once at power-up (about 11 s; SHIFT + push repeats it): each pad's three chain bits in turn, then
every button LED. The bottom line and the listener name each step.

| # | Assumption | Do / look | Expected | If not |
|---|---|---|---|---|
| 9 | PB8 enables the LED chain, active high (confirmed) | Any LED during the test | LEDs light | Nothing lights at all: PB8 polarity inverted (or the chain is not on SPI1) |
| 10 | Chain is 5 x 8-bit shift registers, byte 0 first, active low (M/L) | Pad steps | One pad, one colour at a time, in pad order 1-8 | Wrong pad lights: byte/bit order differs; note pad and bit from the listener |
| 11 | RGB order inside each pad triple (confirmed: red, green, blue) | Pad steps: slot 0, 1, 2 for each pad | Write down the colour of each slot (e.g. R G B) for pad 1; check the other pads follow the same order | Different per pad: record per pad |
| 12 | Button LED bits (H) and the bicolour BANK / PLUGIN/DAW (H) | Button steps (bottom line names the button) | The named button lights; bicolour buttons show two colours | Another button lights: note name and bit |
| 13 | SHIFT (PB9) and LOOP (PB7) are GPIO LEDs, high = on (H from code) | Their steps | SHIFT then LOOP light | Lit all the time and off at their step: polarity inverted |
| 14 | Pad and button LEDs follow presses (after the test) | Press pads and buttons | The pressed pad lights white (all three slots); a pressed button lights its LED | |

### Keys and buttons (§3)

| # | Assumption | Do / look | Expected | If not |
|---|---|---|---|---|
| 15 | Matrix drive/sense pins (H) | Page 1 while pressing keys and buttons | One cell per contact lights | Nothing: matrix pins wrong |
| 16 | Keys: two contacts, even line first, key = 27 − k (H) | Press each key slowly from left to right; listener | Keys 0..24 in order; "first (even line)" closes before "second (odd line)"; note on/off once per key, C3 (48) on the left | Keys out of order or odd contact first: record from the listener |
| 17 | Velocity: stock "Norm" curve (H values, M names) | Play soft and hard; listener shows contact time and velocity | Soft = long contact time, low velocity; hard = short, high | |
| 18 | − / + order (idx 9 / 10, confirmed) | Press − then +; bottom line names the button | "BTN 9 -" for −, "BTN 10 +" for + | Swapped: the two names swap in the map |
| 19 | Transport order LOOP 16, STOP/PLAY 17, REC 18, OVERDUB 19 (confirmed) | Press each | Names on screen match the printed labels | Record the real order |
| 20 | Every other button name (H) | Press every button once | Names match the panel; no "UNMAPPED" | "UNMAPPED": a button the map does not know; record idx |
| 21 | Bootloader combo still works | Unplug, hold SHIFT + UNDO, plug in | "Upgrade" screen | (bootloader behaviour, unaffected by this firmware) |

### Analog (§4)

| # | Assumption | Do / look | Expected | If not |
|---|---|---|---|---|
| 22 | ADC IN0-IN5 on PA0-PA5, 8-position mux on PB0-PB2 (H) | Page 4; BLOCKS/S | about 10 000 blocks/s; values change as you move controls | 0 blocks/s: ADC or DMA not running |
| 23 | **Pad mux: only positions 0-3 used on PA0/PA1 (4052-type mux or half a 4051, M)** | Page 4, rows A0 and A1, press pads | If Y4-Y7 copy Y0-Y3 exactly: 2-bit mux (4052). If Y4-Y7 stay flat/floating: half of a 4051 | Record which |
| 24 | Pad slot table (confirmed: pads 1-4 bottom row, 5-8 top row) | Press pads 1-8 in order; page 3 bars and listener "pad n ON" | Pad n moves bar n; note 36 + n − 1 on ch 10 | Wrong bar: the slot table is wrong; page 4 shows which ADC cell moved |
| 25 | Pad thresholds 209 / 62 (10-bit) and velocity (M) | Tap softly and hard | Soft taps trigger; velocity follows force | Too hard to trigger or retriggers: thresholds |
| 26 | Knob order K1 top-left, wiper tables (confirmed) | Turn K1..K8; page 2 and listener | The turned knob's counter moves; clockwise = positive; CC 24-31 | Wrong knob or direction: record |
| 27 | Pitch wheel on PA4, mod wheel on PA5 (confirmed) | Move each wheel; page 2 | Pitch wheel moves PITCH (A4), mod wheel moves MOD (A5) | Swapped: swap the two in the map |
| 28 | Wheel calibration: settings page wheel 0 = pitch (confirmed) | Page 2 CAL lines; full travel of each wheel | Pitch: bend reaches −8192 / +8191 and rests at 0; mod: CC1 0..127 | Ends not reached or centre off: wheel 0/1 calibration belongs to the other wheel |
| 29 | Encoder on PF4/PF5, one count per detent (H) | Turn the encoder one click each way; page 1 | ±1 per click, clockwise positive | ±2 or 0 per click, or reversed: record |

### Pedal, DIN, USB

| # | Assumption | Do / look | Expected | If not |
|---|---|---|---|---|
| 30 | Sustain on PA7 with pull-up; pressed = low (M) | Plug a pedal in, press; page 1 and listener | Pin LOW when pressed, CC64 127 | Inverted: pedal type is normally closed (stock has a polarity setting) |
| 31 | DIN out: USART1 TX on PB6, 31250 baud (H) | Connect DIN out to a synth or interface; play keys | Same notes as USB | Nothing: pin or baud; garbage: baud |
| 32 | USB on OTGFS1, PA11/PA12, full speed (M) | System report on the computer | "OPEN MPK4", 09E8:005D, 12 Mb/s, one MIDI port | Not enumerating while the screen works: USB core or PHY assumption |
| 33 | Identity and update entry | `python3 tools/mpk4_flash.py probe` → `app`; then `enter-update --send` | probe answers `app`; enter-update shows "Upgrade" | |

### Phase 3 platform build (crosstalk fix, storage, watchdog)

| # | Check | Do / look | Expected | If not |
|---|---|---|---|---|
| 34 | Pad crosstalk gone | Press each pad hard, one at a time; listener | Only the pressed pad fires; no ghost on the next pad of the same line | Ghost still there: note pad pair and peak; the settling estimate (hardware map §4) is off |
| 35 | Update entry with the watchdog running | `python3 tools/mpk4_flash.py enter-update --send`, wait 5 s | "Upgrade" stays on screen, the unit does not re-enumerate | Screen restarts every ~0.3 s: the watchdog survives the software reset (update-protocol §3); replug to leave, report it |
| 36 | Flash with the watchdog running | Any `flash --write` of the next build (enters via SysEx, ~30 s) | Completes | Breaks off: as 35; replug and flash again (the unit stays in update mode) |
| 37 | Storage write | `python3 tools/mpk4_inputs.py --storage check` (no control held) | `STORAGE OK: 2088 bytes`, sectors 12: 10 erased, 2 in use | Any other result: report the line |
| 38 | Second write, after a replug | Unplug, plug in, `--storage check` again | OK, 2 in use, 2 to erase (the previous copy, erased right after while nothing is held) | Any error: report the line |
| 39 | Storage clear | `--storage clear` | `STORAGE OK: 0 bytes`, 12 erased | |

### Not covered by this build
- SWD pads and BOOT0 (§12, L): need the PCB.
- LCD controller marking and the MCU marking: read from the chips when the case is open.

## Debug stream (for tools)

`F0 7D 4F <type> <fields> F7` on the USB MIDI port only (DIN carries the musical messages only). Each field is a
fixed number of 7-bit groups, most significant first; types and widths are in `firmware/src/midi.h`, and
`tools/selftest.py` checks that the listener agrees with them. Types: HELLO (at connect and every 5 s), STATUS
(every second), MATRIX, KEY, BUTTON, KNOB, ENC, PAD, WHEEL, PEDAL, ADC (raw value of every input at every mux
position when it moves by 32 counts or more), LEDTEST, STORAGE (answer to the storage check).

## Results on the unit (2026-10-09, firmware 40.01)

Flashed in 29.4 s. Listener log of a full press-everything pass; user observations in quotes.

| # | Result |
|---|---|
| 1 | IDCODE 0x7005324C (DEV_ID 0x24C, REV 0x7005), flash size register 256 KiB |
| 2 | Crystal started, USB enumerated (full speed, "OPEN MPK4", 40.01, unit serial), uptime real time |
| 3 | Hand-off works: boots straight into our firmware |
| 4-7 | "Clean image", all four frame edges visible, colours correct, backlight on |
| 8 | 56 fps, matches the 13.5 MHz SPI estimate |
| 9-11 | LED chain works; pad colour order "red, green, blue" |
| 15-16 | All 25 keys in order, C3 (48) to C5 (72), one note on/off each |
| 17 | Velocity follows contact time: 2.0 ms → 127, 6.4 ms → 106, 15-60 ms → 73-35, 80-260 ms → 19-8 |
| 18 | **− is button 9, + is button 10** (confirmed) |
| 19 | **LOOP 16, STOP/PLAY 17, REC 18, OVERDUB 19** (confirmed); UNDO 13 |
| 20 | All 16 buttons named correctly in panel order; no UNMAPPED. Indices 6, 7, 14, 15 are not populated |
| 22 | ADC 10 000 blocks/s, zero dropped events |
| 24 | Pads 1-4 = bottom row (notes 36-39), 5-8 = top row (40-43), ch 10 |
| 26 | K1-K8 in panel order, clockwise positive, CC 24-31 |
| 27-28 | **Pitch wheel on PA4, mod wheel on PA5** (confirmed). Pitch reaches −8192 / +8191 and rests at 0; mod 0..127 |
| 29 | Encoder ±1 per detent, clockwise positive |
| 30 | Not tested (no pedal) |
| 31 | Not tested (no DIN device) |
| 32-33 | USB OK; identity and update entry worked in the flash itself |

### Found: pad crosstalk (fixed in phase 3)

A hard press on one pad fired a ghost note on another pad: pad 5 → pad 2, pad 1 → pad 4, pad 4 → pad 5 (velocity
5-6, peak about 240 / 1023, just above the 209 trigger threshold). Pads 1 and 4 are not neighbours on the panel, so it
is electrical, not mechanical: the ghost is the pad sampled next on the same ADC line (all on PA0), i.e. the ADC sampled
before the mux output had settled. Fixed in the sequencer, not the threshold: the scan now starts 20 µs after the mux
switch (timing and settling estimate: hardware map §4). Recheck: press each pad hard, one at a time; no other pad
fires, page 4 shows the neighbouring PA0/PA1 cells staying near their rest value.
