#!/usr/bin/env python3
"""Measure the MIDI clock an MPK mini IV running OPEN MPK4 sends: tempo, jitter, the worst gap, transport, and where
the metronome click lands against the clock.

  python3 tools/mpk4_clock.py [--port NAME] [--seconds N] [--click-ch 10] [--every 5]

Read-only: opens one MIDI input port and never sends anything. Default port: the unit's own USB port (its USB clock).
To measure the DIN clock, connect the unit's MIDI OUT to an interface and pass that interface's input with --port.
Clock out must be on (MENU, CLOCK OUT: USB, DIN or BOTH; the default is BOTH) and the clock INTERNAL.

Prints a line every --every seconds and a summary at the end (Ctrl-C or --seconds):
  bpm      tempo from the mean clock period over everything heard since the last Start (or since listening)
  sd       standard deviation of the clock intervals (ms)
  gap      the shortest and longest interval (nominal = 60000 / bpm / 24 ms)
  late     the worst clock against a straight line fitted through all of them (ms; + = late): a late tick shows here
  click    note-ons on the click channel (10): offset of each from its beat's clock (the 24th after Start, or the
           nearest clock), mean and worst (ms)
  transport Start / Continue / Stop / Song Position seen
Timestamps are the host's arrival times: USB adds the host's own scheduling (1 ms frames), an interface adds its own.
Needs mido + python-rtmidi (pip install mido python-rtmidi).
"""
import argparse, math, os, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

CLOCK, START, CONTINUE, STOP, SPP = 0xF8, 0xFA, 0xFB, 0xFC, 0xF2
TRANSPORT_NAMES = {START: 'Start', CONTINUE: 'Continue', STOP: 'Stop', SPP: 'Song Position'}


def analyse(events, click_ch=10):
    """events: (seconds, status, data1, data2) in arrival order. Returns a dict of the figures above (None when there
    is not enough to say)."""
    clocks, beat0, transport, clicks, spp_beat = [], None, [], [], 0
    for t, st, d1, d2 in events:
        if st == CLOCK:
            clocks.append(t)
        elif st in (START, CONTINUE, SPP, STOP):
            transport.append((t, TRANSPORT_NAMES[st] + (f' {d1 | d2 << 7}' if st == SPP else '')))
            if st == SPP:
                spp_beat = (-(d1 | d2 << 7) * 6) % 24     # the next clock is tick spp * 6
            elif st in (START, CONTINUE):                 # measure the run from its start
                clocks, clicks = [], []
                beat0 = 0 if st == START else spp_beat
                spp_beat = 0
        elif st & 0xF0 == 0x90 and d2 and (st & 15) == click_ch - 1:
            clicks.append(t)
    r = {'clocks': len(clocks), 'transport': transport, 'bpm': None, 'sd_ms': None, 'gap_ms': None, 'late_ms': None,
         'click_ms': None, 'clicks': len(clicks)}
    if len(clocks) < 3:
        return r
    iv = [b - a for a, b in zip(clocks, clocks[1:])]
    mean = (clocks[-1] - clocks[0]) / (len(clocks) - 1)
    r['bpm'] = 60.0 / (24 * mean)
    r['sd_ms'] = 1000 * math.sqrt(sum((x - mean) ** 2 for x in iv) / len(iv))
    r['gap_ms'] = (1000 * min(iv), 1000 * max(iv))
    n = len(clocks)                                      # least-squares line through (index, time)
    mx, my = (n - 1) / 2, sum(clocks) / n
    sxx = sum((i - mx) ** 2 for i in range(n))
    slope = sum((i - mx) * (t - my) for i, t in enumerate(clocks)) / sxx
    dev = [t - (my + slope * (i - mx)) for i, t in enumerate(clocks)]
    r['late_ms'] = (1000 * min(dev), 1000 * max(dev))
    if clicks:
        offs = []
        for c in clicks:
            if beat0 is not None:                        # the beat clocks: every 24th from the run's first
                beats = clocks[beat0::24]
            else:
                beats = clocks
            if beats:
                b = min(beats, key=lambda x: abs(x - c))
                offs.append(1000 * (c - b))
        if offs:
            r['click_ms'] = (sum(offs) / len(offs), max(offs, key=abs))
    return r


def report(r):
    if r['bpm'] is None:
        return f'{r["clocks"]} clocks: not enough yet'
    s = (f'{r["bpm"]:7.2f} BPM  sd {r["sd_ms"]:.2f} ms  gap {r["gap_ms"][0]:.1f}..{r["gap_ms"][1]:.1f} ms '
         f'(nominal {60000 / r["bpm"] / 24:.1f})  late {r["late_ms"][0]:+.2f}..{r["late_ms"][1]:+.2f} ms  '
         f'{r["clocks"]} clocks')
    if r['click_ms']:
        s += f'  click {r["click_ms"][0]:+.2f} ms (worst {r["click_ms"][1]:+.2f}) over {r["clicks"]}'
    return s


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', help="MIDI input port name (default: the unit's own port)")
    ap.add_argument('--seconds', type=float, default=0, help='stop after this long (0 = until Ctrl-C)')
    ap.add_argument('--click-ch', type=int, default=10, help='MIDI channel of the metronome click (1..16)')
    ap.add_argument('--every', type=float, default=5, help='print the figures this often (s)')
    a = ap.parse_args()
    import mido  # pip install mido python-rtmidi
    import mpk4_flash  # port selection only
    name = a.port or mpk4_flash.pick_midi_port(mido.get_input_names())
    events, t0 = [], time.perf_counter()

    def got(m):
        t = time.perf_counter() - t0
        b = m.bytes()
        events.append((t, b[0], b[1] if len(b) > 1 else 0, b[2] if len(b) > 2 else 0))

    print(f'listening on {name} (read-only)')
    seen = 0
    with mido.open_input(name, callback=got):
        try:
            last = time.perf_counter()
            while not a.seconds or time.perf_counter() - t0 < a.seconds:
                time.sleep(0.05)
                if time.perf_counter() - last >= a.every:
                    last = time.perf_counter()
                    snap = list(events)
                    r = analyse(snap, a.click_ch)
                    for t, what in r['transport'][seen:]:
                        print(f'  {t:8.3f} s  {what}')
                    seen = len(r['transport'])
                    print(report(r))
        except KeyboardInterrupt:
            pass
    print('summary: ' + report(analyse(list(events), a.click_ch)))


if __name__ == '__main__':
    main()
