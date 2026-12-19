# MPK mini Plus II (model AD43) hardware map

**Status: static analysis, then checked on MB's unit in probe run `20261219-223831` (2026-12-19; raw log and hand
analysis in `~/music/mpk-backups/probe-runs/`).** Keys, buttons, pads, knobs, wheels and the encoder are now
measured (**[P]**); the LEDs, the pedal, CV and the settings-page header are still open (section 12). The firmware
also boots in an emulator against a unit model made from this file (`tools/fw_smoke.py --board plus2`); that checks
the firmware against the map, not the map against the hardware.

Derived from Akai's stock image `AD43_ICYH114M11_Y1-14_04dc.bin` (firmware 1.14, 256 KiB,
sha256 `8a3ff428616123b1bef4dac12117d8b727485ae8936b075f7a87ba2a5014c8dc`), the same way upstream mapped the
Mini IV (`hardware-map.md`): disassembly, `tools/re/hwtrace.py` (emulated init, register trace) and a DMA-capturing
variant of it. Addresses are stock-image addresses (flash base `0x08000000`, application at `0x0800D000`).

Confidence marks:

- **[H]** read directly from stock code or the emulated register trace.
- **[M]** inferred (part identity, a physical name, a polarity the code implies but does not prove).
- **[P]** measured on a unit with probe mode (`docs/plus2-tuning.md`), run `20261219-223831` unless noted.
- **GUESS** likeliest choice, taken from the Mini IV where the Plus II code does not settle it. Every GUESS is on the
  open list in section 12 and is what probe mode (`docs/plus2-tuning.md`) is there to settle.

## 1. MCU, clocks, memory

| Item | Value | Evidence |
|---|---|---|
| MCU | AT32F405-class, same peripheral set and register addresses as the Mini IV | [H] the whole trace decodes with the AT32F402/405 register map |
| Core clock | 216 MHz | [H] SysTick reload `0x10DF` gives a 20 µs tick |
| Matrix tick | SysTick, 20 µs, one matrix row per tick | [H] fn `0x0800D42A` |
| Block tick | TMR3, `pr = 0x545F` (100 µs): ADC block, LED frame, CV/gate | [H] ISR `0x080207FE` |
| Tick counter | 64-bit at `0x20011508` | [H] |
| GPIOF | not used at all | [H] no GPIOF write in the trace (the Mini IV uses PF4–PF7) |

Init order (from `0x0801FEF6`): LED chain `0x080205CE`, ADC `0x08020194`, matrix + TMR3 `0x08020754`,
LCD `0x0801FFB8`, inputs `0x08020706`, USART1 `0x08020840`, SPI3 DAC `0x08020924`.

Final GPIO configuration after init (hwtrace): `GPIOA.cfgr 0x00004FFF pull 0x00005000`;
`GPIOB.cfgr 0x99546995 pull 0x55584540 muxl 0x07505000 muxh 0x50500000`;
`GPIOC.cfgr 0x56600000 pull 0x55550000 muxh 0x00060600 omode 0x000000FF`; `GPIOD.cfgr 0x00000010 pull 0x00000010`.

## 2. Pin table

| Pin | Function | Mark | Stock address |
|---|---|---|---|
| PA0, PA1 | ADC IN0/IN1: pads, 4 per channel, mux positions 0–3 | [H] | block fn `0x08020382` |
| PA2 | ADC IN2: knob wiper A, 8 knobs via mux | [H] | `0x08020382`, table `0x080307F8` |
| PA3 | ADC IN3: knob wiper B, 8 knobs via mux | [H] | `0x08020382`, table `0x08030800` |
| PA4 | ADC IN4: pitch wheel | [H] | slot `0x18`, calibration fn `0x0801B78C` |
| PA5 | ADC IN5: mod wheel | [H] pin, [M] role | analog mode with PA0–PA4 (`GPIOA.cfgr` = `0xFFF`, pin-setup helper `0x0801A3E2`); sixth conversion of the ADC sequence (`ADC1.osq3` = `0x0A418820`, written at `0x080270CA`); slot `0x19` |
| PA6 | Sustain pedal input, pull-up | [H] pin, GUESS polarity | mask `0x40` at `0x0800D3B6`, `0x08011904` |
| PA7 | GATE out, push-pull, high = gate on | [H] | set `0x0800F650`, clear `0x0801A7F8`, retrigger `0x0801A780` |
| PA11, PA12 | USB FS | [M] | the USB controller at `0x50000000` is set up from `0x08026A3E`; no GPIO mode or mux write for the two pins in the trace (they belong to the USB PHY), same as the Mini IV |
| PB0–PB2 | analog mux address (bit 0–2) | [H] | fn `0x08020508` |
| PB3, PB5 | SPI1 SCK / MOSI: LED shift-register chain | [H] | fn `0x080121F6` |
| PB4 | LED chain latch (low during the frame) | [H] | `0x080121F6` |
| PB6 | USART1 TX: MIDI DIN out, 31250 baud | [H] pin, [M] baud | init `0x08020840` |
| PB7 | one directly driven LED | [H] | level table `0x200112AC`, fn `0x080121F6` |
| PB8 | not configured (LED chain enable on the Mini IV) | [H] | final `GPIOB.cfgr` = `0x99546995` (last write, helper `0x0801A3E2`): bits 16–17 = 0 |
| PB9 | LED chain enable: pull-down, low at init, set high after 51 frames | [H] pin, [M] role | clear `0x08020646`, set `0x080121EA` |
| PB10 | LCD backlight | [H] pin, [M] role | low at init `0x08020028`, high after the LCD init stream `0x08024F50` |
| PB11 | LCD reset | [H] | pulse before the init stream: high `0x08024C0A`, low `0x08024C2A`, high again |
| PB12 | LCD chip select | [H] | low before each of the 100 init bytes at `0x08024BC4`, high after each; idle high from `0x0801FFF4` |
| PB13, PB15 | SPI2 SCK / MOSI: LCD | [H] | init `0x0801FFB8` |
| PB14 | LCD D/C | [H] | low for the 24 command bytes at `0x08024BA6`, high for the 76 data bytes at `0x08024BBE` |
| PC0–PC7 | matrix sense (GPIOC IDR low byte), 0 = closed, no internal pull | [H] | read fn `0x0801A456` |
| PC8, PC9 | encoder A/B, pull-ups | [H] pins, GUESS direction | fn `0x08021E40` |
| PC10, PC12 | SPI3 SCK / MOSI (AF6): CV DAC | [H] | init `0x08020924` |
| PC11 | DAC chip select (low for each 3-byte frame) | [H] | handler `0x0801A4A4` |
| PC13, PC14, PC15 | matrix row address bit 0, 1, 2 | [H] | scan fn `0x0800D42A`; row 11 selected at start-up at `0x08030322`–`0x0803033E` |
| PD2 | matrix row address bit 3 | [H] | `0x0800D42A` |

No MIDI in, no clock jacks: the guide's specification page lists USB-C, a 1/4" sustain input, three 3.5 mm CV/Gate
outputs and one MIDI DIN out.

## 3. Key and button matrix

The Mini IV drives 11 lines one at a time. The Plus II instead writes a **4-bit row address** to PC13/PC14/PC15/PD2
(an external 4-to-16 decoder is implied, [M]) and reads **8 sense bits on PC0–PC7**. One row per 20 µs tick, 13 rows
(0–12), full scan 260 µs. Scan fn `0x0800D42A` runs only while `[0x2000FBD8] == 1`; it XORs each row against the
previous value in `0x2000001C[13]` and queues changes in a 32-entry ring at `0x20000058` (16 bytes per entry: row,
new bits, changed bits, 64-bit tick at +8). Consumer: fn `0x0800D50C`.

### Keys (rows 0–9)

| Item | Value | Mark |
|---|---|---|
| Position | `k = (row >> 1) * 8 + col`, 5 row pairs x 8 = 40 positions, 37 used (k = 0–36) | [H] `0x0800D50C` |
| Contacts | even row = first contact, odd row = second contact; velocity from the time between them | [H] record `0x2000EAB8 + k * 0x28` |
| Lowest key | k = 0 is a C (black-key mask `0x054A` indexed by `k % 12`) | [H] code, [P] k = 0 is the lowest key |
| Order | no index reversal (the Mini IV uses `27 - k`): the 37 keys pressed lowest to highest closed k = 0, 1, ..., 36 on the second contact, both contacts each | [P] |

### Buttons (rows 10–12)

`idx = (row - 10) * 8 + col`, 24 slots, records at `0x200102F0 + idx * 16`, 10 ms debounce (501 ticks). Press handler
`0x0801BA6C` (22-case table; cases 6, 7, 15 unused), release `0x0801C830`, long press `0x0801C790`.

All 18 buttons and the encoder push measured: probe step 8, pressed in MB's order (OCT-, OCT+, the row under the
pads left to right, the centre cluster top row first, then transport) and confirmed by him.

| idx | Name | Mark | Notes |
|---|---|---|---|
| 0, 1 | OCT-, OCT+ | [P] | |
| 2, 3, 4, 5 | ARP, LATCH, CHORDS, SCALES | [P] | the row under the pads |
| 8 | NOTE REPEAT | [P] | |
| 9 | PLUGIN/DAW | [P] | bicolour LED (`3E` / `00`) |
| 10 | TAP TEMPO | [P] | |
| 11 | SHIFT | [H] [P] | bootloader combo row 11 column 3 (`0x08004F68`) |
| 12 | PAD BANK A/B | [P] | bicolour LED (`29` / `28`) |
| 13 | UNDO | [H] [P] | bootloader combo row 11 column 5 |
| 14 | encoder push | [P] | row 11 column 6; no LED |
| 16, 17, 18, 19 | LOOP, STOP/PLAY, REC, OVERDUB | [P] | |
| 20, 21 | BANK -, BANK + | [P] | |

The earlier Mini IV-order guesses were wrong for idx 4, 5, 8, 9, 10, 12, 20 and 21 (the Mini IV has PLUGIN/DAW on
12 and TAP on 5). The firmware's `BTN_*` names follow this table on the Plus II (`firmware/src/inputs.h`); CHORDS and
SCALES have no function in the app yet.

## 4. Analog inputs

Same scheme as the Mini IV: ADC1, 6 channels PA0–PA5, DMA1 channel 2, mux address on PB0–PB2, one block per TMR3
tick. Values land in slots `0x20010EB8 + id * 8`, getter `0x080204F2`.

| Slot id | Source |
|---|---|
| 0–3 | PA0 at mux position `& 3` |
| 4–7 | PA1 at mux position `& 3` |
| 8–15 | PA2 at mux position 0–7 |
| 16–23 | PA3 at mux position 0–7 |
| 24 | PA4 (pitch wheel) |
| 25 | PA5 (mod wheel) |

| Table | Address | Bytes | Mark |
|---|---|---|---|
| Knob wiper A slots, K1–K8 | `0x080307F8` | `08 0B 0A 09 0F 0D 0E 0C` | [H] table, [P] in panel order: knob 1-8 |
| Knob wiper B slots, K1–K8 | `0x08030800` | `15 13 10 11 14 16 17 12` | same |
| Pad slots, pad 1–8 | `0x08030850` | `05 06 00 02 04 03 01 07` | [H] table, [P] in panel order: pad 1-8 |

In the probe's numbering (slot = channel * 8 + mux position, the `ADCSNAP` index) [P]:

| | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Pad, both slots | 9 / 13 | 10 / 14 | 0 / 4 | 2 / 6 | 8 / 12 | 3 / 7 | 1 / 5 | 11 / 15 |
| Knob wiper A | 16 | 19 | 18 | 17 | 23 | 21 | 22 | 20 |
| Knob wiper B | 29 | 27 | 24 | 25 | 28 | 30 | 31 | 26 |
| Wheels | pitch 32 (33–39 mirror it) | mod 40 (41–47 mirror it) | | | | | | |

Pads: fn `0x0801D228`, record `0x200105F8 + pad * 0x30`, 10-bit value (`>> 2`), on/off thresholds 209 / 62 at
`0x200009E8` / `0x200009EA` (the Mini IV numbers). There are 8 physical pads; "16 pads" is two banks of 8.
Each pad reads on two mux positions of its line, the table's and the one 4 on (stock folds them into one slot with
`& 3`); both follow the same force within a few counts [P]. The FSR reaches the ADC's top (4086–4095) at medium
force and stays there; a slow press climbs from the threshold to the top in about 1.5 s, a normal hit gets most of
the way in 1–3 ms [P]. The stock velocity curve is not mapped; this firmware's is in `docs/plus2-tuning.md`.

Knobs: endless, two wipers each, the stock dual-wiper decode turns them the right way round (right = up) [P].

Wheels [P]: pitch rests at 2049–2054, after a release sometimes at about 2176 for a few seconds; fully down 849,
fully up 3358–3371. Mod: 873 at the bottom, 3513–3516 at the top, stays where it is left. The settings-page defaults
in the 1.14 image (`0x3F820`: `0C17 0514 0800 | 0800 0C17 0514`, the Mini IV numbers) do not fit these, so the Plus II
build uses the measured ends (`firmware/src/inputs.c`, `PLUS2_CAL`). What this unit's own settings page holds was
not read.

## 5. Encoder

PC8/PC9 with pull-ups, state `(GPIOC.idt >> 8) & 3`, fn `0x08021E40`, same detent algorithm as the Mini IV [H].
Direction [H] [P]: four clicks left then four right took the count 0 → -4 → 0, one count per detent, right is
positive. Push is matrix button 14 [P].

## 6. LEDs

Shift-register chain on SPI1 (`ctrl1 0xC374`, clock /128; the Mini IV uses /64) with DMA1 channel 3, **8 bytes = 64 chain
bits per frame** (the Mini IV has 40), 64 PWM frames, frame buffer `0x2000FF10 + frame * 8`, fn `0x080121F6`. Idle
frames are all `0xFF`, so 0 = on [H]. Bit n at byte `n >> 3`, bit `n & 7` is a GUESS (the Mini IV rule).

Chain bit per LED object, from the RAM init image (21 single LEDs at `0x200002A0`, stride `0x30`; 13 RGB at
`0x20000690`, stride `0x38`). `0x40` means the GPIO LED on PB7.

| Button idx | LED object | Chain bit |
|---|---|---|
| 0, 1, 2, 3, 4, 5 | 0–5 | `03 07 06 05 04 02` |
| 8 | 6 | `01` |
| 9, 10, 11 | 11, 12, 10 | `3E` (second colour `00`), `3F`, `3D` |
| 12 | 7 | `29` (second colour `28`) |
| 13 | 13 | `38` |
| 16, 17, 18, 19 | 14–17 | `3C 3B 3A 39` |
| 20 | 8 | `30` |
| 21 | 9 | GPIO PB7 |

Source: factory-test table `0x20000E68` (3 bytes per button: state, note, LED object) [H]. LED objects 18 (`26`),
19 (GPIO) and 20 (`2C`) are tied to no button.

RGB triples in object order: `(08 09 0A) (0B 0C 0D) (1B 1C 1D) (18 19 1A) (0E 0F 10) (11 12 13) (14 15 16)
(17 1E 1F) (23 24 25) (20 21 22) (2D 2E 2F) (32 33 34) (35 36 37)`. **GUESS:** the first 8 are pads 1–8 as
red, green, blue. What the other 5 light is open. Unused chain bits: `27 2A 2B 31`.

## 7. LCD

SPI2 (`ctrl1 0xC354`), init command stream byte-identical to the Mini IV's (DMA capture). 160 x 80, same driver.
The upstream LCD code carries over unchanged [H stream, M pins].

## 8. CV and gate

| Item | Value | Mark |
|---|---|---|
| Gate | PA7, high = on, 10 ms retrigger gap | [H] |
| DAC bus | SPI3, `ctrl1 0xC376`: master, CPOL = 1, CPHA = 0, clock /128, MSB first; DMA1 channel 5 | [H] |
| Frame | 3 bytes `[register, high, low]`, PC11 low for the frame | [H] handler `0x0801A4A4` |
| Register `0x09` | PITCH, 16-bit | [H] |
| Register `0x08` | MOD, 7-bit value `<< 9` | [H] |
| DAC part | register map matches a TI DACx0502 | [M], no part id in the image |
| Pitch formula | `usat16(0x444 * note + (note - 60) * 25 / 100 - 39306)` at `0x0801A7B0` | [H] |
| Scale | note 36 = 0, 13107 counts per octave = 65535 / 5 | [H] |
| Volts | 1 V/octave if full scale is 5 V; note 96 = full scale | GUESS (measure it) |

## 9. MIDI DIN out

USART1 TX on PB6, init `0x08020840`. No DIN in.

## 10. Flash layout and update protocol

| Region | Range | Evidence |
|---|---|---|
| Boot stub | `0x0000–0x0FFF` | vectors at 0 |
| Bootloader | `0x1000–0x6FFF`, marker `0x6FFF = 0x03` | literal at `0x08004A76` |
| Staged bootloader copy | `0x7000–0xCFFF`, marker `0xCFFF`; identical to the live copy in the stock image | literal at `0x08004A78` |
| Application | from `0x0800D000` (reset vector `0x0800D004`) | literal at `0x08004FC8` |
| App-valid bytes | `0x36FFE / 0x36FFF` | literal at `0x08004F5A` |
| Erased by every update (C1) | `0x7000–0x3EFFF` | literals at `0x08004842`, `0x08004844` |
| Write window | `0x7000–0x3FFFF`, direct up to `0x3F000` | `0x080048A2`, `0x080048AA`, `0x08004900` |
| Settings page | `0x3F800`, staged page write | literal at `0x08004950` |
| Tail packet | `0x3FFF0`: `09 E8 00 03 FF 03 01 14 .. 04 6C` | literal at `0x0800496A` |
| Kept device header | **60 bytes (`0x3C`)** of the settings page | `cmp r3, #0x3C` at `0x080049BE` |
| Settings tail | `0x3F83C`, `0x7B4` bytes, kept only if layout byte `0x3FFF5 == 0x03` | `0x080049DA`, `0x080049C6` |
| Stock app storage | literals span `0x37000–0x3FFFF` | QA of the feasibility report |

USB `09E8:0003`. The `C4` reply ends in `0x01` (`movs r1, #1` at `0x08004B18`); do not gate on that byte.
App to update mode: `F0 47 <dev> 03 74 00 00 F7` (manufacturer `0x47` at `0x080177EE`, product `0x03` at
`0x08017966`, command `0x74` at `0x08017A3A`, the image's only `NVIC_SystemReset` at `0x08018192`).
Recovery combo at boot: row 11 with columns 3 and 5 low (`0x08004F68`). Checked by hand on a unit running stock
1.14 (2026-12-19): SHIFT + UNDO held while plugging in USB shows "AKAI Professional / MPK mini Plus II / Upgrade /
v01.14". In that mode the unit still enumerates as `09E8:0003` with bcdDevice 1.14, the same as the running app, so
the USB ID cannot tell the two apart: the flasher asks with `C4` and takes only the reply `F4` for the bootloader.
What the stock app answers to `C4` on its HID interface is not known (GUESS: `E4`, as on the Mini IV); the tools do
not depend on it.

Port rules that follow: the app must never erase or program at or above `0x36800` (the sector with the app-valid
bytes, then stock storage, settings backup and settings page). Settings page bytes `0x2C–0x3B` are 16 header bytes
the Mini IV does not have; they are zero in the stock image. GUESS: factory CV trim.

## 11. Differences from the Mini IV, in one table

| Area | Mini IV | Plus II |
|---|---|---|
| Matrix | 11 drive lines x sense PC8–15 | 4-bit row address (PC13–15, PD2), 13 rows, sense PC0–7 |
| Keys | 25, `key = 27 - k` | 37, `key = k` |
| Encoder | PF4 / PF5 | PC8 / PC9 |
| Sustain | PA7 | PA6 |
| LED chain | 40 bits, enable PB8, GPIO LEDs PB7 + PB9 | 64 bits, enable PB9, GPIO LED PB7 |
| SPI1 clock | /64 | /128 |
| CV / gate | none | SPI3 DAC (PC10–12), gate PA7 |
| App base | `0x0800C000` | `0x0800D000` |
| USB PID / SysEx product | `005D` / `5D` | `0003` / `03` |

## 12. Open list for the hands-on bring-up card

Each item is a GUESS above. Probe mode records what is needed to close it. Closed by probe run `20261219-223831`:
key order (k = 0–36 lowest to highest, notes 48–84 at the default octave as on a stock unit), all button names,
pad and knob order, the pad pressure range, the wheel ranges, the encoder direction (sections 3–5).

1. Pad velocity on the unit: the curve in `docs/plus2-tuning.md` is fitted from one run; check it by playing.
2. CHORDS and SCALES (idx 4, 5) have no function in the app yet: a choice for MB.
3. Knob feel: steps per turn on the unit (the decode is the stock one; the probe only shows raw wipers).
4. Sustain pedal polarity (no pedal was plugged in for the run).
5. LED chain: bit order inside the 8-byte frame, PB9 enable polarity, which RGB objects are the pads, what the other
   5 RGB objects and LED objects 18–20 light.
6. CV: DAC part, full-scale voltage, pitch trim, mod range. Needs a multimeter.
7. Settings page bytes `0x2C–0x3B`.
8. What the running app (stock or this firmware) answers to `C4` on the HID interface. The update-mode combo shows
   the same USB ID as the app (`09E8:0003`, seen on a unit 2026-12-19), so the flasher tells the two apart by that
   reply alone. Read it once in each state before the first flash; reading sends nothing that changes the unit.
