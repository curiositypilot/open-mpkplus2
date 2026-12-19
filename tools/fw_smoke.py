#!/usr/bin/env python3
"""Offline smoke test of an OPEN MPK4 image: static layout checks, an emulated boot, and the flash storage under a
model of the flash controller with power cuts. Touches no device.

  python3 -I tools/fw_smoke.py [firmware/build/openmpk4.bin] [--elf firmware/build/openmpk4.elf]

The checks that compare with Akai's stock image (the layout outside the app, the stock app's peripheral setup) need it
(mpk4_layout.find_stock(): backup/firmware/ or the tools/fetch_stock.py cache); without one they are skipped and the
image is the app placed in an erased flash, as mkimage places it.

Needs unicorn, and a Python that may JIT: the python.org framework build (hardened runtime without the allow-jit
entitlement) crashes inside unicorn; use e.g. a Homebrew Python venv with `pip install unicorn`.

Static checks (image + ELF):
  * every loadable ELF segment lies in the app flash (0x0800C000 up to the storage region) or in the 96 KiB SRAM
  * the vector table: initial SP = top of SRAM, every handler a Thumb address inside the app (flash, or the RAM code
    the startup copies from it)
  * the storage region (linker symbols) obeys mpk4_layout.storage_errors(), the rules ld/app.ld asserts: whole
    sectors inside the range every update erases, clear of the bootloader, the app, the sector holding the app-valid
    bytes and the settings pages
  * outside the app the image is exactly what mkimage writes: stock 0x0000-0xBFFF, stock app-valid packet, erased
    (0xFF) storage, data pages and app tail, stock settings pages with our version bytes and checksum
Emulated boot (unicorn, peripherals stubbed by tools/re/hwtrace.py's register model):
  * starts at *(0x0800C004) the way the bootloader jumps: its stack pointer (0x200081E8), VTOR 0x08000000
  * the reset handler must load MSP from the vector table and point VTOR at the app's table (a RAM copy of it)
  * main must reach its loop (midi_poll_in, called once per pass, called repeatedly); then every ISR is run many times
  * USB starts while the boot animation plays: usb_init runs after the animation started (view_init) and before the
    main loop's first pass draws a frame of it, within UI_BOOT_MS (the animation never delays USB or MIDI)
Flash trap (whole run): the FLASH controller and the storage window are modelled (unlock keys, sector erase, word
program, busy time). FAIL on: an erase or program anywhere outside the storage region, a write to flash memory without
a program operation, option-byte (USD) access, a bad unlock sequence, any flash fetch or read while the flash is busy,
any enabled interrupt whose handler is not in RAM when an erase or program starts, any CPU fault, entering
Fault_Handler, a system-reset request (AIRCR).
Storage (calls the image's own storage_* functions): the guard refuses every address outside the region without
touching the controller; an image patched to widen the guard is caught by the trap; the tick ISR runs while the flash
is busy; blobs of every size round-trip and survive a reboot; a full store refuses without losing data; headers are
programmed after all data; power cuts at every flash operation of a write (exhaustive for a small blob, sampled for a
two-sector one) and of a delete leave each slot holding exactly its old or its new blob, never a torn or an older one,
and the store recovers.

Boards: --board mini4 (default) or plus2 (MPK mini Plus II; firmware/build-plus2). The Plus II unit model follows
docs/hardware/plus2-hardware-map.md: a 4-bit row address on PC13/PC14/PC15/PD2, sense lines PC0-7, its ADC slot and
LED tables. The stock comparison then runs against Akai's Plus II image; the CV DAC pins, not ported yet, are listed
one by one instead of compared. --board plus2 --probe takes the probe image (firmware/build-plus2-probe): the same
layout, boot and interrupt checks, then a probe session instead of the app scenario and the storage tests (probe mode
never reaches the storage code): the SysEx stream is decoded and must report a contact on each of the 13 rows, the
update-mode combo's contacts, a pad voltage, the encoder and the pedal, without touching the flash controller.
What this cannot show for the Plus II: that the hardware map itself is right. Both the firmware and this model come
from it; only the unit can settle that (docs/plus2-tuning.md).
"""
import argparse, os, random, re, struct, subprocess, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE); sys.path.insert(0, os.path.join(HERE, 're'))
import mpk4_layout as L  # noqa: E402

# the board is needed before the constants below: --board (or $OPENMPK_BOARD), default mini4; --probe: the Plus II
# probe image (make BOARD=plus2 PROBE=always), which boots into probe mode instead of the app
_pre = argparse.ArgumentParser(add_help=False); L.add_board_arg(_pre); _pre.add_argument('--probe', action='store_true')
_pre = _pre.parse_known_args()[0]
L.use_board(_pre.board)
PROBE = _pre.probe
if PROBE and L.BOARD != 'plus2': sys.exit('--probe needs --board plus2 (the probe image is a Plus II build)')
# What the emulated unit looks like to the firmware, per board. mini4: docs/hardware/hardware-map.md; plus2:
# docs/hardware/plus2-hardware-map.md (from Akai's stock image, not yet checked on a unit: this test proves the
# firmware agrees with that map, not that the map is right).
#   drive      matrix line selected now, from the GPIO output registers (-1 none)
#   sense      bit of GPIOC.idt carrying sense line 0
#   btn0       first button line; key_pos: key index -> matrix position (line >> 1) * 8 + bit
#   pad_slot   pad -> ADC slot (slot >> 2 = channel, & 3 = mux position); led_play / led_rec: LED indices
#   stock_tick the stock app's tick counter when hwtrace cannot find it by itself
#   not_ported pins and registers the stock app sets up and this firmware leaves alone on purpose
BOARD_HW = {
    'mini4': dict(dir='build', sense=8, btn0=8, key_pos=lambda k: 27 - k, pad_slot=[3, 2, 4, 0, 1, 6, 5, 7],
                  btn=dict(BANK=8, PLUS=10, PLAY=17, REC=18),
                  led_play=0x23, led_rec=0x22, stock_tick=None, not_ported_pins={}, not_ported_regs=()),
    'plus2': dict(dir='build-plus2-probe' if PROBE else 'build-plus2', sense=0, btn0=10, key_pos=lambda k: k,
                  pad_slot=[5, 6, 0, 2, 4, 3, 1, 7], led_play=0x3B, led_rec=0x3A, stock_tick=0x20011508,
                  btn=dict(BANK=12, PLUS=21, PLAY=17, REC=18),    # measured on MB's unit (probe run 20261219-223831)
                  # the CV DAC's SPI3 (stock: PC10 clock, PC12 data) is not driven yet; its chip select PC11 is held
                  # idle like stock, so the DAC ignores the two floating lines. value: (what this firmware sets, why)
                  not_ported_pins={'PC10': (None, 'CV DAC clock, SPI3: CV is not ported yet'),
                                   'PC12': (None, 'CV DAC data, SPI3: CV is not ported yet')},
                  not_ported_regs=()),
}
HW = BOARD_HW[L.BOARD]
FW_NAME = L.FW_NAME + ('-probe' if PROBE else '')
FW = os.path.normpath(os.path.join(HERE, '..', 'firmware', HW['dir']))
DEFAULT_IMAGE = os.path.join(FW, FW_NAME + '.bin')
APP_LO, VALID_PKT = L.BASE + L.APP, L.BASE + (L.APP_VALID[0] & ~(L.PKT - 1))
SRAM_LO, SRAM_HI = L.SRAM
FLASH_CTRL = (0x40023C00, 0x40024000)   # AT32F402/405 FLASH register block
BOOT_SP = 0x200081E8                    # the bootloader's stack pointer when it jumps (hardware map section 10)
AIRCR, VTOR = 0xE000ED0C, 0xE000ED08
NVIC_ISER, NVIC_ICER = 0xE000E100, 0xE000E180
WDT = 0x40003000                        # independent watchdog: cmd, div, rld
LICK_HZ = (25000, 45000)                # AT32F405 datasheet: LICK min / max
ERASE_MAX_MS = 16                       # AT32F405xC datasheet: 2 KiB sector erase, max
# the stock app-data pages (unused by OPEN MPK4, shipped erased)
DATA_LO, DATA_HI = L.BASE + L.APP_VALID_SECTOR[1], L.BASE + L.PROTECTED[0]
# On-flash format of firmware/src/storage.c: a header at the start of every sector, then the part's data.
HEADER, MAGIC = 24, 0x31534D4F
PART = L.SECTOR - HEADER
MAX_PARTS = int(re.search(r'#define STORAGE_MAX_PARTS\s+(\d+)', open(os.path.join(HERE, '..', 'firmware', 'src',
                                                                                  'storage.h')).read()).group(1))
UI_BOOT_MS = int(re.search(r'#define UI_BOOT_MS\s+(\d+)', open(os.path.join(HERE, '..', 'firmware', 'src', 'ui',
                                                                            'ui.h')).read()).group(1))
# Read-only registers the status model must not cycle: the OTGFS1 core ID/config registers (guid, gsnpsid,
# ghwcfg1-4 at 0x3C-0x50; AT32F405 FS values from TinyUSB's dwc2_info.py) and DHCSR (no debugger attached).
OTGFS1 = 0x50000000
FIXED = {OTGFS1 + 0x3C + 4 * i: v for i, v in
         enumerate([0x00002000, 0x4F54400A, 0x00000000, 0x228FDD00, 0x020004E8, 0x1FF0A020])}
FIXED[0xE000EDF0] = 0
# configuration registers whose final value after init must equal the stock app's (bit-exact port of its setup)
SAME_AS_STOCK = ['SPI1.ctrl1', 'SPI1.ctrl2', 'SPI2.ctrl1', 'SPI2.ctrl2', 'ADCCOM.cctrl', 'ADC1.ctrl1', 'ADC1.spt2',
                 'ADC1.osq1', 'ADC1.osq3', 'DMA1MUX_CHANNEL1.muxctrl', 'DMA1MUX_CHANNEL2.muxctrl',
                 'DMA1MUX_CHANNEL3.muxctrl', 'DMA1_CHANNEL1.paddr', 'DMA1_CHANNEL2.paddr', 'DMA1_CHANNEL3.paddr',
                 'USART1.ctrl1', 'PWC.ldoov', 'FLASH.psr']
LOOP_FN = 'tud_task_ext' if PROBE else 'midi_poll_in'   # called once per pass of the loop the image ends up in
FAILS = []
L_FB = 160 * 80 * 2                     # the LCD framebuffer (board.c), borrowed for test data


def check(name, cond, detail=''):
    print(f'  {"ok " if cond else "FAIL"} {name}' + (f'  ({detail})' if detail and not cond else ''))
    if not cond: FAILS.append(name)


def symbols(elf):
    """name -> address and name -> size (when nm knows it) for every symbol, local ones included. A local name defined
    in several files is kept under name@size as well (e.g. two static `fb`), so callers can pick the one they mean."""
    out = subprocess.run(['arm-none-eabi-nm', '-S', elf], capture_output=True, text=True, check=True).stdout
    addr, size = {}, {}
    for p in (l.split() for l in out.splitlines()):
        if len(p) == 4:
            addr[p[3]] = int(p[0], 16); size[p[3]] = int(p[1], 16); addr[f'{p[3]}@{int(p[1], 16)}'] = int(p[0], 16)
        elif len(p) == 3: addr[p[2]] = int(p[0], 16)
    return addr, size


def load_segments(elf):
    b = open(elf, 'rb').read()
    phoff, = struct.unpack_from('<I', b, 0x1C); phentsize, phnum = struct.unpack_from('<HH', b, 0x2A)
    segs = []
    for i in range(phnum):
        typ, off, vaddr, paddr, filesz, memsz = struct.unpack_from('<6I', b, phoff + i * phentsize)
        if typ == 1 and memsz: segs.append((vaddr, paddr, filesz, memsz))
    return segs


def static_checks(img, stock, elf, sym):
    print('layout')
    lo, hi = sym['__storage_start'], sym['__storage_end']
    for vaddr, paddr, filesz, memsz in load_segments(elf):
        if filesz:
            check(f'load segment {paddr:#010x}+{filesz:#x} inside the app flash (below the storage at {lo:#010x})',
                  APP_LO <= paddr and paddr + filesz <= lo)
        if SRAM_LO <= vaddr < SRAM_HI or memsz > filesz:
            check(f'RAM segment {vaddr:#010x}+{memsz:#x} inside SRAM', SRAM_LO <= vaddr and vaddr + memsz <= SRAM_HI)
    ebss, stack = sym['_ebss'], sym['_stack_size']
    check(f'.bss end {ebss:#x} + stack {stack:#x} below the top of SRAM', ebss + stack <= SRAM_HI)
    sp, *vec = struct.unpack_from('<120I', img, L.APP)
    app_end = APP_LO + os.path.getsize(os.path.join(os.path.dirname(elf), FW_NAME + '_app.bin'))
    print(f'  (app {app_end - APP_LO} bytes = {(app_end - APP_LO) / 1024:.1f} KiB of its {(lo - APP_LO) / 1024:.0f} KiB; '
          f'storage {(hi - lo) // L.SECTOR} sectors = {(hi - lo) / 1024:.0f} KiB; RAM .bss end {sym["_ebss"]:#x}, '
          f'{(sym["_ebss"] - SRAM_LO + sym["_stack_size"]) / 1024:.1f} KiB with the stack of {(SRAM_HI - SRAM_LO) / 1024:.0f} KiB)')
    ram_code = (sym['__ramfunc_start'], sym['__ramfunc_end'])
    check(f'initial SP {sp:#x} = top of the 96 KiB SRAM', sp == SRAM_HI)
    check('reset vector = Reset_Handler (Thumb)', vec[0] == sym['Reset_Handler'] | 1)
    bad = [i + 1 for i, v in enumerate(vec)
           if not (v & 1 and (APP_LO <= (v & ~1) < app_end or ram_code[0] <= (v & ~1) < ram_code[1]))]
    check('all 119 handler vectors are Thumb addresses inside the app (flash, or its RAM code)', not bad, f'bad slots {bad}')
    errs = L.storage_errors(lo - L.BASE, hi - L.BASE, app_end - L.BASE)
    check(f'storage region {lo:#010x}-{hi:#010x}: whole sectors inside the range updates erase, clear of the bootloader, '
          'the app, the app-valid sector and the settings pages', not errs, '; '.join(errs))
    o = lambda a: a - L.BASE
    check('app tail, storage and everything up to the app-valid packet erased (0xFF)',
          set(img[o(app_end):o(VALID_PKT)]) <= {0xFF})
    if stock is None:
        print('  skipped: no stock image (the layout outside the app is compared with it; tools/fetch_stock.py)')
        return app_end
    check(f'0x00000-0x{L.APP - 1:05X} identical to stock (bootloader + staged copy)', img[:L.APP] == stock[:L.APP])
    check(f'app-valid packet 0x{o(VALID_PKT):05X} identical to stock', img[o(VALID_PKT):o(VALID_PKT) + 16] == stock[o(VALID_PKT):o(VALID_PKT) + 16])
    check(f'stock data pages 0x{o(DATA_LO):05X}-0x{o(DATA_HI) - 1:05X} erased (0xFF)', set(img[o(DATA_LO):o(DATA_HI)]) == {0xFF})
    check('settings pages identical to stock except version and checksum',
          img[L.PROTECTED[0]:L.VERSION[0]] == stock[L.PROTECTED[0]:L.VERSION[0]]
          and img[L.VERSION[1] + 1:L.CHECKSUM] == stock[L.VERSION[1] + 1:L.CHECKSUM])
    check('passes every flasher gate', L.validate(img, allow_layout=stock[L.LAYOUT_BYTE]) == [],
          L.validate(img, allow_layout=stock[L.LAYOUT_BYTE]))
    return app_end


def lcd_stream(tracer):
    """(byte, D/C level) for every byte written to SPI2's data register (D/C = PB14, 1 = data)."""
    return [(v & 0xFF, int(lv.split('B:')[1][:4], 16) >> 14 & 1) for v, lv, pc in tracer.streams.get('SPI2', [])]


def stock_trace(stock):
    """The stock v1.41 app's init, emulated the way tools/re/hwtrace.py does it for the hardware map."""
    import hwtrace
    cls = hwtrace.Tracer
    if HW['stock_tick']:                                # its SysTick handler's first RAM literal is not the counter
        cls = type('StockTracer', (hwtrace.Tracer,), {'_find_tick': lambda self: HW['stock_tick']})
    t = cls(stock, L.BASE + L.APP)
    t.run(30_000_000)
    return t


class Flash:
    """The AT32F405 FLASH controller and the storage window, as far as a firmware may use them. Allowed: unlock with
    the two keys, sector erase and 32-bit program inside [lo, hi), lock. Anything else calls fail(). An operation keeps
    the controller busy for BUSY_READS status reads; then it takes effect. cut_at = n: the n-th operation (counting
    from 0) is interrupted by a power cut: it takes a partial effect and the emulation stops."""
    KEY1, KEY2 = 0x45670123, 0xCDEF89AB
    OBF, PRGMERR, EPPERR, ODF = 0x01, 0x04, 0x10, 0x20
    FPRGM, SECERS, BANKERS, USDPRGM, USDERS, ERSTR, OPLK = 0x01, 0x02, 0x04, 0x10, 0x20, 0x40, 0x80
    BUSY_READS = 4

    def __init__(self, img, lo, hi, fail, on_start, stop):
        self.lo, self.hi = lo, hi
        self.win = (lo & ~0xFFF, (hi + 0xFFF) & ~0xFFF)          # the emulator maps whole 4 KiB pages
        self.mem = bytearray(img[self.win[0] - L.BASE:self.win[1] - L.BASE])
        self.fail, self.on_start, self.stop = fail, on_start, stop
        self.ops, self.reg_writes, self.log, self.cut_at, self.cut = 0, 0, [], None, False
        self.rng = random.Random(4)
        self.reset()

    def reset(self):
        """Power-on state of the controller (the window keeps its contents)."""
        self.locked, self.keys, self.ctrl, self.addr, self.sts, self.busy, self.pending = True, 0, 0, 0, 0, 0, None

    def allowed(self, a, n, align):
        return self.lo <= a and a + n <= self.hi and a % align == 0

    def word(self, a):
        return int.from_bytes(self.mem[a - self.win[0]:a - self.win[0] + 4], 'little')

    def start(self, op, a, value, pc):
        self.on_start(op, a, pc)
        n = self.ops; self.ops += 1
        self.log.append((op, a))
        if n == self.cut_at:                                     # power cut during this operation
            o = a - self.win[0]
            if op == 'erase':                                    # some bits of some bytes already erased
                for i in range(o, o + L.SECTOR):
                    if self.rng.random() < 0.5: self.mem[i] |= self.rng.getrandbits(8)
            else:                                                # some of the bits to clear already cleared
                w = self.word(a) & (value | self.rng.getrandbits(32))
                self.mem[o:o + 4] = w.to_bytes(4, 'little')
            self.cut = True
            self.stop()
            return
        self.pending, self.busy = (op, a, value), self.BUSY_READS

    def finish(self):
        op, a, value = self.pending
        o = a - self.win[0]
        if op == 'erase':
            self.mem[o:o + L.SECTOR] = b'\xff' * L.SECTOR
        elif self.word(a) != 0xFFFFFFFF:
            self.sts |= self.PRGMERR                            # programming a word that is not erased
        else:
            self.mem[o:o + 4] = value.to_bytes(4, 'little')
        self.sts |= self.ODF
        self.ctrl &= ~self.ERSTR
        self.pending = None

    def reg_read(self, off):
        if off == 0x0C:
            if self.busy:
                self.busy -= 1
                if not self.busy: self.finish()
            return self.sts | (self.OBF if self.busy else 0)
        if off == 0x10: return self.ctrl | (self.OPLK if self.locked else 0)
        if off == 0x14: return self.addr
        return None

    def reg_write(self, off, value, pc):
        self.reg_writes += 1
        if off == 0x04:
            if value == self.KEY1 and self.keys == 0: self.keys = 1
            elif value == self.KEY2 and self.keys == 1: self.keys, self.locked = 0, False
            else: self.fail(f'bad flash unlock sequence ({value:#x}) at pc={pc:#x}')
        elif off == 0x0C:
            self.sts &= ~(value & (self.PRGMERR | self.EPPERR | self.ODF))
        elif off == 0x10:
            if self.busy: return self.fail(f'FLASH ctrl written while busy at pc={pc:#x}')
            if self.locked and value & ~self.OPLK: return self.fail(f'FLASH ctrl {value:#x} written while locked at pc={pc:#x}')
            if value & (self.BANKERS | self.USDPRGM | self.USDERS):
                return self.fail(f'bank or option-byte erase/program requested ({value:#x}) at pc={pc:#x}')
            self.ctrl = value & ~self.OPLK
            if value & self.OPLK: self.locked, self.keys = True, 0
            if value & self.ERSTR:
                if not value & self.SECERS: self.fail(f'erase start without sector erase at pc={pc:#x}')
                elif not self.allowed(self.addr, L.SECTOR, L.SECTOR):
                    self.fail(f'sector erase at {self.addr:#010x} outside the storage region at pc={pc:#x}')
                else: self.start('erase', self.addr, None, pc)
        elif off == 0x14:
            self.addr = value
        else:
            self.fail(f'write {value:#x} to FLASH register +{off:#x} at pc={pc:#x}')

    def mem_read(self, a, size, pc):
        if self.busy: self.fail(f'flash read at {a:#010x} while the flash is busy, pc={pc:#x}')
        o = a - self.win[0]
        return int.from_bytes(self.mem[o:o + size], 'little')

    def mem_write(self, a, size, value, pc):
        if self.locked or not self.ctrl & self.FPRGM or self.busy:
            self.fail(f'write to flash {a:#010x} without a program operation at pc={pc:#x}')
        elif size != 4 or not self.allowed(a, 4, 4):
            self.fail(f'program of {size} bytes at {a:#010x} outside the storage region at pc={pc:#x}')
        else:
            self.start('program', a, value & 0xFFFFFFFF, pc)


def boot_state(mu, sym):
    """the boot animation as the view model holds it (app_view.c M; ui_model_t.boot, its first member): (on, t0)"""
    return struct.unpack('<?3xI', mu.mem_read(sym['M'], 8))


def emulate(img, stock, sym, size, app_end, loops, isr_calls):
    from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UcError
    from unicorn.arm_const import (UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_CPSR, UC_ARM_REG_R0,
                                   UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
    import hwtrace

    trap, seen = [], {'loop': 0, 'msp': None, 'usb': None}
    nvic = [0] * 8
    # the unit's controls, as the board sees them: matrix contacts closed (drive line, sense bit) and ADC inputs by
    # (channel, mux position); the scenario below presses keys, buttons and pads through these
    hw = {'closed': set(), 'adc': {}, 'gpio': {}}

    def fail(msg):
        trap.append(msg); t.mu.emu_stop()

    def irq_check(op, a, pc):
        """When an erase or program starts, every enabled interrupt must have its handler in RAM."""
        vt = t.regs.get(VTOR, 0)
        for i, m in enumerate(nvic):
            for b in range(32):
                if m >> b & 1:
                    h = struct.unpack('<I', mu.mem_read(vt + 4 * (16 + 32 * i + b), 4))[0] & ~1
                    if not SRAM_LO <= h < SRAM_HI:
                        fail(f'IRQ {32 * i + b} enabled with its handler in flash ({h:#x}) when a {op} starts, pc={pc:#x}')

    class Smoke(hwtrace.Tracer):
        def _find_tick(self):
            return sym['g_ms']

        def read(self, addr, size=4):
            a4 = addr & ~3
            if a4 in FIXED:                                  # read-only identification registers: fixed values
                return (FIXED[a4] >> ((addr & 3) * 8)) & ((1 << (size * 8)) - 1)
            if NVIC_ISER <= a4 < NVIC_ISER + 0x20: return nvic[(a4 - NVIC_ISER) // 4]
            if NVIC_ICER <= a4 < NVIC_ICER + 0x20: return nvic[(a4 - NVIC_ICER) // 4]
            if a4 == VTOR: return self.regs.get(VTOR, 0)
            if hw.get('dma_done') and a4 == hw['gpio']['DMA1.sts']:   # scenario: every DMA transfer completes
                return 0xFFFFFFFF
            if a4 == hw['gpio'].get('GPIOC.idt'):                # sense lines: low where a closed contact meets the
                low = matrix_line()                              # drive line pulled low right now
                v = 0xFFFF & ~sum(1 << (HW['sense'] + b) for ln, b in hw['closed'] if ln == low)
                if 'enc' in hw: v = v & ~0x300 | hw['enc'] << 8  # Plus II: encoder A/B on PC8/PC9
                return (v >> ((addr & 3) * 8)) & ((1 << (size * 8)) - 1)
            if 'pedal' in hw and a4 == hw['gpio'].get('GPIOA.idt'):   # Plus II: sustain pedal on PA6
                v = 0xFFFF & ~(1 << 6) | hw['pedal'] << 6
                return (v >> ((addr & 3) * 8)) & ((1 << (size * 8)) - 1)
            if FLASH_CTRL[0] < a4 < FLASH_CTRL[1]:
                v = flash.reg_read(a4 - FLASH_CTRL[0])
                if v is not None: return v
            return super().read(addr, size)

        def write(self, addr, size, value):
            pc = self.mu.reg_read(UC_ARM_REG_PC)
            if NVIC_ISER <= addr < NVIC_ISER + 0x20: nvic[(addr - NVIC_ISER) // 4] |= value; return
            if NVIC_ICER <= addr < NVIC_ICER + 0x20: nvic[(addr - NVIC_ICER) // 4] &= ~value; return
            if FLASH_CTRL[0] < addr < FLASH_CTRL[1]:          # offset 0 is PSR (wait states): plain register
                flash.reg_write(addr - FLASH_CTRL[0], value, pc)
            if addr == AIRCR and value >> 16 == 0x05FA and value & 4:
                fail(f'system reset requested at pc={pc:#x}')
            super().write(addr, size, value)
            if addr == hw['gpio'].get('DMA1_CHANNEL2.ctrl') and value & 1:   # ADC scan started: its DMA fills adc_dma
                mux = self.regs.get(hw['gpio']['GPIOB.odt'], 0) & 7
                for c in range(6): self.mu.mem_write(sym['adc_dma'] + 2 * c, struct.pack('<H', adc_input(c, mux)))

    def matrix_line():
        """the matrix line selected now, -1 none. Mini IV: the drive line pulled low (PC0-PC7 = lines 0-7, PF6, PF7,
        PD2 = 8-10). Plus II: the 4-bit row address on PC13, PC14, PC15, PD2 (bit 0..3)."""
        odt = lambda p: t.regs.get(hw['gpio'][f'GPIO{p}.odt'], 0xFFFF)
        if L.BOARD == 'plus2': return (odt('C') >> 13 & 7) | (odt('D') >> 2 & 1) << 3
        for ln, (p, b) in enumerate([('C', i) for i in range(8)] + [('F', 6), ('F', 7), ('D', 2)]):
            if not odt(p) >> b & 1: return ln
        return -1

    def adc_input(c, mux):
        if (c, mux) in hw['adc']: return hw['adc'][(c, mux)]
        if c in (2, 3): return 0x800                             # knob wipers at rest
        if c in (4, 5):                                          # pitch wheel centred, mod wheel at its bottom
            mn, ctr, mx = struct.unpack('<3H', mu.mem_read(sym['g_wheel_cal'] + 6 * (c - 4), 6))
            return ctr if c == 4 else mn
        return 0                                                 # pads released

    flash = Flash(img, sym['__storage_start'], sym['__storage_end'], fail, irq_check, lambda: t.mu.emu_stop())
    if L.storage_errors(flash.lo - L.BASE, flash.hi - L.BASE, app_end - L.BASE):
        flash.hi = flash.lo                              # a region breaking the rules: the trap allows no write at all
    t = Smoke(img, L.BASE + L.APP, mmio_callbacks=True, tick_size=4)   # g_ms: 32-bit, advances on every read
    mu = t.mu
    reg_addr = {v: k for k, v in t.names.regs.items()}
    hw['gpio'] = {n: reg_addr[n] for n in ('GPIOB.odt', 'GPIOC.odt', 'GPIOD.odt', 'GPIOF.odt', 'GPIOC.idt', 'GPIOA.idt',
                                           'DMA1_CHANNEL2.ctrl', 'DMA1.sts')}
    w0, w1 = flash.win
    mu.mem_unmap(w0, w1 - w0)
    mu.mmio_map(w0, w1 - w0, lambda uc, off, sz, u: flash.mem_read(w0 + off, sz, uc.reg_read(UC_ARM_REG_PC)), None,
                lambda uc, off, sz, v, u: flash.mem_write(w0 + off, sz, v, uc.reg_read(UC_ARM_REG_PC)), None)

    def on_flash_write(uc, access, addr, size, value, user):
        what = 'program' if flash.ctrl & flash.FPRGM and not flash.locked else 'write'
        fail(f'{what} at {addr:#010x} outside the storage region, pc={uc.reg_read(UC_ARM_REG_PC):#x}')

    def on_flash_read(uc, access, addr, size, value, user):
        if flash.busy: fail(f'flash read at {addr:#010x} while the flash is busy, pc={uc.reg_read(UC_ARM_REG_PC):#x}')

    def on_code(uc, addr, size, user):
        if addr == sym['Fault_Handler']: fail('Fault_Handler entered')
        elif addr == sym['reset_c'] and seen['msp'] is None: seen['msp'] = uc.reg_read(UC_ARM_REG_SP)
        elif addr == sym[LOOP_FN]:
            seen['loop'] += 1
            if seen['loop'] >= loops: uc.emu_stop()
        elif addr == sym['usb_init'] and seen['usb'] is None:   # the animation's state and the time as USB starts
            seen['usb'] = (*boot_state(uc, sym), struct.unpack('<I', uc.mem_read(sym['g_ms'], 4))[0], seen['loop'])
        elif PROBE and addr == sym['probe_run']: seen['probe'] = seen.get('probe', 0) + 1
        elif PROBE and addr == sym['app_init']: seen['app'] = True

    def on_flash_fetch(uc, addr, size, user):
        if flash.busy: fail(f'instruction fetched from flash at {addr:#x} while the flash is busy')

    flash_outside = ((0, 0x100000), (L.BASE, w0), (w1, L.BASE + L.IMG_SIZE))
    for lo, hi in flash_outside:
        mu.hook_add(UC_HOOK_MEM_WRITE, on_flash_write, begin=lo, end=hi - 1)
    for a in {sym['Fault_Handler'], sym['reset_c'], sym[LOOP_FN], sym['usb_init']} | (
            {sym['probe_run'], sym['app_init']} if PROBE else set()):
        mu.hook_add(UC_HOOK_CODE, on_code, begin=a, end=a)

    print('emulated boot (bootloader-style jump)')
    t.regs[VTOR] = L.BASE
    mu.reg_write(UC_ARM_REG_SP, BOOT_SP); mu.reg_write(UC_ARM_REG_LR, 0xFFFFFFFF)
    rv = struct.unpack_from('<I', img, L.APP + 4)[0]
    try:
        mu.emu_start(rv, 0xFFFFFFFE, count=200_000_000)
    except UcError as e:
        trap.append(f'CPU fault: {e} at pc={mu.reg_read(UC_ARM_REG_PC):#x}')
    check('reset handler loaded MSP from the vector table before any C code',
          seen['msp'] == struct.unpack_from('<I', img, L.APP)[0], f'SP at reset_c = {seen["msp"]}')
    vt = t.regs.get(VTOR, 0)
    table = img[L.APP:L.APP + 120 * 4]
    check(f'VTOR points at the app vector table (a RAM copy identical to the one at 0x{APP_LO:08X})',
          vt == L.BASE + L.APP or (SRAM_LO <= vt < SRAM_HI and vt % 512 == 0 and bytes(mu.mem_read(vt, len(table))) == table),
          f'VTOR = {vt:#x}')
    if PROBE:
        check(f'boots straight into probe mode (probe_run entered, the app never started) and its loop ran {loops} passes',
              seen.get('probe') == 1 and not seen.get('app') and seen['loop'] >= loops,
              f'probe_run {seen.get("probe")}, app_init {seen.get("app")}, {seen["loop"]} passes')
    else:
        check(f'main loop reached and ran {loops} passes', seen['loop'] >= loops, f'{seen["loop"]} passes')
    check('no fault, reset request, flash operation or flash write during boot', not trap and flash.ops == 0,
          '; '.join(trap) or f'{flash.ops} flash operations')
    on, t0, now, passes_before = seen['usb'] or (False, 0, 0, -1)
    if PROBE: check('USB started by probe mode before its first pass', seen['usb'] is not None and passes_before == 0)
    else: check(f'USB starts during the boot animation ({now - t0} ms into its {UI_BOOT_MS}), before the main loop draws '
          'any of it: the animation never delays USB or MIDI', on and now - t0 < UI_BOOT_MS and passes_before == 0,
          f'usb_init: animation {"on" if on else "off"}, {now - t0} ms in, after {passes_before} passes')
    wdt_div, wdt_rld = t.regs.get(WDT + 4), t.regs.get(WDT + 8)
    if PROBE:
        # probe mode entered at power-on runs before wdt_start (main.c): a hang stays on the screen instead of
        # resetting in a loop, and unplugging is the way out (probe.h)
        check('watchdog not started in probe mode entered at power-on (a hang stays visible; unplug to leave)',
              wdt_rld is None and not any(rw == 'W' and ad == WDT and v == 0xCCCC for pc, rw, ad, nm, v in t.log),
              f'div {wdt_div} reload {wdt_rld} last cmd {t.regs.get(WDT, 0):#x}')
    else:
        if wdt_div is not None and wdt_rld is not None:
            ticks = (wdt_rld + 1) * (4 << wdt_div)
            fast, slow = ticks / LICK_HZ[1] * 1000, ticks / LICK_HZ[0] * 1000
        check(f'watchdog started, timeout {fast:.0f}-{slow:.0f} ms (LICK 45-25 kHz): well above a sector erase '
              f'({ERASE_MAX_MS} ms), short enough to recover quickly' if wdt_rld is not None else 'watchdog started',
              wdt_rld is not None and fast >= 10 * ERASE_MAX_MS and slow <= 2000 and t.regs.get(WDT) == 0xCCCC,
              f'div {wdt_div} reload {wdt_rld} last cmd {t.regs.get(WDT, 0):#x}')
    if stock is None:
        print('  skipped: no stock image (GPIO, peripheral and LCD init are compared with the stock app\'s)')
    else:
        st = stock_trace(stock)
        pins = lambda tr: {r[0]: r[1:5] for r in tr.pin_table() if r[1] != 'in' or r[2] != '-'}
        mine, theirs = pins(t), pins(st)
        skip = HW['not_ported_pins']
        diff = sorted(p for p in set(mine) | set(theirs) if mine.get(p) != theirs.get(p) and p not in skip)
        check(f'GPIO setup (mode, pull, type, mux) identical to the stock app on all {len(set(theirs) - set(skip))} '
              'pins it configures' + (f' ({len(skip)} more are not ported yet, below)' if skip else ''),
              not diff, ', '.join(f'{p}: ours {mine.get(p)} stock {theirs.get(p)}' for p in diff))
        for p in sorted(skip):
            ok = mine.get(p) == skip[p][0]
            check(f'{p} ({skip[p][1]}): stock {theirs.get(p)}, here {mine.get(p)}', ok, f'expected {skip[p][0]}')
        inv = {v: k for k, v in t.names.regs.items()}
        same = [n for n in SAME_AS_STOCK if n not in HW['not_ported_regs']]
        regdiff = [f'{n}: ours {t.regs.get(inv[n], 0):#x} stock {st.regs.get(inv[n], 0):#x}' for n in same
                   if t.regs.get(inv[n], 0) != st.regs.get(inv[n], 0)]
        check(f'peripheral setup identical to the stock app ({len(same)} registers: SPI, ADC, DMA routing, USART)',
              not regdiff, '; '.join(regdiff))
        ours = lcd_stream(t)
        ref = lcd_stream(st)
        check(f'LCD init: SPI2 bytes and D/C levels identical to the stock app ({len(ref)} bytes)', ours[:len(ref)] == ref,
              f'first difference at byte {next((i for i, (x, y) in enumerate(zip(ours, ref)) if x != y), min(len(ours), len(ref)))}')

    def run(fn_addr, args=(), count=2_000_000, sp=SRAM_HI - 0x100):
        """Call a function the way an exception or the main loop would: fresh stack, returns to a sentinel."""
        for r, v in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args): mu.reg_write(r, v)
        mu.reg_write(UC_ARM_REG_SP, sp); mu.reg_write(UC_ARM_REG_LR, 0xFFFFFFFF)
        mu.reg_write(UC_ARM_REG_CPSR, 0x01000000)            # fresh xPSR (Thumb, no IT state)
        try:
            mu.emu_start(fn_addr | 1, 0xFFFFFFFE, count=count)
        except UcError as e:
            if mu.reg_read(UC_ARM_REG_PC) & ~1 != 0xFFFFFFFE:
                trap.append(f'CPU fault: {e} at pc={mu.reg_read(UC_ARM_REG_PC):#x}')
        if not trap and not flash.cut and mu.reg_read(UC_ARM_REG_PC) & ~1 != 0xFFFFFFFE:
            trap.append(f'did not return within {count} instructions (pc={mu.reg_read(UC_ARM_REG_PC):#x})')
        r0 = mu.reg_read(UC_ARM_REG_R0)
        return r0 - (1 << 32) if r0 >> 31 else r0

    print(f'interrupt handlers, {isr_calls} calls each')
    for name in ('SysTick_Handler', 'TMR3_GLOBAL_IRQHandler', 'OTGFS1_IRQHandler'):
        trap.clear()
        for _ in range(isr_calls):
            run(sym[name])
            if trap: break
        check(f'{name}: returns cleanly, no fault, reset request or flash access', not trap, '; '.join(trap))
    trap.clear()
    seen['loop'] = 0
    mu.reg_write(UC_ARM_REG_SP, SRAM_HI - 0x400); mu.reg_write(UC_ARM_REG_LR, 0xFFFFFFFF)
    try:
        mu.emu_start(sym['main'] | 1, 0xFFFFFFFE, count=200_000_000)
    except UcError as e:
        trap.append(f'CPU fault: {e} at pc={mu.reg_read(UC_ARM_REG_PC):#x}')
    check('main loop keeps running after the ISRs (second boot of main)', seen['loop'] >= loops and not trap,
          '; '.join(trap) or f'{seen["loop"]} passes')
    feeds = lambda: sum(1 for pc, rw, ad, nm, v in t.log if rw == 'W' and ad == WDT and v == 0xAAAA)
    n0 = feeds(); run(sym['wdt_feed']); run(sym['wdt_feed']); n1 = feeds()
    run(sym['TMR3_GLOBAL_IRQHandler']); run(sym['wdt_feed']); n2 = feeds()
    check('watchdog fed only while the 50 kHz tick advances (a dead tick or a stuck main loop both reset)',
          n1 - n0 <= 1 and n2 == n1 + 1, f'feeds {n0} {n1} {n2}')
    trap.clear()
    if PROBE:
        probe_scenario(sym, t, mu, run, flash, trap, hw, seen)
        return
    app_scenario(sym, t, mu, run, flash, trap, hw)
    flash.mem[:] = bytes(img[flash.win[0] - L.BASE:flash.win[1] - L.BASE]); flash.reset(); flash.ops = 0; flash.log.clear()
    trap.clear()
    # flash fetches and reads while busy: hooked for the storage phase only (no flash operation happens before it,
    # checked above; a read hook over the whole flash slows the boot and upsets unicorn's IT-block state in gfx code)
    mu.hook_add(UC_HOOK_CODE, on_flash_fetch, begin=APP_LO, end=app_end - 1)
    for lo, hi in flash_outside:
        mu.hook_add(UC_HOOK_MEM_READ, on_flash_read, begin=lo, end=hi - 1)
    storage_tests(img, sym, size, flash, trap, run, mu, nvic)


def probe_scenario(sym, t, mu, run, flash, trap, hw, seen):
    """The probe image as the bring-up uses it: probe mode runs from a fresh boot, the 50 kHz tick scans the unit model
    (hw) between passes of the probe loop, and the SysEx stream handed to TinyUSB is decoded. Checks: HELLO names the
    Plus II geometry; a contact closed on each of the 13 rows comes out as a MATRIX message with that row and bit (the
    4-bit row address and the sense lines, through the real scan); SHIFT + UNDO shows as row 11 bits 3 and 5, the
    contacts Akai's bootloader reads for its update mode; a pad voltage, the encoder pins and the pedal pin are
    reported; nothing in the session touches the flash controller or requests a reset."""
    from unicorn import UC_HOOK_CODE, UcError
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP
    print('probe session (inputs through the matrix and ADC models, the SysEx stream decoded)')
    usb, st = [], {'n': 0, 'stop': 3, 'skip': False}

    def stream_write(uc, addr, size, user):                       # tud_midi_n_stream_write(itf, cable, buf, n)
        buf, n = uc.reg_read(UC_ARM_REG_R2), uc.reg_read(UC_ARM_REG_R3)
        usb.append(bytes(uc.mem_read(buf, n)))
        uc.reg_write(UC_ARM_REG_R0, n); uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def mounted(uc, addr, size, user):
        uc.reg_write(UC_ARM_REG_R0, 1); uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def on_pass(uc, addr, size, user):                            # top of a probe-loop pass: stop here between steps
        if st['skip']: st['skip'] = False; return
        st['n'] += 1
        if st['n'] >= st['stop']: uc.emu_stop()
    for name, fn in (('tud_midi_n_stream_write', stream_write), ('tud_midi_n_mounted', mounted), (LOOP_FN, on_pass)):
        mu.hook_add(UC_HOOK_CODE, fn, begin=sym[name], end=sym[name])
    hw['dma_done'] = True
    hw['enc'], hw['pedal'] = 3, 1
    ops0, regw0 = flash.ops, flash.reg_writes
    seen['loop'] = -10**9                                         # the boot's pass counter must not stop this run

    def go(start):
        try:
            mu.emu_start(start | 1, 0xFFFFFFFE, count=400_000_000)
        except UcError as e:
            trap.append(f'CPU fault: {e} at pc={mu.reg_read(UC_ARM_REG_PC):#x}')
        if not trap and mu.reg_read(UC_ARM_REG_PC) & ~1 != sym[LOOP_FN]:
            trap.append(f'probe loop stalled (pc={mu.reg_read(UC_ARM_REG_PC):#x})')

    def step(ticks=80, passes=4):
        """`ticks` 20 us ticks (the scan), as interrupts on the probe loop's stack, then `passes` passes of the loop"""
        if trap: return
        ctx, sp = mu.context_save(), mu.reg_read(UC_ARM_REG_SP)
        for _ in range(ticks): run(sym['TMR3_GLOBAL_IRQHandler'], sp=(sp - 0x80) & ~7)
        mu.context_restore(ctx)
        st['skip'], st['stop'] = True, st['n'] + passes
        go(mu.reg_read(UC_ARM_REG_PC))

    def messages(since=0):
        raw = b''.join(usb)
        out = [m for m in raw.split(b'\xf7') if m]
        bad = [m.hex() for m in out if m[:4] != b'\xf0\x7d\x50\x32' or any(b & 0x80 for b in m[1:])]
        if bad: trap.append(f'malformed SysEx {bad[:3]}')
        return [(m[4], m[5:10], m[10:]) for m in out if len(m) >= 10][since:]
    num = lambda b: int.from_bytes(bytes(b), 'big') if False else sum(x << (7 * (len(b) - 1 - i)) for i, x in enumerate(b))

    mu.reg_write(UC_ARM_REG_SP, SRAM_HI - 0x400); mu.reg_write(UC_ARM_REG_LR, 0xFFFFFFFF)
    go(sym['main'])
    step(); step()
    hello = [f for ty, ts, f in messages() if ty == 1]
    check('HELLO: protocol 1, board 2 (Plus II), 13 rows, 6 ADC channels, 8 mux positions',
          hello and list(hello[0][:5]) == [1, 2, 13, 6, 8] and not trap, f'{[h.hex() for h in hello[:2]]}; ' + '; '.join(trap))
    quiet = [(ty, f.hex()) for ty, ts, f in messages() if ty == 2]
    check('nothing pressed: no MATRIX message', not quiet, quiet[:4])
    bad = []
    for row in range(13):
        bit = (row * 3 + 1) % 8
        for down in (True, False):
            n0 = len(messages())
            (hw['closed'].add if down else hw['closed'].discard)((row, bit))
            step()
            got = [(f[0], num(f[1:3]), num(f[3:5])) for ty, ts, f in messages(n0) if ty == 2]
            if got != [(row, 1 << bit if down else 0, 1 << bit)]: bad.append((row, bit, down, got))
    check('a contact closed and opened on each of the 13 rows: one MATRIX message each, with that row and that bit '
          '(row address PC13/PC14/PC15/PD2, sense PC0-7)', not bad and not trap, f'{bad[:4]}; ' + '; '.join(trap))
    n0 = len(messages())
    hw['closed'] |= {(11, 3), (11, 5)}; step()
    got = [(f[0], num(f[1:3])) for ty, ts, f in messages(n0) if ty == 2]
    check('SHIFT + UNDO (the contacts the bootloader reads for update mode): row 11, bits 3 and 5',
          got and got[-1] == (11, 0x28) and all(r == 11 for r, b in got), got)
    hw['closed'].clear(); step()
    n0 = len(messages())
    s = HW['pad_slot'][0]
    hw['adc'][(s >> 2, s & 3)] = 3000
    for _ in range(4): step()
    got = [(f[0], f[1], num(f[2:4])) for ty, ts, f in messages(n0) if ty == 3]
    check(f'pad 1 pressed (ADC channel {s >> 2}, mux position {s & 3}, raw 3000): an ADC message with that channel, '
          'position and value', (s >> 2, s & 3, 3000) in got, got[:6])
    n0 = len(messages())
    hw['enc'] = 1; step(); hw['enc'] = 0; step(); hw['enc'] = 2; step(); hw['enc'] = 3; step()
    got = [(f[0], num(f[1:3])) for ty, ts, f in messages(n0) if ty == 4]
    check('encoder turned one detent (PC8/PC9): its pin states are reported and the count moves by one',
          [g[0] for g in got][:4] == [1, 0, 2, 3] and got[-1][1] in (1, 0x3FFF), got)
    n0 = len(messages())
    hw['pedal'] = 0; step()
    got = [f[0] for ty, ts, f in messages(n0) if ty == 5]
    check('sustain pedal pin pulled low (PA6): a PEDAL message with level 0', got == [0], got)
    lcd = len(t.streams.get('SPI2', []))
    check('the screen is driven (LCD bytes on SPI2)', lcd > 0, lcd)
    check('probe session: no fault, no reset request, the flash controller never touched (no unlock, erase or program)',
          not trap and flash.ops == ops0 and flash.reg_writes == regw0,
          '; '.join(trap) or f'{flash.ops - ops0} operations, {flash.reg_writes - regw0} register writes')


def app_scenario(sym, t, mu, run, flash, trap, hw):
    """The real app after boot, played through the input layer: the board's matrix scan and ADC see the contacts and
    voltages set in `hw`, the 50 kHz tick and the main-loop functions run as on the unit. USB-MIDI is captured where the
    app hands messages to TinyUSB (tud_midi_n_stream_write; the port reported mounted), DIN where the tick writes the
    UART. Checks: while the boot animation plays MIDI already runs and a key press skips it without sounding; the
    right notes on the right channel reach both outputs, the transport and record state show on the
    button LEDs, a recorded note lands in the looper, the pattern is saved after STOP, and every flash write happens
    inside the storage region (the trap of the whole run), the mod wheel's GLIDE (the first boot's effect) eases the
    active track's pitch down at the top of its travel, in small steps, and back exactly to the centre when released."""
    from unicorn import UC_HOOK_CODE
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_LR, UC_ARM_REG_PC
    print('app scenario (inputs through the matrix and ADC models, MIDI out captured)')
    usb = []

    def stream_write(uc, addr, size, user):                       # tud_midi_n_stream_write(itf, cable, buf, n)
        buf, n = uc.reg_read(UC_ARM_REG_R2), uc.reg_read(UC_ARM_REG_R3)
        usb.append(bytes(uc.mem_read(buf, n)))
        uc.reg_write(UC_ARM_REG_R0, n); uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

    def mounted(uc, addr, size, user):
        uc.reg_write(UC_ARM_REG_R0, 1); uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
    hooks = [mu.hook_add(UC_HOOK_CODE, stream_write, begin=sym['tud_midi_n_stream_write'], end=sym['tud_midi_n_stream_write']),
             mu.hook_add(UC_HOOK_CODE, mounted, begin=sym['tud_midi_n_mounted'], end=sym['tud_midi_n_mounted'])]
    core = open(os.path.join(HERE, '..', 'firmware', 'core', 'core_config.h')).read()
    max_events = int(re.search(r'#define LOOP_MAX_EVENTS\s+(\d+)', core).group(1))
    looper_n = lambda: struct.unpack('<H', mu.mem_read(sym['L'] + 8 * max_events, 2))[0]   # looper_t.n follows ev[]
    led = lambda bit: mu.mem_read(sym['led_level'] + bit, 1)[0]
    LED_PLAY, LED_REC = HW['led_play'], HW['led_rec']              # hardware map section 6
    din_mark = [0]

    def din():                                                     # bytes the tick wrote to USART1 since the mark
        out = bytes(v & 0xFF for v, lv, pc in t.streams.get('USART1', []))
        return out[din_mark[0]:]

    def passes(n, ticks=40):
        for _ in range(n):
            for _ in range(ticks): run(sym['TMR3_GLOBAL_IRQHandler'])
            for name in ('inputs_poll', 'app_poll'): run(sym[name], count=20_000_000)
            q = run(sym['app_quiet'])
            run(sym['storage_poll'], (q & 1,))
            if trap: return

    def key(k, down):                                              # both contacts, first (even) line first
        kk = HW['key_pos'](k)
        for odd in (0, 1):
            c = ((kk // 8) * 2 + odd, kk % 8)
            (hw['closed'].add if down else hw['closed'].discard)(c)
            passes(1, 12)

    def button(b):
        c = (HW['btn0'] + b // 8, b % 8)
        hw['closed'].add(c); passes(3); hw['closed'].discard(c); passes(2)

    PAD_SLOT = HW['pad_slot']                                      # board.c / hardware map section 4

    def pad(p, down):
        s = PAD_SLOT[p]
        if down: hw['adc'][(s >> 2, s & 3)] = 4000
        else: hw['adc'].pop((s >> 2, s & 3), None)
        passes(4)

    def notes(since, status):
        msgs = [m for m in usb[since:] if m and m[0] != 0xF0]
        return [m for m in msgs if m[0] == status]

    def din_has(msg):
        return msg in din()

    hw['dma_done'] = True                                          # ADC blocks, LED frames and LCD frames complete
    passes(4)
    # the boot animation from its start, as at power-up: MIDI does not wait for it (the pitch wheel bends at once on
    # track 1), and a key press skips it without sounding, nor does its release
    run(sym['view_init'])
    pmn, pctr, pmx = struct.unpack('<3H', mu.mem_read(sym['g_wheel_cal'], 6))
    u0 = len(usb)
    for mux in range(8): hw['adc'][(4, mux)] = pmx
    for _ in range(40):
        passes(1)
        if any(m[0] == 0xE0 for m in usb[u0:]) or trap: break
    on, t0 = boot_state(mu, sym)
    check('boot animation playing: the engine and USB-MIDI already run (pitch wheel: a bend on channel 1 at once)',
          on and any(m[0] == 0xE0 for m in usb[u0:]), f'animation {"on" if on else "off"}, {[m.hex() for m in usb[u0:]]}')
    for mux in range(8): hw['adc'].pop((4, mux), None)
    passes(2)
    u0, before = len(usb), boot_state(mu, sym)[0]
    key(12, True); passes(2)
    check('boot animation: a key press skips it and plays no note',
          before and not boot_state(mu, sym)[0] and not notes(u0, 0x90),
          f'{"playing" if before else "already over"} before the press; {[m.hex() for m in usb[u0:]]}')
    key(12, False); passes(2)
    check('boot animation: the release of that key sends nothing', not notes(u0, 0x80), f'{[m.hex() for m in usb[u0:]]}')
    u0 = len(usb); din_mark[0] = len(t.streams.get('USART1', []))
    key(12, True); passes(2)
    on = notes(u0, 0x90)
    check('key: note-on on channel 1 (track 1) over USB', len(on) == 1 and on[0][1] == 60 and on[0][2] > 0,
          f'{[m.hex() for m in usb[u0:]]}')
    passes(6, 120)                                                 # the tick drains the DIN queue (31250 baud)
    check('key: the same note-on out of the DIN socket', din_has(bytes(on[0]) if on else b'?'), din().hex())
    u0 = len(usb); key(12, False); passes(2)
    check('key released: note-off on channel 1', [m[:2] for m in notes(u0, 0x80)] == [b'\x80\x3c'],
          f'{[m.hex() for m in usb[u0:]]}')
    if L.BOARD == 'plus2':                                         # the 37-key bed end to end: rows 0-9 of the matrix
        u0 = len(usb)
        for k in range(37): key(k, True); key(k, False)
        passes(2)
        on, off = [m[1] for m in notes(u0, 0x90)], [m[1] for m in notes(u0, 0x80)]
        check(f'all 37 keys, lowest to highest: 37 notes on channel 1, each higher than the one before '
              f'({on[0] if on else "-"} to {on[-1] if on else "-"}), the 13th is 60, every note ended (the default key map '
              'plays scale steps, so these are not the chromatic 48-84 of a stock unit: the host tests check those)',
              len(on) == 37 and all(a < b for a, b in zip(on, on[1:])) and on[12] == 60 and off == on and not trap,
              f'on {on} off {off}; ' + '; '.join(trap))
    BTN = HW['btn']                                                # button idx: inputs.h / hardware map section 3
    button(BTN['PLUS'])                                            # +: the next track
    u0 = len(usb); key(12, True); key(12, False); passes(2)
    check('+ then key: the note goes to track 2 on channel 2', len(notes(u0, 0x91)) == 1 and len(notes(u0, 0x81)) == 1,
          f'{[m.hex() for m in usb[u0:]]}')
    u0 = len(usb); pad(0, True)
    chord = notes(u0, 0x91)
    check('pad 1: a chord (3 or more note-ons) on channel 2', len(chord) >= 3, f'{[m.hex() for m in usb[u0:]]}')
    pad(0, False)
    check('pad released: every chord note ended', sorted(m[1] for m in notes(u0, 0x81)) == sorted(m[1] for m in chord),
          f'{[m.hex() for m in usb[u0:]]}')
    check('stopped: PLAY LED at its idle glow', led(LED_PLAY) < 8, led(LED_PLAY))
    button(BTN['PLAY'])                                            # STOP/PLAY
    check('PLAY: playing (PLAY LED lit)', led(LED_PLAY) >= 8, led(LED_PLAY))
    n0 = looper_n()
    button(BTN['REC'])                                             # REC
    check('REC while playing: recording (REC LED full)', led(LED_REC) == 32, led(LED_REC))
    key(14, True); passes(3); key(14, False); passes(3)
    check(f'a note played while recording is in the looper ({looper_n() - n0} events added)', looper_n() >= n0 + 2,
          looper_n())
    ops0 = flash.ops
    button(BTN['PLAY'])                                            # stop: recording ends, the pattern is saved
    passes(40)
    stored = run(sym['storage_len'], (2,)) if 'storage_len' in sym else -1   # STORAGE_SLOT_PATTERN0
    check(f'STOP: recording off, the pattern written to its flash slot ({stored} bytes, {flash.ops - ops0} flash '
          'operations, all inside the storage region)', led(LED_REC) < 8 and stored > 0 and not trap, '; '.join(trap))
    n_saved = looper_n()
    button(BTN['BANK'])                                            # BANK: the pads are the pattern slots
    pad(1, True); pad(1, False); passes(4)                         # stopped: switch to pattern 2 at once (empty)
    empty = looper_n()
    pad(0, True); pad(0, False); passes(4)                         # back to pattern 1: loaded from its flash slot
    check(f'pattern slots: P2 starts empty, P1 comes back from flash with its {n_saved} events',
          empty == 0 and looper_n() == n_saved and not trap, f'{empty} / {looper_n()}; ' + '; '.join(trap))
    # the mod wheel plays the first boot's effect, GLIDE: at the top the pitch of the active track (track 2) eases down
    # to the glide depth (1 semitone of the 2-semitone bend range: -4096), no jump (the emulated USB host takes a
    # message about every 20 ms, so steps here are coarser than on a real host: test_app's t_glide_smooth measures
    # those), a slow wow riding on it; released, it eases back exactly to the centre
    button(BTN['BANK'])                                            # pads back to chords
    button(BTN['PLAY'])                                            # PLAY
    mn, ctr, mx = struct.unpack('<3H', mu.mem_read(sym['g_wheel_cal'] + 6, 6))
    value = lambda m: (m[1] | m[2] << 7) - 8192

    def wheel_until(raw, done, limit):
        u = len(usb)
        for mux in range(8): hw['adc'][(5, mux)] = raw
        for _ in range(limit):
            passes(1)
            if any(m[0] == 0xE1 and done(value(m)) for m in usb[u:]) or trap: break
        return [value(m) for m in usb[u:] if m[0] == 0xE1]
    steps = lambda v: max((abs(b - a) for a, b in zip([0] + v, v)), default=0)
    dive = wheel_until(mx, lambda v: v <= -3500, 3000)
    check(f'mod wheel at the top (GLIDE): pitch bend eases down to the glide depth on channel 2 ({len(dive)} bends, '
          f'largest step {steps(dive)})', dive and dive[-1] <= -3500 and len(dive) > 3 and steps(dive) <= 4096 // 8
          and not trap, dive[-4:])
    rise = wheel_until(mn, lambda v: v == 0, 6000)
    check(f'mod wheel released: the glide eases back, pitch bend exactly at the centre ({len(rise)} bends)',
          rise and rise[-1] == 0 and not trap, rise[-4:])
    for mux in range(8): hw['adc'].pop((5, mux), None)
    button(BTN['PLAY'])                                            # STOP
    for h in hooks: mu.hook_del(h)
    hw['dma_done'] = False


def storage_tests(img, sym, size, flash, trap, run, mu, nvic):
    print(f'flash storage {flash.lo:#010x}-{flash.hi:#010x} (flash controller model, power cuts)')
    f = lambda name, *a, **k: run(sym[name], a, **k)
    MAXB = MAX_PARTS * PART
    src = sym[f'fb@{L_FB}']                                  # the framebuffer: nothing draws during these tests
    dst = src + ((MAXB + 0xFF) & ~0xFF)
    check('test buffers fit in the framebuffer', dst + MAXB <= src + L_FB)
    rng = random.Random(7)
    blob = lambda n: bytes(rng.getrandbits(8) for _ in range(n))

    def reboot():
        flash.reset(); flash.cut = False; flash.cut_at = None
        f('storage_init', count=20_000_000)

    def poll_until(cond, idle=True, limit=20000):
        for _ in range(limit):
            if flash.cut or trap or cond(): return
            f('storage_poll', 1 if idle else 0)

    order = []                                               # per write: all data programmed before any header

    def write(slot, data, idle=True):
        mu.mem_write(src, data)
        r = f('storage_write', slot, src, len(data))
        if r: return r
        n0 = len(flash.log)
        poll_until(lambda: not f('storage_busy') & 0xFF, idle)
        progs = [(op, (a - lo) % L.SECTOR < HEADER) for op, a in flash.log[n0:] if op == 'program']
        hdr = [i for i, (_, h) in enumerate(progs) if h]
        order.append(bool(hdr) and all(h for _, h in progs[hdr[0]:]))
        return 'cut' if flash.cut else f('storage_last')

    def settle():
        poll_until(lambda: not f('storage_pending') & 0xFF)

    def read(slot):
        n = f('storage_read', slot, dst, MAXB)
        return bytes(mu.mem_read(dst, n)) if n >= 0 else n

    EMPTY = -6
    irqs = nvic[:]                                           # enabled interrupts as the main loop runs them
    # --- the guard in the lowest function: every address outside the region refused before any register access
    lo, hi = flash.lo, flash.hi
    forbidden = sorted({L.BASE, L.BASE + L.STAGE[0], L.BASE + L.APP, L.BASE + (L.APP_VALID[0] & ~(L.SECTOR - 1)),
                        lo - L.SECTOR, hi, L.BASE + L.PROTECTED[0], L.BASE + L.LAST_PAGE, L.BASE + L.IMG_SIZE})
    refused = []
    for a in forbidden:
        for erase, unit in ((1, L.SECTOR), (0, 4)):
            w = flash.reg_writes
            r = f('flash_op', a, 0, erase)
            refused.append(r == -1 and flash.reg_writes == w and flash.ops == 0)
    for a, erase in ((lo + 2, 0), (lo + L.SECTOR // 2, 1)):   # misaligned inside the region
        w = flash.reg_writes
        refused.append(f('flash_op', a, 0, erase) == -1 and flash.reg_writes == w)
    check(f'guard: erase/program refused at {len(forbidden)} addresses outside the region and misaligned inside it, '
          'no FLASH register touched', all(refused) and not trap, '; '.join(trap))
    trap.clear()

    # --- a patched image whose guard is widened to the whole flash: the trap must catch its writes
    fo, fs = sym['flash_op'] & ~1, size.get('flash_op', 0)
    lma = sym['_sidata'] + fo - sym['_sdata']
    code = bytearray(img[lma - L.BASE:lma - L.BASE + fs])
    hits = [i for i in range(0, len(code) - 3, 2) if struct.unpack_from('<I', code, i)[0] in (lo, hi)]
    ok = len(hits) >= 2
    for i in hits:
        struct.pack_into('<I', code, i, L.BASE if struct.unpack_from('<I', code, i)[0] == lo else L.BASE + L.IMG_SIZE)
    original = bytes(mu.mem_read(fo, fs))
    caught = []
    if ok:
        mu.mem_write(fo, bytes(code))                        # what the startup copy of the patched image would hold
        for a, erase in ((L.BASE + (L.APP_VALID[0] & ~(L.SECTOR - 1)), 1), (L.BASE + L.LAST_PAGE, 1),
                         (L.BASE + L.PROTECTED[0], 0), (L.BASE + L.APP, 0)):
            trap.clear(); flash.reset()
            f('flash_op', a, 0xFFFFFFFF if erase else 0, erase)
            caught.append(any('outside the storage region' in m for m in trap))
        mu.mem_write(fo, original)
        nvic[:] = irqs                                       # the trap stopped flash_op before it unmasked them
    check('patched image (guard widened to all flash) erasing the app-valid sector / settings page, programming the '
          'settings backup / app: every one caught by the flash trap', ok and all(caught),
          'guard constants not found in flash_op' if not ok else f'caught {caught}')
    trap.clear(); flash.reset(); flash.ops = 0; flash.log.clear()

    # --- the tick ISR (and SysTick) while the flash is busy: no flash fetch or read
    flash.busy = 1 << 30
    for _ in range(200):
        for name in ('TMR3_GLOBAL_IRQHandler', 'SysTick_Handler'):
            run(sym[name])
    flash.busy = 0
    check('tick and SysTick handlers run while the flash is busy without touching flash', not trap, '; '.join(trap))
    trap.clear()

    # --- round trips
    reboot()
    nslots = next(k for k in range(256) if f('storage_len', k) != EMPTY)
    check(f'fresh region: all {nslots} slots empty, nothing to erase',
          f('storage_len', nslots) == -3 and not f('storage_pending') & 0xFF)
    sizes = [1, PART, PART + 1, 3 * PART]
    want = {k: blob(n) for k, n in enumerate(sizes)}
    res = [write(k, d) for k, d in want.items()]
    got = {k: read(k) for k in want}
    check(f'blobs of {sizes} bytes written and read back', res == [0] * len(res) and got == want and not trap,
          f'results {res}; ' + '; '.join(trap))
    hdrs = [struct.unpack_from('<IIBBBBHHII', flash.mem, o) for o in range(lo - flash.win[0], hi - flash.win[0], L.SECTOR)]
    fmt = [h[0] == MAGIC and h[8] == zlib.crc32(flash.mem[o + HEADER:o + HEADER + h[6]])
           and h[9] == zlib.crc32(flash.mem[o:o + HEADER - 4])
           for h, o in zip(hdrs, range(lo - flash.win[0], hi - flash.win[0], L.SECTOR)) if h[0] != 0xFFFFFFFF]
    check(f'on-flash format: {len(fmt)} used sectors, each a header with magic and CRC-32s of its data and itself',
          fmt and all(fmt), fmt)
    check('every write programs all data before the first header (the commit marker is last)', all(order), order)
    check('maximum blob accepted, one byte more refused', f('storage_write', 0, src, MAXB + 1) == -3)
    big = blob(MAXB)
    check(f'maximum blob ({MAXB} bytes, {MAXB // PART} sectors) written and read back', write(4, big) == 0 and read(4) == big)
    want[4] = big
    reboot()
    check('after a reboot every slot reads back the same', all(read(k) == d for k, d in want.items()) and not trap,
          '; '.join(trap))
    extra, r = [], 0                                         # fill the other slots with maximum blobs until refused
    for k in range(5, nslots):
        r = write(k, big)
        if r: break
        extra.append(k)
    check(f'full store: after {len(extra)} more maximum blobs the next one is refused, nothing lost',
          r == -2 and all(read(k) == d for k, d in want.items()) and all(read(k) == big for k in extra), f'write -> {r}')
    for k in extra: f('storage_erase', k)
    settle()
    want[1] = blob(PART // 2)
    check('overwrite with a different size', write(1, want[1]) == 0 and read(1) == want[1])
    check('delete: slot empty at once', f('storage_erase', 4) == 0 and read(4) == EMPTY)
    del want[4]
    settle()
    reboot()
    check('after the erases and a reboot: deleted slot empty, the others intact, no garbage left',
          read(4) == EMPTY and all(read(k) == d for k, d in want.items()) and not f('storage_pending') & 0xFF
          and not trap, '; '.join(trap))

    check('interrupts masked during each flash operation are enabled again afterwards', nvic == irqs and any(irqs),
          f'NVIC enabled before {[hex(m) for m in irqs]}, after {[hex(m) for m in nvic]}')

    # --- power cuts
    def cut_test(label, setup, action, expect, sample):
        """setup() builds the flash state; action() is the interrupted work. For every cut index k, after the cut and
        a reboot, expect(k, read) must hold; then the store must recover (settle) and take a new write."""
        flash.mem[:] = b'\xff' * len(flash.mem)
        reboot(); setup(); settle()
        base = bytes(flash.mem)
        reboot(); n0 = flash.ops; action(); settle(); n = flash.ops - n0
        progs = [i for i, (op, a) in enumerate(flash.log[n0:]) if op == 'program']
        commit = progs[-1] if progs else -1
        bad, cuts = [], sample(n, commit)
        for j, k in enumerate(cuts):
            flash.mem[:] = base; reboot(); trap.clear()
            flash.cut_at = flash.ops + k
            action()
            if not flash.cut:
                settle()
            was_cut = flash.cut
            reboot()
            if not was_cut or trap or not expect(k, commit, read): bad.append(k)
            elif j % 8 == 0:                                 # recovery: garbage erased, a new write works
                settle(); d = blob(100)
                if write(nslots - 1, d) != 0 or read(nslots - 1) != d or trap: bad.append(k)
        check(f'{label}: power cut at {len(cuts)} of its {n} flash operations, each slot holds exactly its old or new '
              'blob after a reboot, store recovers', not bad, f'failed at operations {bad[:12]}; ' + '; '.join(trap))
        trap.clear()

    X, Y, Z = blob(PART + 700), blob(PART + 300), blob(50)
    small_old, small_new = blob(40), blob(33)

    def setup_xz():
        write(0, X); write(1, Z)

    def expect_xy(k, commit, rd):
        return rd(1) == Z and rd(0) == (X if k <= commit else Y)

    sampled = lambda n, c: sorted(set(range(0, 6)) | set(range(PART // 4 - 3, PART // 4 + 3)) |
                                  set(range(max(0, c - 13), n)) | set(range(0, n, 53)))
    cut_test('overwrite of a two-sector blob', setup_xz, lambda: write(0, Y), expect_xy, sampled)

    def setup_small():
        write(0, small_old); write(1, Z)
    cut_test('overwrite of a small blob (every operation)', setup_small, lambda: write(0, small_new),
             lambda k, c, rd: rd(1) == Z and rd(0) == (small_old if k <= c else small_new), lambda n, c: range(n))

    def setup_two_versions():                                # X superseded by Y but not yet erased (busy, not idle)
        write(0, X); write(1, Z); write(0, Y, idle=False)

    def delete():
        f('storage_erase', 0)
    # (cut_test settles after its setup, which would erase X: this one builds its state by hand)
    flash.mem[:] = b'\xff' * len(flash.mem); reboot(); setup_two_versions()
    base = bytes(flash.mem)
    bad = []
    reboot(); n0 = flash.ops; delete(); settle(); n = flash.ops - n0
    for k in range(n):
        flash.mem[:] = base; reboot(); trap.clear()
        flash.cut_at = flash.ops + k
        delete(); settle()
        was_cut = flash.cut
        reboot()
        r0 = read(0)
        if not was_cut or trap or r0 not in (Y, EMPTY) or read(1) != Z: bad.append((k, 'X' if r0 == X else r0 if isinstance(r0, int) else 'torn'))
    check(f'delete with an older copy still on flash: power cut at each of its {n} erases, the slot reads the newest '
          'blob or empty, never the older one', not bad and n >= 3, f'{bad[:8]}; ' + '; '.join(trap))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    L.add_board_arg(ap)
    ap.add_argument('--probe', action='store_true', help='the Plus II probe image (make BOARD=plus2 PROBE=always)')
    ap.add_argument('image', nargs='?', default=DEFAULT_IMAGE)
    ap.add_argument('--elf', default=os.path.join(FW, FW_NAME + '.elf'))
    ap.add_argument('--loops', type=int, default=200)
    ap.add_argument('--isr-calls', type=int, default=2000)
    a = ap.parse_args()
    try:
        found = L.find_stock()
    except L.StockError as e:
        sys.exit(f'FAIL {e}')
    stock = found[1] if found else None
    if stock is None and a.image == DEFAULT_IMAGE and not os.path.exists(a.image):
        app = open(os.path.join(os.path.dirname(a.elf), FW_NAME + '_app.bin'), 'rb').read()
        img = bytearray(b'\xff' * L.IMG_SIZE); img[L.APP:L.APP + len(app)] = app; img = bytes(img)
    else:
        img = open(a.image, 'rb').read()
    sym, size = symbols(a.elf)
    app_end = static_checks(img, stock, a.elf, sym)
    emulate(img, stock, sym, size, app_end, a.loops, a.isr_calls)
    print(f'\n{"ALL PASSED" if not FAILS else f"{len(FAILS)} FAILED"}')
    sys.exit(1 if FAILS else 0)


if __name__ == '__main__':
    main()
