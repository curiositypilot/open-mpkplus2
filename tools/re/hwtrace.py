#!/usr/bin/env python3
"""Trace every peripheral access a firmware region makes, by emulating it in unicorn (no hardware is touched).

  python3 -I tools/re/hwtrace.py IMAGE REGION [--budget N] [--call FN[:N]] ... [--idt GPIOC=0xFFFF] [--log FILE]

Runs the region from its reset vector for --budget instructions (default 30M), then optionally calls functions
(e.g. an ISR) N times each with the RAM state left by the init. Output:
  * a log of MMIO accesses (pc, R/W, address, register name, value), build/re/hwtrace_<region>.log by default
  * a pin table reconstructed from the GPIO configuration registers (mode / pull / output type / drive / mux)
  * the byte stream written to each SPI/USART data register, tagged with the GPIO output levels at that moment,
    so command/data framing (D/C, CS pins) can be read straight from the log.

Register model: configuration registers behave like RAM (read returns last write). Status/input registers
(names matching STATUS_RE) cycle through 0xFFFFFFFF, 0, then single-bit values (each returned twice), so polling loops of any
single-bit or single-field condition terminate. A configuration register polled more than 64 times from the same instruction is
switched to the status model (self-clearing bits such as ADC calibration). GPIO inputs can be pinned with --idt.
The SysTick tick counter (the first RAM literal of the SysTick handler) advances by one on every read, so
software delays based on it complete. Register names come from at32regs.py (AT32F402/405 headers by default).
"""
import argparse, collections, os, re, struct, sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UcError
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_PC, UC_ARM_REG_LR

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from at32regs import Names  # noqa: E402

BASE = 0x08000000
SRAM, SRAM_SIZE = 0x20000000, 0x80000
OUT = os.path.normpath(os.path.join(HERE, '..', '..', 'build', 're'))
STATUS_RE = re.compile(r'(\.(sts\w*|idt|ists|ctrlsts|intsts|calval|odt|pdt\d|dt)$)|^CRM\.(ctrl|cfg)$|^FLASH\.(sts|ctrl)$')
CYCLE = [0xFFFFFFFF, 0] + [1 << b for b in range(32)]
GPIO_RE = re.compile(r'^GPIO([A-H])\.(\w+)$')


class Tracer:
    def __init__(self, img, region, idt=None, mmio_callbacks=False, tick_size=8):
        """mmio_callbacks: serve peripherals through unicorn MMIO callbacks instead of memory hooks that rewrite
        RAM. Use it to run code to completion (smoke tests): rewriting memory from a read hook inside a Thumb IT
        block corrupts unicorn's IT state, so conditional instructions after an MMIO read can go wrong. The RAM
        page holding the tick counter is then served the same way. tick_size: width of the tick counter in bytes."""
        self.img, self.region = img, region
        self.names = Names()
        self.mu = mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        mu.mem_map(BASE, (len(img) + 0xFFF) & ~0xFFF); mu.mem_write(BASE, img)
        mu.mem_map(0, 0x100000); mu.mem_write(0, img[region - BASE:][:0x100000])
        mu.mem_map(0x1FFF0000, 0x10000); mu.mem_write(0x1FFF0000, b'\xff' * 0x10000)
        mu.mem_map(SRAM, SRAM_SIZE)
        self.regs = {}                      # last written value per register
        self.cyc = collections.Counter()    # per-address read count for status registers
        self.idt = idt or {}
        self.volatile, self.polls = set(), collections.Counter()
        self.log = []
        self.streams = collections.defaultdict(list)
        self.tick = self._find_tick()
        for base, size in ((0x40000000, 0x20000000), (0xE0000000, 0x100000)):
            if mmio_callbacks:
                mu.mmio_map(base, size, lambda uc, off, sz, b: self.read(b + off, sz), base,
                            lambda uc, off, sz, v, b: self.write(b + off, sz, v), base)
            else:
                mu.mem_map(base, size)
                mu.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, self._mmio, begin=base, end=base + size - 1)
        self.tick_size = tick_size
        if self.tick and mmio_callbacks:
            page, ram = self.tick & ~0xFFF, bytearray(0x1000)
            mu.mem_unmap(page, 0x1000)

            def rd(uc, off, sz, b):
                v = int.from_bytes(ram[off:off + sz], 'little')
                if page + off == self.tick:
                    n = (int.from_bytes(ram[off:off + tick_size], 'little') + 1) % (1 << (8 * tick_size))
                    ram[off:off + tick_size] = n.to_bytes(tick_size, 'little')
                return v

            def wr(uc, off, sz, v, b):
                ram[off:off + sz] = (v & ((1 << (8 * sz)) - 1)).to_bytes(sz, 'little')
            mu.mmio_map(page, 0x1000, rd, None, wr, None)
        elif self.tick:
            mu.hook_add(UC_HOOK_MEM_READ, self._tickread, begin=self.tick, end=self.tick + 3)

    def _find_tick(self):
        h = struct.unpack_from('<I', self.img, self.region - BASE + 15 * 4)[0] & ~1
        for k in range(0, 24, 2):          # first "ldr rX, [pc, #imm]" in the SysTick handler
            hw = struct.unpack_from('<H', self.img, h - BASE + k)[0]
            if hw & 0xF800 == 0x4800:
                la = ((h + k + 4) & ~3) + (hw & 0xFF) * 4
                v = struct.unpack_from('<I', self.img, la - BASE)[0]
                if SRAM <= v < SRAM + SRAM_SIZE: return v
            if hw & 0xFFF0 == 0xF8D0 or hw == 0xF8DF:
                hw2 = struct.unpack_from('<H', self.img, h - BASE + k + 2)[0]
                if hw == 0xF8DF:
                    la = ((h + k + 4) & ~3) + (hw2 & 0xFFF)
                    v = struct.unpack_from('<I', self.img, la - BASE)[0]
                    if SRAM <= v < SRAM + SRAM_SIZE: return v
        return None

    def _tickread(self, uc, access, addr, size, value, user):
        if addr == self.tick:
            t = struct.unpack('<Q', uc.mem_read(self.tick, 8))[0] + 1
            uc.mem_write(self.tick, struct.pack('<Q', t))

    def name(self, a):
        return self.names.name(a) or f'{a:#010x}'

    def gpio_levels(self):
        out = []
        for p in 'ABCDF':
            n = self.names.periph_base(f'GPIO{p}')
            if n is None: continue
            v = self.regs.get(n + 0x14, 0)
            out.append(f'{p}:{v:04x}')
        return ' '.join(out)

    def write(self, addr, size, value):
        pc = self.mu.reg_read(UC_ARM_REG_PC)
        nm = self.name(addr)
        a4 = addr & ~3
        sh = (addr & 3) * 8
        mask = ((1 << (size * 8)) - 1) << sh
        old = self.regs.get(a4, 0)
        new = (old & ~mask) | ((value << sh) & mask)
        m = GPIO_RE.match(self.name(a4))
        if m and m.group(2) in ('scr', 'clr'):
            base = a4 & ~0x3FF
            o = self.regs.get(base + 0x14, 0)
            if m.group(2) == 'scr':
                o = (o | (new & 0xFFFF)) & ~((new >> 16) & 0xFFFF)
            else:
                o &= ~(new & 0xFFFF)
            self.regs[base + 0x14] = o
        else:
            self.regs[a4] = new
        self.log.append((pc, 'W', addr, nm, value))
        if nm.endswith('.dt') and not nm.startswith('ADC'):
            self.streams[nm.split('.')[0]].append((value & 0xFFFF, self.gpio_levels(), pc))

    def read(self, addr, size=4):
        """Model value of the register at addr (see the module docstring), shifted for sub-word reads."""
        pc = self.mu.reg_read(UC_ARM_REG_PC)
        nm = self.name(addr)
        a4 = addr & ~3
        m = GPIO_RE.match(nm)
        if m and m.group(2) == 'idt':
            v = self.idt.get('GPIO' + m.group(1), 0xFFFF)
        elif STATUS_RE.search(nm) or nm.startswith('0x') or a4 in self.volatile:
            k = self.cyc[a4]; self.cyc[a4] += 1
            v = CYCLE[(k // 2) % len(CYCLE)]   # each value twice: "wait, then re-check" passes
        else:
            v = self.regs.get(a4, 0)
            # a configuration register polled over and over holds a self-clearing bit: treat it as status
            key = (pc, a4)
            self.polls[key] += 1
            if self.polls[key] > 64: self.volatile.add(a4)
        self.log.append((pc, 'R', addr, nm, v))
        return (v >> ((addr & 3) * 8)) & ((1 << (size * 8)) - 1)

    def _mmio(self, uc, access, addr, size, value, user):
        if access == 17:  # write
            self.write(addr, size, value)
        else:
            uc.mem_write(addr & ~3, struct.pack('<I', self.read(addr & ~3) & 0xFFFFFFFF))

    def run(self, budget):
        sp0, rv = struct.unpack_from('<II', self.img, self.region - BASE)
        self.mu.reg_write(UC_ARM_REG_SP, sp0)
        self.mu.reg_write(UC_ARM_REG_LR, 0xFFFFFFFF)
        try:
            self.mu.emu_start(rv, 0xFFFFFFFE, count=budget)
        except UcError as e:
            print(f'stopped: {e} pc={self.mu.reg_read(UC_ARM_REG_PC):#x}', file=sys.stderr)
        self.end_pc = self.mu.reg_read(UC_ARM_REG_PC)

    def call(self, fn, n, budget=2_000_000):
        sp = SRAM + SRAM_SIZE - 0x100
        for _ in range(n):
            self.mu.reg_write(UC_ARM_REG_SP, sp)
            self.mu.reg_write(UC_ARM_REG_LR, 0xFFFFFFFF)
            self.log.append((fn, 'C', 0, f'call fn_{fn:08x}', 0))
            try:
                self.mu.emu_start(fn | 1, 0xFFFFFFFE, count=budget)
            except UcError as e:
                if self.mu.reg_read(UC_ARM_REG_PC) & ~1 != 0xFFFFFFFE:   # returning to the LR sentinel is normal
                    print(f'call {fn:#x} stopped: {e} pc={self.mu.reg_read(UC_ARM_REG_PC):#x}', file=sys.stderr)

    def pin_table(self):
        rows = []
        for p in 'ABCDFGH':
            b = self.names.periph_base(f'GPIO{p}')
            if b is None: continue
            cfg, om, drv, pull = (self.regs.get(b + o) for o in (0x00, 0x04, 0x08, 0x0C))
            muxl, muxh, odt = self.regs.get(b + 0x20, 0), self.regs.get(b + 0x24, 0), self.regs.get(b + 0x14, 0)
            if cfg is None: continue
            for pin in range(16):
                mode = (cfg >> (2 * pin)) & 3
                pl = ((pull or 0) >> (2 * pin)) & 3
                mx = ((muxl if pin < 8 else muxh) >> (4 * (pin & 7))) & 0xF
                rows.append((f'P{p}{pin}', ['in', 'out', 'mux', 'analog'][mode], ['-', 'pu', 'pd', '?'][pl],
                             'od' if (om or 0) >> pin & 1 else 'pp', mx if mode == 2 else '', (odt >> pin) & 1))
        return rows


def _periph_base(self, name):
    for b, n in self.periph.items():
        if n == name: return b
    return None


Names.periph_base = _periph_base


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('image'); ap.add_argument('region', type=lambda x: int(x, 0))
    ap.add_argument('--budget', type=int, default=30_000_000)
    ap.add_argument('--call', action='append', default=[], help='FN[:N] call a function N times after init')
    ap.add_argument('--idt', action='append', default=[], help='GPIOx=VALUE input register value')
    ap.add_argument('--log')
    a = ap.parse_args()
    img = open(a.image, 'rb').read()
    idt = {k: int(v, 0) for k, v in (x.split('=') for x in a.idt)}
    t = Tracer(img, a.region, idt)
    t.run(a.budget)
    for c in a.call:
        fn, _, n = c.partition(':')
        t.call(int(fn, 16) & ~1, int(n or 1))
    path = a.log or os.path.join(OUT, f'hwtrace_{a.region:08x}.log')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as fh:
        fh.write(f'; tick counter {t.tick and hex(t.tick)}; init ended at pc={t.end_pc:#x}\n')
        for pc, rw, addr, nm, v in t.log:
            fh.write(f'{pc:08x} {rw} {addr:#010x} {nm:<28} {v:#010x}\n' if rw != 'C' else f'---- {nm}\n')
        fh.write('\n; pins (mode pull otype mux odt)\n')
        for r in t.pin_table():
            if r[1] != 'in' or r[2] != '-':
                fh.write('  ' + ' '.join(str(x) for x in r) + '\n')
        for k, s in t.streams.items():
            fh.write(f'\n; {k} data stream ({len(s)} writes)\n')
            for v, lv, pc in s:
                fh.write(f'  {v:#06x}  [{lv}]  @{pc:08x}\n')
    print(f'{path}: {len(t.log)} accesses, end pc {t.end_pc:#x}, tick {t.tick and hex(t.tick)}, '
          f'streams {", ".join(f"{k}:{len(v)}" for k, v in t.streams.items())}')


if __name__ == '__main__':
    main()
