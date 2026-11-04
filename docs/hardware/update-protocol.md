# Akai MPK mini IV (AT32F405, PID 0x005D): firmware update protocol

Static analysis of stock firmware v1.41 only. Nothing was sent to any device and no downloaded program was run.
Same method and depth as the mk3 `docs/update-protocol.md`; this file replaces guesses in the earlier research
notes where they differ (corrections are listed in §8).

Confidence: **[H]** read from code or bytes, **[M]** strong inference, **[L]** guess, check on hardware.
Addresses are absolute (0x08xxxxxx), Thumb, no +1. "Offset" means image offset (address − 0x08000000).

Sources and tools (all in this repo):

- Akai's stock v1.41 image as `tools/fetch_stock.py` gets it (sha256 d196bc38…, byte-identical to the SIC
  `AD41_ICYH113M17_Y1-41_1717.bin`). The updater's embedded v1.27 image was used for comparison.
- `tools/re/tdis.py IMAGE all` writes `build/re/r0_08000000.lst` (bootloader), `build/re/r1_0800c000.lst` (app)
  plus `*_xref.txt` / `*_funcs.txt`; `tdis.py IMAGE fn ADDR` prints one function.
- `tools/re/raminit.py IMAGE 0x08000000` emulates the IAR C runtime to recover initialised RAM (the USB
  descriptors are stored compressed in flash; the raw bytes at 0x53A2 are not the descriptor).
- `tools/re/hwtrace.py` emulates init and ISRs and logs every peripheral access (used for the hardware map).
- The macOS updater's x86_64 disassembly (`LMPKMiniIVHIDEngine::*`, symbols present).

---

## 0. Summary

| Item | Finding | Conf |
|---|---|---|
| Transport | USB HID, vendor page 0xFFA0, 32-byte reports, no report ID, EP 0x81 IN / 0x01 OUT interrupt, 1 ms. | H |
| Bootloader enumeration | VID 0x09E8, PID **0x005D** (same as the app), bcdDevice 0x0200, iManufacturer/iProduct/iSerial = 1/2/3, **HID interface only** (no MIDI). The app has HID + Audio Control + MIDI Streaming, so the two modes can be told apart by descriptors, unlike the mk3. | H |
| Mode probe | `55 4F C4` → bootloader `55 49 F4 vH vL … [31]=02`, app `55 49 E4 00…` (app handler 0x0802D298 knows only C4). | H |
| Commands | C1 erase, C2 write 16 B, C3 finish, C4 version. C0 and anything else: no reply. | H |
| Erase range (C1) | **0x06000-0x3EFFF** (114 sectors of 2 KiB). Not 0x0000-0x5FFF, not 0x3F000-0x3FFFF. | H |
| Write guards (C2) | < 0x6000: acked F2, not written. 0x6000-0x3EFFF: programmed at once. **0x3F000-0x3F7FF: acked F2, not written.** 0x3F800-0x3FFFF: RAM staging, committed by the packet at 0x3FFF0. ≥ 0x40000: E2. | H |
| Bootloader self-protection | The bootloader never writes 0x0000-0x5FFF. **It does erase and rewrite the staged copy 0x6000-0xBFFF.** | H |
| Update-mode triggers | (1) software reset without the power-on flag (this is what SysEx 0x74 does), (2) byte 0x38FFE or 0x38FFF == 0xFF, (3) **SHIFT + UNDO** held at power-up (PF7 row, PC11 + PC13). Version bytes 0x3FFF6/7 are **not** checked. | H |
| Software entry | SysEx `F0 47 00 5D 74 00 00 F7` → app calls NVIC_SystemReset immediately (0x0800D8E0 → 0x0800C1E0). | H |
| Brick trap | Stock app main 0x0802CEF0: if byte 0x08005FFF ≠ byte 0x0800BFFF **and** 0x0800BFFF ≠ 0xFF → erase 0x0000-0x5FFF and copy 0x6000-0xBFFF over it, no verify, no error handling. | H |
| User data on update | C1 wipes 0x39000-0x3EFFF (16 programs + mirror, arp patterns + mirror, journals); they come back from the image. The settings page keeps the device's 44-byte header always and the rest only if the layout byte matches. | H |

---

## 1. Bootloader USB

### 1.1 Descriptors (from `raminit.py`, bootloader RAM after the IAR runtime) [H]

Device descriptor @0x20000058:
```
12 01 00 02 00 00 00 40 E8 09 5D 00 00 02 01 02 03 01
```
USB 2.0, EP0 64, VID 0x09E8, PID 0x005D, bcdDevice 0x0200, strings 1/2/3, one configuration.

Configuration @0x2000006C (41 bytes), bus-powered 100 mA, **one interface**:
```
09 02 29 00 01 01 00 80 32
09 04 00 00 02 03 00 00 00          IF0 HID, 2 endpoints
09 21 10 01 00 01 22 34 00          HID 1.10, report descriptor 52 bytes
07 05 81 03 20 00 01                EP 0x81 interrupt IN 32 B, 1 ms
07 05 01 03 20 00 01                EP 0x01 interrupt OUT 32 B, 1 ms
```
The HID report descriptor (52 bytes) is the mk3 one (`06 A0 FF 09 01 A1 01 … 95 20 91 02 C0 C0`), as on the live app
(`device-probe.md`). Strings in flash: "Akai Professional" (0x08005174), "MPK mini IV" (0x080051F0), configuration/
interface strings at 0x08005148/0x08005188 [M on which index uses which]. The serial number string is built at runtime
by 0x08004F40 from the **first 16 bytes of flash page 0x0803F800** (UTF-16 at 0x200000EA). The live unit reports
"<unit serial>", so that page holds the unit's serial [H code, M content].

The app's device descriptor (app RAM @0x20000724) is the same 18 bytes; bcdDevice is patched at run time to the
firmware version (the probe saw 0x0141) [H descriptor, M patch].

### 1.2 Receive path [H]

The bootloader main loop (0x08004DE2) calls the command handler 0x0800445A. It runs only when the OUT-report flag
0x200071E2 is set, copies nothing (the report is at 0x20007178), answers, then re-arms EP1 OUT (0x08001222) as its last
step. The OUT endpoint therefore NAKs until the previous report is processed: the host must do stop-and-wait.
Replies go out with 0x08004C4A(EP 0x81, 32 B) from the zeroed buffer 0x20007198.

---

## 2. Packet formats (byte level) [H]

Every packet is 32 bytes. Host → device `55 4F <cmd>`, device → host `55 49 <status>`; all other bytes 0.

### C4: version / mode probe
```
TX: 55 4F C4 00 … 00
RX: 55 49 F4 VH VL 00 … 00 02        VH, VL = flash bytes 0x0803FFF6, 0x0803FFF7 (v1.41 → 01 41); byte 31 = 0x02
```
Handler 0x080048A4. The app answers `55 49 E4` (0x0802D2DE).

### C1: erase
```
TX: 55 4F C1 00 … 00
RX: 55 49 F1 …                      sent after the erase finishes
```
0x080044E4: shows "Start", unlocks flash (0x08004A56, keys 45670123/CDEF89AB), clears status 0x34, then for
`a = 0x08006000; a < 0x0803F000; a += 0x800` sector-erases (FLASH_CTRL SECERS + ERSTR, 0x08004A76), locks, replies F1
and shows "Processing". **Erase status is ignored: F1 is always sent.** 114 sectors; the Akai updater waits 2000 ms
per command, which is tight for this; use ≥ 30 s.

### C2: write 16 bytes
```
off  0  1  2  3  4  5  6  7  8  9 …… 24  25…29  30  31
    55 4F C2 A3 A2 A1 A0 00 SQ D0 …… D15  00     CH  CL
```
- `A3..A0`: big-endian offset; the device ORs 0x08000000 (0x08004574-0x08004586).
- byte 7 = 0 and byte 8 = `(offset >> 4) & 0x3F` in the Akai updater (`SendMPKMiniIVFirmwareBlock`); **the device
  ignores both**.
- `CH CL`: big-endian 16-bit sum of D0..D15, checked at 0x080045CA-0x080045FE.

| Condition (address a = 0x08000000 + offset) | Action | Reply |
|---|---|---|
| a < 0x08006000 | nothing | F2 |
| a ≥ 0x08040000 | nothing | E2 |
| checksum mismatch | nothing | E2 |
| a < 0x0803F000 | program 4 LE words now (0x08004642-0x08004680) | F2 (program status ignored) |
| 0x0803F000 ≤ a < 0x0803F800 | **nothing** | F2 |
| a ≥ 0x0803F800 | copy 16 B to staging RAM 0x20006544 + (a − 0x0803F800) | F2 |
| a == 0x0803FFF0 | after staging, commit the last page (below) | F2 |

**Last-page commit** (0x080046C8-0x0800478A), only on the packet at 0x3FFF0:
1. `staging[0x000..0x02B] = flash[0x0803F800..0x0803F82B]`: the device's own 44-byte header is always kept
   (product serial, PCB serial, wheel calibration; see hardware map §9).
2. If `staging[0x7F5]` (the image's layout byte) == flash 0x0803FFF5, then `staging[0x02C..0x7EF]` =
   flash 0x0803F82C..0x0803FFEF: the user's global settings are kept. Otherwise the image's defaults are written.
3. Erase sector 0x0803F800 and program 0x200 words from staging.

Only `staging[0x7F0..0x7FF]` (VID, PID, FF, layout, version, checksum) always comes from the host. The staging buffer
is not initialised: **every packet 0x3F800-0x3FFE0 must be sent before 0x3FFF0.**

### C3: finish
```
TX: 55 4F C3 00 … 00
RX: 55 49 F3 …                      sent immediately
```
0x080047B6: lock flash, reply F3, wait 10 ms. If byte 0x08005FFF == byte 0x0800BFFF it shows "Completed" and
"vXX.XX" for 1 s. Then it sets 0x200071E1 = 1 and the main loop **jumps straight to the app (no reset)**:
`cpsid i; bx *(0x0800C004)`. USB, SysTick and the LCD are still configured by the bootloader at that point.

### No readback
There is no read command. The only integrity checks are the per-packet sum and the C4 version afterwards.

### Official updater sequence (`LMPKMiniIVHIDEngine::PerformUpdate`) [H]
```
C1 → F1                                  2000 ms
for off in 0 .. size-16 step 16:          every packet, including 0x0000-0x5FFF, in ascending order
    C2(off) → F2                         2000 ms
C3 → F3
```
`PerformPutDeviceIntoUpdateMode` sends the SysEx below on the MIDI port first, then rescans for the HID device.

---

## 3. Bootloader startup: when it stays in update mode [H]

Bootloader `main` = 0x08004C98 (called from the IAR `__cmain` 0x080050B8). SysTick = SystemCoreClock / 50000
(**20 µs** ticks, counter 0x200071D0, 0x080028BC). Clocks are the app's (216 MHz from a 12 MHz crystal, hardware map §1).

```
flags = CRM_CTRLSTS
if  POR flag && !SW-reset flag:  NVIC_SystemReset()                 (0x08004CBE: the first power-on always resets once)
elif POR flag &&  SW-reset flag: clear all reset flags (RSTFC)       (0x08004CE2, 0x08002AB2(0x00740018))
elif !POR flag && SW-reset flag: update = 1                          (software reset after the flags were cleared)
init (clock, SysTick, GPIO, LCD SPI2)                                 0x08002300
wait 5000 ticks (100 ms)
if byte 0x08038FFF == 0xFF or byte 0x08038FFE == 0xFF: update = 1    "app valid" bytes
else:
    GPIOC ODT = 0x00FF (PC0-PC7 high), PF6 high, PF7 low, PD2 high    select the button row on PF7
    wait 1000 ticks (20 ms)
    if PC11 == 0 and PC13 == 0: update = 1                           SHIFT (row PF7, PC11) + UNDO (row PF7, PC13)
if !update: cpsid i; bx *(0x0800C004)                                 MSP not reloaded, VTOR still 0x08000000
else: LCD "Upgrade" + "vXX.XX" (0x080043B0), USB init, loop on the HID handler until C3
```
- The PF7 × PC11 / PC13 positions are the app's button indices 11 and 13 (hardware map §3), which the app's own
  handlers identify as SHIFT (sends CC 17, sets the shift flag) and UNDO (CC 73; LED object 11). Akai's documented
  combo is SHIFT + UNDO. [H for pins and indices, H for the names via the app handlers]
- The bootloader's GPIO init (0x080023DE) makes PC8-PC15 inputs **without** internal pull-ups (the app does the
  same), so the sense lines rely on external pull-ups; PC0-PC7, PF6, PF7 and PD2 are push-pull outputs.
- No checksum, CRC, VID/PID or vector-table check is made on the app.
- The version bytes 0x3FFF6/7 are only displayed and returned by C4; they do not decide anything.
- Reset flag names from the AT32F402/405 header: bit 27 PORRSTF, bit 28 SWRSTF, bit 24 RSTFC.

What this means:
- Power-on: POR → one immediate software reset → flags cleared → normal boot. A later software reset (from the app)
  sees SWRST only → **update mode**. A pin reset or watchdog reset boots normally.
- **Any** `NVIC_SystemReset` in an app lands in the bootloader's update mode, not in a reboot. Power-cycling leaves it.
- The flags are sticky and the bootloader clears them only in the POR + SW case. After a C3 jump (no reset) the app runs
  with SWRSTF still set from the reset that entered update mode, so a later watchdog reset (no POR, SW still set) would
  land in **update mode**, while the same watchdog reset after a normal power-on boots the app. An app that wants one
  behaviour must latch and clear the flags itself (RSTFC); OPEN MPK4 does (startup.c), so its watchdog reset always
  boots straight back into the app. SysEx 0x74 still works: it sets SWRSTF afresh.
- Watchdog vs update mode [M]: the AT32 WDT is the STM32 IWDG design, which a system reset stops; if it kept counting
  through the software reset into update mode, the bootloader (which never feeds it) would reset every timeout and a
  flash started with SysEx 0x74 would break off (no brick: the app-valid bytes are written last, so the unit stays in
  update mode; replug and flash again). The first flash of a watchdog build checks it: `flash --write` enters via SysEx
  and takes ~30 s, far longer than the 0.25-0.45 s timeout.

---

## 4. Entering update mode from the running stock app [H]

The SysEx parser (byte state machine around 0x0800C93C) accepts `F0 47 <dev> 5D <cmd> <lenH> <lenL> …`:
position 3 (`dev`) is stored, not checked; position 4 must be 0x5D; `cmd` and the 14-bit length are read, and at the
length byte the command is dispatched (0x0800CC84 onward). For **cmd 0x74** the dispatcher calls 0x0800C1E0
immediately: `DSB; AIRCR = 0x05FA0004 | prigroup; DSB; b .`. No length, payload, F7 or port check.

```
F0 47 00 5D 74 00 00 F7     (the Akai updater's GetPutIntoUpdateModeSysexMessage)
```
It is the only system reset in the app (the only other AIRCR writer, 0x0801D33C, sets the priority group). The
bootloader then sees a software reset without the POR flag and stays in update mode (§3).

---

## 5. The brick trap: the stock app's bootloader copy [H]

App `main` 0x0802CED4, right after setting VTOR to 0x0800C000 (0x0801D460):
```
0802cef0  r0 = 0x0800BFFF; r1 = 0x08005FFF
          if (*(u8*)0x08005FFF != *(u8*)0x0800BFFF && *(u8*)0x0800BFFF != 0xFF) {
0802cf04      cpsid i
0802cf06      0x0802D12A: unlock; erase 0x08000000..0x08005FFF (12 sectors);
                          program words 0x08006000..0x0800BFFF -> 0x08000000..;  lock
                          (erase/program status ignored, no verify, no retry)
              then "Akai Pro / MPK mini IV / Upgrade - Completed / vXX.XX" for 1 s
          }
```
- Byte 0x5FFF / 0xBFFF is the bootloader's version marker: **0x06** in both v1.41 and v1.27, so the v1.41 app does not
  replace a v1.27 bootloader (the two differ in 664 bytes, same protocol constants). A unit that shipped with v1.27
  keeps that bootloader. [H for the images, M for what a given unit has]
- Brick scenarios: (1) an image whose 0x6000-0xBFFF is not a genuine bootloader with a marker ≠ 0x06/0xFF: the next
  boot of the stock app overwrites the real bootloader; (2) power loss during that copy (~12 erases + 6144 word
  programs). Both need SWD (or the MCU ROM bootloader, hardware map §10) to recover.
- Ordering inside an update protects the copy: C2 writes ascend, so 0xBFFF (the staged marker) is the last byte of
  the slot to be written, and until the app-valid bytes 0x38FFE/F land the bootloader never starts any app.

---

## 6. Interrupted transfers

| Interrupted during | Next power-up | Conf |
|---|---|---|
| C1 erase, before sector 0x38800 is erased | old app-valid bytes still 0x00, app half-erased → the bootloader jumps into it and faults. **Recovery: hold SHIFT + UNDO while plugging in** (checked before the jump), re-flash. | H |
| C1 after 0x38800, or any C2 before the packet at 0x38FF0 | 0x38FFE/F = 0xFF → stays in update mode by itself | H |
| last-page commit (≈20-40 ms) | settings page blank or partial; the app restores it from the backup page 0x3F000 if that page's version bytes are valid (0x0801B138) | H code, M outcome |
| after everything, before C3 | new firmware, boots normally | H |

The bootloader region is never touched by an update, so a bootloader-driven update cannot brick the unit except
through the app copy of §5.

---

## 7. Flash layout as seen by the bootloader [H]

| Range | Bootloader behaviour | Contents (v1.41 image) |
|---|---|---|
| 0x00000-0x05FFF | never written | bootloader, marker 0x06 at 0x5FFF |
| 0x06000-0x0BFFF | erased, rewritten from the image | staged copy, identical to 0x0000 |
| 0x0C000-0x38FFF | erased, rewritten | app (code to ~0x2E1FF, zero-filled to 0x38FFF) |
| 0x38FFE-0x38FFF | erased, rewritten; **0xFF = stay in update mode** | 00 00 |
| 0x39000-0x3EFFF | erased, rewritten | app data: programs, arp patterns, journals (hardware map §9) |
| 0x3F000-0x3F7FF | **never erased or written** | the app's backup copy of the settings page |
| 0x3F800-0x3FFFF | staged, merged, rewritten on the 0x3FFF0 packet | settings page + trailer `09 E8 00 5D FF 02 01 41 FF…FF <sum16 BE>` |

Trailer checksum: big-endian 16-bit sum of bytes 0x00000-0x3FFFD. Only the host updater checks it.

---

## 8. Corrections to the earlier research notes

| Earlier note | Now |
|---|---|
| MCU AT32F435/437 | **AT32F402/405 family** (AT32F405 most likely): DMA1 at 0x40026000 with DMAMUX at +0x104, 120-entry vector table ending at ACC IRQ 103 with the OTGHS IRQs 74-77, CRM register 0x78 = `otghs`. AT32F435 has DMA1 at 0x40026400, EDMA at 0x40026000 and IRQs up to 114. [H family, M part] |
| erased version bytes 0x3FFF6/7 force update mode | the bootloader checks **0x38FFE/0x38FFF**, never 0x3FFF6/7 |
| bootloader descriptor `12 01 00 02 00 00 00 40…` read at 0x53A2 | right values, wrong source: 0x53A2 is IAR-compressed init data; the real descriptor is in RAM after startup |
| C2 counter at bytes 7-8 | byte 7 = 0, byte 8 = (offset >> 4) & 0x3F; ignored by the device |
| settings page preserved as on mk3 (32 B) | 44 bytes always (0x2C), 0x2C-0x7EF if the layout byte matches |

---

## 9. Rules for a safe flasher (implemented in `tools/mpk4_flash.py`, `tools/mpk4_layout.py`)

1. **Dry run by default.** Without `--write` the flasher only validates the image and prints the plan; it does not
   open USB.
2. **Only PID 0x005D**, exactly one unit, vendor HID interface (usage page 0xFFA0). Anything else is refused.
3. **Mode check first:** C4 must answer F4 (bootloader). E4 means the app is running: stop and tell the user.
4. **Image gates** (refuse on any): size 256 KiB; sha256 of 0x0000-0xBFFF is a known genuine Akai pair; 0x0000-0x5FFF
   == 0x6000-0xBFFF; trailer VID/PID 09E8/005D; version bytes ≠ 0xFF; app-valid bytes 0x38FFE/F ≠ 0xFF; app vector
   table sane (SP in SRAM, Thumb reset vector inside 0x0C000-0x38FFD); trailer checksum correct; layout byte equal to
   stock (otherwise the unit's global settings are replaced).
5. **Order of writes:** C1; then ascending C2 for 0x6000-0x3EFFF, skipping packets that are all 0xFF (already
   erased) and never sending < 0x6000 or 0x3F000-0x3F7FF; then **all 128** packets of 0x3F800-0x3FFE0 and 0x3FFF0
   last of them; then **the packet holding 0x38FFE/F last of all**. Until that packet lands, any interruption leaves
   the unit in update mode on its own.
6. **Timeouts:** C1 ≥ 30 s; C2/C3/C4 2 s. On any error or timeout: stop. Do not retry single packets (the device
   ignores program errors, so a retry proves nothing). The unit is still in update mode; replug and run again from C1.
7. **Verify** with C4 (version bytes = image) before C3. C3 makes the bootloader jump to the new app.
8. **Back up first:** C1 wipes programs, arp patterns and journals (0x39000-0x3EFFF). Dump programs 0-16 with SysEx
   0x66 (hardware map §8) before the first flash.
9. Never send the inMusic factory SysEx (`F0 00 20 6E …`, hardware map §8) or program writes (0x64) from flashing
   tools.

## 10. Rules for a safe custom image (enforced by `tools/mkimage.py` and the gates above)

1. Keep 0x0000-0xBFFF **byte-identical to stock** (bootloader + staged copy). Never write flash below 0xC000 from
   the custom app, and never port the stock app's bootloader-copy code.
2. Link the app at **0x0800C000**. Its reset handler must load MSP itself (the bootloader jumps with its own stack) and
   set VTOR = 0x0800C000 before enabling interrupts (the bootloader leaves VTOR at 0x08000000).
3. Do not assume reset state: after a C3 the bootloader jumps in with USB OTGFS1, SysTick, SPI2/LCD and GPIO already
   configured and interrupts masked. Reset those peripherals (CRM periph reset) and stop SysTick before `cpsie i`.
4. Keep the app-valid bytes 0x38FFE/F not 0xFF (mkimage copies the stock 16-byte packet at 0x38FF0); the app may
   use 0x0C000-0x38FEF.
5. Keep the trailer (VID/PID, 0xFF, layout byte 0x02, BCD version not 0xFF) and let mkimage compute the checksum.
6. Treat **0x3F800-0x3F82B** (serials, wheel calibration) as read-only, and 0x3F000-0x3F7FF as the place the stock
   app keeps the settings backup (the bootloader never touches it). Don't touch the option bytes (USD/FAP): turning on
   access protection would lock out SWD.
7. A software reset (`NVIC_SystemReset`) enters update mode, by design. Use it only for "enter update mode", ideally
   behind the same SysEx 0x74 so the Akai updater and our flasher keep working.
8. Leave SWD (PA13/PA14) unconfigured; it is the recovery path.
9. Flash written by the app (OPEN MPK4 `storage.c`) stays inside one region of whole sectors within the C1 erase range
   (0x6000-0x3EFFF), which the bootloader erases on every update and otherwise writes only with the image's bytes
   (ours ship it erased): never 0x0000-0xBFFF, never the application, never the sector 0x38800-0x38FFF that holds the
   app-valid bytes, never 0x3F000-0x3FFFF. Since 40.02 the region is 0x2C000-0x387FF (`firmware/ld/app.ld`), between
   the application and the app-valid sector. The linker script asserts these rules, `tools/mpk4_layout.py`
   `storage_errors()` states them for the image tools, and the lowest flash routine refuses anything outside the
   region. Consequence: a firmware update wipes the stored slots (so moving the region costs nothing extra).
