#!/usr/bin/env python3
"""Check a log of tools/mpk4_inputs.py for notes that are not whole: a note-on for a (channel, note) already sounding
with no note-off between (a duplicate: receivers that count note-ons hang), a note-off for one not sounding (an orphan),
notes still sounding at the end or held a long time.

  python3 tools/mpk4_notecheck.py LOG

Each duplicate and orphan is put down to the mod-wheel effect playing at that moment (WHEELFX events and STATUS, from
40.07; "wheel at rest" while its amount is 0), so a log says which effect produced them. Lines carry the listener's ms
since start (40.07 listener); an older log has only STATUS seconds, used instead. Offline: reads the file only.
"""
import collections, re, sys

LINE = re.compile(r'\s*(\d+)?\s*(STATUS|MIDI|WHEELFX)\s+(.*)')


def analyse(lines):
    """the counts, per (channel, note) and per wheel effect, of a listener log given as lines"""
    on = collections.defaultdict(list)          # (ch, note) -> start times (ms) of the note-ons not ended
    r = {'note_ons': collections.Counter(), 'dups': 0, 'orphans': 0, 'long': [], 'bends': [], 'cc': collections.Counter(),
         'by_effect': collections.defaultdict(lambda: [0, 0]), 'fixes': 0, 'first': None, 'last': 0}
    ms, effect, amount = 0, None, None             # effect and amount unknown until the log says (40.07 on)
    for line in lines:
        m = LINE.match(line)
        if not m: continue
        stamp, tag, rest = m.groups()
        if tag == 'STATUS':
            up = re.match(r'up (\d+) s', rest)
            if up and stamp is None: ms = int(up.group(1)) * 1000
            w = re.search(r'track (\d+) wheel (\S+) at (\d+)/127; note fixes (\d+)', rest)
            if w: effect, amount, r['fixes'] = w.group(2), int(w.group(3)), int(w.group(4))
        if stamp is not None: ms = int(stamp)
        if r['first'] is None and (stamp is not None or tag == 'STATUS'): r['first'] = ms
        r['last'] = ms
        if tag == 'WHEELFX':
            w = re.search(r'wheel effect (\S+)', rest)
            if w: effect = w.group(1)
            continue
        if tag != 'MIDI': continue
        who = 'wheel at rest' if amount == 0 else effect or 'an unknown effect (no WHEELFX / STATUS state in the log)'
        n = re.search(r'note on\s+ch (\d+) \S+ \((\d+)\) velocity (\d+)', rest)
        if n:
            k = (int(n.group(1)), int(n.group(2)))
            if on[k]: r['dups'] += 1; r['by_effect'][who][0] += 1
            on[k].append(ms); r['note_ons'][k[0]] += 1
            continue
        n = re.search(r'note off ch (\d+) \S+ \((\d+)\)', rest)
        if n:
            k = (int(n.group(1)), int(n.group(2)))
            if on[k]:
                st = on[k].pop(0)
                if ms - st >= 8000: r['long'].append((k, st, ms))
            else: r['orphans'] += 1; r['by_effect'][who][1] += 1
            continue
        n = re.search(r'pitch bend ([+-]?\d+) ch (\d+)', rest)
        if n: r['bends'].append((ms, int(n.group(2)), int(n.group(1)))); continue
        n = re.search(r'CC(\d+) = \d+ ch (\d+)', rest)
        if n: r['cc'][(int(n.group(2)), int(n.group(1)))] += 1
    r['open'] = {k: v for k, v in on.items() if v}
    return r


def main():
    r = analyse(open(sys.argv[1]))
    print(f'time span {r["first"]} -> {r["last"]} ms')
    print('note-ons per channel', dict(r['note_ons']))
    print(f'duplicate note-ons (already sounding): {r["dups"]}; orphan note-offs: {r["orphans"]}; '
          f'note fixes the firmware reported: {r["fixes"]}')
    for who, (d, o) in sorted(r['by_effect'].items(), key=lambda x: -sum(x[1])):
        print(f'  while {who}: {d} duplicates, {o} orphans')
    print('notes still on at the end:', [(f'ch{k[0]} n{k[1]}', len(v)) for k, v in r['open'].items()][:20])
    print('held 8 s or more, then released:', [(f'ch{k[0]} n{k[1]}', s, e) for k, s, e in r['long']][:20])
    b = r['bends']
    print('bends:', len(b), 'channels', dict(collections.Counter(c for _, c, _ in b)),
          'range', min((x for *_, x in b), default=None), max((x for *_, x in b), default=None))
    print('controllers (channel, CC):', r['cc'].most_common(12))


if __name__ == '__main__':
    main()
