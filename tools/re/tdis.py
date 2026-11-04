#!/usr/bin/env python3
"""Recursive-descent Thumb-2 disassembler for Cortex-M flash images, with literal-pool and register annotation.

  python3 -I tools/re/tdis.py IMAGE all                     # writes build/re/{boot,app}.lst + *_xref.txt + *_funcs.txt
  python3 -I tools/re/tdis.py IMAGE fn 0x0802D48C [...]     # print one function (region chosen by address)
  python3 -I tools/re/tdis.py IMAGE xref 0x40003800         # who loads this constant (literal, movw/movt, computed)

Regions are discovered from the image itself: every vector table candidate (word 0 = SP inside SRAM, word 1 = odd
pointer into flash) at a 0x400-aligned offset starts a region that runs to the next one. Seeds are the vectors,
BL/B targets, function pointers that code loads from literal pools, and function-pointer words in data that point at
a plausible prologue. Annotations: literal values, tracked register constants (ldr=/movw/movt/mov/add) used as
load/store bases (AT32 register names from at32regs.py), strings, and the containing function of every xref.
Needs capstone (pip install capstone). Read-only: it only reads the image file.
"""
import bisect, collections, os, re, struct, sys

import capstone
from capstone import arm

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from at32regs import Names  # noqa: E402

BASE = 0x08000000
OUT = os.path.normpath(os.path.join(HERE, '..', '..', 'build', 're'))
SRAM = (0x20000000, 0x20080000)


def u32(b, o): return struct.unpack_from('<I', b, o)[0]


class Image:
    def __init__(self, path):
        self.data = open(path, 'rb').read()
        self.end = BASE + len(self.data)
        self.copies = set()
        self.regions = self._find_regions()

    def _find_regions(self):
        starts = []
        for off in range(0, len(self.data) - 8, 0x400):
            sp, rv = u32(self.data, off), u32(self.data, off + 4)
            if SRAM[0] < sp <= SRAM[1] and rv & 1 and BASE + off < (rv & ~1) < self.end:
                # the reset vector must land inside this candidate's own span (rejects data that only looks like one)
                starts.append(off)
            elif any(self.data[off:off + 0x200] == self.data[s:s + 0x200] for s in starts):
                starts.append(off); self.copies.add(BASE + off)   # verbatim copy of an earlier region (staged slot)
        regs = []
        for i, s in enumerate(starts):
            e = starts[i + 1] if i + 1 < len(starts) else len(self.data)
            regs.append((BASE + s, BASE + e))
        return regs

    def region_of(self, a):
        for r in self.regions:
            if r[0] <= a < r[1]: return r
        return None

    def word(self, a):
        o = a - BASE
        return u32(self.data, o) if 0 <= o <= len(self.data) - 4 else None

    def cstr(self, a, minlen=4):
        o = a - BASE
        if not 0 <= o < len(self.data): return None
        e = self.data.find(b'\0', o, o + 80)
        if e < 0 or e - o < minlen: return None
        s = self.data[o:e]
        if all(32 <= c < 127 or c in (9, 10, 13) for c in s): return s.decode()
        return None


class Disasm:
    def __init__(self, img, region):
        self.img, self.lo, self.hi = img, region[0], region[1]
        self.md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB | capstone.CS_MODE_MCLASS)
        self.md.detail = True
        self.insns, self.funcs, self.pool, self.tables = {}, set(), {}, {}
        self.xref = collections.defaultdict(set)   # value -> {insn addr}
        self.calls = collections.defaultdict(set)  # target -> {callsite}
        self.names = Names()
        self.vectors = {}

    def inside(self, a): return self.lo <= a < self.hi

    def decode(self, a):
        o = a - BASE
        try:
            return next(self.md.disasm(self.img.data[o:o + 4], a, 1))
        except StopIteration:
            return None

    # --- seeds ---------------------------------------------------------------------------------------------------
    def vector_seeds(self):
        sp = self.img.word(self.lo)
        n = 0
        for i in range(1, 256):
            v = self.img.word(self.lo + 4 * i)
            if v is None: break
            if v == 0:  # reserved slot
                continue
            if not (v & 1 and self.inside(v & ~1)):
                if i > 16: break
                continue
            self.vectors[i] = v & ~1; n = i
        return sp, n

    def prologue_like(self, a):
        i = self.decode(a)
        if not i: return False
        if i.mnemonic in ('push', 'push.w', 'stmdb') and ('lr' in i.op_str): return True
        return False

    def plausible_code(self, a, n=6):
        """True if n instructions decode from a, none overlapping known code/pools, and none is obviously data."""
        for _ in range(n):
            if not self.inside(a) or a in self.insns or a in self.pool: return False
            i = self.decode(a)
            if i is None or i.mnemonic in ('udf', 'bkpt', 'svc') or i.bytes in (b'\0\0', b'\xff\xff'): return False
            if i.mnemonic in ('bx', 'pop', 'pop.w', 'b', 'b.w') and not self._cond(i): return True
            a += i.size
        return True

    # --- recursive descent ---------------------------------------------------------------------------------------
    def run(self):
        sp, n = self.vector_seeds()
        todo = list(self.vectors.values())
        self.funcs.update(todo)
        self._walk(todo)
        # pass 2: function pointers in literal pools and in data words
        for _ in range(4):
            new = []
            for v in list(self.xref):
                if v & 1 and self.inside(v & ~1) and (v & ~1) not in self.insns and self.prologue_like(v & ~1):
                    new.append(v & ~1)
            for o in range(self.lo, self.hi - 3, 4):
                if o in self.insns: continue
                v = self.img.word(o)
                if v and v & 1 and self.inside(v & ~1) and (v & ~1) not in self.insns and self.prologue_like(v & ~1):
                    new.append(v & ~1)
            if not new: break
            self.funcs.update(new)
            self._walk(new)
        # pass 3: functions reached only indirectly (pointer tables built at runtime). Sweep the gaps that follow a
        # terminating instruction; accept a start only if it decodes as plausible code. Marked as 'sweep' seeds.
        self.swept = set()
        for _ in range(8):
            new = []
            for a, i in list(self.insns.items()):
                if not self._terminates(i): continue
                b = a + i.size
                while self.inside(b) and b not in self.insns and b not in self.pool and \
                        self.img.data[b - BASE:b - BASE + 2] in (b'\0\0', b'\x00\xbf'):
                    b += 2
                if self.inside(b) and b not in self.insns and b not in self.pool and self.plausible_code(b):
                    new.append(b)
            # odd pointers in data that point into undecoded plausible code
            for o in range(self.lo, self.hi - 3, 4):
                if o in self.insns: continue
                v = self.img.word(o)
                if v and v & 1 and self.inside(v & ~1) and self.plausible_code(v & ~1):
                    new.append(v & ~1)
            if not new: break
            self.funcs.update(new); self.swept.update(new)
            self._walk(new)
        return sp, n

    def _terminates(self, i):
        m = i.mnemonic
        if self._cond(i): return False
        return (m in ('bx', 'b', 'b.w', 'b.n', 'tbb', 'tbh') or ((m.startswith('pop') or m.startswith('ldm')) and 'pc' in i.op_str))

    def _walk(self, todo):
        while todo:
            a = todo.pop()
            while self.inside(a) and a not in self.insns and a not in self.pool:
                i = self.decode(a)
                if i is None: break
                self.insns[a] = i
                nxt = a + i.size
                stop = self._analyse(i, todo)
                if stop: break
                a = nxt

    def _cond(self, i):
        try:
            return i.cc not in (arm.ARM_CC_AL, arm.ARM_CC_INVALID)
        except AttributeError:
            return False

    def _imm_target(self, i):
        for op in i.operands:
            if op.type == arm.ARM_OP_IMM: return op.imm
        return None

    def _analyse(self, i, todo):
        m = i.mnemonic
        cond = self._cond(i)
        # literal pool loads
        if m.startswith('ldr') and '[pc' in i.op_str:
            mem = [op for op in i.operands if op.type == arm.ARM_OP_MEM]
            if mem:
                la = ((i.address + 4) & ~3) + mem[0].mem.disp
                size = 4 if m in ('ldr', 'ldr.w') else (8 if m.startswith('ldrd') else 4)
                for k in range(0, size, 4):
                    self.pool[la + k] = i.address
                v = self.img.word(la)
                if v is not None and m in ('ldr', 'ldr.w'):
                    self.xref[v].add(i.address)
                if i.operands[0].type == arm.ARM_OP_REG and i.reg_name(i.operands[0].reg) == 'pc':
                    return True
        if m in ('bl', 'blx') and i.operands[0].type == arm.ARM_OP_IMM:
            t = i.operands[0].imm
            self.calls[t].add(i.address)
            if self.inside(t): self.funcs.add(t); todo.append(t)
            return False
        if m in ('b', 'b.w', 'b.n') or (m.startswith('b') and len(m) <= 5 and m not in ('bl', 'blx', 'bx', 'bkpt', 'bic', 'bics', 'bfi', 'bfc')
                                         and self._imm_target(i) is not None and not m.startswith('bic')):
            t = self._imm_target(i)
            if t is not None and self.inside(t):
                todo.append(t)
                if not cond and m in ('b', 'b.w', 'b.n'):
                    # tail call into a known function keeps it a function
                    return True
            return not cond and m in ('b', 'b.w', 'b.n')
        if m in ('cbz', 'cbnz'):
            t = self._imm_target(i)
            if t is not None and self.inside(t): todo.append(t)
            return False
        if m in ('bx',) :
            return not cond
        if m in ('blx',):
            return False
        if m.startswith('pop') or m.startswith('ldm'):
            if 'pc' in i.op_str: return not cond
        if m.startswith('mov') and i.op_str.startswith('pc'):
            return not cond
        if m in ('tbb', 'tbh'):
            self._table(i, todo)
            return True
        if m in ('udf', 'bkpt'):
            return True
        return False

    def _table(self, i, todo):
        half = i.mnemonic == 'tbh'
        base = i.address + 4
        # bound from a preceding "cmp rX, #N" + bhi/bcs
        n = None
        a = i.address
        for _ in range(6):
            prev = [p for p in (self.insns.get(a - 2), self.insns.get(a - 4)) if p and p.address + p.size == a]
            if not prev: break
            p = prev[0]; a = p.address
            if p.mnemonic.startswith('cmp') and p.operands[-1].type == arm.ARM_OP_IMM:
                n = p.operands[-1].imm + 1; break
        if n is None or n > 512: n = 0
        ents = []
        for k in range(n):
            o = base - BASE + k * (2 if half else 1)
            e = struct.unpack_from('<H', self.img.data, o)[0] if half else self.img.data[o]
            ents.append(base + 2 * e)
        tsize = n * (2 if half else 1)
        for k in range(0, (tsize + 1) & ~1, 2):
            self.pool[base + k] = i.address
        self.tables[i.address] = ents
        for t in ents:
            if self.inside(t): todo.append(t)

    # --- annotation ----------------------------------------------------------------------------------------------
    def describe(self, v):
        parts = []
        n = self.names.name(v)
        if n: parts.append(n)
        if self.inside(v & ~1) and v & 1: parts.append(f'fn_{v & ~1:08x}')
        s = self.img.cstr(v)
        if s: parts.append(repr(s[:40]))
        return ' '.join(parts)

    def listing(self, fh, only=None):
        fstarts = sorted(self.funcs)
        regs = {}
        addrs = sorted(self.insns)
        if only is not None:
            addrs = [a for a in addrs if only[0] <= a < only[1]]
        prev_end = None
        for a in addrs:
            i = self.insns[a]
            if a in self.funcs:
                callers = sorted(self.calls.get(a, ()))
                fh.write(f'\nfn_{a:08x}:' + (f'   ; called from {", ".join(f"{c:08x}" for c in callers[:12])}'
                                             f'{" ..." if len(callers) > 12 else ""}' if callers else '') + '\n')
                vec = [k for k, v in self.vectors.items() if v == a]
                if vec: fh.write(f'    ; vector(s) {vec}  (IRQ {[k - 16 for k in vec]})\n')
                regs = {}
            elif prev_end != a:
                regs = {}
                fh.write('    ...\n')
            note = self._note(i, regs)
            fh.write(f'  {a:08x}: {i.bytes.hex():<9} {i.mnemonic:<8} {i.op_str:<32}{" ; " + note if note else ""}\n')
            if i.address in self.tables:
                fh.write('             ; table -> ' + ' '.join(f'{t:08x}' for t in self.tables[i.address]) + '\n')
            prev_end = a + i.size

    def _note(self, i, regs):
        m, ops = i.mnemonic, i.operands
        note = ''
        try:
            dst = i.reg_name(ops[0].reg) if ops and ops[0].type == arm.ARM_OP_REG else None
        except Exception:
            dst = None
        if m.startswith('ldr') and '[pc' in i.op_str:
            mem = [op for op in ops if op.type == arm.ARM_OP_MEM][0]
            la = ((i.address + 4) & ~3) + mem.mem.disp
            v = self.img.word(la)
            if v is not None and m in ('ldr', 'ldr.w'):
                regs[dst] = v
                d = self.describe(v)
                return f'={v:#010x}' + (f' {d}' if d else '')
            if dst: regs.pop(dst, None)
            return f'[{la:#x}]'
        if m in ('movw', 'mov.w', 'movs', 'mov') and len(ops) == 2 and ops[1].type == arm.ARM_OP_IMM:
            regs[dst] = ops[1].imm & 0xFFFFFFFF
            if m == 'movw': return ''
            return ''
        if m == 'movt' and dst in regs:
            regs[dst] = (regs[dst] & 0xFFFF) | (ops[1].imm << 16)
            v = regs[dst]; d = self.describe(v)
            self.xref[v].add(i.address)
            return f'={v:#010x}' + (f' {d}' if d else '')
        if m in ('adds', 'add', 'add.w', 'adds.w', 'addw', 'subs', 'sub', 'sub.w', 'subw') and len(ops) >= 2 and ops[-1].type == arm.ARM_OP_IMM:
            src = i.reg_name(ops[-2].reg) if ops[-2].type == arm.ARM_OP_REG else None
            if src in regs and dst:
                k = ops[-1].imm if m.startswith('add') else -ops[-1].imm
                regs[dst] = (regs[src] + k) & 0xFFFFFFFF
                d = self.describe(regs[dst])
                return f'={regs[dst]:#010x}' + (f' {d}' if d else '')
            if dst: regs.pop(dst, None)
            return ''
        if m == 'adr' or (m.startswith('add') and 'pc' in i.op_str and ops[-1].type == arm.ARM_OP_IMM):
            v = ((i.address + 4) & ~3) + ops[-1].imm
            if dst: regs[dst] = v
            d = self.describe(v)
            return f'&{v:#010x}' + (f' {d}' if d else '')
        mem = [op for op in ops if op.type == arm.ARM_OP_MEM]
        if mem and (m.startswith('ldr') or m.startswith('str')):
            b = i.reg_name(mem[0].mem.base)
            if b in regs:
                ea = (regs[b] + mem[0].mem.disp) & 0xFFFFFFFF
                n = self.names.name(ea)
                note = f'[{ea:#010x}]' + (f' {n}' if n else '')
            if m.startswith('ldr') and dst:
                regs.pop(dst, None)
                if m.startswith('ldrd') and len(ops) > 1 and ops[1].type == arm.ARM_OP_REG:
                    regs.pop(i.reg_name(ops[1].reg), None)
            return note
        if m in ('bl', 'blx'):
            for r in ('r0', 'r1', 'r2', 'r3', 'r12', 'lr'): regs.pop(r, None)
            return ''
        # any other write to dst invalidates it
        if dst and ops and m not in ('cmp', 'cmn', 'tst', 'teq') and not m.startswith('str') and not m.startswith('b'):
            regs.pop(dst, None)
        if m.startswith('ldm') or m.startswith('pop'):
            regs.clear()
        return note

    def func_end(self, a):
        """Address after the last instruction reachable without crossing into the next function start."""
        fs = sorted(self.funcs)
        k = bisect.bisect_right(fs, a)
        nxt = fs[k] if k < len(fs) else self.hi
        return nxt

    def containing(self, a):
        fs = sorted(self.funcs)
        k = bisect.bisect_right(fs, a) - 1
        return fs[k] if k >= 0 else None


def build(path):
    img = Image(path)
    out = []
    for r in img.regions:
        if r[0] in img.copies: continue
        d = Disasm(img, r)
        d.run()
        out.append(d)
    return img, out


def write_all(path):
    img, ds = build(path)
    os.makedirs(OUT, exist_ok=True)
    names = []
    for k, d in enumerate(ds):
        tag = f'r{k}_{d.lo:08x}'
        names.append(tag)
        with open(os.path.join(OUT, tag + '.lst'), 'w') as fh:
            fh.write(f'; region {d.lo:#x}-{d.hi:#x}  SP={img.word(d.lo):#x} reset={img.word(d.lo + 4):#x}\n')
            d.listing(fh)
        # build note pass populates movw/movt xrefs; listing ran once already
        with open(os.path.join(OUT, tag + '_xref.txt'), 'w') as fh:
            for v in sorted(d.xref):
                sites = sorted(d.xref[v])
                fns = sorted({d.containing(s) or 0 for s in sites})
                fh.write(f'{v:#010x} {d.describe(v):<40} ' + ' '.join(f'{s:08x}' for s in sites)
                         + '   in ' + ' '.join(f'fn_{f:08x}' for f in fns) + '\n')
        with open(os.path.join(OUT, tag + '_funcs.txt'), 'w') as fh:
            for f in sorted(d.funcs):
                fh.write(f'fn_{f:08x} calls_in={len(d.calls.get(f, ()))}\n')
        cov = sum(i.size for i in d.insns.values())
        print(f'{tag}: {len(d.funcs)} functions, {len(d.insns)} insns, {cov} code bytes of {d.hi - d.lo}')
    return names


def main():
    if len(sys.argv) < 3: sys.exit(__doc__)
    path, cmd, args = sys.argv[1], sys.argv[2], sys.argv[3:]
    if cmd == 'all':
        write_all(path); return
    img, ds = build(path)
    if cmd == 'fn':
        for a in args:
            a = int(a, 16) & ~1
            for d in ds:
                if d.inside(a):
                    start = a if a in d.funcs else d.containing(a)
                    d.listing(sys.stdout, only=(start, d.func_end(start)))
    elif cmd == 'xref':
        for a in args:
            v = int(a, 16)
            for d in ds:
                # run a listing pass to collect movw/movt pairs
                d.listing(open(os.devnull, 'w'))
                for s in sorted(d.xref.get(v, ())):
                    print(f'{v:#x} @ {s:08x} in fn_{d.containing(s):08x}')
    elif cmd == 'regions':
        for r in img.regions: print(f'{r[0]:#x}-{r[1]:#x}' + ('  (copy of an earlier region)' if r[0] in img.copies else ''))
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
