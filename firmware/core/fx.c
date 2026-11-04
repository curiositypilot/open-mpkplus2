/* OPENMPK3 — MIDI effects stage. */
#include "fx.h"
#include "arp.h"
#include "wheelfx.h"
#include "core_config.h"
#include <string.h>

const char *const OCTAVER_NAMES[OCT_COUNT] = { "Off", "+1 oct", "-1 oct", "+2 oct", "-2 oct", "+/-1 oct" };
const char *const GATE_NAMES[GATE_PATTERNS] = { "Off", "1/8 pulse", "1/4 pulse", "Offbeat", "Gallop", "Syncopated",
                                                "Stutter", "Half bar", "Trance" };
static const uint16_t GATE_PAT[GATE_PATTERNS] = { 0xFFFF, 0x5555, 0x1111, 0x4444, 0xDDDD, 0x2449, 0x5777, 0x00FF, 0x5D5D };
const char *const EUCLID_NAMES[EUCLID_PRESETS] = { "Off", "3 of 8", "5 of 8", "3 of 16", "5 of 16", "7 of 16", "9 of 16", "11 of 16" };
static const uint8_t EUC_K[EUCLID_PRESETS] = { 0, 3, 5, 3, 5, 7, 9, 11 };
static const uint8_t EUC_N[EUCLID_PRESETS] = { 0, 8, 8, 16, 16, 16, 16, 16 };

const char *const HARMONY_NAMES[HARM_COUNT] = { "Off", "+3rd", "+4th", "+5th", "+6th", "-3rd", "-4th", "3rd+5th" };

static fx_cfg_t *C;
static uint32_t rng = 0x9E3779B9u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static int clampn(int n) { return n < 0 ? 0 : n > 127 ? 127 : n; }
static bool on_wheel(uint8_t trk) { return C->wheel.trk < FX_TRACKS && trk == C->wheel.trk; }   /* the wheel's notes */
static const fx_params_t *P(uint8_t trk) { return C->params(trk < FX_TRACKS ? trk : 0); }

bool fx_params_valid(const fx_params_t *p)
{
    return p->drift <= FX_DRIFT_MAX && p->shift >= -FX_SHIFT_MAX && p->shift <= FX_SHIFT_MAX && p->echo <= FX_ECHO_MAX &&
           p->harmony < HARM_COUNT && p->octaver < OCT_COUNT && p->strum_ms <= FX_STRUM_MAX &&
           p->ratchet <= FX_RATCHET_MAX && p->gate < GATE_PATTERNS && p->thin <= 100 && p->euclid < EUCLID_PRESETS &&
           p->accent <= 1;
}

/* ---- sources: output notes each held source produced, so its note-off releases exactly those ---- */
#define NSRC FX_SOURCES
#define NOUT FX_SOURCE_OUTS
/* outputs follow the settings while the source sounds (fx_poll); `drift` is the walk drawn for it, under `drift_at` */
typedef struct { bool used, join; uint8_t trk, dest, note, n, vel, out[NOUT], fired, gated, from, drift_at; int8_t drift; } src_t;
static src_t src[NSRC];

/* ---- scheduler: delayed note-ons (strum) and generated notes (echo, ratchet) ---- */
#define NQ FX_QUEUE
typedef struct { uint32_t t; bool used; uint8_t dest, note, vel; int8_t s, o; } qev_t;   /* s = source or -1 */
static qev_t q[NQ];

/* ---- outputs: every (channel, note) sounding, with the sources it sounds for. What goes out is whole notes, on and
 * off in turn per output (midi.h's rule never has to act): a pitch struck while it sounds is struck again (its note-off,
 * then the note-on) unless it was struck in this same millisecond (one attack, merged); an output that only follows a
 * setting joins a sounding pitch without a new attack; the last source letting go sends the note-off to every output
 * the note went to. ---- */
typedef struct { uint8_t ch, note, cnt, outs; uint16_t at; } snd_t;   /* cnt 0 = free; at = ms of its last attack (low 16 bits) */
static snd_t snd[FX_SOUNDING];

static snd_t *snd_find(uint8_t ch, uint8_t n)
{
    for (int i = 0; i < FX_SOUNDING; i++) if (snd[i].cnt && snd[i].ch == ch && snd[i].note == n) return &snd[i];
    return NULL;
}
/* a source starts sounding pitch n on dest; attack: struck (else it joins what sounds) */
static bool out_on(uint8_t dest, uint8_t n, uint8_t v, bool attack, uint32_t now)
{
    uint8_t ch = dest_ch(dest), outs = dest_outs(dest);
    v = v ? v : 1;
    snd_t *e = snd_find(ch, n);
    if (!e) {
        for (int i = 0; i < FX_SOUNDING && !e; i++) if (!snd[i].cnt) e = &snd[i];
        if (!e) return false;                         /* table full: drop the note rather than risk a stuck one */
        *e = (snd_t){ ch, n, 1, outs, (uint16_t)now };
        C->out(dest, n, v);
        return true;
    }
    if (e->cnt == 255) return false;
    e->cnt++;
    uint8_t add = (uint8_t)(outs & ~e->outs);
    if (attack && e->at != (uint16_t)now) {           /* struck again: off, then on where it sounds and here */
        C->out(dest_make(ch, e->outs), n, 0);
        e->outs |= outs; e->at = (uint16_t)now;
        C->out(dest_make(ch, e->outs), n, v);
    } else if (add) {                                 /* joins: only the outputs it was not on yet */
        e->outs |= add;
        C->out(dest_make(ch, add), n, v);
    }
    return true;
}
static void out_off(uint8_t dest, uint8_t n)
{
    snd_t *e = snd_find(dest_ch(dest), n);
    if (!e) return;
    if (--e->cnt == 0) C->out(dest_make(e->ch, e->outs), n, 0);
}

static int free_slots(void) { int f = 0; for (int i = 0; i < NQ; i++) f += !q[i].used; return f; }
static void schedule(uint32_t t, uint8_t dest, uint8_t note, uint8_t vel, int s, int o)
{
    for (int i = 0; i < NQ; i++) if (!q[i].used) { q[i] = (qev_t){ .t = t, .used = true, .dest = dest, .note = note, .vel = vel, .s = (int8_t)s, .o = (int8_t)o }; return; }
    if (vel == 0) out_off(dest, note);                /* never lose a note-off */
}
/* a generated note: on at t, off at t + len (both or nothing, so it can never stick) */
static void schedule_pair(uint32_t t, uint32_t len, uint8_t dest, uint8_t note, uint8_t vel)
{
    if (free_slots() < 2 + 8) return;
    schedule(t, dest, note, vel, -1, -1);
    schedule(t + len, dest, note, 0, -1, -1);
}

static int scale_steps(int note, int steps)          /* `steps` scale steps from `note`, in key */
{
    if (!steps) return note;
    const theory_cfg_t *t = C->theory;
    int q2 = quantize(t, note);
    return clampn(t->root + scale_degree_offset(t->scale, note_to_degree(t, q2) + steps) + (note - q2));
}

/* repeats of a note sounding from t0: `ratchet` fast ones right after it, `echo` spiral ones */
static void repeats(uint8_t dest, uint8_t note, uint8_t vel, uint32_t t0, uint8_t ratchet, uint8_t echo)
{
    if (ratchet && C->ratchet_ms) {                   /* fast repeats right after the note */
        uint32_t iv = C->ratchet_ms, len = iv / 2 > 8 ? iv / 2 : 8; int v = vel;
        for (int k = 1; k <= ratchet; k++) { v = v * 7 / 8; schedule_pair(t0 + iv * (uint32_t)k, len, dest, note, (uint8_t)(v < 1 ? 1 : v)); }
    }
    if (echo && C->echo_ms) {                         /* spiral: fading, one scale step higher each repeat */
        uint32_t iv = C->echo_ms, len = iv / 2 > 20 ? iv / 2 : 20; int v = vel;
        for (int k = 1; k <= echo; k++) {
            v = v * 3 / 4; if (v < 8) break;
            schedule_pair(t0 + iv * (uint32_t)k, len, dest, (uint8_t)scale_steps(note, k), (uint8_t)v);
        }
    }
}
/* SHIMMER: high echoes of a note, in key: an octave up; with more echoes also the fifth above that, then two octaves
 * up; tempo-synced. Each lands on a pitch the channel is not sounding (else an octave higher, while one fits: an echo
 * on a sounding pitch would only strike it again), and fades from 3/4 of the note's velocity to half of it at the
 * last echo: heard over the notes it shimmers on (QA 40.02 #33) */
static void shimmer(uint8_t dest, uint8_t note, uint8_t vel, uint32_t t0, uint8_t n)
{
    if (!n || !C->shimmer_ms) return;
    int heights = n <= 2 ? 1 : n <= 4 ? 2 : 3;
    uint32_t iv = C->shimmer_ms, len = iv / 2 > 20 ? iv / 2 : 20;
    for (int k = 1; k <= n; k++) {
        int h = (k - 1) % heights, p = h == 0 ? note + 12 : h == 1 ? scale_steps(note + 12, 4) : note + 24;
        while (p <= 127 && snd_find(dest_ch(dest), (uint8_t)p)) p += 12;
        int v = vel / 2 + (n > 1 ? vel / 4 * (n - k) / (n - 1) : vel / 4);
        if (p <= 127) schedule_pair(t0 + iv * (uint32_t)k, len, dest, (uint8_t)p, (uint8_t)(v < 1 ? 1 : v));
    }
}
/* what follows a note of track trk sounding from t0: the ratchet (the wheel's at least, on its track), the echo and
 * the shimmer of a source's main note */
static void generated(uint8_t trk, uint8_t dest, uint8_t note, uint8_t vel, uint32_t t0, bool main)
{
    bool w = on_wheel(trk);
    const fx_params_t *p = P(trk);
    uint8_t ratchet = w && C->wheel.ratchet > p->ratchet ? C->wheel.ratchet : p->ratchet;
    repeats(dest, note, vel, t0, ratchet, main ? p->echo : 0);
    if (w && main) shimmer(dest, note, vel, t0, C->wheel.shimmer);
}

/* a semitone apart (or a major seventh, folded)? */
static bool semi(int a, int b) { int d = ((a - b) % 12 + 12) % 12; return d == 1 || d == 11; }
/* is a layer note c over note n (source x) not wanted: already sounding (or about to) on the channel from another
 * source, or rubbing against the chord: a semitone from a note there or in out[0..k) that n itself does not rub */
static bool clashes(const src_t *x, int c, int n, const uint8_t *out, int k)
{
    for (int i = 0; i < k; i++) if (semi(out[i], c) && !semi(out[i], n)) return true;
    for (int s = 0; s < NSRC; s++) {
        const src_t *y = &src[s];
        if (y == x || !y->used || dest_ch(y->dest) != dest_ch(x->dest)) continue;   /* (a channel sounds as one) */
        for (int o = 0; o < y->n; o++) if (y->out[o] == c || (semi(y->out[o], c) && !semi(y->out[o], n))) return true;
    }
    return false;
}
/* a loop note under the wheel's voicing (RISE, SPREAD): voiced with the loop notes sounding on its track as the chord */
static int loop_voiced(const src_t *x)
{
    uint8_t chord[16]; int k = 0;
    for (int s = 0; s < NSRC && k < 16; s++) {
        if (!src[s].used || src[s].from != FXS_LOOP || src[s].trk != x->trk) continue;
        bool dup = false;
        for (int i = 0; i < k; i++) dup |= chord[i] == src[s].note;
        if (!dup) chord[k++] = src[s].note;
    }
    return wfx_map(chord, k, C->wheel.rise, C->wheel.spread, x->note);
}

/* the output notes of a source under the settings now: its note (on the loop: the wheel's voicing, scale shift; drift),
 * the shadow, the octaver, the wheel's bloom layers. The drift walk is drawn once per source and again only when the
 * drift setting changes. */
static int outputs_of(src_t *x, uint8_t *out)
{
    int n = x->note, k = 0;
    bool w = on_wheel(x->trk);
    const fx_params_t *p = P(x->trk);
    if (x->from == FXS_LOOP && w && (C->wheel.rise || C->wheel.spread)) n = loop_voiced(x);
    if (x->from == FXS_LOOP) n = scale_steps(n, p->shift);
    if (x->drift_at != p->drift) {                    /* triangular random walk within +-drift scale steps */
        int a = (int)(rnd() % (p->drift + 1)), b = (int)(rnd() % (p->drift + 1));
        x->drift = (int8_t)(a - b); x->drift_at = p->drift;
    }
    n = scale_steps(n, x->drift);
    out[k++] = (uint8_t)n;
    switch (p->harmony) {                             /* shadow voices, in the scale */
    case HARM_3RD:    out[k++] = (uint8_t)scale_steps(n, 2); break;
    case HARM_4TH:    out[k++] = (uint8_t)scale_steps(n, 3); break;
    case HARM_5TH:    out[k++] = (uint8_t)scale_steps(n, 4); break;
    case HARM_6TH:    out[k++] = (uint8_t)scale_steps(n, 5); break;
    case HARM_3RD_DN: out[k++] = (uint8_t)scale_steps(n, -2); break;
    case HARM_4TH_DN: out[k++] = (uint8_t)scale_steps(n, -3); break;
    case HARM_TRIAD:  out[k++] = (uint8_t)scale_steps(n, 2); out[k++] = (uint8_t)scale_steps(n, 4); break;
    default: break;
    }
    switch (p->octaver) {
    case OCT_UP1:   out[k++] = (uint8_t)clampn(n + 12); break;
    case OCT_DOWN1: out[k++] = (uint8_t)clampn(n - 12); break;
    case OCT_UP2:   out[k++] = (uint8_t)clampn(n + 24); break;
    case OCT_DOWN2: out[k++] = (uint8_t)clampn(n - 24); break;
    case OCT_BOTH:  out[k++] = (uint8_t)clampn(n + 12); out[k++] = (uint8_t)clampn(n - 12); break;
    default: break;
    }
    if (w && C->wheel.bloom) {                        /* BLOOM: octave, fifth above it, ninth; in key, never rubbing */
        int layer[3] = { n + 12, scale_steps(n + 12, 4), scale_steps(n + 12, 1) };
        for (int l = 0; l < 3 && l < C->wheel.bloom && k < NOUT; l++) {
            int c = layer[l];
            bool skip = c > 127 || clashes(x, c, n, out, k);
            for (int i = 0; i < k && !skip; i++) skip = out[i] == c;
            if (!skip) out[k++] = (uint8_t)c;
        }
    }
    return k;
}
static void outputs(src_t *x) { x->n = (uint8_t)outputs_of(x, x->out); }

static uint8_t out_vel(int s, int o) { return (uint8_t)(src[s].vel - (o ? src[s].vel / 5 : 0)); }

static void start_output(int s, int o, uint32_t t, uint32_t now)
{
    src_t *x = &src[s];
    if ((int32_t)(t - now) <= 0) {
        if (!out_on(x->dest, x->out[o], out_vel(s, o), !x->join, now)) return;
        x->fired |= (uint8_t)(1u << o);
        generated(x->trk, x->dest, x->out[o], out_vel(s, o), now, o == 0);
    } else schedule(t, x->dest, x->out[o], out_vel(s, o), s, o);
}

/* ---- strum groups: the sources of one chord; their outputs are made when the chord is complete ---- */
static bool grouping, roll_down;
static uint8_t strum_down;                            /* per track (bit): its last stroke went down */
static uint8_t grp[FX_GROUP], ngrp;

void fx_init(fx_cfg_t *cfg)
{
    C = cfg; memset(src, 0, sizeof src); memset(q, 0, sizeof q); memset(snd, 0, sizeof snd);
    memset(&C->wheel, 0, sizeof C->wheel); C->wheel.trk = FX_NO_WHEEL;
    grouping = false; ngrp = 0;
}

void fx_note(uint8_t trk, uint8_t dest, uint8_t note, uint8_t vel, uint32_t now, uint8_t from)
{
    if (!vel) {                                       /* release whatever this source (of this kind) produced */
        for (int s = 0; s < NSRC; s++) if (src[s].used && src[s].trk == trk && src[s].dest == dest && src[s].note == note &&
                                            src[s].from == from) {
            for (int o = 0; o < src[s].n; o++) {
                if ((src[s].fired >> o & 1) && !(src[s].gated >> o & 1)) out_off(dest, src[s].out[o]);
                else if (!(src[s].fired >> o & 1))
                    for (int i = 0; i < NQ; i++) if (q[i].used && q[i].s == s && q[i].o == o) q[i].used = false;
            }
            src[s].used = false;
            /* still waiting for its chord: out of it, or a note struck again in the same chord (the loop's retrigger
             * at its boundary: off, then on) would take this slot and start twice */
            for (int i = 0; i < ngrp; i++) if (grp[i] == s) { grp[i] = grp[--ngrp]; break; }
            break;
        }
        return;
    }
    bool join = from & FXS_JOIN;
    from &= (uint8_t)~FXS_JOIN;
    int s = -1;
    for (int i = 0; i < NSRC; i++) if (!src[i].used) { s = i; break; }
    if (s < 0) return;                                /* table full: skip the note rather than risk a stuck one */
    src_t *x = &src[s];
    memset(x, 0, sizeof *x); x->used = true; x->join = join; x->trk = trk; x->dest = dest; x->note = note; x->vel = vel;
    x->from = from;
    const fx_params_t *p = P(trk);
    if (from != FXS_LIVE) {                           /* density + euclidean filter: loop and arp only */
        if (p->thin && rnd() % 100 < p->thin) return;                       /* source kept: its off is swallowed */
        if (p->euclid && !arp_euclid_hit(EUC_K[p->euclid], EUC_N[p->euclid], C->step16)) return;
    }
    if (p->accent && from != FXS_LIVE) {             /* generated accent: beat strong, 8ths normal, 16ths ghost */
        int st = C->step16 & 3, v = x->vel;
        v = st == 0 ? v + 24 : st == 2 ? v : v * 3 / 5;
        x->vel = (uint8_t)(v < 1 ? 1 : v > 127 ? 127 : v);
    }
    if (grouping && !join && ngrp < FX_GROUP) { grp[ngrp++] = (uint8_t)s; return; }   /* made with its chord */
    outputs(x);
    for (int o = 0; o < x->n; o++) start_output(s, o, now, now);
}

void fx_group_begin(void) { grouping = true; ngrp = 0; }

/* the chord complete: its outputs made (each knowing the others), ordered by pitch and started, strummed per track:
 * the wheel's roll on its track (rising, or alternating strokes), the track's strum setting on the others */
#define CHORD_OUTS 32
void fx_group_end(uint32_t now)
{
    grouping = false;
    uint8_t ls[CHORD_OUTS], lo[CHORD_OUTS], cnt[FX_TRACKS] = { 0 }, at[FX_TRACKS] = { 0 }; int n = 0;
    for (int i = 0; i < ngrp; i++) if (src[grp[i]].used) outputs(&src[grp[i]]);   /* twice: each sees all the others */
    for (int i = 0; i < ngrp; i++) {
        src_t *x = &src[grp[i]];
        if (!x->used) continue;                       /* released before its chord was complete */
        outputs(x);
        for (int o = 0; o < x->n; o++) {
            if (n == CHORD_OUTS) { start_output(grp[i], o, now, now); continue; }
            ls[n] = grp[i]; lo[n] = (uint8_t)o; cnt[x->trk % FX_TRACKS]++; n++;
        }
    }
    ngrp = 0;
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && src[ls[j - 1]].out[lo[j - 1]] > src[ls[j]].out[lo[j]]; j--) {
        uint8_t ts = ls[j], to = lo[j]; ls[j] = ls[j - 1]; lo[j] = lo[j - 1]; ls[j - 1] = ts; lo[j - 1] = to;
    }
    for (int t = 0; t < FX_TRACKS; t++) {             /* each track's stroke: the wheel's roll, else its strum */
        if (cnt[t] < 2) continue;
        if (on_wheel((uint8_t)t) && C->wheel.roll_ms) roll_down = C->wheel.roll_alt && !roll_down;
        else if (P((uint8_t)t)->strum_ms) strum_down ^= (uint8_t)(1u << t);
    }
    for (int i = 0; i < n; i++) {
        uint8_t t = src[ls[i]].trk % FX_TRACKS, k = at[t]++;
        bool roll = on_wheel(t) && C->wheel.roll_ms, down = roll ? roll_down : strum_down >> t & 1;
        uint32_t step = roll ? C->wheel.roll_ms : P(t)->strum_ms;
        start_output(ls[i], lo[i], now + (uint32_t)(down ? cnt[t] - 1 - k : k) * step, now);
    }
}

/* BLOOM at the top: now and then on a sixteenth a soft sparkle, an octave or two over a note the wheel's channel plays */
static void sparkle(uint32_t now)
{
    if (C->wheel.bloom < WFX_BLOOM_STEPS || rnd() % 3) return;
    int cand = 0;
    for (int s = 0; s < NSRC; s++) cand += src[s].used && on_wheel(src[s].trk) && (src[s].fired & 1);
    if (!cand) return;
    int pick = (int)(rnd() % (uint32_t)cand);
    for (int s = 0; s < NSRC; s++) {
        if (!src[s].used || !on_wheel(src[s].trk) || !(src[s].fired & 1) || pick--) continue;
        int p = src[s].out[0] + 12 * (1 + (int)(rnd() % 2)), v = src[s].vel * 2 / 5;
        while (p > 127) p -= 12;
        if (snd_find(dest_ch(src[s].dest), (uint8_t)p)) return;   /* sounding already: no sparkle this time */
        uint32_t len = C->shimmer_ms / 2 > 20 ? C->shimmer_ms / 2 : 20;
        schedule_pair(now, len, src[s].dest, (uint8_t)p, (uint8_t)(v < 1 ? 1 : v));
        return;
    }
}

static bool gate_open(uint8_t trk, uint8_t step)  /* the track's trance gate on this sixteenth */
{
    uint8_t g = P(trk)->gate;
    return (GATE_PAT[g < GATE_PATTERNS ? g : 0] >> (step & 15)) & 1;
}

void fx_step16(uint8_t step, uint32_t now)
{
    sparkle(now);
    C->step16 = step & 15;
    for (int s = 0; s < NSRC; s++) {
        src_t *x = &src[s];
        if (!x->used) continue;
        bool open = gate_open(x->trk, step);
        for (int o = 0; o < x->n; o++) {
            if (!(x->fired >> o & 1)) continue;
            bool gated = x->gated >> o & 1;
            if (!open && !gated) { out_off(x->dest, x->out[o]); x->gated |= (uint8_t)(1u << o); }
            else if (open && gated && out_on(x->dest, x->out[o], out_vel(s, o), true, now)) x->gated &= (uint8_t)~(1u << o);
        }
    }
}

/* a source's outputs moved to the settings now: the outputs that leave stop, the ones that enter start (with the
 * trance gate where it is), the ones that stay are not struck again; outputs still waiting (strum) start now */
static void refresh(int s, uint32_t now)
{
    src_t *x = &src[s];
    uint8_t nw[NOUT], fired = 0, gated = 0, keep = 0;
    int k = outputs_of(x, nw);
    bool open = gate_open(x->trk, C->step16);
    for (int i = 0; i < NQ; i++) if (q[i].used && q[i].s == s) q[i].used = false;
    for (int o = 0; o < x->n; o++) {                  /* each sounding output: kept if the new set has it */
        if (!(x->fired >> o & 1)) continue;
        int j = -1;
        for (int t = 0; t < k && j < 0; t++) if (!(keep >> t & 1) && nw[t] == x->out[o]) j = t;
        if (j >= 0) { keep |= (uint8_t)(1u << j); fired |= (uint8_t)(1u << j); gated |= (uint8_t)((x->gated >> o & 1) << j); }
        else if (!(x->gated >> o & 1)) out_off(x->dest, x->out[o]);
    }
    memcpy(x->out, nw, (size_t)k); x->n = (uint8_t)k;
    x->fired = fired; x->gated = gated;
    for (int o = 0; o < k; o++) {
        if (keep >> o & 1) continue;
        if (!open) { x->fired |= (uint8_t)(1u << o); x->gated |= (uint8_t)(1u << o); }   /* sounds when the gate opens */
        else if (out_on(x->dest, x->out[o], out_vel(s, o), false, now)) x->fired |= (uint8_t)(1u << o);
    }
}

/* the settings the outputs are made of, as last applied: the key and the wheel's, and each track's own */
static struct { theory_cfg_t th; uint8_t wheel_trk, bloom, rise, spread; } applied;
static struct { uint8_t harmony, octaver, drift; int8_t shift; } applied_trk[FX_TRACKS];

static void refresh_moved(uint32_t now)              /* settings changed: what sounds moves to them */
{
    bool all = memcmp(&applied.th, C->theory, sizeof applied.th) || applied.wheel_trk != C->wheel.trk ||
               applied.bloom != C->wheel.bloom || applied.rise != C->wheel.rise || applied.spread != C->wheel.spread;
    uint8_t moved = 0;                                /* tracks whose own settings changed */
    for (int t = 0; t < FX_TRACKS; t++) {
        const fx_params_t *p = P((uint8_t)t);
        if (applied_trk[t].harmony == p->harmony && applied_trk[t].octaver == p->octaver &&
            applied_trk[t].drift == p->drift && applied_trk[t].shift == p->shift) continue;
        applied_trk[t].harmony = p->harmony; applied_trk[t].octaver = p->octaver;
        applied_trk[t].drift = p->drift; applied_trk[t].shift = p->shift;
        moved |= (uint8_t)(1u << t);
    }
    if (all) {
        memcpy(&applied.th, C->theory, sizeof applied.th); applied.wheel_trk = C->wheel.trk;
        applied.bloom = C->wheel.bloom; applied.rise = C->wheel.rise; applied.spread = C->wheel.spread;
    }
    if (all || moved) for (int s = 0; s < NSRC; s++) if (src[s].used && src[s].n && (all || (moved >> src[s].trk & 1))) refresh(s, now);
}

void fx_poll(uint32_t now)
{
    if (C->theory) refresh_moved(now);
    for (int i = 0; i < NQ; i++) {
        if (!q[i].used || (int32_t)(now - q[i].t) < 0) continue;
        qev_t e = q[i]; q[i].used = false;
        if (e.vel == 0) { out_off(e.dest, e.note); continue; }
        if (e.s >= 0) {
            src_t *x = &src[(int)e.s];
            if (!x->used || !out_on(e.dest, e.note, e.vel, !x->join, now)) continue;
            x->fired |= (uint8_t)(1u << e.o);
            generated(x->trk, e.dest, e.note, e.vel, now, e.o == 0);
        } else out_on(e.dest, e.note, e.vel, true, now);
    }
}

void fx_pulse(uint32_t now)
{
    if (!C->wheel.ratchet && !C->wheel.shimmer) return;
    for (int s = 0; s < NSRC; s++) {
        const src_t *x = &src[s];
        if (!x->used || x->from != FXS_LIVE || !on_wheel(x->trk)) continue;
        for (int o = 0; o < x->n; o++) {
            if (!(x->fired >> o & 1) || (x->gated >> o & 1)) continue;
            repeats(x->dest, x->out[o], out_vel(s, o), now, C->wheel.ratchet, 0);
            if (o == 0) shimmer(x->dest, x->out[o], out_vel(s, o), now, C->wheel.shimmer);
        }
    }
}

bool fx_scheduled(void) { for (int i = 0; i < NQ; i++) if (q[i].used) return true; return false; }

void fx_panic(void)
{
    memset(q, 0, sizeof q); memset(src, 0, sizeof src);
    for (int i = 0; i < FX_SOUNDING; i++) if (snd[i].cnt) { snd[i].cnt = 1; out_off(dest_make(snd[i].ch, snd[i].outs), snd[i].note); }
    grouping = false; ngrp = 0;
}

#define FX_RAM (sizeof src + sizeof applied + sizeof applied_trk + sizeof q + sizeof snd + sizeof grp + sizeof ngrp + \
                sizeof grouping + sizeof strum_down + sizeof roll_down + sizeof C + sizeof rng)
_Static_assert(FX_RAM <= CORE_RAM_FX, "fx state exceeds its RAM share");
size_t fx_ram_bytes(void) { return FX_RAM; }
