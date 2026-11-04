#!/usr/bin/env python3
"""Build an address -> register-name map for an Artery AT32 family from the vendor headers.

For f402_405 the headers are read from the firmware's vendored copy (firmware/lib/at32f402_405). Other families
are not vendored; fetch them once (they are plain C headers, nothing is executed):

  python3 -I tools/re/at32regs.py fetch [FAMILY]          # into build/re/ref/FAMILY/
  python3 -I tools/re/at32regs.py lookup 0x40003800 [...]
  AT32_FAMILY=f435_437 python3 -I tools/re/at32regs.py lookup ...

FAMILY is f402_405 (default; the MPK mini IV MCU, see docs/hardware/hardware-map.md section 1) or f435_437.
Register offsets come from parsing each `typedef struct {...} xxx_type;` in the driver headers (unions are one
register; `reservedN[K]` arrays advance the offset), and instance bases from `#define NAME ((xxx_type *) X_BASE)`.
Cortex-M4 core registers (SCB, NVIC, SysTick) are architectural and listed in CORE below.
"""
import json, os, re, sys, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
FAMILIES = {
    'f402_405': ('AT32F402_405_Firmware_Library', 'at32f402_405',
                 'acc adc crm dma ertc exint flash gpio i2c misc pwc qspi scfg spi tmr usart usb wdt wwdt'),
    'f435_437': ('AT32F435_437_Firmware_Library', 'at32f435_437',
                 'acc adc crm dma dvp edma exint flash gpio i2c misc qspi scfg spi tmr usart usb wdt xmc'),
}
FAMILY = os.environ.get('AT32_FAMILY', 'f402_405')
REF = os.path.normpath(os.path.join(HERE, '..', '..', 'build', 're', 'ref', FAMILY))
CACHE = os.path.join(REF, 'at32regs.json')
_repo, _pfx, _drv = FAMILIES[FAMILY]
URL = f'https://raw.githubusercontent.com/ArteryTek/{_repo}/master/libraries/' + '{}'
FILES = [f'cmsis/cm4/device_support/{_pfx}.h'] + [f'drivers/inc/{_pfx}_{p}.h' for p in _drv.split()]
VENDORED = os.path.normpath(os.path.join(HERE, '..', '..', 'firmware', 'lib', _pfx))


def _src(f):
    """Header path: the firmware's vendored copy if it has this family, else the fetched one in REF."""
    v = os.path.join(VENDORED, f.replace('cm4/device_support/', ''))
    return v if os.path.exists(v) else os.path.join(REF, os.path.basename(f))

CORE = {  # ARMv7-M architectural registers
    0xE000E010: 'SysTick.CTRL', 0xE000E014: 'SysTick.LOAD', 0xE000E018: 'SysTick.VAL', 0xE000E01C: 'SysTick.CALIB',
    0xE000ED00: 'SCB.CPUID', 0xE000ED04: 'SCB.ICSR', 0xE000ED08: 'SCB.VTOR', 0xE000ED0C: 'SCB.AIRCR',
    0xE000ED10: 'SCB.SCR', 0xE000ED14: 'SCB.CCR', 0xE000ED18: 'SCB.SHPR1', 0xE000ED1C: 'SCB.SHPR2',
    0xE000ED20: 'SCB.SHPR3', 0xE000ED24: 'SCB.SHCSR', 0xE000ED88: 'SCB.CPACR', 0xE000EF34: 'FPU.FPCCR',
    0xE000E100: 'NVIC.ISER0', 0xE000E180: 'NVIC.ICER0', 0xE000E200: 'NVIC.ISPR0', 0xE000E280: 'NVIC.ICPR0',
    0xE000E400: 'NVIC.IPR0', 0xE0042004: 'DBGMCU.CR',
}


def fetch():
    os.makedirs(REF, exist_ok=True)
    for f in FILES:
        dst = os.path.join(REF, os.path.basename(f))
        if not os.path.exists(dst):
            with urllib.request.urlopen(URL.format(f)) as r:
                open(dst, 'wb').write(r.read())
        print('ok', dst)


def _eval_bases(text_all):
    defs = dict(re.findall(r'#define\s+(\w+_BASE)\s+(.+?)\s*(?:/\*.*)?$', text_all, re.M))
    vals = {}

    def ev(name, depth=0):
        if name in vals: return vals[name]
        expr = defs[name]
        expr = re.sub(r'\(\(uint32_t\)(0x[0-9A-Fa-f]+)\)', r'\1', expr)
        expr = re.sub(r'\b(\w+_BASE)\b', lambda m: str(ev(m.group(1), depth + 1)), expr)
        vals[name] = int(eval(expr, {'__builtins__': {}}))  # only digits, hex, + and parentheses remain
        return vals[name]

    for n in defs:
        try: ev(n)
        except Exception: pass
    return vals


def _struct_layouts(text):
    """{type_name: {offset: reg}} for every typedef struct whose members are __IO registers."""
    out = {}
    for m in re.finditer(r'typedef struct\s*\{', text):
        i, depth, off, regs, union_reg = m.end(), 1, 0, {}, None
        body_start = i
        while depth and i < len(text):
            c = text[i]
            if c == '{': depth += 1
            elif c == '}': depth -= 1
            i += 1
        body = text[body_start:i - 1]
        name = re.match(r'\s*(\w+)\s*;', text[i:])
        if not name: continue
        # walk body line by line with brace depth relative to the struct body
        d, in_union = 0, False
        for line in body.split('\n'):
            s = line.strip()
            if s.startswith('union'): in_union, union_reg = True, None
            if s.startswith('struct') and d >= 1: pass
            mm = re.match(r'(?:__IO\s+)?uint(8|16|32)_t\s+(\w+)\s*(\[(\w+)\])?\s*;', s)
            if mm:
                size = int(mm.group(1)) // 8
                cnt = int(mm.group(4), 0) if mm.group(4) else 1
                if in_union and d == 1:
                    if union_reg is None: union_reg = mm.group(2); regs[off] = union_reg
                elif d == 0:
                    if not mm.group(2).startswith('reserved'):
                        for k in range(cnt): regs[off + k * size] = mm.group(2) + (f'[{k}]' if cnt > 1 else '')
                    off += size * cnt
            d += s.count('{') - s.count('}')
            if in_union and d == 0 and '}' in s:
                in_union = False; off += 4
        if regs: out[name.group(1)] = regs
    return out


def build():
    texts = {}
    os.makedirs(REF, exist_ok=True)
    for f in FILES:
        p = _src(f)
        if not os.path.exists(p): sys.exit(f'missing {p}; run: python3 -I {sys.argv[0]} fetch')
        texts[p] = open(p, encoding='utf-8', errors='replace').read()
    allt = '\n'.join(texts.values())
    bases = _eval_bases(allt)
    layouts = {}
    for t in texts.values(): layouts.update(_struct_layouts(t))
    regmap, periph = {}, {}
    for inst, typ, base in re.findall(r'#define\s+(\w+)\s+\(\((\w+)\s*\*\)\s*(\w+)\)', allt):
        if base not in bases or typ not in layouts: continue
        b = bases[base]; periph[b] = inst
        for off, reg in layouts[typ].items():
            regmap.setdefault(b + off, f'{inst}.{reg}')
    for n, b in bases.items():
        periph.setdefault(b, n[:-5])
    regmap.update(CORE)
    json.dump({'regs': {hex(k): v for k, v in regmap.items()}, 'periph': {hex(k): v for k, v in periph.items()}},
              open(CACHE, 'w'), indent=0, sort_keys=True)
    return regmap, periph


def load():
    if not os.path.exists(CACHE): return build()
    j = json.load(open(CACHE))
    return ({int(k, 16): v for k, v in j['regs'].items()}, {int(k, 16): v for k, v in j['periph'].items()})


class Names:
    """Name an absolute address: exact register, else nearest peripheral base below it (within 0x400)."""
    def __init__(self):
        self.regs, self.periph = load()
        self._bases = sorted(b for b in self.periph if b >= 0x40000000)

    def name(self, a):
        if a in self.regs: return self.regs[a]
        import bisect
        i = bisect.bisect_right(self._bases, a) - 1
        if i >= 0 and a - self._bases[i] < 0x400 and 0x40000000 <= a < 0x60000000:
            b = self._bases[i]
            return self.periph[b] + (f'+{a - b:#x}' if a != b else '')
        return None


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == 'fetch':
        if len(sys.argv) > 2 and sys.argv[2] != FAMILY:
            os.environ['AT32_FAMILY'] = sys.argv[2]
            os.execv(sys.executable, [sys.executable, '-I', __file__, 'fetch'])
        fetch(); build(); print('built', CACHE)
    elif len(sys.argv) > 2 and sys.argv[1] == 'lookup':
        n = Names()
        for a in sys.argv[2:]: print(a, n.name(int(a, 0)))
    else:
        r, p = build(); print(len(r), 'registers,', len(p), 'bases ->', CACHE)
