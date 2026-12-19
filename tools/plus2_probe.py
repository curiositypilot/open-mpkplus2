#!/usr/bin/env python3
"""Probe-mode companion for the MPK mini Plus II port: records and decodes what the unit's hardware reads.

Probe mode is a small part of the firmware (firmware/src/probe.h) that sends raw matrix rows, raw ADC readings,
the encoder pins and the pedal pin over USB-MIDI. This tool turns that into the tables the drivers need.
It never writes to the unit's flash and never resets it. Full procedure: docs/plus2-tuning.md.

  python3 tools/plus2_probe.py listen [--log run.jsonl]      print everything the unit sends, decoded
  python3 tools/plus2_probe.py walk [--out plus2-probe-report.json] [--log run.jsonl] [--steps keys,pads,...]
                                                             guided walk-through: you press, it writes the tables
  python3 tools/plus2_probe.py report run.jsonl              the same analysis from a recorded log, no unit needed
  python3 tools/plus2_probe.py enter                         ask the running firmware to switch to probe mode
  python3 tools/plus2_probe.py led N LEVEL                   light LED N (0-64, 127 = all) at LEVEL 0-32
  python3 tools/plus2_probe.py check-stream FILE             check the stream of firmware/test/probe (make test-probe)
  python3 tools/plus2_probe.py selftest                      offline test of the decoder and the analysis

listen, walk, enter and led need `pip install mido python-rtmidi`; the others need nothing.
Reference from a stock unit (firmware 1.14, preset USER1): the 37 keys send notes 48-84 on channel 1, lowest key
first; the 8 pads of bank A send notes 36-43 on channel 10.
"""
import argparse, collections, json, sys, time

HDR = bytes([0xF0, 0x7D, 0x50, 0x32])
TYPES = {1: 'HELLO', 2: 'MATRIX', 3: 'ADC', 4: 'ENC', 5: 'PEDAL', 6: 'ADCSNAP', 7: 'MXSNAP'}
CMD_LED, CMD_THRESH, CMD_ENTER = 0x10, 0x12, 0x7F
KEY_ROWS, BTN_ROW0, ROWS, N_KEYS, N_PADS, N_KNOBS = 10, 10, 13, 37, 8, 8
ADC_CH, MUX_N = 6, 8
STOCK_KEY_NOTE0, STOCK_PAD_NOTE0 = 48, 36      # the stock capture: key 1 = note 48, pad 1 (bank A) = note 36
PORT_NAMES = ('OPEN MPK P2',)
PAD_MIN_RISE, KNOB_MIN_RANGE, WHEEL_MIN_RANGE = 300, 1500, 600   # 12-bit counts


# ---------------------------------------------------------------- decoding
def num(groups):
    v = 0
    for g in groups: v = v << 7 | g
    return v


def split_sysex(data):
    """The complete F0..F7 messages in a byte stream (realtime bytes dropped, anything outside a SysEx ignored)."""
    out, cur = [], None
    for b in data:
        if b >= 0xF8: continue
        if b == 0xF0: cur = bytearray([b])
        elif cur is not None:
            cur.append(b)
            if b == 0xF7: out.append(bytes(cur)); cur = None
            elif b & 0x80: cur = None
    return out


def decode(msg):
    """One probe message as a dict, or None when it is not one. Times are microseconds since power-on."""
    if len(msg) < 11 or msg[:4] != HDR or msg[-1] != 0xF7 or msg[4] not in TYPES: return None
    kind, d = TYPES[msg[4]], msg[10:-1]
    if any(b & 0x80 for b in msg[1:-1]): return None
    want = {'HELLO': 12, 'MATRIX': 5, 'ADC': 4, 'ENC': 3, 'PEDAL': 1}.get(kind)
    if (want is not None and len(d) != want) or (want is None and (len(d) % 2 or not d)): return None
    ev = {'type': kind, 't_us': num(msg[5:10]) * 20}
    try:
        if kind == 'HELLO':
            ev.update(protocol=d[0], board={1: 'mini4', 2: 'plus2'}.get(d[1], d[1]), rows=d[2], adc_channels=d[3],
                      mux_positions=d[4], version=f'{d[5]:02X}.{d[6]:02X}', dropped=num(d[7:10]), matrix_dropped=num(d[10:12]))
        elif kind == 'MATRIX':
            bits, changed = num(d[1:3]), num(d[3:5])
            ev.update(row=d[0], bits=bits, changed=changed,
                      contacts=[{'col': c, 'closed': bool(bits >> c & 1)} for c in range(8) if changed >> c & 1])
        elif kind == 'ADC':
            ev.update(ch=d[0], mux=d[1], value=num(d[2:4]))
        elif kind == 'ENC':
            n = num(d[1:3])
            ev.update(a=d[0] & 1, b=d[0] >> 1 & 1, count=n - 0x4000 if n & 0x2000 else n)
        elif kind == 'PEDAL':
            ev.update(level=d[0])
        elif kind == 'ADCSNAP':
            ev.update(values=[num(d[i:i + 2]) for i in range(0, len(d), 2)])
        elif kind == 'MXSNAP':
            ev.update(rows=[num(d[i:i + 2]) for i in range(0, len(d), 2)])
    except IndexError:
        return None
    return ev


def describe(ev):
    t = f"{ev['t_us'] / 1e6:10.4f}s {ev['type']:8}"
    k = ev['type']
    if k == 'MATRIX':
        what = []
        for c in ev['contacts']:
            if ev['row'] < KEY_ROWS:
                what.append(f"key position {(ev['row'] >> 1) * 8 + c['col']} contact {1 + (ev['row'] & 1)}")
            else:
                what.append(f"button idx {(ev['row'] - BTN_ROW0) * 8 + c['col']}")
            what[-1] += ' closed' if c['closed'] else ' open'
        return f"{t} row {ev['row']:2} bits {ev['bits']:08b}  " + ', '.join(what)
    if k == 'ADC': return f"{t} channel {ev['ch']} mux {ev['mux']} = {ev['value']}"
    if k == 'ENC': return f"{t} A={ev['a']} B={ev['b']} count {ev['count']}"
    if k == 'PEDAL': return f"{t} pin {'high (open)' if ev['level'] else 'low (closed)'}"
    if k == 'HELLO': return (f"{t} {ev['board']} firmware {ev['version']}, {ev['rows']} rows, {ev['adc_channels']}x"
                             f"{ev['mux_positions']} analog slots, dropped {ev['dropped']} + {ev['matrix_dropped']}")
    return f"{t} {len(ev.get('values', ev.get('rows', [])))} values"


# ---------------------------------------------------------------- analysis (pure: lists of decoded events in, tables out)
def key_presses(events):
    """Key presses in the order they started: position, which contact closed first, time between the contacts."""
    presses, open_ = [], {}
    for ev in events:
        if ev['type'] != 'MATRIX' or ev['row'] >= KEY_ROWS: continue
        for c in ev['contacts']:
            pos, contact = (ev['row'] >> 1) * 8 + c['col'], ev['row'] & 1
            if c['closed']:
                p = open_.get(pos)
                if p is None:
                    p = open_[pos] = {'position': pos, 'row': ev['row'] & ~1, 'col': c['col'], 'first_contact': contact,
                                      't_us': ev['t_us'], 'travel_us': None, 'released': False}
                    presses.append(p)
                elif p['travel_us'] is None and contact != p['first_contact']:
                    p['travel_us'] = ev['t_us'] - p['t_us']
            elif pos in open_:
                p = open_[pos]
                if contact == p['first_contact']: p['released'] = True; del open_[pos]
    return presses


def analyse_keys(events):
    presses = key_presses(events)
    order = [p['position'] for p in presses]
    r = {'presses': presses, 'order': order, 'count': len(order), 'problems': []}
    if len(order) != N_KEYS: r['problems'].append(f'{len(order)} presses seen, {N_KEYS} expected: repeat the step')
    if len(set(order)) != len(order): r['problems'].append('a position was pressed twice (or two keys share one)')
    one = [p['position'] for p in presses if p['travel_us'] is None]
    if one: r['problems'].append(f'only one contact seen at positions {one}')
    odd = sorted({p['first_contact'] for p in presses})
    r['first_contact'] = odd[0] if len(odd) == 1 else odd
    if order == list(range(N_KEYS)): r['mx_key'] = '#define MX_KEY(pos) (pos)'
    elif order == list(range(N_KEYS - 1, -1, -1)): r['mx_key'] = f'#define MX_KEY(pos) ({N_KEYS - 1} - (pos))'
    elif len(order) == N_KEYS and len(set(order)) == N_KEYS:
        lo, hi = min(order), max(order)
        if order == list(range(hi, lo - 1, -1)): r['mx_key'] = f'#define MX_KEY(pos) ({hi} - (pos))'
        elif order == list(range(lo, hi + 1)): r['mx_key'] = f'#define MX_KEY(pos) ((pos) - {lo})'
        else: r['mx_key'] = 'no simple rule: use the table in "order" (index = key, lowest first; value = matrix position)'
    r['notes'] = {str(STOCK_KEY_NOTE0 + i): pos for i, pos in enumerate(order)}   # stock note -> matrix position
    travel = [p['travel_us'] for p in presses if p['travel_us'] is not None]
    if travel: r['travel_us'] = {'fastest': min(travel), 'slowest': max(travel)}
    return r


def analyse_buttons(events, names=None):
    seen = []
    for ev in events:
        if ev['type'] != 'MATRIX' or ev['row'] < BTN_ROW0: continue
        for c in ev['contacts']:
            idx = (ev['row'] - BTN_ROW0) * 8 + c['col']
            if c['closed'] and idx not in [s['idx'] for s in seen]: seen.append({'idx': idx, 'row': ev['row'], 'col': c['col']})
    for i, s in enumerate(seen):
        if names and i < len(names): s['name'] = names[i]
    return {'buttons': seen, 'count': len(seen)}


def analog_slots(events, baseline=None):
    """Per analog slot (channel, mux): rest value, lowest, highest, and when it first moved, in order of first move."""
    slots, rest = {}, {}
    if baseline:
        for i, v in enumerate(baseline): rest[(i // MUX_N, i % MUX_N)] = v
    for ev in events:
        if ev['type'] == 'ADCSNAP' and not rest:
            for i, v in enumerate(ev['values']): rest[(i // MUX_N, i % MUX_N)] = v
        if ev['type'] != 'ADC': continue
        k = (ev['ch'], ev['mux'])
        s = slots.setdefault(k, {'ch': k[0], 'mux': k[1], 'rest': rest.get(k, ev['value']), 'min': ev['value'],
                                 'max': ev['value'], 't_us': ev['t_us'], 'first': ev['value'], 'last': ev['value']})
        s['min'], s['max'], s['last'] = min(s['min'], ev['value']), max(s['max'], ev['value']), ev['value']
    return sorted(slots.values(), key=lambda s: s['t_us'])


def cluster(slots, size, gap_us=60_000):
    """One entry per thing the user moved. A pad or wheel can show up in several analog slots at once (a wheel has no
    multiplexer, so it reads the same at all 8 mux positions; a 4-way pad multiplexer repeats at mux + 4): slots that
    started moving within gap_us of each other are one control. The slot that moved most stands for it, the others
    are listed under 'also'."""
    groups = []
    for s in slots:
        if groups and s['t_us'] - groups[-1][0]['t_us'] < gap_us: groups[-1].append(s)
        else: groups.append([s])
    out = []
    for g in groups:
        main = max(g, key=lambda s: (size(s), -s['mux']))
        out.append(dict(main, also=[(s['ch'], s['mux']) for s in g if s is not main]))
    return out


def analyse_pads(events, baseline=None):
    hit = cluster([dict(s, rise=s['max'] - s['rest']) for s in analog_slots(events, baseline)
                   if s['max'] - s['rest'] >= PAD_MIN_RISE], lambda s: s['rise'])
    r = {'pads': [dict(s, pad=i + 1, stock_note=STOCK_PAD_NOTE0 + i) for i, s in enumerate(hit)], 'count': len(hit), 'problems': []}
    if len(hit) != N_PADS: r['problems'].append(f'{len(hit)} separate hits seen (rise of {PAD_MIN_RISE} or more), {N_PADS} expected')
    return r


def analyse_sweeps(events, want, min_range, baseline=None):
    moved = cluster([dict(s, range=s['max'] - s['min'], rises=s['last'] > s['first'])
                     for s in analog_slots(events, baseline) if s['max'] - s['min'] >= min_range], lambda s: s['range'])
    r = {'controls': [dict(s, n=i + 1) for i, s in enumerate(moved)], 'count': len(moved), 'problems': []}
    if len(moved) != want: r['problems'].append(f'{len(moved)} controls moved by {min_range} or more, {want} expected')
    return r


def analyse_encoder(events):
    e = [ev for ev in events if ev['type'] == 'ENC']
    if not e: return {'problems': ['no encoder event']}
    # the first event of a turn is a pin leaving the detent, with the count still what it was before the turn
    return {'count_change': e[-1]['count'] - e[0]['count'],
            'pin_states': [ev['b'] << 1 | ev['a'] for ev in e], 'last_count': e[-1]['count'], 'problems': []}


def analyse_pedal(events):
    lv = [ev['level'] for ev in events if ev['type'] == 'PEDAL']
    return {'levels': lv, 'pressed_level': lv[0] if lv else None, 'problems': [] if lv else ['no pedal event']}


def analyse_idle(events):
    """Nothing touched: what is stuck closed and how much each analog slot moves on its own."""
    stuck = [(ev['row'], ev['bits']) for ev in events if ev['type'] == 'MATRIX']
    rows = next((ev['rows'] for ev in reversed(events) if ev['type'] == 'MXSNAP'), None)
    noise = [dict(ch=s['ch'], mux=s['mux'], min=s['min'], max=s['max']) for s in analog_slots(events)]
    hello = next((ev for ev in reversed(events) if ev['type'] == 'HELLO'), None)
    r = {'matrix_events_while_idle': len(stuck), 'rows_at_rest': rows, 'noisy_slots': noise, 'hello': hello, 'problems': []}
    if stuck: r['problems'].append(f'{len(stuck)} matrix events with nothing pressed')
    if rows and any(rows): r['problems'].append(f'contacts closed at rest: rows {[i for i, b in enumerate(rows) if b]}')
    if hello and (hello['dropped'] or hello['matrix_dropped']): r['problems'].append('the unit dropped messages')
    return r


STEPS = [
    ('idle', 'Take your hands off the unit and wait three seconds.'),
    ('keys', 'Press all 37 keys one at a time, from the LOWEST to the HIGHEST, each fully down, then released.\n'
             '  (stock firmware: the lowest key is note 48, the highest 84)'),
    ('pads', 'Hit the 8 pads one at a time, pad 1 to pad 8 as printed on the panel, each a firm hit held for a second.\n'
             '  (stock firmware, bank A: pad 1 is note 36, pad 8 is note 43)'),
    ('pad_pressure', 'On pad 1 only: rest a finger, then press slowly harder for three seconds up to as hard as you play.'),
    ('knobs', 'Turn the 8 knobs one at a time, knob 1 to knob 8: fully LEFT first, then fully RIGHT, and leave it there.'),
    ('pitch', 'Pitch wheel: push it fully UP, let go, pull it fully DOWN, let go.'),
    ('mod', 'Mod wheel: fully DOWN (towards you) first, then fully UP, and leave it up.'),
    ('buttons', 'Press every button once, one at a time, left to right, top row first. Leave out the encoder push.'),
    ('encoder', 'Turn the encoder four clicks to the RIGHT, then push it once.'),
    ('pedal', 'If a sustain pedal is plugged in: press and release it once. If not, just continue.'),
]


def analyse_step(step, events, baseline=None, names=None):
    if step == 'idle': return analyse_idle(events)
    if step == 'keys': return analyse_keys(events)
    if step == 'pads': return analyse_pads(events, baseline)
    if step == 'pad_pressure': return analyse_sweeps(events, 1, PAD_MIN_RISE, baseline)
    if step == 'knobs': return analyse_sweeps(events, N_KNOBS, KNOB_MIN_RANGE, baseline)
    if step in ('pitch', 'mod'): return analyse_sweeps(events, 1, WHEEL_MIN_RANGE, baseline)
    if step == 'buttons': return analyse_buttons(events, names)
    if step == 'encoder': return dict(analyse_encoder(events), push=analyse_buttons(events)['buttons'])
    if step == 'pedal': return analyse_pedal(events)
    raise ValueError(step)


def walk(source, ask, steps=None, log=None, say=print):
    """Run the walk-through. source(): the probe messages (decoded) that arrived since the last call. ask(prompt):
    show the prompt, return what the user typed once they are done. Returns the report dict."""
    report = {'tool': 'plus2_probe walk', 'steps': {}}
    baseline = None
    todo = [s for s in STEPS if not steps or s[0] in steps]
    for i, (step, text) in enumerate(todo, 1):
        while True:
            source()                                         # forget what came in before the step
            say(f'\nStep {i} of {len(todo)}: {step}\n  {text}')
            answer = ask('  Press Enter when done (s = skip this step): ').strip().lower()
            if answer == 's': report['steps'][step] = {'skipped': True}; break
            if step == 'idle': time.sleep(0 if log is None and ask is not input else 3)
            events = source()
            if log:
                for ev in events: log.write(json.dumps(dict(ev, step=step)) + '\n')
            snaps = [ev['values'] for ev in events if ev['type'] == 'ADCSNAP']
            names = None
            if step == 'buttons':
                n = analyse_buttons(events)['count']
                typed = ask(f'  {n} buttons seen. Type their names in the order you pressed them, comma-separated: ')
                names = [x.strip() for x in typed.split(',') if x.strip()]
            res = analyse_step(step, events, baseline, names)
            if step == 'idle' and snaps: baseline = snaps[-1]
            elif snaps and step in ('knobs', 'mod'): baseline = snaps[-1]       # knobs and the mod wheel stay where left
            report['steps'][step] = res
            for p in res.get('problems', []): say(f'  ! {p}')
            if not res.get('problems') or ask('  Repeat this step? (y/N): ').strip().lower() != 'y':
                say(f'  recorded: {summary(step, res)}'); break
    return report


def summary(step, r):
    if r.get('skipped'): return 'skipped'
    if step == 'keys': return f"{r['count']} keys; {r.get('mx_key', 'order unclear')}"
    if step == 'pads': return ', '.join(f"pad {p['pad']} = channel {p['ch']} mux {p['mux']} (rest {p['rest']}, peak {p['max']})" for p in r['pads'])
    if step in ('knobs', 'pitch', 'mod', 'pad_pressure'):
        return ', '.join(f"{c['n']}: channel {c['ch']} mux {c['mux']} {c['min']}..{c['max']}{' rising' if c['rises'] else ' falling'}" for c in r['controls'])
    if step == 'buttons': return ', '.join(f"{b.get('name', '?')} = idx {b['idx']}" for b in r['buttons'])
    if step == 'encoder': return f"count change {r.get('count_change')}, push = {[b['idx'] for b in r.get('push', [])]}"
    if step == 'pedal': return f"levels {r['levels']}"
    return f"{r['matrix_events_while_idle']} stray matrix events, {len(r['noisy_slots'])} analog slots moving"


# ---------------------------------------------------------------- MIDI (only listen / walk / enter / led touch the unit)
def pick_port(names):
    ours = [n for n in names if any(p in n for p in PORT_NAMES)]
    if len(ours) != 1:
        sys.exit(f'REFUSED: need exactly one MIDI port of a unit running this firmware ({" / ".join(PORT_NAMES)}), found {ours}')
    return ours[0]


def open_ports(callback=None):
    import mido  # pip install mido python-rtmidi
    return mido, mido.open_input(pick_port(mido.get_input_names()), callback=callback), \
        mido.open_output(pick_port(mido.get_output_names()))


def live_source():
    """(source, callback). The port is read by the MIDI backend's own thread through callback, all the time, so the
    unit's output never waits on this script: in probe run 20261219-223831 the unit dropped 528 messages while the
    walk sat at a prompt and nothing read the port."""
    q = collections.deque()

    def source():
        out = []
        while q:
            m = q.popleft()
            if m.type != 'sysex': continue
            raw = bytes([0xF0, *m.data, 0xF7]); ev = decode(raw)
            if ev: out.append(ev)
        return out
    return source, q.append


def send(cmd, *data):
    mido, _, o = open_ports()
    o.send(mido.Message('sysex', data=[0x7D, 0x50, 0x32, cmd, *data]))
    print('sent', ' '.join(f'{b:02X}' for b in [0xF0, 0x7D, 0x50, 0x32, cmd, *data, 0xF7]))


# ---------------------------------------------------------------- offline checks
def enc_msg(kind, ticks, fields):
    """Encode a message the way firmware/src/probe.c does (the selftest's stand-in for a unit)."""
    b = bytearray(HDR) + bytes([kind]) + bytes((ticks >> 7 * g) & 0x7F for g in range(4, -1, -1))
    for v, groups in fields: b += bytes((v >> 7 * g) & 0x7F for g in range(groups - 1, -1, -1))
    return bytes(b) + b'\xF7'


def check_stream(data):
    """The stream firmware/test/probe/test_probe.c records must decode to the session scripted there."""
    evs = [decode(m) for m in split_sysex(data)]
    errs = []
    if any(e is None for e in evs): errs.append('a message did not decode')
    evs = [e for e in evs if e]
    mx = [(e['t_us'] // 1000, e['row'], e['bits'], e['changed']) for e in evs if e['type'] == 'MATRIX']
    want = [(100, 2, 0x08, 0x08), (103, 3, 0x08, 0x08), (300, 3, 0, 0x08), (301, 2, 0, 0x08), (400, 11, 0x08, 0x08),
            (450, 11, 0, 0x08), (500, 12, 0x80, 0x80), (500, 12, 0x81, 0x01), (520, 12, 0x01, 0x80), (520, 12, 0, 0x01)]
    if mx != want: errs.append(f'matrix events {mx}')
    p = key_presses(evs)
    if [(x['position'], x['first_contact'], x['released']) for x in p] != [(11, 0, True)] or not 2900 <= p[0]['travel_us'] <= 3100:
        errs.append(f'key press {p}')
    if [b['idx'] for b in analyse_buttons(evs)['buttons']] != [11, 23, 16]: errs.append('buttons')
    pad = [(e['t_us'] // 1000, e['value']) for e in evs if e['type'] == 'ADC' and (e['ch'], e['mux']) == (0, 5)]
    if [v for _, v in pad] != [100, 2000, 100] or not (600 <= pad[1][0] <= 602 and 700 <= pad[2][0] <= 702): errs.append(f'pad slot {pad}')
    knob = [e['value'] for e in evs if e['type'] == 'ADC' and (e['ch'], e['mux']) == (2, 1)]
    if not knob or knob != sorted(knob) or knob[-1] < 4095 - 24 or len(knob) < 50: errs.append(f'knob sweep {knob[:5]}..{knob[-3:]}')
    hello = [e for e in evs if e['type'] == 'HELLO']
    if len(hello) != 2 or hello[0]['board'] != 'plus2' or (hello[0]['rows'], hello[0]['adc_channels'], hello[0]['mux_positions']) != (ROWS, ADC_CH, MUX_N) \
            or hello[-1]['dropped'] or hello[0]['protocol'] != 1: errs.append(f'hello {hello}')
    enc = [(e['a'], e['b'], e['count']) for e in evs if e['type'] == 'ENC']
    if enc != [(1, 0, 1), (1, 1, 1), (0, 1, 2), (1, 1, 2)]: errs.append(f'encoder {enc}')
    if [e['level'] for e in evs if e['type'] == 'PEDAL'] != [0, 1]: errs.append('pedal')
    snaps = [e for e in evs if e['type'] == 'ADCSNAP']
    if len(snaps) != 2 or any(len(s['values']) != ADC_CH * MUX_N for s in snaps) or snaps[0]['values'][3 * MUX_N + 2] != 1302:
        errs.append('adc snapshots')
    if [len(e['rows']) for e in evs if e['type'] == 'MXSNAP'] != [ROWS, ROWS]: errs.append('matrix snapshots')
    # after the host raised the threshold to 200 (1360 ms) the knob is at rest: nothing new may come from it
    if any(e['type'] == 'ADC' and e['t_us'] > 1_010_000 for e in evs): errs.append('analog events after the inputs came to rest')
    ts = [e['t_us'] for e in evs if e['type'] in ('MATRIX', 'ENC', 'PEDAL')]
    if ts != sorted(ts): errs.append('events out of order')
    return errs, len(evs)


def selftest():
    fails = []

    def check(name, ok, detail=''):
        print(f'  {"ok " if ok else "FAIL"} {name}' + (f'  ({detail})' if detail and not ok else ''))
        if not ok: fails.append(name)

    def mx(t_ms, row, bits, changed): return enc_msg(2, t_ms * 50, [(row, 1), (bits, 2), (changed, 2)])
    def adc(t_ms, ch, mux, v): return enc_msg(3, t_ms * 50, [(ch, 1), (mux, 1), (v, 2)])
    def dec(msgs): return [decode(m) for m in split_sysex(b''.join(msgs))]

    print('probe decoder')
    e = decode(enc_msg(2, 0x7FFFFFF, [(11, 1), (0xA8, 2), (0x28, 2)]))
    check('MATRIX: row, bits, changed contacts, 35-bit time', e['row'] == 11 and e['bits'] == 0xA8 and e['t_us'] == 0x7FFFFFF * 20
          and e['contacts'] == [{'col': 3, 'closed': True}, {'col': 5, 'closed': True}])
    check('SHIFT + UNDO (row 11, columns 3 and 5: the update-mode combo) reads as button idx 11 and 13',
          [b['idx'] for b in analyse_buttons([e])['buttons']] == [11, 13])
    check('ENC: negative counts', decode(enc_msg(4, 5, [(2, 1), (0x3FFE, 2)]))['count'] == -2)
    check('other SysEx, short and damaged messages are not probe messages',
          decode(bytes.fromhex('f07e7f0601f7')) is None and decode(HDR + b'\x02\xF7') is None and decode(enc_msg(2, 0, [(1, 1)])) is None)
    check('a stream with realtime bytes and channel messages in between splits into its SysEx messages',
          len(split_sysex(b'\x90\x3c\x40' + mx(1, 0, 1, 1)[:6] + b'\xF8' + mx(1, 0, 1, 1)[6:] + b'\xF0\x7D\x90' + adc(2, 1, 1, 9))) == 2)

    print('walk-through analysis (simulated units)')
    def keys(order, first=0, travel_ms=4):
        m, t = [], 1000
        for pos in order:
            r, c = (pos >> 3) * 2, pos & 7
            m += [mx(t, r + first, 1 << c, 1 << c), mx(t + travel_ms, r + (first ^ 1), 1 << c, 1 << c),
                  mx(t + 200, r + (first ^ 1), 0, 1 << c), mx(t + 204, r + first, 0, 1 << c)]
            t += 400
        return dec(m)
    r = analyse_keys(keys(range(37)))
    check('37 keys, position 0 lowest: MX_KEY(pos) (pos), stock notes 48-84 on positions 0-36',
          r['mx_key'] == '#define MX_KEY(pos) (pos)' and not r['problems'] and r['notes']['48'] == 0 and r['notes']['84'] == 36
          and r['travel_us'] == {'fastest': 4000, 'slowest': 4000} and r['first_contact'] == 0)
    r = analyse_keys(keys(range(36, -1, -1), first=1))
    check('keybed wired the other way round: MX_KEY(pos) (36 - (pos)), odd row first',
          r['mx_key'] == '#define MX_KEY(pos) (36 - (pos))' and r['first_contact'] == 1 and not r['problems'])
    check('keybed offset by three positions: rule found', analyse_keys(keys(range(3, 40)))['mx_key'] == '#define MX_KEY(pos) ((pos) - 3)')
    check('a missed key is reported, not guessed', analyse_keys(keys(range(36)))['problems'] != [])
    check('a key with one dead contact is reported',
          'only one contact' in ' '.join(analyse_keys([x for i, x in enumerate(keys(range(37))) if i != 1])['problems']))
    slots = [5, 6, 0, 2, 4, 3, 1, 7]                         # the stock pad slot table (hardware map section 5)
    base = [1000] * (ADC_CH * MUX_N)
    for s in range(8): base[(s >> 2) * MUX_N + (s & 3)] = 60
    m, t = [], 1000
    for s in slots:
        ch, mux = s >> 2, s & 3
        m += [adc(t, ch, mux, 900), adc(t + 2, ch, mux, 2600), adc(t + 300, ch, mux, 70)]; t += 600
    r = analyse_pads(dec(m), base)
    check('8 pads hit in panel order: their analog slots come out in that order, with rest and peak',
          [(p['ch'], p['mux']) for p in r['pads']] == [(s >> 2, s & 3) for s in slots] and not r['problems']
          and r['pads'][0]['rest'] == 60 and r['pads'][0]['max'] == 2600 and r['pads'][7]['stock_note'] == 43)
    m, t = [], 1000
    for s in slots:                                          # a 4-way pad multiplexer: every pad also at mux + 4
        ch, mux = s >> 2, s & 3
        m += [adc(t, ch, mux, 2600), adc(t + 1, ch, mux + 4, 2590), adc(t + 300, ch, mux, 70), adc(t + 301, ch, mux + 4, 70)]; t += 600
    r = analyse_pads(dec(m), list(base))
    check('pads that read in two mux positions at once still count as 8, the repeat listed',
          r['count'] == 8 and [(p['ch'], p['mux']) for p in r['pads']] == [(s >> 2, s & 3) for s in slots]
          and r['pads'][0]['also'] == [(1, 5)])
    w = analyse_sweeps(dec([adc(1000 + 40 * i, 4, mx_, 2048 + 150 * i) for i in range(10) for mx_ in range(8)]), 1, WHEEL_MIN_RANGE)
    check('a wheel read at all 8 mux positions is one control',
          w['count'] == 1 and len(w['controls'][0]['also']) == 7 and not w['problems'])
    check('a soft touch below the threshold is not taken for a hit',
          analyse_pads(dec([adc(1, 0, 0, 200)]), base)['count'] == 0)
    m = []
    for i in range(8): m += [adc(1000 + 500 * i, 2, i, 3000), adc(1100 + 500 * i, 2, i, 10), adc(1300 + 500 * i, 2, i, 4080)]
    r = analyse_sweeps(dec(m), 8, KNOB_MIN_RANGE)
    check('8 knobs swept left then right: slot, range and direction for each',
          [c['mux'] for c in r['controls']] == list(range(8)) and all(c['rises'] and c['min'] == 10 and c['max'] == 4080 for c in r['controls']))
    r = analyse_encoder(dec([enc_msg(4, 100, [(1, 1), (7, 2)]), enc_msg(4, 200, [(3, 1), (11, 2)])]))
    check('encoder: four clicks right count up by four, whatever the count was before', r['count_change'] == 4)
    r = analyse_encoder(dec([enc_msg(4, 100, [(2, 1), (1, 2)]), enc_msg(4, 200, [(3, 1), (0x3FFD, 2)])]))
    check('encoder: four clicks counting down read as -4 (A and B swapped)', r['count_change'] == -4)

    print('walk-through run (scripted user and unit)')
    feed = {'idle': dec([enc_msg(6, 10, [(v, 2) for v in base]), enc_msg(7, 11, [(0, 2)] * ROWS),
                         enc_msg(1, 12, [(1, 1), (2, 1), (ROWS, 1), (ADC_CH, 1), (MUX_N, 1), (0x40, 1), (7, 1), (0, 3), (0, 2)])]),
            'keys': keys(range(37)),
            'buttons': dec([mx(10, 11, 8, 8), mx(60, 11, 0, 8), mx(100, 11, 0x20, 0x20), mx(160, 11, 0, 0x20)])}
    state = {'step': None, 'pending': []}
    said = []
    def ask(prompt):
        if 'Press Enter' in prompt: state['pending'] = feed.get(state['step'], [])
        return 'SHIFT, UNDO' if 'names' in prompt else ''
    def say(text):
        said.append(text)
        for name, _ in STEPS:
            if f': {name}\n' in text: state['step'] = name
    def source():
        out, state['pending'] = state['pending'], []
        return out
    rep = walk(source, ask, steps=['idle', 'keys', 'buttons'], say=say)
    check('walk: idle baseline, 37 keys and the two named buttons end up in the report',
          rep['steps']['keys']['mx_key'] == '#define MX_KEY(pos) (pos)' and rep['steps']['idle']['hello']['board'] == 'plus2'
          and [(b['name'], b['idx']) for b in rep['steps']['buttons']['buttons']] == [('SHIFT', 11), ('UNDO', 13)])
    check('walk: the report is plain JSON', json.loads(json.dumps(rep)) == rep)
    check('port selection: this firmware only, one unit only',
          pick_port(['Midi Through', 'OPEN MPK P2 MIDI 1']) == 'OPEN MPK P2 MIDI 1')
    for name, ports in [('stock firmware port refused (probe mode is ours)', ['MPK mini Plus II MIDI Port']),
                        ('Mini IV firmware port refused', ['OPEN MPK4 MIDI Port']),
                        ('two units refused', ['OPEN MPK P2', 'OPEN MPK P2 #2'])]:
        try:
            pick_port(ports); check(name, False, 'was accepted')
        except SystemExit:
            check(name, True)
    print(f'\n{"ALL PASSED" if not fails else f"{len(fails)} FAILED"}')
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest='cmd', required=True)
    p = sp.add_parser('listen'); p.add_argument('--log')
    p = sp.add_parser('walk'); p.add_argument('--log'); p.add_argument('--out', default='plus2-probe-report.json'); p.add_argument('--steps')
    p = sp.add_parser('report'); p.add_argument('log')
    sp.add_parser('enter'); sp.add_parser('selftest')
    p = sp.add_parser('led'); p.add_argument('n', type=int); p.add_argument('level', type=int)
    p = sp.add_parser('check-stream'); p.add_argument('file')
    a = ap.parse_args()
    if a.cmd == 'selftest': sys.exit(selftest())
    if a.cmd == 'check-stream':
        errs, n = check_stream(open(a.file, 'rb').read())
        for e in errs: print('FAIL', e)
        print(f'probe stream: {n} messages decoded, ' + ('matches the scripted session' if not errs else f'{len(errs)} mismatches'))
        sys.exit(1 if errs else 0)
    if a.cmd == 'report':
        by = {}
        for line in open(a.log):
            ev = json.loads(line); by.setdefault(ev.get('step', 'all'), []).append(ev)
        rep = {s: analyse_step(s, evs) for s, evs in by.items() if s in dict(STEPS)}
        print(json.dumps(rep, indent=1)); return
    if a.cmd == 'enter': send(CMD_ENTER); return
    if a.cmd == 'led':
        if not (0 <= a.n <= 64 or a.n == 127) or not 0 <= a.level <= 32: sys.exit('REFUSED: LED 0-64 (or 127 = all), level 0-32')
        send(CMD_LED, a.n, a.level); return
    source, on_message = live_source()
    _, port, _ = open_ports(on_message)
    log = open(a.log, 'a') if a.log else None
    if a.cmd == 'listen':
        print('listening: Ctrl-C to stop')
        try:
            while True:
                for ev in source():
                    if ev['type'] not in ('ADCSNAP', 'MXSNAP'): print(describe(ev))
                    if log: log.write(json.dumps(ev) + '\n')
                time.sleep(0.01)
        except KeyboardInterrupt:
            return
    rep = walk(source, input, steps=a.steps.split(',') if a.steps else None, log=log)
    json.dump(rep, open(a.out, 'w'), indent=1)
    print(f'\nreport written: {a.out}. Next: docs/plus2-tuning.md, "From the report to the drivers".')


if __name__ == '__main__':
    main()
