#!/usr/bin/env python3
"""Back up the MPK mini IV's programs over SysEx (read-only).

  python3 tools/mpk4_backup.py            # -> backup/programs/<timestamp>/program_NN.syx + meta.json

Sends only "get program" (cmd 0x66) for the current program (0) and the 16 stored ones (1..16) and stores each
0x67 reply verbatim, so it can be sent back later with cmd 0x64. Format: docs/hardware/hardware-map.md §8.
"""
import json, os, sys, time

import mido  # pip install mido python-rtmidi

HDR = [0x47, 0x00, 0x5D]
GET_PROGRAM, PROGRAM_REPLY = 0x66, 0x67
PROGRAMS = range(0, 17)
TIMEOUT_S = 1.5


def port(names, kind):
    hits = [n for n in names if 'MPK mini IV' in n and 'MIDI Port' in n]
    if len(hits) != 1: sys.exit(f'need exactly one "MPK mini IV MIDI Port" {kind}, found {hits}')
    return hits[0]


def payload(msg):
    """Data bytes after the 14-bit length, or None if msg is not a program reply."""
    d = list(msg.data)
    if msg.type != 'sysex' or d[:3] != HDR or d[3] != PROGRAM_REPLY: return None
    n = (d[4] << 7) | d[5]
    return d[6:6 + n] if len(d) >= 6 + n else None


def main():
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'backup', 'programs',
                        time.strftime('%Y%m%d-%H%M%S'))
    os.makedirs(root)
    meta = {}
    with mido.open_input(port(mido.get_input_names(), 'input')) as i, \
         mido.open_output(port(mido.get_output_names(), 'output')) as o:
        for p in PROGRAMS:
            for _ in i.iter_pending(): pass
            o.send(mido.Message('sysex', data=HDR + [GET_PROGRAM, 0x00, 0x01, p]))
            t, got = time.time(), None
            while got is None and time.time() - t < TIMEOUT_S:
                for m in i.iter_pending():
                    d = payload(m)
                    if d and d[0] == p: got = m
                time.sleep(0.005)
            if got is None: sys.exit(f'no reply for program {p}; partial backup in {root}')
            mido.write_syx_file(os.path.join(root, f'program_{p:02d}.syx'), [got])
            name = bytes(b for b in payload(got)[1:17] if 32 <= b < 127).decode().strip()
            meta[p] = {'name': name, 'bytes': len(got.bin())}
            print(f'program {p:2d}  {name:16s} {len(got.bin())} bytes')
    with open(os.path.join(root, 'meta.json'), 'w') as f:
        json.dump(meta, f, indent=1)
    print('saved to', os.path.relpath(root))


if __name__ == '__main__':
    main()
