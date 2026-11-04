# MPK mini IV (PID 0x005D, AT32F405) — hardware map from stock fw v1.41

Source image: Akai's stock v1.41 image (`tools/fetch_stock.py`; base 0x08000000). Static RE only, no device touched.
Same method as the mk3 `docs/hardware-map.md`; companion to `update-protocol.md`.

Confidence marks: **[H]** read directly from code/registers, **[U]** confirmed on the unit (bring-up 40.01,
`bringup-checklist.md` "Results on the unit"), **[M]** strong inference, **[L]** guess / needs a hardware
check. Function addresses are the evidence (Thumb, no +1). App functions are in `build/re/r1_0800c000.lst`.

How it was done, so it can be repeated on a new firmware version:
- `tools/re/tdis.py IMAGE all` — recursive-descent disassembly with literal, string and register-name annotation
  (AT32F402/405 register names parsed from the ArteryTek headers by `tools/re/at32regs.py`).
- `tools/re/hwtrace.py IMAGE 0x0800C000` — emulates the app's init (unicorn), logs every peripheral access and
  rebuilds the pin table and the SPI byte streams with the GPIO levels at each byte. The LCD init sequence in §7 and the
  pin table in §0 come straight from that trace and agree with the code. `--call FN:N` runs an ISR N times (§3).
- `tools/re/raminit.py IMAGE 0x0800C000` — initialised RAM (USB descriptors, LED and pad tables).
- Button and LED identities were confirmed by emulating the press handler and the factory-test handler for every
  button index and diffing the LED objects (§3, §6).

---

## 0. Pin map, at a glance

| Pin | Mode (stock init) | Function | Evidence | Conf |
|---|---|---|---|---|
| PA0 | analog | ADC1_IN0: pads 1,2,4,5 via mux position 0-3 | 0801dbaa, 0801dde4, table 0x0802d7e4; unit | H, U (mux part M) |
| PA1 | analog | ADC1_IN1: pads 3,6,7,8 via mux position 0-3 | same | H, U (mux part M) |
| PA2 | analog | ADC1_IN2: knob phase A, 8 knobs via mux 0-7 | 0801dde4, 08020800, table 0x0802d75c | H |
| PA3 | analog | ADC1_IN3: knob phase B, 8 knobs via mux 0-7 | table 0x0802d764 | H |
| PA4 | analog | ADC1_IN4: **pitch wheel** (calibrated, centre dead zone ±300) | 0802139c; unit | H, U |
| PA5 | analog | ADC1_IN5: **mod wheel** | 0802139c; unit | U |
| PA7 | input, pull-up | sustain pedal (polarity from global "Sust") | 08018fd4 | H |
| PA11 / PA12 | USB | OTGFS1 D− / D+ | OTGFS1 IRQ 67 used; unit enumerates | U |
| PA13 / PA14 | SWD | SWDIO / SWCLK, never reconfigured | — | H |
| PB0 / PB1 / PB2 | out PP | analog mux address S0 / S1 / S2 (binary, position = ADC block counter) | 0801dffc | H |
| PB3 | AF5 | SPI1_SCK → LED shift-register clock | 0801e218 | H |
| PB4 | out PP, PU | LED shift-register latch (low while shifting, high after DMA) | 0801bb52 | H |
| PB5 | AF5 | SPI1_MOSI → LED shift-register data | 0801e218 | H |
| PB6 | AF7 | USART1_TX → 5-pin DIN MIDI out | 0801e508 | H |
| PB7 | out PP, PU | LED: LOOP (software PWM on the pin) | 0801bb52, test-mode map | H |
| PB8 | out PP, PD | LED chain enable, active high: low during LED init, high once all LEDs are cleared | 0801e218, 0801ba40; unit | U |
| PB9 | out PP, PU | LED: SHIFT (software PWM on the pin) | 0801bb52, 0801f8ea | H |
| PB10 | out PP, PU | LCD backlight enable (low in SPI2 init, high after display-on) | 0801d97a, 0801caa8; unit | U |
| PB11 | out PP, PU | LCD RESET (active low) | 0801caa8 | H |
| PB12 | out PP, PU | LCD CS (active low) | 0801ca08, 0801ce04 | H |
| PB13 | AF5 | SPI2_SCK → LCD | 0801d97a | H |
| PB14 | out PP, PU | LCD D/C (0 command, 1 data) | 0801ca08 / 0801ca58 | H |
| PB15 | AF5 | SPI2_MOSI → LCD | 0801d97a | H |
| PC0..PC7 | out PP, PU | key/button matrix drive lines 0..7 (active low) | 08016018 | H |
| PC8..PC15 | input, no pull | matrix sense lines (active low, external pull-ups presumed) | 08016018, 0801e3ec | H |
| PD2 | out PP, PU | matrix drive line 10 (buttons 16..23) | 08016018 | H |
| PF4 / PF5 | input, pull-up | push-encoder quadrature A/B (read as GPIOF bits 5:4) | 0802164c | H |
| PF6 | out PP, PU | matrix drive line 8 (buttons 0..7) | 08016018 | H |
| PF7 | out PP, PU | matrix drive line 9 (buttons 8..15); the bootloader's SHIFT+UNDO row | 08016018, boot 08004c98 | H |
| PF0 / PF1 | OSC | HEXT crystal, 12 MHz (USB enumerates and the uptime keeps real time at 216 MHz from it) | 08023878; unit | U |
| unused | — | PA6, PA8, PA9, PA10, PA15 are never configured (more may exist depending on the package) | — | M |

---

## 1. MCU, clocks, timers, interrupts

### MCU [H family, M exact part]
- **Artery AT32F402/405 family, most likely AT32F405** (Cortex-M4F, 256 KiB flash variant "xC"), not AT32F435.
  On the unit: DEBUG_IDCODE 0x7005324C (DEV_ID 0x24C), flash size register 256 KiB [U]. Evidence from the code:
  - DMA1 at 0x40026000 with channel 1 at +0x08 and DMAMUX channels at +0x104 (DMA1MUX_CHANNEL1 = 0x40026104). On
    AT32F435 DMA1 is at 0x40026400 and 0x40026000 is EDMA.
  - The vector table has 120 entries and its populated slots match the F402/405 IRQ list exactly (43, 46-50, 61-66, 70,
    78-80, 84, 86-91, 93, 95-102 empty; OTGHS EP1 OUT/EP1 IN/WKUP/global at 74-77; ACC = 103 last).
  - CRM offset 0x78 (`CRM.otghs`, the HS-PHY control register of the F405) is programmed by both bootloader and app.
  - F402 vs F405: both share the header and vector table; the OTGHS PHY setup (0x08023970) suggests F405 [M]. Package
    is not visible from code; PF4-PF7 and PD2 being bonded narrows it, check the marking [L].
- The app reads DEBUG_IDCODE (0xE0042000) in its factory-test code (0800fc34, "MCUPID") [H].
- Compiler: IAR EWARM (literal pools after functions, `__iar_data_init3` compressed initialisers) [M].

### Clock tree [H registers, M absolute frequencies]
`0801d8ea` (app) and `0800234e` (bootloader) are the same sequence:
- FLASH_PSR = 0x156; PWC LDO raised (PWC_LDOOV |= 3).
- HEXT on, wait stable; PLL source HEXT, PLL_NS = 72, PLL_MS = 1, PLL_FR = /4 (index 2 in table 0x0802d618) →
  **SCLK = 12 MHz × 72 / 4 = 216 MHz**; PLLU divider /18 → **48 MHz USB** from the PLL.
- AHB /1 (216 MHz), APB1 /2 (108 MHz, timers ×2 = 216 MHz), APB2 /1 (216 MHz, as programmed).
- SystemCoreClock variable 0x20000590 (app), 0x20000000 (bootloader); HEXT_VALUE 12 000 000 and HICK 8 MHz are
  the BSP constants used to compute it.

### SysTick [H] (`0802320c`, handler `08023234`)
- LOAD = SystemCoreClock / 50000 − 1 → **20 µs tick (50 kHz)**, 64-bit counter 0x200104C0 (`now()`), same as the mk3.
- Once main sets 0x200105B2 = 1: every tick → matrix scan step `08016018`; every 5th tick (100 µs) → LED refresh
  step `0801bb52`.
- Time constants count in 20 µs ticks: 501 = 10 ms, 1001 = 20 ms, 6001 = 120 ms, 12501 = 250 ms, 50001 = 1 s,
  100001 = 2 s, 150001 = 3 s, 250001 = 5 s.

### TMR3 [H] (init `0801e3ec`, IRQ 29 `0801e4c0`)
- PR = 21599, DIV = 0 at 216 MHz → **10 kHz (100 µs)**, NVIC priority 2.
- ISR order: `0801dde4` ADC/mux block → `0801ce04` LCD DMA state machine → `0800c408` USB-MIDI TX/RX service →
  (not in test mode) `0801d48c` and `080199e8` (one pad per tick).

### Other interrupts [H]
- OTGFS1 IRQ 67 → `0802d120` (Artery USB device stack). Every other vector is a `b .` stub. No EXTI, no watchdog, DMA
  completion is polled.

---

## 2. Init order (app main `0802ced4`)

1. VTOR = 0x0800C000 (`0801d460`); bootloader copy check (`update-protocol.md` §5).
2. `0801af54` flash data repair/mirror (§9), `0801d864` hardware init: clocks `0801d8ea`, SysTick, option-byte check
   `0801e648/0801e614`, DMA1/DMA2 reset, all NVIC disabled, then `0801e218` LED SPI1, `0801dbaa` ADC1, `0801e3ec`
   matrix + TMR3, `0801d97a` LCD SPI2, `0801e392` PA7/PF4/PF5 inputs, `0801e508` USART1, `0801db2a`, `cpsie i`.
3. `0801ba40` LED init, `0801caa8` LCD init.
4. Boot-time combo on row PF7 (same scan as the bootloader, 20 ms settle): **SHIFT + BANK (PC11 + PC8) → factory test
   mode** (flag 0x200105D0; plus PLUGIN/DAW (PC12) clears 0x2000089D). Avoid this combo.
5. USB init `0802d218`, restore last program (journal 0x3A800) and arp pattern (journal 0x39000), main loop:
   `0801bc2a, 08020800 (knobs/encoder/wheels), 08016110 (matrix events), 08013038 (UI), 0802d298 (HID C4), 08010148`.

Option bytes: `0801e648` reads USD data0/data1 (0x1FFFF804/806); if bit 15 is set `0801e614` erases the user system
data and rewrites it, keeping FAP = 0xA5 (unprotected) [H code, M purpose: factory-test status like the mk3].

---

## 3. Key and button matrix [H] (scan `08016018`, decode `08016120`)

- 11 drive lines, active low: idx 0..7 = PC0..PC7, idx 8 = **PF6**, idx 9 = **PF7**, idx 10 = **PD2**.
  Sense lines PC8..PC15 (IDR >> 8), active low.
- One step per 20 µs SysTick: read PC[15:8]; XOR with the last state of the current line (0x20010420[11]); on change
  push {line, bits, changed, t64} into a 32 × 16 B ring at 0x2000F2C0; drive all lines high; line = (line+1) % 11;
  pull the next line low. Full scan **220 µs**, 20 µs time stamps. (Confirmed by running the SysTick handler in
  `hwtrace.py --call 0x08023234:30`.)

### Keys (25, two contacts each)
- Lines 0..7 in pairs (0,1), (2,3), (4,5), (6,7); k = (line >> 1) × 8 + bit, **key = 27 − k** (key 0 = lowest C).
- **Even line = first contact** (stores t1 in the 40-byte key record at 0x2000E0A0 + key × 0x28); **odd line = second
  contact** → dt = t2 − t1 → velocity → note-on. Release: the even contact opening sends the note-off. Same scheme as
  the mk3.
- Velocity (`08016120`): thresholds T0..T3 = **4800, 1000, 400, 140 ticks** (96, 20, 8, 2.8 ms) at 0x20000348, values
  V = 120, 64, 32, 0 at 0x20000350, piecewise-linear between them, MIDI velocity = 128 − v. For keys whose semitone
  bit is set in **0x054A** (C#, D#, F#, G#, A#: the black keys, table 0x0801E74E indexed by key mod 12) every T is first
  scaled by 0x20000894 / 10 (= 9 → 0.9).
- Three keyboard curves are stored in the settings page at 0x2C (defaults 0x0802D470): {6400, 2000, 800, 140, 9},
  {4800, 1000, 400, 140, 9}, {3200, 800, 300, 100, 9} — u16 T0..T3 + black-key scale; the Global menu's KbdCrv
  "Light / Norm / Heavy" picks one [H values, M names].

### Buttons
- Lines 8..10, **button idx = (line − 8) × 8 + bit**; state records 0x2000F4C0 + idx × 16. Polled one per main-loop
  pass: ≥ 10 ms → press `0801f8ea`, ≥ 2 s → long (stub), ≥ 5 s → very long `0802012c`, release → `0801fed8`.
  Factory-test mode uses `08015526` / `080156c0` instead.
- Each button sends a CC on the DAW port (`08020328` → `0800c2b6`), value 127 on press, 0 on release.

| idx | drive × sense | Button | CC | Evidence (press handler `0801f8ea`) | LED object (§6) | Conf |
|---|---|---|---|---|---|---|
| 0 | PF6 × PC8 | **OCT −** (SHIFT: PROG EDIT) | — | octave −1, both OCT = reset; SHIFT → "a control / to edit" `08013cb0` | 0 | H |
| 1 | PF6 × PC9 | **OCT +** (SHIFT: SAVE) | — | octave +1 (max 8); SHIFT → "Save To" `08013420` | 1 | H |
| 2 | PF6 × PC10 | **ARP** (SHIFT: CONFIG) | — | sets ARP-held flag, "Arp Setup" `0801270c`; release toggles arp | 2 | H |
| 3 | PF6 × PC11 | **LATCH** (SHIFT: FULL LEVEL) | — | toggles latch `08018f50`; SHIFT → `0801a47a` | 3 | H (SHIFT M) |
| 4 | PF6 × PC12 | **NOTE REPEAT** (SHIFT: CONFIG) | — | "Note Repeat" `08012ecc` | 4 | H |
| 5 | PF6 × PC13 | **TAP TEMPO** (SHIFT: METRONOME) | 82 | tap interval 250 ms-2 s, BPM = 60 s / interval `08018c76` | 5 | H |
| 6, 7 | PF6 × PC14/15 | unused | | | | H |
| 8 | PF7 × PC8 | **BANK A/B** | 12 | toggles pad bank 0x200105C6 `0801a40c` | 6 (bicolour) | H |
| 9 | PF7 × PC9 | **−** | 80 | | 7 | U |
| 10 | PF7 × PC10 | **+** | 81 | | 8 | U |
| 11 | PF7 × PC11 | **SHIFT** | 17 | sets shift flag 0x2001057A | 9 (GPIO PB9) | H |
| 12 | PF7 × PC12 | **PLUGIN/DAW** (SHIFT: USER PRESETS) | — | mode toggle `0801b33e`; SHIFT → "Load Program" `08013354` | 10 (bicolour) | H |
| 13 | PF7 × PC13 | **UNDO** (SHIFT: REDO) | 73 | | 11 | H |
| 14 | PF7 × PC14 | **encoder push** | 13 | "Enter" per screen | none | H |
| 15 | PF7 × PC15 | unused | | | | H |
| 16 | PD2 × PC8 | **LOOP** (SHIFT: GLOBAL) | 74 | SHIFT → "Global" `0801371c` | 12 (GPIO PB7) | H |
| 17 | PD2 × PC9 | **STOP/PLAY** (SHIFT: CONTINUE) | 76 | | 13 | U |
| 18 | PD2 × PC10 | **RECORD** (SHIFT: QUANTIZE) | 77 | | 14 | U |
| 19 | PD2 × PC11 | **OVERDUB** (SHIFT: AUTOMATION) | 78 | | 15 | U |
| 20..23 | PD2 × PC12..15 | unused | | | | H |

Names come from what each handler does and shows (strings in brackets) and the bootloader's SHIFT + UNDO check; every
name was confirmed by pressing each button on the unit (LOOP 16, STOP/PLAY 17, RECORD 18, OVERDUB 19, − 9, + 10). The factory-test handler lights LED object n for button
n in the order above, which ties every LED to its button.

### Boot-time combos (row PF7)
- Bootloader: **SHIFT (PC11) + UNDO (PC13) → update mode** (`update-protocol.md` §3).
- App: **SHIFT + BANK A/B → factory test mode**; adding PLUGIN/DAW changes a test flag.

---

## 4. Analog: ADC, mux, knobs, pads, wheels

### ADC1 [H] (init `0801dbaa`, per-TMR3 block `0801dde4`, getter `0801dfe2`)
- 12-bit, scan of **6 channels IN0..IN5 (PA0..PA5)**, sample time code 7 (longest), calibrated at init. DMA1 channel 2
  (DMAMUX request 5 = ADC1), 16-bit, 6 transfers into one of two 12-byte buffers at 0x20010388 (ping-pong).
- Every TMR3 tick (100 µs) when the block is done: stop DMA, advance the mux address `(addr + 1) & 7` on PB0..PB2
  (`0801dffc`), re-arm, start, then process the finished block. One mux position per block → full sweep **800 µs**.
- Slots 0x2000FE10 + id × 8 = {u16 out, u16 filt, u16 min, u16 max}:
  - id 0..3: PA0 at mux position & 3; id 4..7: PA1 at mux & 3 (positions 4-7 overwrite 0-3: only 4 inputs per pin
    are meaningful) [H code; hardware likely a 4-channel mux or the upper half unused, M]
  - id 8..15: PA2 at mux 0..7; id 16..23: PA3 at mux 0..7
  - id 24: PA4, id 25: PA5, every block, with auto-expanding calibration (min/max move by 60 when exceeded by 120),
    out = (filt − min) × 4095 / (max − min)
- Filter: no averaging; hysteresis on each sample: change < 21 ignored, 21..40 → ±1, ≥ 41 → jump.

### Mux settling and the pad crosstalk (found on the unit, fixed in OPEN MPK4) [U symptom, M model]
- Symptom (40.01): a hard press fires a ghost note on the pad **sampled next on the same ADC line**: pad 5 (PA0 Y1) →
  pad 2 (PA0 Y2), pad 4 (PA0 Y0) → pad 5 (PA0 Y1), pad 1 (PA0 Y3) → pad 4 (PA0 Y0, sampled after positions 4-7, so
  position 7 reads pad 1's level: either Y4-Y7 repeat Y0-Y3 or they float and keep the charge). Ghost peak about
  240/1023 after a saturated pad. All ghosts are on PA0, none on PA1.
- Timing of the stock sequence (and 40.01): ADC clock = AHB / 8 = **27 MHz** (ADCCOM.cctrl 0x00060000; datasheet max
  28 MHz). Sample time 239.5 cycles = **8.87 µs**, conversion 12.5 cycles; **252 cycles = 9.33 µs per channel**, 56 µs
  for the 6-channel scan. The mux address changes and the scan starts in the same tick, so IN0 (PA0) stops sampling
  8.9 µs after the switch and IN1 (PA1) 18.2 µs after it.
- The ADC's own input is not the problem: the datasheet allows R_AIN up to 50 kΩ at 239.5 cycles (C_ADC 8.5-13 pF).
  What is slow is the **mux output node** (mux, pin and board capacitance) recharged through the FSR divider's high
  source impedance when the mux moves from a pressed pad to a released one. Single-pole fit to the unit: residual
  240/1023 = 23 % at 8.9 µs → **τ ≈ 6 µs**. The same τ predicts 23 % × e^(−9.33/6) ≈ 5 % ≈ 50/1023 on PA1, below the
  209 trigger threshold: which is why every ghost was on PA0. The one-parameter model explains all observations.
- Fix (OPEN MPK4, `firmware/src/board.c`): the scan of a block starts **one 20 µs tick after** the mux switch (tick 0:
  store the finished scan, switch the mux; tick 1: start the scan). PA0 then stops sampling at 20 + 8.87 = 28.9 µs:
  e^(−28.9/6) ≈ 0.8 % ≈ 8/1023 (PA1: 38.2 µs, ≈ 2/1023), far below the 62 release threshold even if τ were 50 %
  larger (e^(−28.9/9) ≈ 4 % ≈ 41/1023). The scan ends 76 µs into the 100 µs block, so the rate stays **10 000
  blocks/s** (full mux sweep 800 µs) and the thresholds stay stock.

### Knobs: 8 endless dual-wiper pots [H] (`08020800`, records 0x2000FEE0 + k × 0x18)
- Phase A slot = table 0x0802D75C `09 0C 0F 08 0A 0E 0D 0B` (PA2 mux Y1, Y4, Y7, Y0, Y2, Y6, Y5, Y3 for K1..K8);
  phase B slot = table 0x0802D764 `15 13 12 14 17 10 11 16` (PA3 mux Y5, Y3, Y2, Y4, Y7, Y0, Y1, Y6).
  K order = table index: index 0 is the top-left knob K1, K1-K8 in panel order, clockwise = positive [U].
- Same algorithm as the mk3: with A, B the slot values and the previous ones,
  A ≥ 0xE66: Δ = (Bprev − B)·180/4095; A < 0x19A: Δ = (B − Bprev)·180/4095; else B ≥ 0x801: Δ = (A − Aprev)·180/4095;
  else Δ = (Aprev − A)·180/4095. SHIFT divides Δ by 4 (fine). Idle ≥ 200 ms (10001 ticks) → first step forced and a
  larger dead band. Acceleration tables at 0x0802D7D4 / 0x0802D7DC.

### Push encoder [H] (`0802164c`)
- Quadrature on **PF4/PF5** (pull-ups), 2-bit state = GPIOF[5:4]. On each change into state 3 after ≥ 3 transitions
  the direction comes from the previous state (1 → −1, 2 → +1): one count per full cycle (detent). Every 10 ms the
  accumulated count is applied to the current screen, or sent as **CC 14** relative (1..63 up, 128 − n down) on the
  DAW port. Push = matrix button 14.

### Pads: 8 FSR pads, velocity + pressure [H core, M details] (`080199e8`, one pad per TMR3 tick)
- Slot per pad from table 0x0802D7E4 = `03 02 04 00 01 06 05 07` (pad 1..8 → PA0 Y3, PA0 Y2, PA1 Y0, PA0 Y0, PA0 Y1,
  PA1 Y2, PA1 Y1, PA1 Y3). Raw value >> 2 (10-bit), pad record 0x2000F640 + pad × 0x30.
- Trigger when value ≥ **209** (0x20000564), release threshold **62** (0x20000568); peak window 20 ms (1001 ticks),
  50 ms and 250 ms timers for aftertouch (channel or poly, Global "Aft"), same structure as the mk3.
- Pads 1-4 are the bottom row, 5-8 the top row (notes 36-43 on channel 10 in the bring-up build) [U].
- Pad index 0 = pad 1: SHIFT + pad 2/3/4 select Program Change / CC / Note mode, SHIFT + pad 5 toggles chords, pad 6
  chord config, pad 7 scales, pad 8 scale config — exactly the printed labels [H].

### Wheels [H] (`0802139c`)
- Slot 24 (PA4): **pitch bend**, centre from settings, dead zone ±300 counts, 14-bit output (0x2000 ± 0x1FFF).
- Slot 25 (PA5): **mod wheel** [U].
- Calibration (settings page 0x20..0x2F, see §9; "VR UP/DOWN Setting OK!", "VR Reset!" in `08015c1c` / `0801e110`):
  defaults max 0x0C17, min 0x0514, centre 0x0800 per wheel.

---

## 5. Sustain and DIN MIDI [H]
- Sustain: PA7 input pull-up, polled (`08018fd4`), 5 ms debounce (251 ticks), polarity = global setting "Sust"
  (program byte 0x15). Sends CC64 127/0 on cable 0 and cable 4 (DIN), and shows "SUST".
- DIN out: **USART1 TX on PB6 (AF7), 31250 baud**, TX only (CTRL1 = UEN | TEN), DMA1 channel 4 (DMAMUX 0x19 = USART1_TX)
  from a buffer (`0801e508`, `0800fb90`). USB cable 4 "Din Port" OUT is forwarded here. No MIDI in.

---

## 6. LEDs [H] (init `0801e218` / `0801ba40`, refresh `0801bb52`, set `0801bc36`)

### Chain: 40 outputs on SPI1 + 2 GPIO LEDs
- SPI1 master TX only, 8-bit, mode 0, MSB first, divider /64 (≈3.4 MHz at 216 MHz APB2). DMA1 channel 3 (DMAMUX 0x0B =
  SPI1_TX), **5 bytes per frame** → 40 outputs: 5 × 8-bit serial-in latches (74HC595-type) [H count, M part].
- Software PWM, **64 levels**: frame table 0x2000F7C0 = 64 frames × 5 bytes; LED bit n = byte n >> 3, bit n & 7;
  **0 = on** (active low); brightness b clears the bit in frames 0..b−1.
- Every 100 µs alternately: PB4 low + start a 5-byte DMA of frame f; then wait DMA done + SPI not busy, PB4 high
  (latch), f = (f + 1) & 63. One frame per 200 µs → **12.8 ms PWM period (78 Hz)**.
- Two LEDs are on plain GPIOs with their own 64-entry on/off tables: **SHIFT on PB9** (table 0x200100B8, LED object
  at 0x20000120) and **LOOP on PB7** (table 0x200100F8, object 0x20000180).
- PB8 goes high after all LEDs are cleared at init: chain enable, active high [U].
- `led_set(obj, b)` (`0801bc36`), b = 0..64. Unlit button LEDs idle at brightness 4 (the dim glow).

### LED objects (0x20000000 + n × 0x20, first byte = chain bit) and pad RGB (0x20000200 + p × 0x28, 3 chain bits)

| obj | bit | LED | | obj | bit | LED |
|---|---|---|---|---|---|---|
| 0 | 0x18 | OCT − | | 8 | 0x20 | + |
| 1 | 0x1F | OCT + | | 9 | PB9 | SHIFT |
| 2 | 0x1E | ARP | | 10 | 0x27 / 0x26 | PLUGIN/DAW (bicolour) |
| 3 | 0x1D | LATCH | | 11 | 0x24 | UNDO |
| 4 | 0x1C | NOTE REPEAT | | 12 | PB7 | LOOP |
| 5 | 0x1B | TAP TEMPO | | 13 | 0x23 | STOP/PLAY |
| 6 | 0x1A / 0x19 | BANK A/B (bicolour: the object's bit is switched) | | 14 | 0x22 | RECORD |
| 7 | 0x25 | − | | 15 | 0x21 | OVERDUB |

| pad | chain bits (struct order) | | pad | chain bits |
|---|---|---|---|---|
| 1 | 0x10 0x11 0x12 | | 5 | 0x0C 0x0D 0x0E |
| 2 | 0x09 0x0A 0x0B | | 6 | 0x0F 0x00 0x01 |
| 3 | 0x13 0x14 0x15 | | 7 | 0x02 0x03 0x04 |
| 4 | 0x16 0x17 0x08 | | 8 | 0x05 0x06 0x07 |

Pads use bits 0x00-0x17 (the first three bytes of the frame), buttons 0x18-0x27. Inside each triple the struct order
is **red, green, blue** [U]; the 14 single + 2 bicolour + 24 pad channels = 42 = 40 chain + 2 GPIO, which matches Akai's spec.

---

## 7. LCD: ST7735S-class, 160 × 80, RGB565, SPI2 [H]

- Bus: **SPI2** master TX only (1-line bidirectional, transmit), 8-bit, mode 0, MSB first, divider /8 →
  **13.5 MHz** (APB1 108 MHz) [H divider, M clock]; DMA1 channel 1 (DMAMUX 0x0D = SPI2_TX), memory → SPI, byte-wide.
- Pins: SCK PB13, MOSI PB15 (AF5), **CS PB12**, **D/C PB14** (0 = command), **RESET PB11**, **backlight PB10**.
- Command byte `0801ca08`: PB14 low, PB12 low, write, wait, PB12 high. Data byte `0801ca58`: same with PB14 high.
- **Init sequence** (`0801caa8`, also the exact SPI2 stream captured by `hwtrace.py`):
  ```
  RESET: PB11 high, 40 µs, low, 1 ms, high, 40 µs
  11                      SLPOUT, then wait 120 ms (6001 ticks)
  B1 05 3C 3C             frame rate (normal)
  B2 05 3C 3C             frame rate (idle)
  B3 05 3C 3C 05 3C 3C    frame rate (partial)
  B4 07                   column inversion control
  C0 E9 09 04             power control 1
  C1 C5                   power control 2
  C2 0D 00                power control 3
  C3 8D 6A                power control 4
  C4 8D EE                power control 5
  C5 15                   VCOM
  36 68                   MADCTL: MX | MV | BGR  (landscape, BGR panel)
  3A 05                   COLMOD: 16 bit/pixel (RGB565)
  2A 00 18 00 67          CASET 24..103 (overwritten by the frame window below)
  2B 00 00 00 9F          RASET 0..159
  E0 07 0E 08 07 10 07 02 07 09 0F 25 36 00 08 04 10    gamma +
  E1 0A 0D 08 07 0F 07 02 07 09 0F 25 35 00 09 04 10    gamma −
  FC C0                   (vendor command, as sent)
  3A 05                   COLMOD again
  13                      NORON
  29                      DISPON
  then PB10 high (backlight)
  ```
  The B1-B4 / C0-C5 / E0-E1 set and their parameter counts are the ST7735S command set [H that it is ST7735S-class,
  M exact controller].
- **Resolution 160 × 80** [H]: frame window `2A 00 00 00 9F` / `2B 00 18 00 67` (x 0..159, y 24..103 in controller
  space: the 80-row panel sits at **row offset 24** with MV set; `0801cf02` adds it), pixel writer `0801d006` clips
  x < 160, y < 80, the framebuffer is 160 × 80 × 2 = 25 600 bytes, and SysEx 0x71 dumps 160-pixel rows × 80.
- **Colour format**: RGB565, stored **big-endian** in the framebuffer (high byte first, `0801d006`), sent as-is by DMA
  (MSB first, as the controller expects). Panel is BGR (MADCTL bit 3): send RGB565 normally.
- Framebuffers: **two**, 0x200008A0 and 0x20006CA0 (index 0x200105AA). Refresh `0801ce04` in the TMR3 ISR: when a
  frame is flagged (0x200105AC), DMA 25 600 bytes with CS low, D/C high; the address window is re-sent every 3 s.
  At 13.5 MHz a full frame takes ≈15 ms (≈60 fps ceiling at this clock).
- Fonts "Arial16h" / "Arial24h" and bitmaps live at ~0x08024000-0x0802D000 [H strings, M extent].

---

## 8. Stock SysEx (app parser around `0800c93c`)

Format **`F0 47 <dev> 5D <cmd> <lenH> <lenL> <data…> F7`**, lengths 14-bit (7 + 7). `dev` is stored, not checked.
Replies use `F0 47 00 5D <cmd> <lenH> <lenL> … F7` (`0800f1f8` / `0800f284`) on the port the request came from.
Commands without payload are answered at the length byte; with payload they enter a per-byte state (`0800c986`).

| cmd | dir | len | What it does | Conf |
|---|---|---|---|---|
| **0x66** | → | 1 | **Get program p**: reply **0x67**, len 0x114: `p` + **275 bytes**. p = 0 current (RAM 0x2000F900), 1..16 stored (flash 0x3D000 + (p−1) × 0x200) | H |
| **0x64** | → | 0x114 | **Write program p**: `p` + 275 bytes (same layout as 0x67). p = 0 edits RAM; 1..16 rewrites the flash page and its mirror (`0801b4ba`), applies at the last byte | H |
| 0x62 | → | 1 | select program / mode `p − 1` (`0801b33e`) | H |
| 0x60 | ↔ | 3 | state query → reply 0x60, 11 bytes (8 knob values, bank, and two state bytes) | H |
| 0x61 | → | 4 | send two MIDI messages from the payload (CC + note style, `0800c2b6`/`0800c2f6`) | M |
| 0x6A | ↔ | n × 3 | get/set parameter by 14-bit index (< 0x84) through the pointer table 0x20000354 → reply 0x6A (index, value) | H |
| 0x6B | ↔ | 0 / n | get (16 bytes) / set the current arp pattern | M |
| 0x6C | ↔ | 0 / n | get / set tempo (14-bit, 0x2001054E) | H |
| 0x6D | ↔ | 0 / n | get the current program's 16-byte name (0x2000F900) / set it | H get, M set |
| 0x6E | ↔ | n | knob/encoder state, reply 0x6E len 0x11 | M |
| 0x68 | ↔ | 0 | reply 0x69, 1 byte | M |
| 0x70 | → | n | accepted only from one cable (0x2000089C); pad/LED colours (`0801c20a/0801c236`) | M |
| 0x71 | ↔ | 0 | **screen dump**: replies 0x71 in 30-row chunks, each pixel as R5 G6 B5 bytes | H |
| 0x72, 0x73 | → | n | display text / screen control (`0801d006`, `0801cf5c`) | M |
| **0x74** | → | 0 | **reset into the bootloader update mode** (NVIC_SystemReset at the length byte) | H |
| 0x79 | → | n | write settings page (`0801b64e`) | M |
| 0x10-0x15, 0x19, 0x1C, 0x1D, 0x2A-0x2E, 0x3A, 0x3B, 0x5A | ↔ | various | DAW/plugin integration (pad and LED feedback, mode, bank (0x3A), octave (0x3B), 0x5A = pad thresholds as nibbles, 0x13 = 10-byte state) | M |
| `F0 7E <id> 06 01 F7` | ↔ | | universal identity request → identity reply (seen live in `device-probe.md`) | H |
| `F0 00 20 6E <dev> …` | ↔ | | **inMusic factory protocol** (state 4): cmd 1 writes settings + test screen, 2 returns the serial, 4 runs the factory tester `0800fc34` ("erase", ProductSN/PCBSN writes, T20/A10 status). **Never send.** | M |

**Preset backup (read-only):** for p in 0..16 send `F0 47 00 5D 66 00 01 <p> F7`, store each `F0 47 00 5D 67 02 14 …
F7` (283 bytes). Restore later with cmd 0x64 (`F0 47 00 5D 64 02 14 <p> <275 bytes> F7`). The stored program starts
with its 16-byte name ("DAW", "PLUGIN", "USER1".."USER13", "NKS" in stock). Global settings live in the settings page
(§9), which the bootloader keeps; arp patterns (0x3A000) are not covered by 0x66 [M: use 0x6B per pattern].

---

## 9. Flash map [H] (`0801af54` load/repair, `0801b64e` settings save, `0801b4ba` program save)

| Range | Use | Notes |
|---|---|---|
| 0x00000-0x05FFF | Akai bootloader | marker 0x06 at 0x5FFF |
| 0x06000-0x0BFFF | staged bootloader copy | see `update-protocol.md` §5 |
| 0x0C000-~0x2E1FF | app code + const data; fonts/bitmaps ~0x24000-0x2D000 | zero-filled after the end |
| 0x38FFE-0x38FFF | app-valid bytes (00 00) | 0xFF → bootloader stays in update mode |
| 0x39000-0x397FF | journal: last arp pattern (byte entries, last non-0xFF wins, page erased when full) | `0801b858` / `0801b8d4` |
| 0x39800-0x39FFF | mirror of the arp-pattern page | marker 0x5A at the last byte |
| 0x3A000-0x3A7FF | **16 arp patterns × 0x80** (25 bytes used each), marker 0x5A at 0x3A7FF | `0801b786`, `0801b900` |
| 0x3A800-0x3AFFF | journal: last program / mode (0..15) | `0801b75a`, `0801b6de` |
| 0x3B000-0x3CFFF | mirror of the program pages | |
| 0x3D000-0x3EFFF | **16 programs × 0x200** (275 bytes used, marker 0x5A at +0x1FF) | `0801b620`, `0801b4ba` |
| 0x3F000-0x3F7FF | **backup of the settings page** (never touched by the bootloader) | `0801b64e` writes both |
| 0x3F800-0x3FFFF | **settings page**, mirrored to RAM 0x2000D0A0 | below |

Repair at boot (`0801af54`): for each program, arp page and the settings page, if the primary's marker (0x5A, or
version bytes ≠ 0xFF for settings) is missing and the mirror's is present, the primary is rebuilt from the mirror; if
only the primary is valid, the mirror is rewritten. A stock update leaves the mirrors blank, so the first boot after an
update copies primary → mirror.

### Settings page layout (0x3F800, RAM 0x2000D0A0)

| Offset | Contents | Kept by the bootloader |
|---|---|---|
| 0x00 | ProductSN, 16 bytes ASCII ("<unit serial>" on the probed unit; USB serial string) | always |
| 0x10 | PCBSN, 16 bytes | always |
| 0x20 | wheel 0 (pitch, [U]) calibration: u16 max, u16 min | always |
| 0x24 | u16 centre wheel 0, u16 centre wheel 1 | always |
| 0x28 | wheel 1 (mod) calibration: u16 max, u16 min | always |
| 0x2C | 3 keyboard curves × {u16 T0..T3, u8 black-key scale} | if layout byte equal |
| … | global settings | if layout byte equal |
| 0x7EF | settings init flag (0 → defaults are written, then 2) | if layout byte equal |
| 0x7F0 | 09 E8 00 5D FF | from image |
| 0x7F5 | layout byte (0x02) | from image |
| 0x7F6 | firmware version BCD (01 41) | from image |
| 0x7FE | BE sum16 of the whole image | from image |

### OPEN MPK4 storage (`firmware/src/storage.c`, region from `firmware/ld/app.ld`)
- **Region 0x2C000-0x387FF** (25 sectors of 2 KiB, 50 KiB, since 40.02; 40.01 used the stock app-data pages
  0x39000-0x3EFFF): between the application (0xC000-0x2BFFF, 128 KiB) and the sector holding the app-valid bytes,
  inside the range the bootloader erases on every update (C1) and otherwise writes only with the image's bytes, which
  ship it erased. Never 0x0000-0xBFFF, never the app, never the sector holding the app-valid bytes (0x38800-0x38FFF),
  never 0x3F000-0x3FFFF (settings backup, serials, **wheel calibration**: read-only, `inputs.c` reads the calibration).
  A firmware update therefore wipes the stored slots, so the line between app and storage can move in any release.
- **Guard**: `ld/app.ld` asserts the rules (whole sectors, inside the C1 erase range, clear of 0x0000-0xBFFF, the app,
  the app-valid sector and 0x3F000-0x3FFFF); `tools/mpk4_layout.py` `storage_errors()` checks the same on the image. `flash_op()` (the only code that starts an erase or program) refuses any address outside it before touching a
  FLASH register. `tools/fw_smoke.py` models the controller and fails on any erase/program outside the region, and
  shows that an image with the guard patched wider is caught.
- **Slots**: 8 patterns + settings (with the song) + scratch (the storage check); opaque blobs up to 6 sectors
  (12 144 bytes: a full 2000-event pattern). One part per
  sector: 24-byte header {magic, seq, slot, part, nparts, format, len, blob_len, CRC-32 data, CRC-32 header}, then the
  data. Per slot the newest blob whose parts are all valid is current.
- **Power loss**: a write programs the data into erased sectors (each word read back), checks the source did not
  change, then programs the headers (commit marker last). The old blob is untouched until the new one is complete, then
  becomes garbage. Garbage is erased oldest seq first, so a superseded or deleted copy can never come back. A cut at
  any point leaves each slot with exactly its old or its new blob (`fw_smoke.py` cuts at every operation of a small
  write, sampled operations of a two-sector write, every erase of a delete).
- **Timing** (datasheet AT32F405xC: word program 40-42 µs, 2 KiB sector erase 13.2-16 ms, single bank: no flash
  fetch or read while busy). `flash_op()` runs from RAM; during an operation only interrupts whose handler is in RAM stay
  enabled: the 50 kHz tick (matrix scan with timestamps, encoder, ADC blocks, LED PWM, DIN out) and SysTick, with VTOR
  on a RAM copy of the vector table. USB's interrupt waits at most one erase; the USB core NAKs meanwhile, nothing is
  lost. `storage_poll(idle)` from the main loop programs at most 4 words per call (≈ 0.17 ms) at any time and erases at
  most one sector per call, only when the caller passes idle. The app passes `app_quiet()`: nothing held or moving,
  no note sounding or scheduled, no arp running, and no loop event, clock-out tick or click due within 20 ms. During an idle erase the main loop
  pauses ≤ 16 ms: input events are queued by the tick with exact timestamps and sent after it.
- **Wear**: 100 k erase cycles per sector, 10 years retention at 105 °C (datasheet DS AT32F405/402 v2.02, table 20).
  Allocation is round-robin from after the newest sector, so rewrites rotate over every sector not holding a blob (8-16
  of the 25 with typical patterns). The app saves at STOP, at a pattern switch and after a minute untouched, never
  while recording (`app_store.c`): about 40 sectors an hour of play, against about 280 in 40.02 (which saved after every
  edit). At 4 hours a day that is 14-28 years to 100 k erases (40.02: 2-4 years).

---

## 10. RAM map [H addresses, M boundaries]

App (SP 0x200115F0, ~70 KB of the F405's 96 KB):

| Range | Use |
|---|---|
| 0x20000000-0x200002FF | LED objects (16 × 0x20) and pad RGB objects (8 × 0x28) |
| 0x20000348 / 0x20000350 | key velocity thresholds / values |
| 0x20000564 | pad thresholds (209, 62, …) |
| 0x20000590 | SystemCoreClock |
| 0x20000724 / 0x20000738 | USB device / configuration descriptors |
| 0x200008A0, 0x20006CA0 | LCD framebuffers (2 × 25 600 B) |
| 0x2000D0A0 | settings page mirror (2 KiB); 0x2000D8A0 page buffer for flash rewrites (2 KiB) |
| 0x2000E0A0 | key records (25 × 0x28) |
| 0x2000F2C0 / 0x2000F4C0 | matrix event ring / button states |
| 0x2000F640 | pad records (8 × 0x30) |
| 0x2000F7C0 | LED PWM frames (64 × 5) |
| 0x2000F900 | current program (275 B), 0x2000FD14 current arp pattern |
| 0x2000FE10 | analog slots (26 × 8) |
| 0x2000FEE0 | knob records (8 × 0x18) |
| 0x200100B8 / 0x200100F8 | SHIFT / LOOP GPIO-LED PWM tables |
| 0x20010388 | ADC DMA buffers (2 × 12 B) |
| 0x200104C0 | 64-bit tick counter |
| ~0x200105F0-0x200115F0 | stack |
| 0x200115F0-0x20017FFF | unused (~26 KB) |

Bootloader: SP 0x200081E8; tick 0x200071D0, HID OUT buffer 0x20007178, reply 0x20007198, last-page staging 0x20006544.

---

## 11. USB (app) [H]
- Device: VID 0x09E8, PID 0x005D, EP0 64, strings 1/2/3, bcdDevice = firmware version.
- Configuration (176 bytes, RAM 0x20000738): IF0 HID (EP 0x81 IN / 0x01 OUT, 32 B, 1 ms, same report descriptor as the
  bootloader), IF1 Audio Control, IF2 MIDI Streaming with **5 OUT cables** (embedded IN jacks 1-5 on bulk EP 0x02,
  64 B) and **4 IN cables** (jacks 6-9 on bulk EP 0x82, 64 B). Names: MIDI Port, DAW Port, Plugin Port, Software
  Control Port, Din Port (OUT only).
- HID in the app answers only `55 4F C4` with `55 49 E4` (`0802d298`).
- Core: AT32 OTGFS1 at 0x50000000, IRQ 67, clocked from PLLU 48 MHz.

---

## 12. Recovery paths
- **Bootloader update mode** via SHIFT + UNDO, always checked before the app runs (covers every app-side failure).
- **SWD** on PA13/PA14 (never reconfigured by stock code); pads not yet located on the PCB [L].
- **AT32 ROM bootloader** (BOOT0 high at reset; USART/USB DFU on this family) as a second path if BOOT0 is reachable [L].
- The option bytes are left unprotected (FAP 0xA5) by the stock app, so SWD can read and write flash [M].

---

## 13. Implications for OPEN MPK4 (checklist)
- Link at 0x0800C000; set MSP and VTOR yourself; reset USB/SPI2/DMA/SysTick left running by the bootloader.
- Clocks: copy `0801d8ea` (216 MHz, PLLU 48 MHz for USB).
- Timing that works on this hardware: 20 µs matrix step over 11 lines, 100 µs ADC/mux block with the scan started
  20 µs after the mux switch (§4, pad crosstalk), 100 µs LED latch step.
- LCD: copy the init of §7 exactly; draw 160 × 80 at row offset 24, RGB565 big-endian, DMA on SPI2. 13.5 MHz gives
  ~60 fps full-frame; raising the SPI clock (divider 4 → 27 MHz) is worth testing against the panel.
- Keep the stock SysEx 0x74 → `NVIC_SystemReset` so both flashers keep working.

## 14. Open items (need a look at the hardware)
Resolved on the unit (bring-up 40.01, `bringup-checklist.md` "Results on the unit"): MCU IDCODE 0x7005324C with 256 KiB
flash, 12 MHz crystal, LCD controller and stock init, pad RGB order, PB8 polarity, − / + and transport order, knob
order, pitch on PA4 / mod on PA5, pad rows.
1. MCU and LCD markings and the package (needs the case open).
2. PA0/PA1 pad muxing (only mux positions 0-3 used): 4052-type mux or half of a 4051 (page 4 of the bring-up build).
3. SWD pads and BOOT0 on the PCB.
