"""Akai MPK mini IV (AT32F405, USB 09E8:005D) flash layout and image safety gates.

One place for every number the image builder and the flasher depend on. Each constant is a fact about the
genuine Akai bootloader (pinned below by sha256), with the bootloader instruction that proves it in
EVIDENCE; `derive_from_bootloader()` re-reads those instructions from a stock image so the self-test can
prove the table matches the code. Full analysis: docs/hardware/update-protocol.md.
"""
import hashlib, os, struct

BASE = 0x08000000
IMG_SIZE = 0x40000            # 256 KiB: whole internal flash
PKT = 16                      # payload bytes per C2 packet
SECTOR = 0x800                # erase granularity used by the bootloader (2 KiB)

BOOT = (0x0000, 0x6000)       # Akai bootloader, never written by the bootloader itself
STAGE = (0x6000, 0xC000)      # staged bootloader copy; the stock app copies it over BOOT when markers differ
BOOT_MARKER = BOOT[1] - 1     # last byte of each half is the bootloader "version marker"
STAGE_MARKER = STAGE[1] - 1
APP = 0xC000                  # application vector table; the bootloader jumps to *(BASE + APP + 4)
ERASE = (0x6000, 0x3F000)     # C1 erases these sectors
WRITE_MIN, WRITE_MAX = 0x6000, 0x40000   # C2 below WRITE_MIN: acked F2, ignored; at/above WRITE_MAX: E2
PROTECTED = (0x3F000, 0x3F800)           # C2 acked F2 and ignored; C1 never erases it (app's settings backup)
LAST_PAGE = 0x3F800           # C2 here goes to a RAM staging page, committed by the packet at TAIL_PKT
TAIL_PKT = 0x3FFF0
APP_VALID = (0x38FFE, 0x38FFF)  # if either byte is 0xFF the bootloader stays in update mode
APP_VALID_SECTOR = (APP_VALID[0] & ~(SECTOR - 1), (APP_VALID[1] | (SECTOR - 1)) + 1)   # 0x38800-0x38FFF
PRESERVE_ALWAYS = 0x2C        # last-page bytes [0, 0x2C) always kept from the device (serials, wheel cal)
PRESERVE_IF_LAYOUT = (0x2C, 0x7F0)  # kept too when the image's layout byte equals the device's
LAYOUT_BYTE = 0x3FFF5
VIDPID = 0x3FFF0              # 09 E8 00 5D, big-endian
VERSION = (0x3FFF6, 0x3FFF7)  # BCD major, minor; returned by C4
CHECKSUM = 0x3FFFE            # big-endian 16-bit byte sum of [0, CHECKSUM); checked by the host only
VID, PID = 0x09E8, 0x005D
# USB product strings of the firmwares that run on the unit (both use VID/PID above): stock Akai, OPEN MPK4.
# Hosts name the MIDI ports after them, e.g. "MPK mini IV MIDI Port" / "OPEN MPK4 MIDI Port".
PRODUCT_NAMES = ('MPK mini IV', 'OPEN MPK4')
SRAM = (0x20000000, 0x20018000)  # AT32F405: 96 KiB SRAM [M]; the stock app uses up to 0x200115F0

# sha256 of image[0:STAGE[1]] (bootloader + staged copy) of genuine Akai images. Both are the same
# protocol (identical constants, marker 0x06); v1.41 is the one our images carry.
KNOWN_STOCK_BOOT = {
    '709d90ac544a9f5c4f1aced836b363d7d292be2582f54c37e75dc5aa6f8e64d0': 'v1.41',
    '92a9955a46aa72c9570edb3b607d6f23ed1e2857b2c2b129e0b389b216a360c7': 'v1.27',
}

# sha256 of the whole genuine Akai stock image every OPEN MPK4 image is assembled from (its bootloader + staged copy,
# app-valid packet and settings pages are copied from it). It is Akai's own file: never distributed by this project;
# tools/fetch_stock.py takes it from Akai's public installer (or a file the user has) and checks it against this pin.
STOCK_NAME = 'MPKminiIV_v1.41_stock.bin'
KNOWN_STOCK_IMAGE = {'d196bc38d1f55b53c6ecc49c2401db0f94fc682b3317aa4f0af501c9c9db4c19': 'v1.41'}

SYSEX_ENTER_UPDATE = bytes([0xF0, 0x47, 0x00, 0x5D, 0x74, 0x00, 0x00, 0xF7])

# Bootloader instructions (v1.41, absolute addresses) whose literal-pool value is the constant.
EVIDENCE = {
    'erase_start': (0x08004512, BASE + ERASE[0]),
    'erase_end': (0x08004516, BASE + ERASE[1]),
    'write_min': (0x0800458E, BASE + WRITE_MIN),
    'write_max': (0x080045AE, BASE + WRITE_MAX),
    'direct_write_end': (0x08004644, BASE + PROTECTED[0]),   # C2 below this: programmed at once
    'stage_page': (0x08004688, BASE + LAST_PAGE),            # C2 at/above this: RAM staging page
    'tail_packet': (0x080046C2, BASE + TAIL_PKT),
    'preserve_tail': (0x08004712, BASE + LAST_PAGE + PRESERVE_ALWAYS),
    'layout_byte': (0x080046F4, BASE + LAYOUT_BYTE),
    'version_major': (0x080048AA, BASE + VERSION[0]),
    'version_minor': (0x080048B2, BASE + VERSION[1]),
    'app_valid_hi': (0x08004D34, BASE + APP_VALID[1]),
    'app_valid_lo': (0x08004D3E, BASE + APP_VALID[0]),
    'app_reset_vector': (0x08004DBE, BASE + APP + 4),
    'marker_live': (0x080047F2, BASE + BOOT_MARKER),
    'marker_staged': (0x080047F6, BASE + STAGE_MARKER),
}


def sum16(b):
    return sum(b) & 0xFFFF


def _ldr_literal(img, addr):
    """Value loaded by a Thumb PC-relative LDR at absolute `addr` (T1 0x48xx-0x4Fxx or T2 F8DF)."""
    o = addr - BASE
    hw = struct.unpack_from('<H', img, o)[0]
    if hw & 0xF800 == 0x4800:
        la = ((addr + 4) & ~3) + (hw & 0xFF) * 4
    elif hw & 0xFF7F == 0xF85F:                      # ldr.w rX, [pc, #+-imm12]
        hw2 = struct.unpack_from('<H', img, o + 2)[0]
        la = ((addr + 4) & ~3) + ((hw2 & 0xFFF) if hw & 0x0080 else -(hw2 & 0xFFF))
    else:
        raise ValueError(f'no PC-relative LDR at {addr:#010x} ({hw:#06x})')
    return struct.unpack_from('<I', img, la - BASE)[0]


def derive_from_bootloader(img):
    """{name: (read, expected)} for every EVIDENCE entry, read from the image's bootloader code."""
    return {k: (_ldr_literal(img, a), v) for k, (a, v) in EVIDENCE.items()}


def boot_hash(img):
    return hashlib.sha256(img[:STAGE[1]]).hexdigest()


def validate(img, allow_layout=None):
    """Return a list of refusal reasons (empty = the image is safe to flash).

    allow_layout: if given, the image's layout byte must equal it (pass the stock value to make sure the
    bootloader keeps the user's settings instead of overwriting them with the image's defaults).
    """
    errs = []
    if len(img) != IMG_SIZE:
        return [f'image must be exactly {IMG_SIZE} bytes, got {len(img)}']
    h = boot_hash(img)
    if h not in KNOWN_STOCK_BOOT:
        errs.append(f'0x0000-0x{STAGE[1] - 1:04X} is not a genuine Akai bootloader + staged copy (sha256 mismatch)')
    if img[BOOT[0]:BOOT[1]] != img[STAGE[0]:STAGE[1]]:
        errs.append(f'staged slot 0x{STAGE[0]:04X}-0x{STAGE[1] - 1:04X} differs from the bootloader: the stock app would copy it over '
                    'the bootloader (brick)')
    if img[VIDPID:VIDPID + 4] != struct.pack('>HH', VID, PID):
        errs.append(f'trailer VID/PID is {img[VIDPID:VIDPID + 4].hex()}, expected {VID:04x}{PID:04x}')
    if 0xFF in img[VERSION[0]:VERSION[1] + 1]:
        errs.append('version bytes 0x3FFF6/7 are 0xFF (the app treats the settings page as blank, C4 readback fails)')
    if 0xFF in (img[APP_VALID[0]], img[APP_VALID[1]]):
        errs.append(f'app-valid bytes 0x{APP_VALID[0]:05X}/0x{APP_VALID[1]:05X} are 0xFF: the bootloader would never start the app')
    if allow_layout is not None and img[LAYOUT_BYTE] != allow_layout:
        errs.append(f'layout byte {img[LAYOUT_BYTE]:#04x} != {allow_layout:#04x}: the device settings at '
                    f'0x{LAST_PAGE + PRESERVE_ALWAYS:05X}-0x3FFEF would be replaced by the image defaults')
    sp, rv = struct.unpack_from('<II', img, APP)
    if not (SRAM[0] < sp <= SRAM[1] and sp % 8 == 0):
        errs.append(f'app initial SP {sp:#x} outside SRAM')
    if not (rv & 1 and BASE + APP + 0x40 <= (rv & ~1) < BASE + APP_VALID[0]):
        errs.append(f'app reset vector {rv:#x} is not a Thumb address inside the app region')
    elif not reset_loads_table_sp(img):
        # the range above is wider than the 0x1000 between the two boards' link addresses, so a Plus II app
        # placed at the Mini IV link (or the reverse) still falls inside it. The handler has to match the table.
        errs.append(f'app reset vector {rv:#x} does not load the vector table\'s stack '
                    f'(linked for a different address than {BASE + APP:#x})')
    if struct.unpack_from('>H', img, CHECKSUM)[0] != sum16(img[:CHECKSUM]):
        errs.append('trailer checksum (BE sum16 of 0x00000-0x3FFFD) mismatch')
    return errs


def storage_errors(lo, hi, app_end):
    """Reasons the firmware's storage region [lo, hi) (image offsets) breaks the rules; [] = fine. The same rules as
    the ASSERTs in firmware/ld/app.ld: whole sectors; inside the range C1 erases on every update (so an update always
    starts it empty and nothing of stock lives there); clear of the bootloader and its staged copy, the sector holding
    the app-valid bytes, the settings backup / settings page, and the application [APP, app_end)."""
    errs = []
    overlaps = lambda a, b: lo < b and a < hi
    if lo % SECTOR or hi % SECTOR: errs.append(f'storage {lo:#x}-{hi:#x} is not whole {SECTOR:#x}-byte sectors')
    if hi <= lo: errs.append('storage is empty')
    if lo < ERASE[0] or hi > ERASE[1]:
        errs.append(f'storage {lo:#x}-{hi:#x} outside the range every update erases {ERASE[0]:#x}-{ERASE[1]:#x}')
    if overlaps(BOOT[0], STAGE[1]): errs.append('storage overlaps the bootloader or its staged copy')
    if overlaps(*APP_VALID_SECTOR): errs.append('storage overlaps the sector holding the app-valid bytes')
    if overlaps(PROTECTED[0], IMG_SIZE): errs.append('storage overlaps the settings backup / settings page')
    if overlaps(APP, app_end): errs.append(f'storage overlaps the application {APP:#x}-{app_end:#x}')
    return errs


def flash_plan(img):
    """Ordered list of C2 offsets that leaves the device recoverable if interrupted at any point.

    * nothing below WRITE_MIN or inside PROTECTED (the bootloader ignores them anyway)
    * erased-range packets that are all 0xFF are skipped (C1 already left 0xFF there)
    * every LAST_PAGE packet is sent (staging RAM is not initialised), TAIL_PKT last of them (commit)
    * the packet holding the app-valid bytes goes last: until it lands the bootloader keeps update mode
    """
    marker_pkt = APP_VALID[0] & ~(PKT - 1)
    body = [o for o in range(ERASE[0], ERASE[1], PKT)
            if o != marker_pkt and not PROTECTED[0] <= o < PROTECTED[1] and img[o:o + PKT] != b'\xff' * PKT]
    tail = [o for o in range(LAST_PAGE, IMG_SIZE, PKT) if o != TAIL_PKT] + [TAIL_PKT]
    return body + tail + [marker_pkt]


def c2_packet(off, data):
    """55 4F C2, BE offset, 00, (off>>4)&0x3F counter (as the Akai updater), 16 data, 0 pad, BE sum16."""
    assert len(data) == PKT and off % PKT == 0
    p = bytearray(32)
    p[0:3] = b'\x55\x4F\xC2'
    p[3:7] = struct.pack('>I', off)
    p[8] = (off >> 4) & 0x3F
    p[9:25] = data
    p[30:32] = struct.pack('>H', sum16(data))
    return bytes(p)


def command(c):
    return bytes([0x55, 0x4F, c]) + bytes(29)


# ------------------------------------------------------------------ the stock image: where it is, whether it is genuine
class StockError(Exception):
    pass


def cache_dir():
    """The user-local folder holding the stock image fetched by tools/fetch_stock.py (outside any checkout)."""
    return os.environ.get('OPENMPK4_HOME') or os.path.join(os.path.expanduser('~'), '.openmpk4')


def stock_candidates():
    """Where the stock image is looked for, in order: the repo's own backup copy (private checkouts), then the cache."""
    here = os.path.dirname(os.path.abspath(__file__))
    return [os.path.normpath(os.path.join(here, '..', 'backup', 'firmware', STOCK_NAME)),
            os.path.join(cache_dir(), STOCK_NAME)]


def stock_errors(img):
    """Reasons `img` is not the pinned genuine stock image ([] = it is)."""
    if len(img) != IMG_SIZE: return [f'stock image must be exactly {IMG_SIZE} bytes, got {len(img)}']
    errs = []
    if hashlib.sha256(img).hexdigest() not in KNOWN_STOCK_IMAGE:
        errs.append('sha256 is not the pinned Akai stock image ' + ', '.join(KNOWN_STOCK_IMAGE))
    if boot_hash(img) not in KNOWN_STOCK_BOOT: errs.append('bootloader + staged copy is not a known genuine one')
    errs += validate(img)
    return errs


def find_stock(path=None):
    """(path, bytes) of the verified stock image: `path` if given, else the first of stock_candidates() that exists;
    None when there is none. Raises StockError when the file found is missing (explicit path) or not genuine."""
    if path is not None and not os.path.exists(path): raise StockError(f'{path}: no such file')
    for p in [path] if path is not None else stock_candidates():
        if os.path.exists(p):
            with open(p, 'rb') as f: img = f.read()
            errs = stock_errors(img)
            if errs: raise StockError(f'{p} is not the genuine stock image: ' + '; '.join(errs))
            return p, img
    return None


def require_stock(path=None):
    """find_stock(), but no stock image is an error that says how to get one."""
    found = find_stock(path)
    if found is None:
        raise StockError('no stock image found (looked in ' + ', '.join(stock_candidates()) + '). '
                         'Get it with: python3 tools/fetch_stock.py')
    return found


# ------------------------------------------------------------------ app package: an app binary that carries what
# mkimage needs (version, storage region, which board it was linked for), so a build can be published without any Akai
# bytes and assembled into a full image on the user's computer from their own stock image. Layout: app bytes, then a
# footer (little-endian).
#   format 1 (60 bytes, the Mini IV package, byte-identical to upstream): magic 12 | format 1 | version major, minor |
#     reserved 0 | app length 4 | storage lo, hi 4+4 (image offsets) | sha256 of the app bytes 32.
#     A format-1 footer is the Mini IV package: pid 0x005D, linked at 0x0800C000. The reserved byte stays 0.
#   format 2 (68 bytes, any other board): the same fields, then pid 2 | link base 4 | pad 2, then the sha256.
#     unpack_app refuses a footer whose pid or link base is not the board selected now.
PKG_MAGIC = b'OPENMPK4APP\x00'
PKG_FORMAT = 1
PKG_FORMAT_V2 = 2
PKG_FOOTER = struct.Struct('<12sBBBBIII32s')
PKG_FOOTER_V2 = struct.Struct('<12sBBBBIIIHIH32s')   # + pid, link base, pad


def reset_loads_table_sp(img, app_off=None):
    """True when the handler at the reset vector loads the vector table's initial SP into MSP.

    Akai's stock app and this firmware both do that in the first handful of instructions (the bootloader jumps to the
    reset vector without reloading MSP). An app linked 0x1000 off — the other board's link address — still has a Thumb
    reset vector inside the wide app range, but it points at other code, which fails this.
    """
    app_off = APP if app_off is None else app_off
    if app_off < 0 or app_off + 8 > len(img): return False
    sp, rv = struct.unpack_from('<II', img, app_off)
    if not rv & 1: return False
    off = (rv & ~1) - BASE
    if not 0 <= off <= len(img) - 16: return False
    for i in range(0, 10, 2):
        hw = struct.unpack_from('<H', img, off + i)[0]
        if (hw >> 8) != 0x48: continue                 # Thumb ldr r0, [pc, #imm8]
        lit = ((off + i + 4) & ~3) + (hw & 0xFF) * 4
        if not 0 <= lit <= len(img) - 4: continue
        if struct.unpack_from('<I', img, lit)[0] != sp: continue
        if b'\x80\xf3\x08\x88' in img[off + i + 2:off + i + 10]: return True   # msr msp, r0
    return False


def _footer(data):
    """(footer size, format byte) if a package magic is at the end, else None. An unknown format is still reported."""
    if (len(data) > PKG_FOOTER_V2.size and data[-PKG_FOOTER_V2.size:][:len(PKG_MAGIC)] == PKG_MAGIC
            and data[-PKG_FOOTER_V2.size + len(PKG_MAGIC)] != PKG_FORMAT):
        return PKG_FOOTER_V2.size, data[-PKG_FOOTER_V2.size + len(PKG_MAGIC)]
    if len(data) > PKG_FOOTER.size and data[-PKG_FOOTER.size:][:len(PKG_MAGIC)] == PKG_MAGIC:
        return PKG_FOOTER.size, data[-PKG_FOOTER.size + len(PKG_MAGIC)]
    return None


def is_app_package(data):
    return _footer(data) is not None


def footer_len(data):
    """Byte length of the footer on an app package."""
    found = _footer(data)
    if found is None: raise ValueError('not an OPEN MPK4 app package (footer magic missing)')
    return found[0]


def _legacy_identity():
    """Format 1 is the upstream Mini IV package, whichever board is selected now."""
    b = BOARDS['mini4']
    return b['PID'], BASE + b['APP']


def pack_app(app, version, storage):
    """App package bytes for `app` (the linked binary), BCD (major, minor) and the storage region (lo, hi offsets).

    Mini IV stays format 1 with the reserved byte 0, so its package bytes match upstream. Every other board is format 2
    and records its USB PID and link base; unpack_app refuses the package on a different board.
    """
    digest = hashlib.sha256(app).digest()
    if BOARD == 'mini4':
        return bytes(app) + PKG_FOOTER.pack(PKG_MAGIC, PKG_FORMAT, version[0], version[1], 0, len(app), storage[0],
                                            storage[1], digest)
    return bytes(app) + PKG_FOOTER_V2.pack(PKG_MAGIC, PKG_FORMAT_V2, version[0], version[1], 0, len(app), storage[0],
                                           storage[1], PID, BASE + APP, 0, digest)


def unpack_app(data):
    """(app, (major, minor), (lo, hi)) from an app package; ValueError if it is not one, it is damaged, or it was
    linked for a different board than the one selected now."""
    found = _footer(data)
    if found is None: raise ValueError('not an OPEN MPK4 app package (footer magic missing)')
    size, fmt = found
    if fmt == PKG_FORMAT:
        magic, fmt, vmaj, vmin, reserved, n, lo, hi, digest = PKG_FOOTER.unpack(data[-size:])
        if reserved != 0: raise ValueError(f'app package format 1 reserved byte is {reserved:#x}, not 0')
        pid, link = _legacy_identity()
    elif fmt == PKG_FORMAT_V2:
        magic, fmt, vmaj, vmin, _, n, lo, hi, pid, link, _, digest = PKG_FOOTER_V2.unpack(data[-size:])
    else:
        raise ValueError(f'app package format {fmt} is not supported (this tool reads {PKG_FORMAT} and {PKG_FORMAT_V2})')
    app = data[:-size]
    if len(app) != n: raise ValueError(f'app package truncated or padded: {len(app)} app bytes, footer says {n}')
    if hashlib.sha256(app).digest() != digest: raise ValueError('app package damaged: sha256 of the app does not match')
    if pid != PID or link != BASE + APP:
        raise ValueError(f'app package is for pid {pid:#06x} linked at {link:#010x}, not this board '
                         f'({BOARD}, pid {PID:#06x} linked at {BASE + APP:#010x})')
    return app, (vmaj, vmin), (lo, hi)


# ------------------------------------------------------------------ boards
# Everything above is the MPK mini IV, as upstream wrote it. This fork also runs on the MPK mini Plus II (model AD43,
# USB 09E8:0003): the same protocol, different numbers. use_board() swaps this module's constants, so every function
# here and every tool that reads them through the module (mkimage, mpk4_flash, selftest) follows the selected board.
# The board comes from the tools' --board option or the OPENMPK_BOARD environment variable (firmware/Makefile exports
# it); the default is mini4. Plus II numbers: docs/hardware/plus2-hardware-map.md section 10; the stock-bootloader
# evidence behind each one is in tools/plus2_layout.py, which checks them against the stock image on its own.
FW_STORAGE = (0x2C000, 0x38800)   # the firmware's storage region (firmware/ld/app.ld), image offsets
FW_NAME = 'openmpk4'              # firmware/build*/<name>.bin
BOARD = 'mini4'
_BOARD_KEYS = ('BOOT', 'STAGE', 'BOOT_MARKER', 'STAGE_MARKER', 'APP', 'ERASE', 'WRITE_MIN', 'WRITE_MAX', 'PROTECTED',
               'LAST_PAGE', 'TAIL_PKT', 'APP_VALID', 'APP_VALID_SECTOR', 'PRESERVE_ALWAYS', 'PRESERVE_IF_LAYOUT',
               'LAYOUT_BYTE', 'VIDPID', 'VERSION', 'CHECKSUM', 'VID', 'PID', 'PRODUCT_NAMES', 'SRAM', 'KNOWN_STOCK_BOOT',
               'STOCK_NAME', 'KNOWN_STOCK_IMAGE', 'SYSEX_ENTER_UPDATE', 'EVIDENCE', 'FW_STORAGE', 'FW_NAME')
BOARDS = {'mini4': {k: globals()[k] for k in _BOARD_KEYS}}
BOARDS['mini4']['MODEL'] = 'MPK mini IV'
BOARDS['plus2'] = dict(
    BOARDS['mini4'],
    MODEL='MPK mini Plus II',
    BOOT=(0x1000, 0x7000),            # 0x0000-0x0FFF is a first-stage loader; the Akai bootloader starts at 0x1000
    STAGE=(0x7000, 0xD000),
    BOOT_MARKER=0x6FFF, STAGE_MARKER=0xCFFF,
    APP=0xD000,
    ERASE=(0x7000, 0x3F000),
    WRITE_MIN=0x7000,
    APP_VALID=(0x36FFE, 0x36FFF),
    APP_VALID_SECTOR=(0x36800, 0x37000),
    PRESERVE_ALWAYS=0x3C,             # 60 header bytes kept from the device (bootloader cmp r3, #0x3C at 0x080049BE)
    PRESERVE_IF_LAYOUT=(0x3C, 0x7F0),
    PID=0x0003,
    PRODUCT_NAMES=('MPK mini Plus II', 'OPEN MPK P2'),
    # sha256 of image[0:0xD000] (first stage + bootloader + staged copy) of Akai's v1.14 image
    KNOWN_STOCK_BOOT={'de23cb0f65b0b9a530c5fe4086cd03b44472f64d3bd4e1fed6c149afb997c590': 'v1.14'},
    STOCK_NAME='MPKminiPlusII_v1.14_stock.bin',
    # Akai's own update file AD43_ICYH114M11_Y1-14_04dc.bin; never distributed by this project
    KNOWN_STOCK_IMAGE={'8a3ff428616123b1bef4dac12117d8b727485ae8936b075f7a87ba2a5014c8dc': 'v1.14'},
    SYSEX_ENTER_UPDATE=bytes([0xF0, 0x47, 0x00, 0x03, 0x74, 0x00, 0x00, 0xF7]),
    EVIDENCE={
        'erase_start': (0x08004842, BASE + 0x7000),
        'erase_end': (0x08004844, BASE + 0x3F000),
        'write_min': (0x080048A2, BASE + 0x7000),
        'write_max': (0x080048AA, BASE + 0x40000),
        'direct_write_end': (0x08004900, BASE + 0x3F000),
        'stage_page': (0x08004950, BASE + 0x3F800),
        'tail_packet': (0x0800496A, BASE + 0x3FFF0),
        'preserve_tail': (0x080049DA, BASE + 0x3F800 + 0x3C),
        'layout_byte': (0x080049C6, BASE + 0x3FFF5),
        'app_valid_lo': (0x08004F5A, BASE + 0x36FFE),
        'app_reset_vector': (0x08004FC8, BASE + 0xD000 + 4),
        'marker_live': (0x08004A76, BASE + 0x6FFF),
        'marker_staged': (0x08004A78, BASE + 0xCFFF),
    },
    FW_STORAGE=(0x2B000, 0x36800),    # firmware/ld/app_plus2.ld: below the app-valid sector
    FW_NAME='openmpk-plus2',
)
MODEL = 'MPK mini IV'


def use_board(name):
    """Make `name` ('mini4' or 'plus2') the board every constant and function of this module describes."""
    if name not in BOARDS: raise ValueError(f'unknown board {name!r} (known: {", ".join(BOARDS)})')
    globals().update(BOARDS[name], BOARD=name)


def add_board_arg(ap):
    """The --board option of the tools; apply_board_arg() applies it."""
    ap.add_argument('--board', choices=sorted(BOARDS), default=os.environ.get('OPENMPK_BOARD') or 'mini4',
                    help='the hardware: mini4 (MPK mini IV, default) or plus2 (MPK mini Plus II); '
                         'default from $OPENMPK_BOARD')


if os.environ.get('OPENMPK_BOARD'): use_board(os.environ['OPENMPK_BOARD'])
