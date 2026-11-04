/* OPEN MPK4 — multi-track overdub looper (see looper.h). */
#include "looper.h"
#include "arp.h"
#include <string.h>

_Static_assert(sizeof(loop_ev_t) == 8, "event layout");
_Static_assert(sizeof(looper_t) <= CORE_RAM_LOOPER, "looper exceeds its RAM share");
_Static_assert(LOOP_MAX_EVENTS < 65535 && LOOP_MAX_LEN <= 65535, "16-bit counts and positions");
_Static_assert(LOOP_UNDO_DEPTH * 2 < 255, "take ids are 1..255");

#define BEND_LANE 128

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static uint32_t rnd(looper_t *l) { uint32_t r = l->rng; r ^= r << 13; r ^= r >> 17; r ^= r << 5; return l->rng = r; }
static uint16_t wrap_pos(int p, uint16_t len) { p %= len; if (p < 0) p += len; return (uint16_t)p; }

/* ------------------------------------------------------------------ tracks and time */
uint16_t looper_track_len(const looper_t *l, uint8_t t) { return (uint16_t)(l->trk[t].steps * l->step); }

bool looper_track_audible(const looper_t *l, uint8_t t)
{
    bool any_solo = false;
    for (int i = 0; i < LOOP_TRACKS; i++) any_solo |= l->trk[i].solo;
    return !l->trk[t].mute && (!any_solo || l->trk[t].solo);
}

uint8_t looper_dest(const looper_t *l, uint8_t t) { return dest_make(l->trk[t].ch, l->trk[t].outs); }

/* Swing as a time warp over each pair of steps: the first step stretches to `swing` % of the pair, the second shrinks.
 * It is monotonic, so note order (and every note's on-before-off) survives. A trailing half pair stays straight. */
static uint32_t swing_mid(const looper_t *l, uint8_t t) { return l->step + l->step * (uint32_t)(l->trk[t].swing - 50) / 50; }
static bool swung(const looper_t *l, uint8_t t, uint32_t base) { return l->trk[t].swing > 50 && base + 2u * l->step <= looper_track_len(l, t); }
static uint32_t warp(const looper_t *l, uint8_t t, uint32_t p)          /* straight -> heard */
{
    uint32_t s = l->step, pair = 2 * s, base = p / pair * pair, off = p - base;
    if (!swung(l, t, base)) return p;
    uint32_t mid = swing_mid(l, t);
    return off < s ? base + off * mid / s : base + mid + (off - s) * (pair - mid) / s;
}
static uint32_t unwarp(const looper_t *l, uint8_t t, uint32_t p)        /* heard -> straight (recording) */
{
    uint32_t s = l->step, pair = 2 * s, base = p / pair * pair, off = p - base;
    if (!swung(l, t, base)) return p;
    uint32_t mid = swing_mid(l, t);
    return off < mid ? base + off * s / mid : base + s + (off - mid) * s / (pair - mid);
}

/* ------------------------------------------------------------------ takes */
static bool applied(const looper_t *l, uint8_t id) { return id == 0 || (l->applied[id >> 3] >> (id & 7) & 1); }
static void set_applied(looper_t *l, uint8_t id, bool on)
{
    if (on) l->applied[id >> 3] |= (uint8_t)(1u << (id & 7)); else l->applied[id >> 3] &= (uint8_t)~(1u << (id & 7));
}
bool looper_visible(const looper_t *l, const loop_ev_t *e) { return applied(l, e->born) && !(e->dead && applied(l, e->dead)); }

/* drop the events `gone` picks, keeping order */
static void compact(looper_t *l, bool (*gone)(const loop_ev_t *e, uint8_t id), uint8_t id)
{
    int k = 0;
    for (int i = 0; i < l->n; i++) if (!gone(&l->ev[i], id)) l->ev[k++] = l->ev[i];
    if (k != l->n) l->full = false;
    l->n = (uint16_t)k;
}
static bool is_garbage(const loop_ev_t *e, uint8_t id) { (void)id; return e->born && e->born == e->dead; }   /* written and erased by one take */
static bool born_in(const loop_ev_t *e, uint8_t id) { return e->born == id; }
static bool erased_by(const loop_ev_t *e, uint8_t id) { return e->dead == id; }

static bool take_used(const looper_t *l, uint8_t id)
{
    for (int i = 0; i < l->n; i++) if (l->ev[i].born == id || l->ev[i].dead == id) return true;
    return false;
}
static void drop_redo(looper_t *l)                   /* a new take: what was undone is gone for good */
{
    for (int r = 0; r < l->nredo; r++) {
        uint8_t id = l->redo[r];
        compact(l, born_in, id);
        for (int i = 0; i < l->n; i++) if (l->ev[i].dead == id) l->ev[i].dead = 0;
    }
    l->nredo = 0;
}
static bool commit_oldest(looper_t *l)               /* the oldest take can't be undone any more: free what it erased */
{
    if (!l->nundo || l->undo[0] == l->cur) return false;
    uint8_t id = l->undo[0];
    compact(l, erased_by, id);
    for (int i = 0; i < l->n; i++) if (l->ev[i].born == id) l->ev[i].born = 0;
    memmove(l->undo, l->undo + 1, --l->nundo);
    set_applied(l, id, false);
    return true;
}
static void make_room(looper_t *l)                   /* pool full: reclaim garbage, then commit old takes */
{
    compact(l, is_garbage, 0);
    while (l->n >= LOOP_MAX_EVENTS && commit_oldest(l)) {}
}
static void pop_empty_takes(looper_t *l)             /* a pass that recorded nothing is not worth an undo */
{
    while (l->nundo && !take_used(l, l->undo[l->nundo - 1])) {
        set_applied(l, l->undo[--l->nundo], false);
        l->cur = l->nundo ? l->undo[l->nundo - 1] : 0; l->cur_key = 0;
    }
}
static uint8_t new_id(const looper_t *l)
{
    for (int id = 1; id < 256; id++) {
        bool used = false;
        for (int i = 0; i < l->nundo; i++) used |= l->undo[i] == id;
        for (int i = 0; i < l->nredo; i++) used |= l->redo[i] == id;
        if (!used) return (uint8_t)id;
    }
    return 0;   /* unreachable: at most LOOP_UNDO_DEPTH ids are in use */
}
static void new_take(looper_t *l, uint32_t key)
{
    drop_redo(l);
    pop_empty_takes(l);
    compact(l, is_garbage, 0);
    if (l->nundo == LOOP_UNDO_DEPTH) commit_oldest(l);
    uint8_t id = new_id(l);
    l->undo[l->nundo++] = id; set_applied(l, id, true);
    l->cur = id; l->cur_key = key;
    memset(l->touched, 0, sizeof l->touched);
}
void looper_take_begin(looper_t *l, uint32_t key)
{
    if (l->recording || l->rec_auto) return;          /* edits during a recording pass belong to it */
    if (key && key == l->cur_key && l->nundo && l->undo[l->nundo - 1] == l->cur) return;
    new_take(l, key);
}
bool looper_can_undo(const looper_t *l)
{
    for (int i = 0; i < l->nundo; i++) if (take_used(l, l->undo[i])) return true;
    return false;
}
bool looper_can_redo(const looper_t *l) { return l->nredo > 0; }

bool looper_insert_ev(looper_t *l, loop_ev_t e)
{
    if (l->n >= LOOP_MAX_EVENTS) { l->full = true; return false; }
    e.born = l->cur; e.dead = 0;
    l->ev[l->n++] = e; l->edits++;
    return true;
}
bool looper_insert(looper_t *l, uint8_t trk, uint16_t pos, uint8_t note, uint8_t vel)
{
    return looper_insert_ev(l, (loop_ev_t){ .pos = (uint16_t)(pos % looper_track_len(l, trk)), .d1 = note, .d2 = vel,
                                            .meta = ev_meta(trk, LOOP_EV_NOTE, 1), .prob = ev_prob(100, false) });
}
static bool record_ev(looper_t *l, loop_ev_t e)      /* live recording may reclaim room (nothing is iterating the pool) */
{
    if (l->n >= LOOP_MAX_EVENTS) make_room(l);
    return looper_insert_ev(l, e);
}

/* ------------------------------------------------------------------ sounding notes */
static void send(looper_t *l, uint8_t kind, uint8_t t, uint8_t d1, uint8_t d2)
{
    loop_msg_t m = { kind, t, looper_dest(l, t), d1, d2 };
    l->out(&m, l->ctx);
}
static bool snd_on(looper_t *l, uint8_t t, uint8_t note)
{
    for (int i = 0; i < l->nsnd; i++) if (l->snd[i].note == note && l->snd[i].trk == t) return true;
    if (l->nsnd >= LOOP_MAX_SOUNDING) return false;
    l->snd[l->nsnd].trk = t; l->snd[l->nsnd].note = note; l->nsnd++;
    return true;
}
static bool snd_off(looper_t *l, uint8_t t, uint8_t note)
{
    for (int i = 0; i < l->nsnd; i++) if (l->snd[i].note == note && l->snd[i].trk == t) {
        l->snd[i] = l->snd[--l->nsnd]; return true; }
    return false;
}
static void rat_drop(looper_t *l, int t, int note)  /* -1 = any */
{
    for (int i = 0; i < l->nrat; ) {
        if ((t < 0 || l->rat[i].trk == t) && (note < 0 || l->rat[i].note == note)) l->rat[i] = l->rat[--l->nrat];
        else i++;
    }
}
static void release_where(looper_t *l, int t, int note)    /* -1 = any */
{
    for (int i = 0; i < l->nsnd; ) {
        if ((t < 0 || l->snd[i].trk == t) && (note < 0 || l->snd[i].note == note)) {
            send(l, LOOP_EV_NOTE, l->snd[i].trk, l->snd[i].note, 0);
            l->snd[i] = l->snd[--l->nsnd];
        } else i++;
    }
    rat_drop(l, t, note);
}
static void release_inaudible(looper_t *l)
{
    for (uint8_t t = 0; t < LOOP_TRACKS; t++) if (!looper_track_audible(l, t)) release_where(l, t, -1);
}
static void drop_held(looper_t *l, int t, int note)   /* -1 = any */
{
    for (int i = 0; i < l->nheld; ) {
        if ((t < 0 || l->held[i].trk == t) && (note < 0 || l->held[i].note == note)) l->held[i] = l->held[--l->nheld];
        else i++;
    }
}

void looper_kill(looper_t *l, int i)
{
    loop_ev_t *e = &l->ev[i];
    if (!looper_visible(l, e)) return;
    e->dead = l->cur; l->edits++;
    if (ev_kind(e) == LOOP_EV_NOTE) release_where(l, ev_track(e), e->d1);   /* its pair is going too: never leave it hanging */
}

/* ------------------------------------------------------------------ setup */
static void default_tracks(looper_t *l)
{
    for (uint8_t t = 0; t < LOOP_TRACKS; t++)        /* track n on channel n, to every output */
        l->trk[t] = (loop_track_t){ .ch = t, .outs = DEST_ALL, .steps = (uint16_t)(l->length / l->step), .swing = 50 };
}

void looper_init(looper_t *l, loop_out_fn out, loop_wrap_fn wrap, void *ctx)
{
    memset(l, 0, sizeof *l);
    l->out = out; l->wrap = wrap; l->ctx = ctx;
    l->step = LOOP_PPQN / 4;                          /* pattern step = 1/16 */
    l->length = LOOP_DEFAULT_LEN;
    l->rng = 1;
    default_tracks(l);
}

void looper_reset(looper_t *l)
{
    release_where(l, -1, -1);
    l->n = 0; l->full = false; l->edits++;
    l->nundo = l->nredo = 0; l->cur = 0; l->cur_key = 0;
    memset(l->applied, 0, sizeof l->applied); memset(l->touched, 0, sizeof l->touched);
    l->nheld = 0; l->recording = l->rec_auto = false;
    l->pos = 0; memset(l->tpos, 0, sizeof l->tpos); l->from_start = l->playing; l->own = l->own_incl = 0; l->jumps++;
    l->length = LOOP_DEFAULT_LEN;
    default_tracks(l);
}

void looper_seed(looper_t *l, uint32_t seed) { l->rng = seed ? seed : 1; }

void looper_set_length(looper_t *l, uint16_t len)
{
    len = (uint16_t)clampi(len, l->step, LOOP_MAX_LEN);
    release_where(l, -1, -1);
    l->length = len;
    l->pos = (uint16_t)(l->pos % len);
    for (uint8_t t = 0; t < LOOP_TRACKS; t++) {
        l->trk[t].steps = (uint16_t)(len / l->step);
        l->tpos[t] = (uint16_t)(l->tpos[t] % looper_track_len(l, t));
        l->hpos[t] = (uint16_t)(l->hpos[t] % looper_track_len(l, t));
    }
    l->edits++;
}

void looper_set_active(looper_t *l, uint8_t t) { if (t < LOOP_TRACKS) l->active = t; }
void looper_track_channel(looper_t *l, uint8_t t, uint8_t ch)
{
    if (t >= LOOP_TRACKS || l->trk[t].ch == (ch & 15)) return;
    release_where(l, t, -1); l->trk[t].ch = ch & 15; l->edits++;
}
void looper_track_outputs(looper_t *l, uint8_t t, uint8_t outs)
{
    if (t >= LOOP_TRACKS || l->trk[t].outs == (outs & DEST_ALL)) return;
    release_where(l, t, -1); l->trk[t].outs = outs & DEST_ALL; l->edits++;
}
void looper_track_mute(looper_t *l, uint8_t t, bool on)
{
    if (t >= LOOP_TRACKS) return;
    l->trk[t].mute = on; release_inaudible(l); l->edits++;
}
void looper_track_solo(looper_t *l, uint8_t t, bool on)
{
    if (t >= LOOP_TRACKS) return;
    l->trk[t].solo = on; release_inaudible(l); l->edits++;
}
void looper_track_steps(looper_t *l, uint8_t t, uint16_t steps)
{
    if (t >= LOOP_TRACKS) return;
    release_where(l, t, -1);
    l->trk[t].steps = (uint16_t)clampi(steps, 1, LOOP_MAX_LEN / l->step);
    l->tpos[t] = (uint16_t)(l->tpos[t] % looper_track_len(l, t));
    l->hpos[t] = (uint16_t)(l->hpos[t] % looper_track_len(l, t));
    l->edits++;
}
void looper_track_swing(looper_t *l, uint8_t t, uint8_t swing)
{
    if (t >= LOOP_TRACKS) return;
    l->trk[t].swing = (uint8_t)clampi(swing, 50, 75); l->edits++;
}
void looper_track_sound(looper_t *l, uint8_t t, const loop_sound_t *s)
{
    if (t >= LOOP_TRACKS || !memcmp(&l->trk[t].sound, s, sizeof *s)) return;
    l->trk[t].sound = *s; l->edits++;
}

/* ------------------------------------------------------------------ recording */
static void close_held(looper_t *l)
{
    for (int i = 0; i < l->nheld; i++) {
        uint8_t t = l->held[i].trk;
        int p = (int)unwarp(l, t, l->tpos[t]) + l->held[i].shift;
        record_ev(l, (loop_ev_t){ .pos = wrap_pos(p, looper_track_len(l, t)), .d1 = l->held[i].note,
                                  .meta = ev_meta(t, LOOP_EV_NOTE, 1) });
    }
    l->nheld = 0;
}

void looper_play(looper_t *l, bool on)
{
    if (on == l->playing) return;
    if (!on) {
        looper_record(l, false); looper_record_auto(l, false);
        release_where(l, -1, -1);
    }
    l->playing = on; l->pos = 0; memset(l->tpos, 0, sizeof l->tpos);
    l->from_start = on; l->own = l->own_incl = 0; l->jumps++;
}

static void pass_begin(looper_t *l)                 /* the first of note/automation recording opens the take */
{
    if (!l->playing) looper_play(l, true);
    if (!l->recording && !l->rec_auto) new_take(l, 0);
}
static void pass_end(looper_t *l) { if (!l->recording && !l->rec_auto) pop_empty_takes(l); }

void looper_record(looper_t *l, bool on)
{
    if (on == l->recording) return;
    if (on) pass_begin(l); else close_held(l);
    l->recording = on;
    pass_end(l);
}

void looper_record_auto(looper_t *l, bool on)
{
    if (on == l->rec_auto) return;
    if (on) pass_begin(l);
    l->rec_auto = on;
    pass_end(l);
}

void looper_input(looper_t *l, uint8_t note, uint8_t vel)
{
    if (!l->recording) return;
    uint8_t t = l->active;
    uint16_t len = looper_track_len(l, t);
    int now = (int)unwarp(l, t, l->tpos[t]);
    if (vel) {
        int shift = 0;
        if (l->quant) { int q = l->quant; shift = ((now + q / 2) / q) * q - now; }
        record_ev(l, (loop_ev_t){ .pos = wrap_pos(now + shift, len), .d1 = note, .d2 = vel,
                                  .meta = ev_meta(t, LOOP_EV_NOTE, 1), .prob = ev_prob(100, false) });
        if (l->nheld < LOOP_MAX_HELD) { l->held[l->nheld].trk = t; l->held[l->nheld].note = note; l->held[l->nheld].shift = (int16_t)shift; l->nheld++; }
    } else {
        for (int i = 0; i < l->nheld; i++) if (l->held[i].note == note) {
            uint8_t ht = l->held[i].trk;              /* the track the note started on, even if the active one changed */
            int p = (int)unwarp(l, ht, l->tpos[ht]) + l->held[i].shift;
            record_ev(l, (loop_ev_t){ .pos = wrap_pos(p, looper_track_len(l, ht)), .d1 = note, .meta = ev_meta(ht, LOOP_EV_NOTE, 1) });
            l->held[i] = l->held[--l->nheld];
            break;
        }
    }
}

static int lane_of(uint8_t kind, uint8_t d1) { return kind == LOOP_EV_BEND ? BEND_LANE : d1; }
static bool lane_touched(const looper_t *l, int lane) { return l->touched[lane >> 3] >> (lane & 7) & 1; }

static void input_auto(looper_t *l, uint8_t kind, uint8_t d1, uint8_t d2)
{
    if (!l->rec_auto) return;
    uint8_t t = l->active;
    uint16_t pos = (uint16_t)(unwarp(l, t, l->tpos[t]) % looper_track_len(l, t));
    int lane = lane_of(kind, d1);
    l->touched[lane >> 3] |= (uint8_t)(1u << (lane & 7));
    for (int i = 0; i < l->n; i++) {                  /* several moves within one tick: keep the latest */
        loop_ev_t *e = &l->ev[i];
        if (e->born == l->cur && !e->dead && e->pos == pos && ev_track(e) == t && ev_kind(e) == kind &&
            lane_of(kind, e->d1) == lane) { e->d1 = d1; e->d2 = d2; l->edits++; return; }
    }
    record_ev(l, (loop_ev_t){ .pos = pos, .d1 = d1, .d2 = d2, .meta = ev_meta(t, kind, 1) });
}
void looper_input_cc(looper_t *l, uint8_t cc, uint8_t val) { input_auto(l, LOOP_EV_CC, cc & 127, val & 127); }
void looper_input_bend(looper_t *l, uint16_t val) { input_auto(l, LOOP_EV_BEND, val & 127, (val >> 7) & 127); }

/* ------------------------------------------------------------------ playback */
int looper_pair_off(const looper_t *l, int i)
{
    const loop_ev_t *on = &l->ev[i];
    uint8_t t = ev_track(on);
    int len = looper_track_len(l, t), best = -1, bestd = 1 << 30;
    for (int j = 0; j < l->n; j++) {
        const loop_ev_t *e = &l->ev[j];
        if (e->d2 || ev_kind(e) != LOOP_EV_NOTE || e->d1 != on->d1 || ev_track(e) != t || e->born != on->born ||
            !looper_visible(l, e)) continue;
        int d = ((int)e->pos - (int)on->pos + len) % len;
        if (d == 0) d = len;
        if (d < bestd) { bestd = d; best = j; }
    }
    return best;
}

/* a ratcheted note: its length split into equal hits, retriggered in track time */
static void ratchet_start(looper_t *l, int i, uint8_t vel, uint32_t at)
{
    const loop_ev_t *e = &l->ev[i];
    uint8_t t = ev_track(e), hits = ev_ratchet(e);
    uint32_t len = looper_track_len(l, t), dur = len;
    int off = looper_pair_off(l, i);
    if (off >= 0) { dur = (warp(l, t, l->ev[off].pos) + len - at) % len; if (!dur) dur = len; }
    uint32_t iv = dur / hits;
    if (!iv || l->nrat >= LOOP_MAX_RATCHETS) return;
    loop_ratchet_t *r = &l->rat[l->nrat++];
    r->trk = t; r->note = e->d1; r->vel = vel; r->left = (uint8_t)(hits - 1);
    r->at = (uint16_t)((at + iv) % len); r->iv = (uint16_t)iv;
}

static void fire(looper_t *l, int i)
{
    const loop_ev_t *e = &l->ev[i];
    uint8_t t = ev_track(e), kind = ev_kind(e);
    if (kind != LOOP_EV_NOTE) { if (looper_track_audible(l, t)) send(l, kind, t, e->d1, e->d2); return; }
    if (!e->d2) {
        if (snd_off(l, t, e->d1)) { rat_drop(l, t, e->d1); send(l, kind, t, e->d1, 0); }
        return;
    }
    if (!looper_track_audible(l, t)) return;
    if (l->recording) for (int h = 0; h < l->nheld; h++)            /* don't double a note being played live */
        if (l->held[h].note == e->d1 && l->held[h].trk == t) return;
    uint8_t p = ev_probability(e);
    if (p < 100 && rnd(l) % 100 >= p) return;          /* skipped: its note-off then finds nothing sounding */
    if (snd_off(l, t, e->d1)) { rat_drop(l, t, e->d1); send(l, kind, t, e->d1, 0); }   /* retrigger cleanly */
    if (!snd_on(l, t, e->d1)) return;
    uint8_t vel = (uint8_t)clampi(e->d2 + (ev_accent(e) ? LOOP_ACCENT : 0), 1, 127);
    send(l, kind, t, e->d1, vel);
    if (ev_ratchet(e) > 1) ratchet_start(l, i, vel, warp(l, t, e->pos));
}

/* is heard position w in a track's window (a, a + d], or [a, a + d] when incl */
static bool in_window(uint32_t w, uint32_t a, uint32_t d, uint32_t len, bool incl)
{
    uint32_t dist = (w + len - a) % len;
    return dist == 0 ? (incl || d >= len) : dist <= d;
}

static void fire_or_overwrite(looper_t *l, int i)
{
    const loop_ev_t *e = &l->ev[i];
    if (l->rec_auto && ev_track(e) == l->active && ev_kind(e) != LOOP_EV_NOTE && e->born != l->cur &&
        lane_touched(l, lane_of(ev_kind(e), e->d1))) looper_kill(l, i);   /* the lane is being rewritten by this pass */
    else fire(l, i);
}

/* first straight position heard at or after h (warp is monotonic) */
static uint32_t first_heard(const looper_t *l, uint8_t t, uint32_t h, uint32_t len)
{
    if (h >= len) return len;
    uint32_t p = unwarp(l, t, h);
    while (p > 0 && warp(l, t, p - 1) >= h) p--;
    while (p < len && warp(l, t, p) < h) p++;
    return p;
}

/* fire what the tracks in `mask` pass moving d ticks on from their heard positions `at`: offs first, then ons and
 * automation, then ratchet hits. Each track's heard window is turned into a range of stored (straight) positions once,
 * so events compare directly. */
static void fire_windows(looper_t *l, uint8_t mask, const uint16_t *at, uint32_t d, bool incl)
{
    if (!d && !incl) return;
    struct { uint16_t from, count, len; } w[LOOP_TRACKS];
    for (uint8_t t = 0; t < LOOP_TRACKS; t++) {
        uint32_t len = looper_track_len(l, t), heard = d + incl;
        w[t].len = (uint16_t)len;
        if (!(mask >> t & 1)) { w[t].from = 0; w[t].count = 0; continue; }
        if (heard >= len) { w[t].from = 0; w[t].count = (uint16_t)len; continue; }
        uint32_t h0 = (at[t] + !incl) % len, h1 = h0 + heard;
        uint32_t s = first_heard(l, t, h0, len), e = first_heard(l, t, h1 % len, len);
        w[t].from = (uint16_t)s;
        w[t].count = (uint16_t)(h1 >= len ? len - s + e : e - s);
    }
    /* one scan: offs fire at once, the rest wait in `later` so offs on a shared tick go first (a long jump that
     * passes more events than `later` holds falls back to a second scan) */
    uint16_t later[32]; int nlater = 0; bool rescan = false;
    for (int pass = 0; pass < 1 + rescan; pass++)
        for (int i = 0; i < l->n; i++) {
            const loop_ev_t *e = &l->ev[i];
            bool off = ev_kind(e) == LOOP_EV_NOTE && !e->d2;
            if (pass && off) continue;
            uint8_t t = ev_track(e);
            uint32_t p = e->pos, x = p >= w[t].from ? p - w[t].from : p + w[t].len - w[t].from;
            if (p >= w[t].len || x >= w[t].count || !looper_visible(l, e)) continue;
            if (!off && !pass) { if (nlater < (int)(sizeof later / sizeof later[0])) later[nlater++] = (uint16_t)i; else rescan = true; continue; }
            fire_or_overwrite(l, i);
        }
    if (!rescan) for (int k = 0; k < nlater; k++) fire_or_overwrite(l, later[k]);
    for (int r = 0; r < l->nrat; ) {
        loop_ratchet_t *x = &l->rat[r];
        uint32_t len = w[x->trk].len;
        if (!(mask >> x->trk & 1)) { r++; continue; }
        while (x->left && in_window(x->at, at[x->trk], d, len, incl)) {
            send(l, LOOP_EV_NOTE, x->trk, x->note, 0);
            send(l, LOOP_EV_NOTE, x->trk, x->note, x->vel);
            x->at = (uint16_t)((x->at + x->iv) % len);
            x->left--;
        }
        if (!x->left) *x = l->rat[--l->nrat]; else r++;
    }
}

/* every track d ticks on with the clock; the tracks the app moves itself (own) keep their heard playhead */
static void step_tracks(looper_t *l, uint32_t d, bool incl)
{
    fire_windows(l, (uint8_t)~l->own, l->tpos, d, incl);
    for (uint8_t t = 0; t < LOOP_TRACKS; t++) l->tpos[t] = (uint16_t)((l->tpos[t] + d) % looper_track_len(l, t));
}

uint16_t looper_heard(const looper_t *l, uint8_t t) { return l->own >> t & 1 ? l->hpos[t] : l->tpos[t]; }

void looper_track_own(looper_t *l, uint8_t t, bool on)
{
    if (t >= LOOP_TRACKS || on == (l->own >> t & 1)) return;
    if (on) { l->own |= (uint8_t)(1u << t); l->hpos[t] = l->tpos[t]; l->own_incl &= (uint8_t)~(1u << t); return; }
    release_where(l, t, -1);                          /* back with the clock: what the heard playhead started ends */
    l->own &= (uint8_t)~(1u << t);
}

uint16_t looper_last_on(const looper_t *l, uint8_t t, uint16_t heard)
{
    if (t >= LOOP_TRACKS) return LOOP_NO_POS;
    uint32_t len = looper_track_len(l, t), best = len;
    uint16_t at = LOOP_NO_POS;
    for (int i = 0; i < l->n; i++) {
        const loop_ev_t *e = &l->ev[i];
        if (ev_track(e) != t || ev_kind(e) != LOOP_EV_NOTE || !e->d2 || !looper_visible(l, e)) continue;
        uint32_t h = warp(l, t, e->pos) % len, d = (heard % len + len - h) % len;
        if (d < best) { best = d; at = (uint16_t)h; }
    }
    return at;
}

void looper_track_move(looper_t *l, uint8_t t, uint16_t pos)
{
    if (t >= LOOP_TRACKS || !(l->own >> t & 1) || !l->playing) return;
    uint32_t len = looper_track_len(l, t), d = (pos % len + len - l->hpos[t]) % len;
    bool incl = l->own_incl >> t & 1;
    l->own_incl &= (uint8_t)~(1u << t);
    fire_windows(l, (uint8_t)(1u << t), l->hpos, d, incl);
    l->hpos[t] = (uint16_t)(pos % len);
}

void looper_track_jump(looper_t *l, uint8_t t, uint16_t pos)
{
    if (t >= LOOP_TRACKS || !(l->own >> t & 1)) return;
    release_where(l, t, -1);
    l->hpos[t] = (uint16_t)(pos % looper_track_len(l, t));
    l->own_incl |= (uint8_t)(1u << t);
}


void looper_advance(looper_t *l, uint16_t np)
{
    if (!l->playing) return;
    np = (uint16_t)(np % l->length);
    uint32_t d = (uint32_t)(np + l->length - l->pos) % l->length;
    if (!d && !l->from_start) return;
    bool incl = l->from_start; l->from_start = false;
    if (l->pos + d < l->length) { step_tracks(l, d, incl); l->pos = np; return; }
    /* crossing the master boundary: finish this lap, let the app switch patterns, then play on */
    uint32_t d1 = (uint32_t)(l->length - 1 - l->pos), rest = d - d1;
    step_tracks(l, d1, incl);
    l->pos = (uint16_t)(l->length - 1);
    if (l->wrap) l->wrap(l, l->ctx);
    if (l->from_start) {                              /* the hook moved the playhead (loaded a pattern): go on from it */
        l->from_start = false;
        step_tracks(l, (rest - 1) % l->length, true);
        l->pos = (uint16_t)((l->pos + rest - 1) % l->length);
    } else {
        step_tracks(l, rest, false);
        l->pos = np;
    }
}

void looper_jump(looper_t *l, uint16_t pos)
{
    release_where(l, -1, -1);
    l->pos = (uint16_t)(pos % l->length);
    for (uint8_t t = 0; t < LOOP_TRACKS; t++) l->tpos[t] = l->hpos[t] = (uint16_t)(l->pos % looper_track_len(l, t));
    l->from_start = true; l->own_incl = l->own; l->jumps++;
}

/* ------------------------------------------------------------------ undo / redo / erase */
void looper_undo(looper_t *l)
{
    if (l->recording || l->rec_auto) {               /* empty the pass being recorded; recording goes on */
        compact(l, born_in, l->cur);
        for (int i = 0; i < l->n; i++) if (l->ev[i].dead == l->cur) l->ev[i].dead = 0;
        l->nheld = 0; memset(l->touched, 0, sizeof l->touched);
    } else {
        pop_empty_takes(l);
        if (!l->nundo) return;
        uint8_t id = l->undo[--l->nundo];
        set_applied(l, id, false);
        l->redo[l->nredo++] = id;
        l->cur = l->nundo ? l->undo[l->nundo - 1] : 0; l->cur_key = 0;
    }
    release_where(l, -1, -1);
    l->edits++;
}

void looper_redo(looper_t *l)
{
    if (l->recording || l->rec_auto || !l->nredo) return;
    uint8_t id = l->redo[--l->nredo];                 /* undo + redo stacks never hold more than LOOP_UNDO_DEPTH */
    l->undo[l->nundo++] = id; set_applied(l, id, true);
    l->cur = id; l->cur_key = 0;
    release_where(l, -1, -1);
    l->edits++;
}

static void erase_where(looper_t *l, int t, int note)   /* -1 = any; a note number erases only note events */
{
    looper_take_begin(l, 0);
    for (int i = 0; i < l->n; i++) {
        const loop_ev_t *e = &l->ev[i];
        if ((t < 0 || ev_track(e) == t) && (note < 0 || (ev_kind(e) == LOOP_EV_NOTE && e->d1 == note))) looper_kill(l, i);
    }
    drop_held(l, t, note);
}
void looper_clear(looper_t *l) { erase_where(l, -1, -1); }
void looper_clear_track(looper_t *l, uint8_t t) { erase_where(l, t, -1); }
void looper_erase_note(looper_t *l, uint8_t note, uint8_t t) { erase_where(l, t == LOOP_ANY_TRACK ? -1 : t, note); }

uint16_t looper_count(const looper_t *l, uint8_t t)
{
    uint16_t c = 0;
    for (int i = 0; i < l->n; i++) c += looper_visible(l, &l->ev[i]) && (t == LOOP_ANY_TRACK || ev_track(&l->ev[i]) == t);
    return c;
}
bool looper_empty(const looper_t *l) { return looper_count(l, LOOP_ANY_TRACK) == 0; }

uint32_t looper_next_due(const looper_t *l)
{
    if (!l->playing) return LOOP_MAX_LEN;
    uint32_t best = LOOP_MAX_LEN;
    for (int i = 0; i < l->n; i++) {
        const loop_ev_t *e = &l->ev[i];
        uint8_t t = ev_track(e);
        if (!looper_track_audible(l, t) || !looper_visible(l, e)) continue;
        uint32_t len = looper_track_len(l, t), d = (warp(l, t, e->pos) + len - looper_heard(l, t)) % len;
        if (!d && !l->from_start) d = len;           /* fired on the current position already: next lap */
        if (d < best) best = d;
    }
    for (int r = 0; r < l->nrat; r++) {
        uint32_t len = looper_track_len(l, l->rat[r].trk), d = (l->rat[r].at + len - looper_heard(l, l->rat[r].trk)) % len;
        if (d < best) best = d;
    }
    return best;
}

/* ------------------------------------------------------------------ step edit */
static bool step_note_on(const looper_t *l, const loop_ev_t *e, uint8_t t, uint32_t from, uint32_t to)
{
    return ev_kind(e) == LOOP_EV_NOTE && e->d2 && ev_track(e) == t && e->pos >= from && e->pos < to && looper_visible(l, e);
}

bool looper_step_get(const looper_t *l, uint8_t t, uint16_t step, uint16_t grid, loop_step_t *s)
{
    memset(s, 0, sizeof *s);
    if (t >= LOOP_TRACKS || !grid) return false;
    uint32_t from = (uint32_t)step * grid, len = looper_track_len(l, t);
    int first = -1;
    for (int i = 0; i < l->n; i++) {
        if (!step_note_on(l, &l->ev[i], t, from, from + grid)) continue;
        if (s->n < LOOP_STEP_NOTES) s->note[s->n++] = l->ev[i].d1;
        if (first < 0 || l->ev[i].pos < l->ev[first].pos) first = i;
    }
    if (first < 0) return false;
    const loop_ev_t *e = &l->ev[first];
    int off = looper_pair_off(l, first);
    s->vel = e->d2; s->offset = (uint16_t)(e->pos - from);
    s->gate = (uint16_t)(off < 0 ? len : (l->ev[off].pos + len - e->pos) % len);
    if (!s->gate) s->gate = (uint16_t)len;
    s->prob = ev_probability(e); s->ratchet = ev_ratchet(e); s->accent = ev_accent(e);
    return true;
}

static void kill_step(looper_t *l, uint8_t t, uint32_t from, uint32_t to)
{
    for (int i = 0; i < l->n; i++) if (step_note_on(l, &l->ev[i], t, from, to)) {
        int off = looper_pair_off(l, i);
        looper_kill(l, i);
        if (off >= 0) looper_kill(l, off);
    }
}
static void write_notes(looper_t *l, uint8_t t, uint32_t at, const loop_step_t *s)
{
    uint32_t len = looper_track_len(l, t), gate = (uint32_t)clampi(s->gate, 1, (int)len - 1);
    for (int k = 0; k < s->n && k < LOOP_STEP_NOTES; k++) {
        if (l->n + 2 > LOOP_MAX_EVENTS) { l->full = true; return; }   /* both halves of a note or neither */
        looper_insert_ev(l, (loop_ev_t){ .pos = (uint16_t)(at % len), .d1 = s->note[k] & 127, .d2 = (uint8_t)clampi(s->vel, 1, 127),
                                         .meta = ev_meta(t, LOOP_EV_NOTE, (uint8_t)clampi(s->ratchet, 1, LOOP_MAX_RATCHET)),
                                         .prob = ev_prob(s->prob, s->accent) });
        looper_insert_ev(l, (loop_ev_t){ .pos = (uint16_t)((at + gate) % len), .d1 = s->note[k] & 127,
                                         .meta = ev_meta(t, LOOP_EV_NOTE, 1) });
    }
}

void looper_step_set(looper_t *l, uint8_t t, uint16_t step, uint16_t grid, const loop_step_t *s)
{
    if (t >= LOOP_TRACKS || !grid) return;
    uint32_t from = (uint32_t)step * grid;
    if (from >= looper_track_len(l, t)) return;
    looper_take_begin(l, (uint32_t)grid << 16 | (uint32_t)step << 3 | t);   /* a knob sweep on one step = one undo */
    kill_step(l, t, from, from + grid);
    if (s && s->n) write_notes(l, t, from + s->offset % grid, s);
}
void looper_step_clear(looper_t *l, uint8_t t, uint16_t step, uint16_t grid) { looper_step_set(l, t, step, grid, NULL); }

void looper_euclid_fill(looper_t *l, uint8_t t, uint8_t k, uint8_t n, uint8_t rot, const loop_step_t *tpl)
{
    if (t >= LOOP_TRACKS || !n || !tpl || !tpl->n) return;
    looper_take_begin(l, 0);
    for (int i = 0; i < l->n; i++) {
        const loop_ev_t *e = &l->ev[i];
        if (ev_kind(e) != LOOP_EV_NOTE || ev_track(e) != t) continue;
        for (int j = 0; j < tpl->n && j < LOOP_STEP_NOTES; j++)
            if (e->d1 == tpl->note[j]) { looper_kill(l, i); break; }
    }
    for (uint16_t s = 0; s < l->trk[t].steps; s++)
        if (arp_euclid_hit(k, n, (uint16_t)((s + rot) % n))) write_notes(l, t, (uint32_t)s * l->step + tpl->offset % l->step, tpl);
}
