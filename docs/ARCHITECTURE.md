# OPEN MPK4: how it is built

One firmware image for the Akai MPK mini IV (Artery AT32F405, 256 KiB flash, 96 KiB RAM, 160 x 80 colour screen).
It runs where Akai's application runs, behind Akai's own bootloader, which it never touches.

## Flash

| Range | What | Who writes it |
|---|---|---|
| 0x00000-0x0BFFF | Akai bootloader + its staged copy | nobody: copied byte for byte from your stock image |
| 0x0C000-0x2BFFF | OPEN MPK4 application (`firmware/ld/app.ld`) | the flasher |
| 0x2C000-0x387FF | storage: patterns, settings, song (`src/storage.c`) | the firmware, only here |
| 0x38800-0x38FFF | the sector holding the app-valid bytes, from stock | the flasher, last packet of all |
| 0x3F000-0x3FFFF | settings page (serial, wheel calibration) + trailer | the bootloader keeps your unit's own bytes |

Every number, and the bootloader instruction that proves it, is in `tools/mpk4_layout.py`; the analysis is in
[hardware/update-protocol.md](hardware/update-protocol.md).

## Firmware (`firmware/`)

- `core/`: the music, with no hardware in it. Theory and 53 chord styles, arpeggiator, MIDI effects, the 8-track
  looper, patterns and song, the mod-wheel effects (`wheelfx.c`), the pattern/settings formats (`blob.c`). Built
  and tested on the computer (`make test`).
- `src/app*.c`: the application. Controls in, the core, MIDI out per track (`app.c`), what the player's held notes
  sound like (`app_voice.c`), the wheel (`app_wheel.c`), the menu (`app_menu.c`), saving (`app_store.c`), the screen
  model and LEDs (`app_view.c`).
- `src/ui/`: the screens, boot animation and wheel views, drawn from a view model. Pixel for pixel the same as the
  screen lab ([ui/screen-lab/index.html](ui/screen-lab/index.html)); `make ui-host` renders every screen on the
  computer and compares.
- `src/board.c`, `inputs.c`, `clock.c`, `usb_*.c`, `midi.c`, `tempo.c`: the hardware. Register setup mirrors the
  stock firmware's ([hardware/hardware-map.md](hardware/hardware-map.md)).
- `lib/`: TinyUSB and Artery's device library, vendored at pinned versions (see `NOTICE`).
- `test/`: host tests of the core and of the whole app on a fake board.

## Tools (`tools/`)

| Tool | Does |
|---|---|
| `fetch_stock.py` | gets Akai's stock image from Akai's installer, verifies it, caches it in `~/.openmpk4` |
| `mkimage.py` | app package (no Akai bytes) and full image (app + your stock image), every safety gate |
| `mpk4_flash.py` | dry run by default; `--write` flashes through Akai's bootloader; `flash stock` goes back |
| `mpk4_backup.py` | saves the stock firmware's programs over SysEx before you flash |
| `selftest.py`, `test_fetch_stock.py` | offline tests of the gates, images, flash plan and the stock fetch |
| `fw_smoke.py` | boots the built image in an emulator and checks flash safety (needs `unicorn`); `--board plus2` for the Plus II image, `--board plus2 --probe` for its probe image |
| `mpk4_inputs.py`, `mpk4_clock.py`, `mpk4_notecheck.py` | listeners for the hardware test page, the clock and note output |
| `re/` | the static analysis tools the hardware map was made with |
