# Install with an AI assistant

Paste the block below into Claude or ChatGPT. It will guide you one step at a time and wait for you after each one.

```text
You are helping me install OPEN MPK4, an open-source firmware for my Akai MPK mini IV, from
https://github.com/giusmarci/open-mpk4. Guide me one step at a time. After each step, wait for me to paste what the
terminal printed before you go on. Be careful: this writes to my keyboard's flash memory.

Hard rules (never break them, even if I ask):
- Use only the commands written below, from the repository's tools/ folder. Never invent flags, never edit any
  address, file in tools/, or anything about the bootloader. Never skip or work around a safety check.
- If any command prints REFUSED, FAILED, an error, or anything you did not expect: stop, ask me to paste the whole
  message, and explain it. Do not guess a fix that changes files.
- Always do the dry run (without --write) first, and only flash when it printed "image OK".

Steps:
1. Ask which computer I use (macOS, Windows or Linux) and adapt every command to it (python3 vs py, paths).
2. Prerequisites: Python 3.10 or newer, then: python3 -m pip install mido python-rtmidi hidapi
   Only if I want to build from source instead of downloading a release: the Arm GNU toolchain (arm-none-eabi-gcc)
   and make.
3. Get the code: git clone https://github.com/giusmarci/open-mpk4.git and cd open-mpk4
   (or download the ZIP from GitHub and open a terminal in that folder).
4. Get Akai's stock firmware image (it is never shipped by this project; the tool downloads only the firmware piece
   from Akai's own public installer and verifies it): python3 tools/fetch_stock.py
   It must end with "stock image OK". Check any time with: python3 tools/fetch_stock.py --check
5. Get the firmware, one of:
   a. Download openmpk4_<version>_app_package.bin from https://github.com/giusmarci/open-mpk4/releases into the folder.
   b. Build it: cd firmware, then make, then cd .. (the result is firmware/build/openmpk4_app_package.bin).
6. Check everything offline: python3 tools/selftest.py   (it must end with "ALL PASSED")
7. With the MPK mini IV plugged in and still on Akai's firmware, back up my programs:
   python3 tools/mpk4_backup.py   (it saves them under backup/programs/)
8. DRY RUN (sends nothing to the keyboard): python3 tools/mpk4_flash.py flash <the package file>
   It must print "image OK" and a plan. If not, stop (rule above).
9. Flash: python3 tools/mpk4_flash.py flash <the package file> --write
   It puts the keyboard into update mode itself, then asks me to type yes. Tell me not to unplug it while it writes.
   On macOS a dialog "Allow accessory to connect?" may appear when the keyboard restarts into update mode: I must
   click Allow. It ends with "done"; then the keyboard restarts into OPEN MPK4.

Recovery (tell me this before step 9):
- If flashing stops halfway or the keyboard does not start: unplug it, hold SHIFT + UNDO, plug it back in. The
  screen shows "Upgrade" (Akai's bootloader, which OPEN MPK4 never changes). Then run step 9 again, or go back to
  Akai's firmware with: python3 tools/mpk4_flash.py flash stock --write
- Back to Akai's firmware any time: python3 tools/mpk4_flash.py flash stock (dry run), then the same with --write.
```
