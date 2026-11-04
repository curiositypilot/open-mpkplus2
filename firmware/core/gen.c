/* OPENMPK3 — generative tools. */
#include "gen.h"
#include "arp.h"

static uint32_t r;
_Static_assert(sizeof r <= CORE_RAM_GEN, "generator state exceeds its RAM share");
static uint32_t rnd(void) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r; }
static int rr(int n) { return n > 0 ? (int)(rnd() % (uint32_t)n) : 0; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

#define STEP 24                                     /* one 1/16 in 96 PPQN units */
#define BAR  LOOP_BAR

static bool room(const looper_t *l, int n) { return l->n + n <= LOOP_MAX_EVENTS - 8; }

static void note(looper_t *l, int pos, int dur, uint8_t trk, int n, int vel)
{
    if (!room(l, 2) || n < 0 || n > 127) return;
    looper_insert(l, trk, (uint16_t)pos, (uint8_t)n, (uint8_t)clampi(vel, 1, 127));
    looper_insert(l, trk, (uint16_t)(pos + dur), (uint8_t)n, 0);
}

void gen_generate(looper_t *l, const theory_cfg_t *t, gen_chord_fn chord, uint8_t trk, uint32_t seed)
{
    r = seed | 1;
    looper_take_begin(l, 0);
    for (int i = 0; i < l->n; i++) if (ev_track(&l->ev[i]) == trk && ev_kind(&l->ev[i]) == LOOP_EV_NOTE) looper_kill(l, i);
    int length = looper_track_len(l, trk), start = l->n;
    static const uint8_t CK[] = { 3, 2, 5, 3, 4 }, CN[] = { 8, 8, 16, 16, 16 };
    int ci = rr(5), ck = CK[ci], cn = CN[ci], crot = rr(3);
    int mk = 5 + rr(5), mrot = rr(4);
    int bars = length / BAR; if (bars < 1) bars = 1;
    int unique = bars > 4 ? 4 : bars;               /* compose up to 4 bars, then repeat them */
    int steps = length < BAR ? length / STEP : 16;
    int pad = 0, deg = 7;
    for (int b = 0; b < unique; b++) {
        int bar0 = b * BAR;
        if (b > 0) { int np; do np = rr(8); while (np == pad); pad = np; }   /* one chord per bar, start on pad 1 */
        uint8_t cnotes[8]; int nc = chord(pad, cnotes);
        /* chord stabs on the euclidean hits */
        int hits[16], nh = 0;
        for (int s = 0; s < steps; s++) if (arp_euclid_hit((uint8_t)ck, (uint8_t)cn, (uint16_t)((s + crot) % cn))) hits[nh++] = s;
        for (int h = 0; h < nh; h++) {
            int next = h + 1 < nh ? hits[h + 1] : steps;
            int dur = (next - hits[h]) * STEP - 12; if (dur < STEP) dur = STEP;
            int vel = 88 + rr(14) - (hits[h] % 4 ? 12 : 0);
            for (int i = 0; i < nc; i++) note(l, bar0 + hits[h] * STEP, dur, trk, cnotes[i], vel);
        }
        /* melody: random walk in the scale over the chord, on its own euclidean rhythm */
        if (nc) { int q = quantize(t, cnotes[0]); if (b == 0) deg = note_to_degree(t, q) + scale_size(t->scale); }
        nh = 0;
        for (int s = 0; s < steps; s++) if (arp_euclid_hit((uint8_t)mk, 16, (uint16_t)((s + mrot) % 16))) hits[nh++] = s;
        static const int8_t WALK[] = { -2, -1, -1, 0, 1, 1, 2, 3, -3, 1 };
        for (int h = 0; h < nh; h++) {
            if (rr(100) < 18) continue;              /* breathe */
            deg += WALK[rr(10)];
            int n = t->root + scale_degree_offset(t->scale, deg);
            while (n > 86) { deg -= scale_size(t->scale); n -= 12; }
            while (n < 64) { deg += scale_size(t->scale); n += 12; }
            int next = h + 1 < nh ? hits[h + 1] : steps;
            int dur = (next - hits[h]) * STEP; dur = dur > 2 * STEP ? 2 * STEP : dur - 4;
            if (dur < 12) dur = 12;
            note(l, bar0 + hits[h] * STEP, dur, trk, n, 72 + rr(26) + (hits[h] % 4 == 0 ? 14 : 0));
        }
    }
    int base = l->n;                                 /* repeat the composed bars to fill the track */
    for (int b = unique; b < bars; b++)
        for (int i = start; i < base && room(l, 1); i++) {
            loop_ev_t e = l->ev[i];
            e.pos = (uint16_t)((e.pos + (uint32_t)(b / unique) * (uint32_t)unique * BAR) % (uint32_t)length);
            looper_insert_ev(l, e);
        }
}

void gen_mutate(looper_t *l, const theory_cfg_t *t, uint8_t trk, int percent, uint32_t seed)
{
    r = seed | 1;
    looper_take_begin(l, 0);                         /* new events belong to this take, so pairs never mix old and new */
    int n0 = l->n;
    for (int i = 0; i < n0; i++) {
        loop_ev_t on = l->ev[i];
        if (ev_kind(&on) != LOOP_EV_NOTE || !on.d2 || (trk != LOOP_ANY_TRACK && ev_track(&on) != trk) ||
            !looper_visible(l, &on) || rr(100) >= percent) continue;
        int off = looper_pair_off(l, i);
        if (off < 0 || !room(l, 2)) continue;
        loop_ev_t of = l->ev[off];
        int length = looper_track_len(l, ev_track(&on));
        switch (rr(3)) {
        case 0: {                                    /* a scale step up or down */
            int q = quantize(t, on.d1), d = note_to_degree(t, q) + (rr(2) ? 1 : -1);
            on.d1 = of.d1 = (uint8_t)clampi(t->root + scale_degree_offset(t->scale, d), 24, 108);
            break; }
        case 1: {                                    /* nudge by a 1/16, keeping the length */
            int sh = rr(2) ? STEP : -STEP;
            on.pos = (uint16_t)((on.pos + length + sh) % length);
            of.pos = (uint16_t)((of.pos + length + sh) % length);
            break; }
        default:                                     /* new velocity */
            on.d2 = (uint8_t)clampi(on.d2 + rr(51) - 25, 20, 127);
            break;
        }
        looper_kill(l, i); looper_kill(l, off);
        looper_insert_ev(l, on); looper_insert_ev(l, of);
    }
}
