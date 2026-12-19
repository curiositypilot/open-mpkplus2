#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0. If a copy of the MPL was not
# distributed with this file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""MPK mini Plus II (AD43) flash layout, with the stock-bootloader evidence for every number.

Work in progress: this is the Plus II counterpart of the constants in mpk4_layout.py. It is NOT wired into
mkimage.py / mpk4_flash.py yet, so no tool can build or send a Plus II image with it. What it does today:

    python3 -I tools/plus2_layout.py STOCK_IMAGE.bin

checks every constant against the stock image (literal loads in the bootloader, the tail packet, the two bootloader
copies) and exits non-zero on any mismatch. It reads a file and touches no device.

Source of the numbers: docs/hardware/plus2-hardware-map.md section 10.
"""
import struct
import sys

FLASH_BASE = 0x08000000
FLASH_SIZE = 0x40000

USB_VID, USB_PID = 0x09E8, 0x0003
SYSEX_PRODUCT = 0x03                 # F0 47 <dev> 03 74 00 00 F7 = restart into update mode

BOOT_START, BOOT_END = 0x1000, 0x7000          # live bootloader
STAGE_START, STAGE_END = 0x7000, 0xD000        # staged bootloader copy
MARKER_LIVE, MARKER_STAGED = 0x6FFF, 0xCFFF
MARKER_VALUE = 0x03
APP_BASE = 0xD000
APP_VALID_LO, APP_VALID_HI = 0x36FFE, 0x36FFF
VALID_SECTOR = 0x36800                         # 2 KiB sector holding the app-valid bytes
ERASE_START, ERASE_END = 0x7000, 0x3F000       # C1 erases this on every update
WRITE_MIN, WRITE_MAX = 0x7000, 0x40000
SETTINGS_PAGE = 0x3F800
PRESERVE_ALWAYS = 0x3C                         # device header bytes the bootloader keeps (60, not the Mini IV's 44)
PRESERVE_IF_LAYOUT = (0x3C, 0x7F0)             # settings tail kept only if LAYOUT_BYTE == 0x03
LAYOUT_BYTE = 0x3FFF5
TAIL_PACKET = 0x3FFF0
TAIL_PREFIX = bytes.fromhex("09e80003ff03")    # VID, PID, FF, layout

# The app must never erase or program inside this range (app-valid sector, stock storage, settings backup and page).
APP_NO_WRITE = (VALID_SECTOR, FLASH_SIZE)

# name: (address of a pc-relative literal load in the stock bootloader, the absolute value it loads)
EVIDENCE = {
    "erase_start":      (0x08004842, FLASH_BASE + ERASE_START),
    "erase_end":        (0x08004844, FLASH_BASE + ERASE_END),
    "write_min":        (0x080048A2, FLASH_BASE + WRITE_MIN),
    "write_max":        (0x080048AA, FLASH_BASE + WRITE_MAX),
    "direct_write_end": (0x08004900, FLASH_BASE + ERASE_END),
    "stage_page":       (0x08004950, FLASH_BASE + SETTINGS_PAGE),
    "tail_packet":      (0x0800496A, FLASH_BASE + TAIL_PACKET),
    "preserve_tail":    (0x080049DA, FLASH_BASE + SETTINGS_PAGE + PRESERVE_ALWAYS),
    "layout_byte":      (0x080049C6, FLASH_BASE + LAYOUT_BYTE),
    "app_valid_lo":     (0x08004F5A, FLASH_BASE + APP_VALID_LO),
    "app_reset_vector": (0x08004FC8, FLASH_BASE + APP_BASE + 4),
    "marker_live":      (0x08004A76, FLASH_BASE + MARKER_LIVE),
    "marker_staged":    (0x08004A78, FLASH_BASE + MARKER_STAGED),
}
# name: (address, expected instruction bytes, meaning)
OPCODES = {
    "header_len":    (0x080049BE, bytes.fromhex("3c2b"), "cmp r3, #0x3C: 60 header bytes kept"),
    "c4_last_byte":  (0x08004B18, bytes.fromhex("0121"), "movs r1, #1: C4 reply byte 31"),
    "sysex_product": (0x08017966, bytes.fromhex("b8f1030f"), "cmp.w r8, #3: SysEx product byte"),
    "sysex_cmd":     (0x08017A3A, bytes.fromhex("7429"), "cmp r1, #0x74: restart into update mode"),
}


def ldr_literal(img, addr):
    """Value loaded by the Thumb `ldr rX, [pc, #imm]` (16-bit or 32-bit ldr.w) at flash address `addr`."""
    off = addr - FLASH_BASE
    hw, = struct.unpack_from("<H", img, off)
    if hw & 0xF800 == 0x4800:
        lit = ((addr + 4) & ~3) + (hw & 0xFF) * 4
    elif hw & 0xFF7F == 0xF85F:
        hw2, = struct.unpack_from("<H", img, off + 2)
        imm = hw2 & 0xFFF
        lit = ((addr + 4) & ~3) + (imm if hw & 0x0080 else -imm)
    else:
        raise ValueError("no pc-relative ldr at 0x%08X (0x%04X)" % (addr, hw))
    return struct.unpack_from("<I", img, lit - FLASH_BASE)[0]


def check(img):
    """List of (name, ok, detail) for every claim this file makes about the stock image."""
    out = []
    out.append(("size", len(img) == FLASH_SIZE, "%d bytes" % len(img)))
    if len(img) != FLASH_SIZE:
        return out
    for name, (addr, want) in EVIDENCE.items():
        try:
            got = ldr_literal(img, addr)
            out.append((name, got == want, "0x%08X loads 0x%08X, want 0x%08X" % (addr, got, want)))
        except ValueError as e:
            out.append((name, False, str(e)))
    for name, (addr, want, why) in OPCODES.items():
        got = img[addr - FLASH_BASE:addr - FLASH_BASE + len(want)]
        out.append((name, got == want, "0x%08X = %s (%s)" % (addr, got.hex(), why)))
    out.append(("tail_packet_bytes", img[TAIL_PACKET:TAIL_PACKET + 6] == TAIL_PREFIX, img[TAIL_PACKET:TAIL_PACKET + 16].hex()))
    out.append(("layout_byte_value", img[LAYOUT_BYTE] == MARKER_VALUE, "0x%02X" % img[LAYOUT_BYTE]))
    out.append(("markers", img[MARKER_LIVE] == MARKER_VALUE and img[MARKER_STAGED] == MARKER_VALUE,
                "0x%02X 0x%02X" % (img[MARKER_LIVE], img[MARKER_STAGED])))
    out.append(("staged_copy_matches_live", img[BOOT_START:BOOT_END] == img[STAGE_START:STAGE_END], ""))
    sp, rv = struct.unpack_from("<II", img, APP_BASE)
    out.append(("app_vectors", 0x20000000 <= sp <= 0x20018000 and FLASH_BASE + APP_BASE < rv < FLASH_BASE + VALID_SECTOR,
                "sp 0x%08X reset 0x%08X" % (sp, rv)))
    return out


def main(argv):
    if len(argv) != 2:
        print(__doc__)
        return 2
    with open(argv[1], "rb") as f:
        img = f.read()
    res = check(img)
    for name, ok, detail in res:
        print("%-26s %s  %s" % (name, "ok  " if ok else "FAIL", detail))
    bad = [n for n, ok, _ in res if not ok]
    print("%d checks, %d failed" % (len(res), len(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
