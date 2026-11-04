#!/usr/bin/env python3
"""Listen to an MPK mini IV running OPEN MPK4 and print its debug stream and its MIDI in plain words.

  python3 tools/mpk4_inputs.py [--no-adc] [--port NAME] [--storage check|clear]

Read-only: opens the unit's MIDI input port and never sends anything, except with --storage: then it first sends one
bring-up command (F0 7D 4F 40/41 F7, firmware/src/midi.h) that makes the firmware write and read back a test blob in its
scratch flash slot (check) or erase that slot (clear), and prints the STORAGE answer. Decodes the debug SysEx stream
(F0 7D 4F <type> <7-bit groups> F7, defined in firmware/src/midi.h: HELLO, STATUS and WHEELFX always, every input
event while the hardware test page is open (SHIFT + LOOP, HARDWARE TEST)) and the ordinary MIDI the unit sends. Every
line after the first starts with the milliseconds since the listener started, so a log can be lined up with what was
played (tools/mpk4_notecheck.py reads them).
Needs mido + python-rtmidi (pip install mido python-rtmidi). Ctrl-C to stop.
What to press and what each result proves: docs/hardware/bringup-checklist.md.
"""
import argparse, os, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mpk4_flash  # noqa: E402  (port selection only)

# button idx = (drive line - 8) * 8 + sense bit; names from the hardware map, section 3 (same as firmware inputs.c)
BTN_NAMES = ['OCT-', 'OCT+', 'ARP', 'LATCH', 'NOTE RPT', 'TAP', '', '',
             'BANK', '-', '+', 'SHIFT', 'PLUG/DAW', 'UNDO', 'ENC PUSH', '',
             'LOOP', 'STOP/PLAY', 'REC', 'OVERDUB', '', '', '', '']
DRIVE = ['PC0', 'PC1', 'PC2', 'PC3', 'PC4', 'PC5', 'PC6', 'PC7', 'PF6', 'PF7', 'PD2']
NOTE = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B']
RESET_FLAGS = {26: 'NRST pin', 27: 'power-on', 28: 'software', 29: 'watchdog', 30: 'window watchdog',
               31: 'low power'}   # CRM ctrlsts bits (Artery header)

# field widths in 7-bit groups per debug type (firmware/src/midi.h)
TYPES = {
    0x01: ('HELLO', [3, 5, 2, 1, 5] + [1] * 16),
    0x02: ('STATUS', [3, 2, 3, 3, 3, 3, 3, 3, 3, 3, 1, 1, 1, 3]),
    0x10: ('MATRIX', [1, 2, 2]),
    0x11: ('KEY', [1, 1, 1, 1, 2, 1]),
    0x12: ('BUTTON', [1, 1]),
    0x13: ('KNOB', [1, 2, 3, 1]),
    0x14: ('ENC', [2, 3, 1]),
    0x15: ('PAD', [1, 1, 1, 2]),
    0x16: ('WHEEL', [1, 2, 2]),
    0x17: ('PEDAL', [1]),
    0x18: ('ADC', [1, 1, 2]),
    0x19: ('LEDTEST', [1, 1, 1, 1, 1]),
    0x1A: ('STORAGE', [1, 2, 1, 1, 1, 1, 1]),
    0x1B: ('WHEELFX', [1, 1]),
}
# the mod-wheel effects in catalogue order (firmware/core/wheelfx.c WFX)
WFX_NAMES = ['GLIDE', 'BLOOM', 'RISE', 'SHIMMER', 'SWELL', 'SPREAD', 'STRUM', 'DENSITY', 'STUTTER']
STORAGE_CMDS = {'check': 0x40, 'clear': 0x41}
STORAGE_RESULTS = ['ok', 'busy', 'full', 'bad argument', 'flash error', 'buffer changed', 'empty', 'read back differs']


def fields(payload, widths):
    """the values of the payload; a shorter payload (an older firmware's) gives the fields it has"""
    out, i = [], 0
    for w in widths:
        if i + w > len(payload): break
        v = 0
        for b in payload[i:i + w]: v = (v << 7) | b
        out.append(v); i += w
    return out


def wfx_name(fx):
    return WFX_NAMES[fx] if fx < len(WFX_NAMES) else f'effect {fx}'


def note_name(n):
    return f'{NOTE[n % 12]}{n // 12 - 1}'


def bits(mask):
    return [b for b in range(8) if mask >> b & 1]


def matrix_words(line, closed, changed):
    parts = []
    for b in bits(changed):
        state = 'closed' if closed >> b & 1 else 'opened'
        if line >= 8:
            idx = (line - 8) * 8 + b
            parts.append(f'button {idx} {BTN_NAMES[idx] or "(no button in the stock map)"} {state}')
        else:
            key = 27 - ((line >> 1) * 8 + b)
            contact = 'first (even line)' if line % 2 == 0 else 'second (odd line)'
            parts.append(f'key {key} {contact} contact {state}' if 0 <= key < 25 else f'unused key position {state}')
    return f'matrix line {line} ({DRIVE[line]} x PC8-PC15) sense bits {bits(changed)}: ' + '; '.join(parts)


def describe(t, v):
    if t == 0x01:
        ver, idc, kb, hext, rst = v[:5]
        sn = bytes(v[5:]).split(b'\0')[0].decode('ascii', 'replace')
        flags = ', '.join(n for b, n in RESET_FLAGS.items() if rst >> b & 1) or 'none'
        return (f'firmware {ver >> 8:X}.{ver & 0xFF:02X}; MCU IDCODE {idc:#010x} (DEV_ID {idc & 0xFFF:#05x}, '
                f'REV {idc >> 16:#06x}); flash size register {kb} KiB; crystal {"started" if hext else "FAILED"}; '
                f'reset flags {rst:#010x} ({flags}); serial {sn or "none"}')
    if t == 0x02:
        up, fps, blk, evd, mxd, usbd, frame, loop, looper, store = v[:10]
        s = (f'up {up} s, screen {fps} fps, ADC {blk} blocks/s (one mux position each), dropped: '
             f'{evd} input events, {mxd} matrix events, {usbd} USB messages; worst this second: frame render '
             f'{frame} us, MIDI wait {loop} us, looper advance {looper} us, storage call {store} us')
        if len(v) >= 14:
            trk, fx, amount, fixes = v[10:14]
            s += f'; track {trk + 1} wheel {wfx_name(fx)} at {amount}/127; note fixes {fixes}'
        return s
    if t == 0x10:
        return matrix_words(*v)
    if t == 0x11:
        key, note, on, vel, dt, odd = v
        if not on: return f'key {key} ({note_name(note)}, note {note}) OFF'
        return (f'key {key} ({note_name(note)}, note {note}) ON velocity {vel}, contact time {dt * 0.02:.2f} ms'
                + (', odd contact closed first' if odd else ''))
    if t == 0x12:
        idx, down = v
        return f'button {idx} {BTN_NAMES[idx] or "(no button in the stock map)"} {"down" if down else "up"}'
    if t == 0x13:
        k, d, cnt, cc = v
        return f'knob K{k + 1} {d - 8192:+d} step(s), count {cnt - (1 << 20)} (0-127 clamp {cc})'
    if t == 0x14:
        d, cnt, ab = v
        return f'encoder {d - 8192:+d} detent(s), count {cnt - (1 << 20)}, A/B pins (PF5 PF4) = {ab:02b}'
    if t == 0x15:
        p, on, vel, peak = v
        return f'pad {p + 1} ' + (f'ON velocity {vel}, peak {peak}/1023' if on else 'OFF')
    if t == 0x16:
        w, raw, out = v
        return (f'pitch wheel (PA4) raw {raw}, bend {out - 8192:+d}' if w == 0 else
                f'mod wheel (PA5) raw {raw}, position {out - 8192} of 127')
    if t == 0x17:
        return f'sustain pedal pin PA7 {"HIGH (open, pull-up)" if v[0] else "LOW (closed to ground)"}'
    if t == 0x18:
        ch, mux, val = v
        what = 'mux Y{mux}'.format(mux=mux) if ch < 4 else 'not muxed'
        return f'ADC IN{ch} (PA{ch}) {what} = {val}'
    if t == 0x19:
        step, led, group, idx, slot = v
        what = (f'pad {idx + 1} slot {slot}' if group == 0 else
                f'button {idx} {BTN_NAMES[idx]}' + (' (second colour)' if slot else ''))
        name = {40: 'SHIFT GPIO PB9', 41: 'LOOP GPIO PB7'}.get(led, f'chain bit {led:#04x}')
        return f'LED test step {step}: {name} = {what}. Note what lights and in which colour.'
    if t == 0x1B:
        trk, fx = v
        return f'track {trk + 1} wheel effect {wfx_name(fx)}'
    if t == 0x1A:
        res, n, sectors, free, live, dirty, bad = v
        what = STORAGE_RESULTS[res] if res < len(STORAGE_RESULTS) else f'code {res}'
        return (f'storage {what.upper()}: {n} bytes; sectors {sectors}: {free} erased, {live} in use, {dirty} to erase, '
                f'{bad} bad')
    return f'unknown debug type {t:#04x} {v}'


MIDI_WORDS = {
    'note_on': lambda m: f'MIDI note on  ch {m.channel + 1} {note_name(m.note)} ({m.note}) velocity {m.velocity}',
    'note_off': lambda m: f'MIDI note off ch {m.channel + 1} {note_name(m.note)} ({m.note})',
    'control_change': lambda m: f'MIDI CC{m.control} = {m.value} ch {m.channel + 1}',
    'pitchwheel': lambda m: f'MIDI pitch bend {m.pitch:+d} ch {m.channel + 1}',
}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--no-adc', action='store_true', help='hide raw ADC change events')
    ap.add_argument('--port', help='MIDI input port name (default: the unit\'s own port)')
    ap.add_argument('--storage', choices=sorted(STORAGE_CMDS), help='send one storage command first (writes flash)')
    a = ap.parse_args()
    import mido  # pip install mido python-rtmidi
    name = a.port or mpk4_flash.pick_midi_port(mido.get_input_names())
    print(f'listening on {name} ({"Ctrl-C to stop" if a.storage else "read-only; Ctrl-C to stop"})')
    t0 = time.monotonic()
    stamp = lambda: f'{int((time.monotonic() - t0) * 1000):9d} '   # ms since the listener started
    with mido.open_input(name) as port:
        if a.storage:
            out = a.port or mpk4_flash.pick_midi_port(mido.get_output_names())
            with mido.open_output(out) as o:
                o.send(mido.Message('sysex', data=[0x7D, 0x4F, STORAGE_CMDS[a.storage]]))
            print(f'{stamp()}sent storage {a.storage} to {out}')
        for m in port:
            if m.type == 'sysex':
                d = list(m.data)
                if d[:2] == [0x7D, 0x4F] and len(d) >= 3:
                    t = d[2]
                    if a.no_adc and t == 0x18: continue
                    tag, widths = TYPES.get(t, (f'{t:#04x}', []))
                    print(f'{stamp()}{tag:8} {describe(t, fields(d[3:], widths))}')
                else:
                    print(f'{stamp()}SYSEX   ', ' '.join(f'{b:02X}' for b in d))
            elif m.type in MIDI_WORDS:
                print(f'{stamp()}MIDI    ', MIDI_WORDS[m.type](m))


if __name__ == '__main__':
    main()
