#!/usr/bin/env python3
"""Recover the initial RAM image (initialised .data, incl. USB descriptors) of a region by emulating its C runtime.

  python3 -I tools/re/raminit.py IMAGE REGION_START [--stop ADDR] [--out FILE]
  e.g. raminit.py backup/firmware/MPKminiIV_v1.41_stock.bin 0x08000000      -> build/re/ram_08000000.bin

IAR (and other toolchains) store .data compressed in flash and unpack it before main(), so descriptors and tables
are not readable as plain bytes in the image. This runs the region's reset handler in unicorn (no hardware involved)
and snapshots SRAM when the runtime hands over to main(). The hand-over point is found without knowing main():
the first peripheral (MMIO) access that happens after the runtime has written non-stack SRAM. Override with --stop.
MMIO reads return 0xFFFFFFFF and 0 alternately per address, which lets the usual "wait for ready/clear" loops of a
SystemInit pass. Needs unicorn (pip install unicorn). Read-only: it only reads the image file.
"""
import argparse, os, struct, sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, \
    UC_HOOK_CODE, UcError
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_PC, UC_ARM_REG_LR

BASE = 0x08000000
SRAM, SRAM_SIZE = 0x20000000, 0x80000
OUT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'build', 're'))


def run(img, region, stop=None, budget=20_000_000, stack_guard=0x1000):
    sp0, rv = struct.unpack_from('<II', img, region - BASE)
    mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    mu.mem_map(BASE, (len(img) + 0xFFF) & ~0xFFF)
    mu.mem_write(BASE, img)
    mu.mem_map(0x00000000, 0x100000)                     # boot alias of flash
    mu.mem_write(0, img[region - BASE:region - BASE + 0x100000][:0x100000])
    mu.mem_map(0x1FFF0000, 0x10000)                      # system memory / user system data
    mu.mem_write(0x1FFF0000, b'\xff' * 0x10000)
    mu.mem_map(SRAM, SRAM_SIZE)
    mu.mem_map(0x40000000, 0x20000000)                   # APB/AHB peripherals
    mu.mem_map(0xE0000000, 0x100000)                     # core peripherals
    state = {'data_writes': 0, 'stop_pc': None, 'toggle': {}, 'first_write': None}

    def mmio(uc, access, addr, size, value, user):
        pc = uc.reg_read(UC_ARM_REG_PC)
        if state['data_writes'] and stop is None:
            state['stop_pc'] = pc; uc.emu_stop(); return
        if access == 16:  # UC_MEM_READ
            t = state['toggle'].get(addr, 0)
            uc.mem_write(addr, (b'\xff' * size) if t == 0 else bytes(size))
            state['toggle'][addr] = t ^ 1

    def ramw(uc, access, addr, size, value, user):
        if not (sp0 - stack_guard <= addr < sp0):
            state['data_writes'] += 1
            if state['first_write'] is None: state['first_write'] = uc.reg_read(UC_ARM_REG_PC)

    def code(uc, addr, size, user):
        if stop is not None and addr == stop:
            state['stop_pc'] = addr; uc.emu_stop()

    mu.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, mmio, begin=0x40000000, end=0x5FFFFFFF)
    mu.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, mmio, begin=0xE0000000, end=0xE00FFFFF)
    mu.hook_add(UC_HOOK_MEM_WRITE, ramw, begin=SRAM, end=SRAM + SRAM_SIZE - 1)
    if stop is not None:
        mu.hook_add(UC_HOOK_CODE, code)
    mu.reg_write(UC_ARM_REG_SP, sp0)
    mu.reg_write(UC_ARM_REG_LR, 0xFFFFFFFF)
    try:
        mu.emu_start(rv, 0xFFFFFFFE, count=budget)
    except UcError as e:
        print(f'emulation stopped: {e} at pc={mu.reg_read(UC_ARM_REG_PC):#x}', file=sys.stderr)
    ram = bytes(mu.mem_read(SRAM, SRAM_SIZE))
    return ram, state


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('image'); ap.add_argument('region', type=lambda x: int(x, 0))
    ap.add_argument('--stop', type=lambda x: int(x, 0)); ap.add_argument('--out')
    a = ap.parse_args()
    img = open(a.image, 'rb').read()
    ram, st = run(img, a.region, a.stop)
    out = a.out or os.path.join(OUT, f'ram_{a.region:08x}.bin')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    open(out, 'wb').write(ram)
    used = [i for i in range(0, len(ram), 4) if ram[i:i + 4] != b'\0\0\0\0']
    hi = (used[-1] + 4) if used else 0
    print(f'{out}: stopped at pc={st["stop_pc"] and hex(st["stop_pc"])}, first data write by '
          f'{st["first_write"] and hex(st["first_write"])}, {st["data_writes"]} data writes, '
          f'non-zero RAM up to {SRAM + hi:#x}')


if __name__ == '__main__':
    main()
