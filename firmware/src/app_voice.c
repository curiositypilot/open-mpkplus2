/* OPEN MPK4: the player's voices. What sounds from the keys and pads is a function of what is held and of the state
 * now: the notes each held key or pad plays under the current key, scale, style, scale chords, voicing and octaves
 * (app.c's voice_notes), voiced by the mod wheel (RISE, SPREAD), then shaped by fx.c (octaver, shadow, drift, which
 * fx.c keeps current itself). voices_sync() recomputes that for every held voice and moves only the difference: a
 * note-off for each note that leaves, a note-on at the press's velocity for each that enters, nothing for the notes
 * that stay. It runs when a voice starts or stops and every millisecond something is held, so any change (a knob, the
 * menu, the encoder, the wheel) is heard at once on what is held, without a list of what can change.
 *
 * A live voice latched (LATCH on, the arp off) sounds on after its release, as if still held, until a fresh gesture
 * replaces the latched set or LATCH goes off (app.c).
 * Voices that feed the arp (held, or latched after release) move the arp's held notes the same way (arp_retune); the
 * arp's own notes are voiced against its held chord and tracked here so their note-offs end what they started as.
 * The looper records what was played (voice_t.rec), never this. */
#include "app_int.h"
#include "board.h"
#include <string.h>

#define VOICES     (N_KEYS + N_PADS)
#define CHORD_MAX  16                /* notes a voicing takes (wfx_voice) */
#define ARP_MAPPED 32                /* arp notes sounding at once */

static uint8_t rise, spread;         /* the mod wheel's voicing in effect */
static uint32_t synced_ms;
static struct { bool used; uint8_t trk, dest, note, sent, vel; } amap[ARP_MAPPED];   /* arp notes sounding: played, sent */

static voice_t *voice_at(int i) { return i < N_KEYS ? &A.kv[i] : &A.pv[i - N_KEYS]; }
static bool live(const voice_t *v) { return (v->held || v->latched) && !v->to_arp; }   /* sounding from keys / pads */
static bool feeds_arp(const voice_t *v) { return v->to_arp && (v->held || v->latched); }

/* ------------------------------------------------------------------ voicing (RISE, SPREAD)
 * A chord pad is voiced as its chord. Notes played one per key (or note pad) are voiced together, as the chord the
 * hands hold: a single key is a chord of one, which RISE lifts an octave a step (while it fits) and SPREAD leaves. */
static int held_singles(uint8_t *c)          /* the chord of the single notes held: distinct, at most CHORD_MAX */
{
    int n = 0;
    for (int i = 0; i < VOICES && n < CHORD_MAX; i++) {
        const voice_t *v = voice_at(i);
        if (!live(v) || v->n != 1) continue;
        bool dup = false;
        for (int j = 0; j < n; j++) dup |= c[j] == v->notes[0];
        if (!dup) c[n++] = v->notes[0];
    }
    return n;
}
static void voicing(const voice_t *v, const uint8_t *singles, int ns, uint8_t *want)   /* what v's notes sound as */
{
    if (v->n == 1) { want[0] = (uint8_t)wfx_map(singles, ns, rise, spread, v->notes[0]); return; }
    int8_t sh[8];
    wfx_voice(v->notes, v->n, rise, spread, sh);
    for (int i = 0; i < v->n; i++) want[i] = (uint8_t)(v->notes[i] + sh[i]);
}
static uint8_t arp_voiced(uint8_t n) { return (uint8_t)wfx_map(ARP.held, ARP.nheld, rise, spread, n); }

static int take(uint8_t *set, int n, uint8_t x)   /* remove one x from the multiset: its new size, -1 = not there */
{
    for (int i = 0; i < n; i++) if (set[i] == x) { set[i] = set[n - 1]; return n - 1; }
    return -1;
}

/* ------------------------------------------------------------------ the sync
 * The notes that enter start first, then the ones that leave stop: a pitch that moves from one voice to another (or
 * one arp note to another) under a new setting goes on sounding, not struck again. A voice just pressed strikes its
 * notes (as one chord, strummed); a voice re-voiced carries on (FXS_JOIN). */
void voices_sync(void)
{
    uint8_t singles[CHORD_MAX], want[8], gone[ARP_MAPPED];
    wheel_voicing(&rise, &spread);
    synced_ms = g_ms;
    for (int i = 0; i < VOICES; i++) {                /* what each voice plays now; the arp's held notes follow */
        voice_t *v = voice_at(i);
        if (v->latched && v->to_arp && !ARP.nheld) v->latched = false;     /* the arp let go of its latch */
        if (!live(v) && !feeds_arp(v)) continue;
        uint8_t now[8]; int n = voice_notes(i, now);
        if (n == v->n && !memcmp(now, v->notes, (size_t)n)) continue;
        if (v->to_arp) arp_retune(&ARP, v->notes, v->n, now, n, v->vel);
        memcpy(v->notes, now, (size_t)n); v->n = (uint8_t)n;
    }
    int ns = held_singles(singles);
    fx_group_begin();                                 /* first what enters ... */
    for (int i = 0; i < VOICES; i++) {
        voice_t *v = voice_at(i);
        if (!live(v)) continue;
        voicing(v, singles, ns, want);
        int nw = v->n;
        for (int j = 0; j < v->nsent; j++) { int r = take(want, nw, v->sent[j]); if (r >= 0) nw = r; }
        uint8_t from = v->nsent ? FXS_LIVE | FXS_JOIN : FXS_LIVE;   /* nothing sent yet: just pressed */
        for (int j = 0; j < nw; j++) fx_note(v->trk, v->dest, want[j], v->vel, g_ms, from);
    }
    for (int k = 0; k < ARP_MAPPED; k++) {
        gone[k] = amap[k].sent;
        if (!amap[k].used || amap[k].sent == arp_voiced(amap[k].note)) continue;
        amap[k].sent = arp_voiced(amap[k].note);
        fx_note(amap[k].trk, amap[k].dest, amap[k].sent, amap[k].vel, g_ms, FXS_ARP | FXS_JOIN);
    }
    fx_group_end(g_ms);
    for (int i = 0; i < VOICES; i++) {                /* ... then what leaves; each voice sends what it wants now */
        voice_t *v = voice_at(i);
        if (!live(v)) continue;
        voicing(v, singles, ns, want);
        int nw = v->n;
        for (int j = 0; j < v->nsent; j++) {
            int r = take(want, nw, v->sent[j]);
            if (r < 0) fx_note(v->trk, v->dest, v->sent[j], 0, g_ms, FXS_LIVE); else nw = r;
        }
        voicing(v, singles, ns, v->sent); v->nsent = v->n;
    }
    for (int k = 0; k < ARP_MAPPED; k++) if (amap[k].used && gone[k] != amap[k].sent) fx_note(amap[k].trk, amap[k].dest, gone[k], 0, g_ms, FXS_ARP);
}

void voices_poll(void)
{
    if (g_ms == synced_ms) return;
    bool any = false;
    for (int i = 0; i < VOICES && !any; i++) any = live(voice_at(i)) || feeds_arp(voice_at(i));
    for (int k = 0; k < ARP_MAPPED && !any; k++) any = amap[k].used;
    if (any) voices_sync();
}

/* ------------------------------------------------------------------ voices starting and stopping (app.c) */
void voice_sound(voice_t *v)
{
    v->nsent = 0;
    voices_sync();                                    /* it sounds; the chord the keys hold may have changed too */
}

void voice_silence(voice_t *v)
{
    for (int k = 0; k < v->nsent; k++) fx_note(v->trk, v->dest, v->sent[k], 0, g_ms, FXS_LIVE);
    v->nsent = 0;
    voices_sync();
}

void voice_restrike(const voice_t *v)
{
    if (!live(v)) return;
    for (int k = 0; k < v->nsent; k++) fx_note(v->trk, v->dest, v->sent[k], 0, g_ms, FXS_LIVE);
    fx_group_begin();
    for (int k = 0; k < v->nsent; k++) fx_note(v->trk, v->dest, v->sent[k], v->vel, g_ms, FXS_LIVE);
    fx_group_end(g_ms);
}

void voices_restrike(uint8_t dest) { for (int i = 0; i < VOICES; i++) if (voice_at(i)->dest == dest) voice_restrike(voice_at(i)); }

void voices_new_gesture(void)                         /* the arp replaces its latched chord: those voices let go */
{
    for (int i = 0; i < VOICES; i++) if (voice_at(i)->to_arp) voice_at(i)->latched = false;
}

/* the chord RISE / SPREAD voice: a held chord pad's, else the single notes held */
int voices_chord(uint8_t *c)
{
    for (int p = 0; p < N_PADS; p++) if (live(&A.pv[p]) && A.pv[p].n > 1) { memcpy(c, A.pv[p].notes, A.pv[p].n); return A.pv[p].n; }
    return held_singles(c);
}

/* ------------------------------------------------------------------ the arp's notes */
void voice_arp_note(uint8_t trk, uint8_t dest, uint8_t n, uint8_t v)
{
    wheel_voicing(&rise, &spread);
    int k = -1;
    for (int i = 0; i < ARP_MAPPED && k < 0; i++) if (amap[i].used && amap[i].trk == trk && amap[i].dest == dest && amap[i].note == n) k = i;
    if (k >= 0) { amap[k].used = false; fx_note(trk, dest, amap[k].sent, 0, g_ms, FXS_ARP); }   /* ends what it started as */
    else if (!v) fx_note(trk, dest, n, 0, g_ms, FXS_ARP);
    if (!v) return;
    for (k = 0; k < ARP_MAPPED && amap[k].used; k++) {}
    uint8_t s = n;                                    /* table full: unvoiced rather than unreleasable */
    if (k < ARP_MAPPED) { s = arp_voiced(n); amap[k].used = true; amap[k].trk = trk; amap[k].dest = dest; amap[k].note = n; amap[k].sent = s; amap[k].vel = v; }
    fx_note(trk, dest, s, v, g_ms, FXS_ARP);
}
