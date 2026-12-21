/* OPEN MPK4 application: controls -> music core -> MIDI out per track, tempo and transport, the menu rows. The screen
 * model and the LEDs are in app_view.c, flash in app_store.c, the mod-wheel effects in app_wheel.c, the menu's
 * navigation in app_menu.c; the control layout is docs/MANUAL.md. */
#include "app.h"
#include "app_int.h"
#include "board.h"
#include "midi.h"
#include "tempo.h"
#include "gen.h"
#include "gfx.h"
#include "diag.h"
#include "storage.h"
#include <stdio.h>
#include <string.h>

engine_settings_t S;
theory_cfg_t TH;
arp_t ARP;
fx_cfg_t FX;
looper_t L;
song_t SONG;
app_t A;

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int wrapi(int v, int n) { return ((v % n) + n) % n; }

/* ------------------------------------------------------------------ tables (names shown on screen) */
/* printed key labels (SHIFT + key), left to right on the strip above the keys */
enum { KEY_DIV0 = 0, KEY_MODE0 = 8, KEY_CHORD = 14, KEY_OCT1 = 15, KEY_SWING = 19, KEY_PATTERN = 20, KEY_EDIT = 21,
       KEY_MUTATE = 22, KEY_FREEZE = 23, KEY_SYNC = 24 };
static const uint8_t KEY_MODES[6] = { ARP_UP, ARP_DOWN, ARP_UPDOWN, ARP_INCL, ARP_ORDER, ARP_RANDOM };
static const uint8_t KEY_ALT[6] = { ARP_SCALEWALK, ARP_CONVERGE, ARP_BOUNCE, ARP_PINKY, ARP_THUMB, ARP_DOWNUP };

/* loop lengths K7 steps through (96 PPQN units); LOOP held + encoder sets any whole number of bars */
static const uint16_t LOOP_LENS[] = { LOOP_BAR / 2, LOOP_BAR, 2 * LOOP_BAR, 4 * LOOP_BAR, 8 * LOOP_BAR, 16 * LOOP_BAR };
#define N_LOOP_LENS ((int)(sizeof LOOP_LENS / sizeof LOOP_LENS[0]))
/* record quantize grids (96 PPQN units), 0 = off */
static const uint8_t QUANT[] = { 0, 24, 48, 96, 12, 32, 16 };
static const char *const QUANT_NAMES[] = { "OFF", "1/16", "1/8", "1/4", "1/32", "1/8T", "1/16T" };
#define N_QUANT ((int)(sizeof QUANT / sizeof QUANT[0]))
/* stutter / freeze slice (96 PPQN units) */
static const uint8_t STUTTER[] = { 0, 96, 48, 24, 12 };
static const char *const STUTTER_NAMES[] = { "OFF", "1/4", "1/8", "1/16", "1/32" };
#define N_STUTTER ((int)(sizeof STUTTER / sizeof STUTTER[0]))
#define FREEZE_DEFAULT 2                       /* FREEZE without a stutter length set: 1/8 */
static const uint8_t SPEED_UNITS[] = { 2, 4, 8 };   /* 96 PPQN units per clock tick: half, normal, double time */
static const char *const SPEED_NAMES[] = { "HALF", "1X", "DOUBLE" };
static const char *const OUT_NAMES[] = { "OFF", "USB", "DIN", "BOTH" };   /* by DEST_* bits */
static const char *const ONOFF[] = { "OFF", "ON" };
static const char *const PAD_MODE_NAMES[PADS_MODE_COUNT] = { "CHORDS", "NOTES", "CC", "PROG CHNG" };
static const char *const KEYMAP_NAMES[KEYMAP_COUNT] = { "SPREAD", "WHITE KEYS", "CHROMATIC" };
const char *const ROMAN[12] = { "I", "BII", "II", "BIII", "III", "IV", "#IV", "V", "BVI", "VI", "BVII", "VII" };

#define CLICK_MS 30                            /* metronome note length */
#define ERASE_QUIET_US 20000                   /* a sector erase pauses the main loop up to 16 ms (datasheet) + margin */

/* ------------------------------------------------------------------ sounds: every scale but chromatic, then every style */
int sound_count(void) { return (SCALE_COUNT - 1) + PACK_COUNT; }
int sound_index(void) { return S.play.style == STYLE_NONE ? TH.scale % (SCALE_COUNT - 1) : SCALE_COUNT - 1 + S.play.style; }
const char *sound_name(int s) { return s >= SCALE_COUNT - 1 ? PACKS[s - (SCALE_COUNT - 1)].name : SCALES[s].name; }

static void sound_set(int s)
{
    if (s >= SCALE_COUNT - 1) { S.play.style = (uint8_t)(s - (SCALE_COUNT - 1)); TH.scale = PACKS[S.play.style].scale; }
    else { S.play.style = STYLE_NONE; TH.scale = (uint8_t)s; }
}

int pad_chord(int pad, uint8_t *out, char *name)
{
    int n;
    if (S.play.style != STYLE_NONE) n = pack_chord(S.play.style, pad, TH.root, S.play.voicing, out, name);
    else if (pad < 7) n = scale_chord(TH.scale, TH.root, pad, S.play.flavour, S.play.voicing, out, name);  /* I..VII */
    else n = scale_chord(TH.scale, TH.root, 0, S.play.flavour, VOICE_HIGH, out, name);                     /* I, high */
    int k = 0;
    for (int i = 0; i < n; i++) { int v = out[i] + 12 * S.play.pad_octave; if (v >= 0 && v <= 127) out[k++] = (uint8_t)v; }
    return k;
}

int pad_root_semis(int pad)
{
    if (S.play.style == STYLE_NONE) return scale_degree_offset(TH.scale, pad < 7 ? pad : 0) % 12;
    const pack_chord_t *c = &PACKS[S.play.style].ch[pad & 7];
    return (c->fl < 0x80 ? scale_degree_offset(PACKS[S.play.style].scale, c->deg) : c->deg) % 12;
}
static int gen_chord(int pad, uint8_t *out) { return pad_chord(pad, out, NULL); }

/* ------------------------------------------------------------------ MIDI out */
uint8_t active_dest(void) { return looper_dest(&L, L.active); }
void send3(uint8_t dest, uint8_t status, uint8_t a, uint8_t b)
{
    uint8_t m[3] = { (uint8_t)(status | dest_ch(dest)), a, b };
    midi_send(dest_outs(dest), m, 3);
}
static void fx_out(uint8_t dest, uint8_t note, uint8_t vel) { vel = wheel_note_out(dest, vel); send3(dest, vel ? 0x90 : 0x80, note, vel); }
static const fx_params_t *track_fx(uint8_t t) { return &L.trk[t].sound.fx; }   /* each track's own effect settings */
static void loop_out(const loop_msg_t *m, void *ctx)
{
    (void)ctx;
    if (m->kind == LOOP_EV_NOTE) fx_note(m->trk, m->dest, m->d1, m->d2, g_ms, FXS_LOOP);
    else if (m->kind == LOOP_EV_CC) send3(m->dest, 0xB0, m->d1, m->d2);
    else wheel_auto_bend(m->dest, (uint16_t)(m->d1 | m->d2 << 7));   /* bend: its channel's one owner sums it */
}
/* clock and transport go to the clock outputs; while FOLLOW is set the USB host is the master, so DIN only (never back
 * to the source). The clock bytes themselves come from the timer (tempo.h). */
uint8_t clock_outs(void) { return S.tempo.clock_out & (uint8_t)(S.tempo.follow ? DEST_DIN : DEST_ALL); }
static bool clock_din(void) { return clock_outs() & DEST_DIN; }
static void transport_out(const uint8_t *m, int n) { if (clock_outs()) midi_send(clock_outs(), m, n); }
static void clock_out(uint8_t status) { transport_out(&status, 1); }

/* ------------------------------------------------------------------ transport and the loop position
 * The clock position runs in 96 PPQN units x 256, advanced a fixed amount per 24 PPQN tick (2 / 4 / 8 units: half,
 * normal, double time) and interpolated inside the tick; it wraps at the loop length. Stutter (SHIFT + K7, FREEZE)
 * maps it onto a short slice. The mod wheel moves the active track on its own (app_wheel.c: wheel_loop). */
static uint32_t clk_q8, interp_last;           /* ticks x units x 256 (wraps), last interpolated value */
static uint32_t pos_q8;                        /* position in the loop, Q8 96 PPQN units */
static uint16_t stut_start;
static uint8_t slice_on;                       /* the stutter slice stut_start is on, 96 PPQN units, 0 = none */
static uint16_t stop_pos;                      /* where STOP left the loop (CONTINUE) */
static bool resume_on_start;                   /* MIDI Stop paused the loop: the next Start / Continue resumes */
static bool await_clock;                       /* after MIDI Start / Continue: the next clock is the position set */
static uint32_t eng_prev;                      /* engine time (g_ticks + tempo lead) at its last run */

uint32_t loop_speed_q16(void) { return (uint32_t)SPEED_UNITS[A.speed] * 65536u / SPEED_UNITS[1]; }

/* the stutter slice playing: the knob's (FREEZE alone: its default), 0 = none */
static uint8_t slice_now(void) { return STUTTER[A.freeze ? (A.stutter ? A.stutter : FREEZE_DEFAULT) : A.stutter]; }
static void stutter_follow(void)               /* a new slice starts on its grid where we are; none: back there */
{
    uint8_t sl = slice_now();
    if (sl == slice_on) return;
    slice_on = sl;
    uint16_t raw = (uint16_t)((pos_q8 >> 8) % L.length);
    if (sl) stut_start = (uint16_t)(raw / sl * sl);
    else if (L.playing) looper_jump(&L, raw);
}
static uint16_t stutter_map(uint16_t p)
{
    if (!slice_on) return p;
    uint32_t off = ((uint32_t)p + L.length - stut_start) % L.length;
    return (uint16_t)((stut_start + off % slice_on) % L.length);
}
uint16_t loop_pos96(void) { return stutter_map((uint16_t)((pos_q8 >> 8) % L.length)); }

uint32_t loop_beats_at(int32_t dt_us)
{
    uint32_t len = (uint32_t)L.length << 8, p = ((uint32_t)loop_pos96() << 8) | (pos_q8 & 0xFF);
    uint32_t mpt = tempo_us_per_tick(S.tempo.bpm);
    if (L.playing && !await_clock && mpt) {        /* SPEED_UNITS[1] 96 PPQN units per tick at the loop's rate */
        int64_t d = (int64_t)dt_us * SPEED_UNITS[1] * 256 * loop_speed_q16() / 65536 / mpt;
        p = (uint32_t)((((int64_t)p + d) % len + len) % len);
    }
    return (uint32_t)((uint64_t)p * 65536 / (LOOP_PPQN * 256));
}

static void set_pos(uint32_t p96)              /* the position to p96 (start, continue, song position) */
{
    pos_q8 = (p96 % L.length) << 8;
}

static void on_tick(uint32_t tc);
/* start the transport at the loop start (or where STOP left it: CONTINUE); `rec` records from the first event on */
static void play_start(bool from_stop, bool rec)
{
    uint16_t p = from_stop ? stop_pos : 0;
    bool started = !L.playing;
    if (started) {
        if (from_stop) {
            uint8_t spp[3] = { 0xF2, (uint8_t)(p / 24 & 0x7F), (uint8_t)(p / 24 >> 7 & 0x7F) };
            transport_out(spp, 3);
        }
        clock_out(from_stop ? 0xFB : 0xFA);         /* before the start tick's clock byte, which the timer sends */
        tempo_restart(S.tempo.bpm, p / SPEED_UNITS[A.speed], clock_din());   /* internal clock: the start tick (not
                                                                               while following) */
    }
    looper_play(&L, true);
    set_pos(p);
    looper_jump(&L, (uint16_t)(p % L.length));      /* events exactly on the start fire on the first advance */
    interp_last = clk_q8;
    A.armed = false; A.punch = false; A.page_manual = false;
    if (rec) looper_record(&L, true);
    if (started && !tempo_external()) {             /* the start is itself a tick: its click, gate step, arp step and */
        arp_reset_phase(&ARP);                      /* clock byte go out together, so the first beat is the loop start */
        uint32_t k = tempo_tick_count();
        eng_prev = tempo_tick_due(k);               /* the loop's first events (next engine run) at the start tick */
        midi_stage(true, eng_prev);
        on_tick(k);
        midi_stage(false, 0);
    }
}

static void play_stop(void)
{
    if (!L.playing) return;
    stop_pos = (uint16_t)(pos_q8 >> 8);
    looper_play(&L, false);
    clock_out(0xFC);
    A.freeze = false; A.punch = false;
    store_save();
}

/* recording always layers onto the active track: a take adds, UNDO takes it back */
static void record_start(void)
{
    if (L.playing) { A.armed = false; A.punch = false; looper_record(&L, true); }
    else play_start(false, true);
}

/* a pattern switch at the loop boundary: the one the player queued, or the song's next */
static void loop_wrap(looper_t *l, void *ctx)
{
    (void)l; (void)ctx;
    int p = song_boundary(&SONG, S.play.pattern);
    if (p >= 0 && store_switch(p) == 0) song_queue(&SONG, p);   /* the store is still writing: next boundary */
}

static void loop_update(void)
{
    stutter_follow();
    if (!L.playing || await_clock) return;
    uint32_t interp = clk_q8, units = SPEED_UNITS[A.speed] * 256u, mpt = tempo_us_per_tick(S.tempo.bpm);
    uint32_t frac = mpt ? (uint32_t)((uint64_t)tempo_us_since_tick() * units / mpt) : 0;
    interp += frac < units ? frac : units - 1;
    uint32_t d = interp - interp_last, len = (uint32_t)L.length << 8;
    interp_last = interp;
    if (d > units * 24) d = 0;                       /* a clock jump (start, song position): nothing passes */
    uint32_t was = pos_q8 >> 8;
    pos_q8 = (pos_q8 + d) % len;
    uint32_t now96 = pos_q8 >> 8;                    /* OVERDUB armed: recording starts as the clock crosses a bar line */
    if (A.punch && d && (now96 / LOOP_BAR != was / LOOP_BAR || now96 < was)) record_start();
    uint16_t now = loop_pos96();
    if (slice_on && now < L.pos && L.pos - now < L.length / 2)   /* the slice wrapped: play it again from its start */
        L.pos = (uint16_t)((stut_start + L.length - 1) % L.length);
    uint32_t c0 = cycles();
    fx_group_begin();
    looper_advance(&L, now);
    wheel_loop(d);
    fx_group_end(g_ms);
    diag_looper_time(cycles_us(cycles() - c0));
}

static void stutter_set(uint8_t s, bool freeze) { A.stutter = s; A.freeze = freeze; stutter_follow(); }

/* ------------------------------------------------------------------ playing: voices remember what each key / pad sent
 * (app_wheel.c sounds them under the mod wheel's voicing); the looper records the notes played */
static void record_notes(const voice_t *v, uint8_t vel)
{
    if (!A.step_edit) for (int i = 0; i < v->nrec; i++) looper_input(&L, v->rec[i], vel);
}
static void arp_out(uint8_t n, uint8_t v, bool on, void *ctx)
{
    (void)ctx;
    uint8_t vel = on ? (v ? v : 1) : 0;
    voice_arp_note(L.active, active_dest(), n, vel);
    if (!A.step_edit) looper_input(&L, n, vel);
    if (on) A.arp_ms = g_ms;
}

/* a live voice stops sounding: its notes end and the recording gets their offs */
static void voice_end(voice_t *v)
{
    v->held = v->latched = false;
    voice_silence(v);
    record_notes(v, 0);
    v->n = 0;
}
static void voice_unlatch_all(void)                   /* every live voice LATCH holds lets go */
{
    for (int i = 0; i < N_KEYS + N_PADS; i++) {
        voice_t *v = i < N_KEYS ? &A.kv[i] : &A.pv[i - N_KEYS];
        if (v->latched && !v->to_arp) voice_end(v);
    }
}
static bool any_held(void)
{
    for (int i = 0; i < N_KEYS; i++) if (A.kv[i].held) return true;
    for (int i = 0; i < N_PADS; i++) if (A.pv[i].held) return true;
    return false;
}

static void voice_start(voice_t *v, const uint8_t *notes, int n, uint8_t vel, bool to_arp)
{
    if (!to_arp && ARP.latch && !any_held()) voice_unlatch_all();   /* LATCH: a fresh gesture replaces the latched set */
    else if (v->latched && !v->to_arp) voice_end(v);  /* the same key again while others are held: its old notes end */
    v->n = v->nrec = (uint8_t)n; v->trk = L.active; v->dest = active_dest(); v->vel = vel ? vel : 1; v->to_arp = to_arp;
    v->held = true;
    v->latched = false;
    memcpy(v->notes, notes, (size_t)n); memcpy(v->rec, notes, (size_t)n);
    if (to_arp && ARP.latch && !ARP.phys_down) voices_new_gesture();   /* as the arp: a new chord replaces the latched */
    if (to_arp) for (int i = 0; i < n; i++) arp_note_on(&ARP, notes[i], v->vel);
    if (A.armed) record_start();                     /* armed: the first note starts the loop and the recording */
    if (to_arp) return;                              /* the arp plays them on its steps */
    voice_sound(v);
    record_notes(v, v->vel);
}
static void voice_stop(voice_t *v)
{
    if (!v->held) return;
    v->held = false;
    if (v->to_arp) { for (int i = 0; i < v->n; i++) arp_note_off(&ARP, v->notes[i]); v->latched = ARP.latch; }
    else if (ARP.latch) { v->latched = true; return; }   /* LATCH: it sounds on (and stays recorded as held) */
    else voice_silence(v);
    record_notes(v, 0);
    if (!v->latched) v->n = 0;
}
static void pads_release(void) { for (int i = 0; i < N_PADS; i++) voice_stop(&A.pv[i]); }
static void all_notes_off(void)
{
    for (int i = 0; i < N_KEYS; i++) voice_stop(&A.kv[i]);
    pads_release();
    voice_unlatch_all();
    arp_clear(&ARP);
    fx_panic();
}

static void track_set(int t)
{
    t = wrapi(t, LOOP_TRACKS);
    if (t == L.active) { A.pop = POP_TRACK; A.pop_ms = g_ms; return; }
    arp_clear(&ARP);                                  /* its notes end on the track they started on */
#ifdef BOARD_PLUS2
    /* LATCH: what it holds is dropped (note-offs on the track it started on), so nothing latched stays behind for
     * OCT or a setting to re-voice on the old track. LATCH stays on; keys still down keep sounding as before. */
    voice_unlatch_all();
#endif
    looper_set_active(&L, (uint8_t)t);
    A.pop = POP_TRACK; A.pop_ms = g_ms;
}

/* ------------------------------------------------------------------ popups */
void popup_knob(int num, const char *name, int32_t v, int32_t lo, int32_t hi, const char *text, const char *unit)
{
    A.pop = POP_KNOB; A.pop_ms = g_ms;
    A.knob.num = (uint8_t)num; A.knob.value = v; A.knob.min = lo; A.knob.max = hi;
    snprintf(A.knob.name, sizeof A.knob.name, "%s", name);
    snprintf(A.knob.text, sizeof A.knob.text, "%s", text ? text : "");
    snprintf(A.knob.unit, sizeof A.knob.unit, "%s", unit ? unit : "");
}
void popup_msg(const char *l1, const char *l2)
{
    A.pop = POP_MSG; A.pop_ms = g_ms;
    snprintf(A.msg[0], sizeof A.msg[0], "%s", l1);
    snprintf(A.msg[1], sizeof A.msg[1], "%s", l2);
}
void text_upper(char *d, size_t n, const char *s)
{
    size_t i = 0;
    for (; s[i] && i + 1 < n; i++) d[i] = (char)(s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]);
    d[i] = 0;
}
static void popup_list(const char *what, const char *value)   /* a named choice: too long for the knob ring */
{
    char v[20]; text_upper(v, sizeof v, value); popup_msg(what, v);
}

/* ------------------------------------------------------------------ patterns */
static int pattern_target(void) { return SONG.queued >= 0 ? SONG.queued : S.play.pattern; }
static void pattern_select(int p)
{
    char b[20];
    p = wrapi(p, CORE_PATTERNS);
    if (p == S.play.pattern) { song_queue(&SONG, -1); snprintf(b, sizeof b, "P%d", p + 1); popup_msg("PATTERN", b); return; }
    if (L.playing) {
        song_queue(&SONG, p);
        snprintf(b, sizeof b, "P%d AT LOOP END", p + 1); popup_msg("NEXT PATTERN", b);
        return;
    }
    int r = store_switch(p);
    if (r == 0) song_queue(&SONG, p);                 /* the store is still writing: switched as soon as it is done */
    if (r < 0) return;                                /* storage full: the screen says so, the pattern stays */
    snprintf(b, sizeof b, "P%d%s", p + 1, looper_empty(&L) ? " EMPTY" : ""); popup_msg("PATTERN", b);
}

static void song_append(int p)
{
    char b[20];
    song_chain_t *c = &S.song;
    if (c->n && c->step[c->n - 1].pat == p && c->step[c->n - 1].reps < 255) c->step[c->n - 1].reps++;
    else if (c->n < SONG_MAX_STEPS) c->step[c->n++] = (song_step_t){ (uint8_t)p, 1 };
    else { popup_msg("SONG FULL", "MENU: SONG CLEAR"); return; }
    snprintf(b, sizeof b, "%d: P%d X%d", c->n, c->step[c->n - 1].pat + 1, c->step[c->n - 1].reps);
    popup_msg("SONG", b);
}

static void song_toggle(void)
{
    char b[20];
    if (SONG.on) { song_stop(&SONG); popup_msg("SONG", "OFF"); return; }
    int p = song_start(&SONG);
    if (p < 0) { popup_msg("SONG EMPTY", "LOOP + SLOT PAD ADDS"); return; }
    if (L.playing) song_queue(&SONG, p);
    else if (store_switch(p) == 0) song_queue(&SONG, p);
    snprintf(b, sizeof b, "%u STEPS FROM P%u", (unsigned)S.song.n % 100u, (unsigned)p % 10u + 1u);
    popup_msg("SONG ON", b);
}

/* ------------------------------------------------------------------ step edit
 * The pads edit one page of N_PADS steps of the active track; the selection (knobs, keys, encoder push) is always
 * on that page, so the page is A.step_sel / N_PADS. While playing, the page follows the playhead until the player
 * pages or selects by hand (until step edit is entered again or playback restarts). */
static uint16_t grid(void) { return L.step; }
static void step_page(int page, bool manual)        /* the page, keeping the selection's place on it */
{
    int steps = L.trk[L.active].steps, pages = (steps + N_PADS - 1) / N_PADS;
    int sel = wrapi(page, pages) * N_PADS + A.step_sel % N_PADS;
    A.step_sel = (uint16_t)(sel < steps ? sel : steps - 1);
    if (manual) A.page_manual = true;
}
static void step_follow(void)                       /* every pass: the selection inside the track, the page on the playhead */
{
    if (A.step_sel >= L.trk[L.active].steps) A.step_sel = (uint16_t)(L.trk[L.active].steps - 1);
    if (A.step_edit && L.playing && !A.page_manual) step_page(looper_heard(&L, L.active) / grid() / N_PADS, false);
}
static void step_get(loop_step_t *s)
{
    if (!looper_step_get(&L, L.active, A.step_sel, grid(), s)) {
        memset(s, 0, sizeof *s);
        s->vel = 100; s->gate = (uint16_t)(grid() / 2); s->prob = 100; s->ratchet = 1;
    }
}
static void step_toggle(uint16_t st)
{
    loop_step_t s;
    A.step_sel = st;
    if (looper_step_get(&L, L.active, st, grid(), &s)) { looper_step_clear(&L, L.active, st, grid()); return; }
    step_get(&s);
    s.n = 1; s.note[0] = A.last_note;
    looper_step_set(&L, L.active, st, grid(), &s);
}
static void step_note(uint8_t note, bool add)
{
    loop_step_t s; step_get(&s);
    if (!add || !s.n) s.n = 0;
    if (s.n < LOOP_STEP_NOTES) s.note[s.n++] = note;
    looper_step_set(&L, L.active, A.step_sel, grid(), &s);
}

/* ------------------------------------------------------------------ keys */
static int keys_held(void) { int n = 0; for (int k = 0; k < N_KEYS; k++) n += A.kv[k].held; return n; }

static void key_label(int key)               /* SHIFT + key: the label printed above it */
{
    char v[20];
    if (key < KEY_MODE0) { ARP.rate = (uint8_t)(key - KEY_DIV0); popup_list("ARP DIVISION", ARP_RATE_NAMES[ARP.rate]); }
    else if (key < KEY_CHORD) {                  /* press again for the alternative mode */
        int m = key - KEY_MODE0;
        ARP.mode = ARP.mode == KEY_MODES[m] ? KEY_ALT[m] : KEY_MODES[m];
        ARP.dirty = true; popup_list("ARP MODE", ARP_MODE_NAMES[ARP.mode]);
    }
    else if (key == KEY_CHORD) { ARP.mode = ARP_CHORD; ARP.dirty = true; popup_list("ARP MODE", ARP_MODE_NAMES[ARP.mode]); }
    else if (key < KEY_SWING) { ARP.octaves = (uint8_t)(key - KEY_OCT1 + 1); ARP.dirty = true; snprintf(v, sizeof v, "%d", ARP.octaves); popup_msg("ARP OCTAVES", v); }
    else if (key == KEY_SWING) {                 /* steps through the classic swing amounts */
        static const uint8_t SW[] = { 50, 55, 57, 59, 61, 64, 67, 71, 75 };
        int i = 0; while (i < (int)sizeof SW && SW[i] <= ARP.swing) i++;
        ARP.swing = SW[i % (int)sizeof SW];
        snprintf(v, sizeof v, "%d%%", ARP.swing); popup_msg("ARP SWING", v);
    }
    else if (key == KEY_PATTERN) {
        gen_generate(&L, &TH, gen_chord, L.active, g_ms * 2654435761u + L.edits);
        if (!L.playing) play_start(false, false);
        snprintf(v, sizeof v, "TRACK %d", L.active + 1); popup_msg("GENERATED", v);
    }
    else if (key == KEY_EDIT) {
        A.step_edit = !A.step_edit; A.page_manual = false;
        popup_msg("STEP EDIT", ONOFF[A.step_edit]);
    }
    else if (key == KEY_MUTATE) {
        if (looper_count(&L, L.active) == 0) { popup_msg("MUTATE", "TRACK IS EMPTY"); return; }
        gen_mutate(&L, &TH, L.active, 15, g_ms * 2246822519u + L.edits);
        snprintf(v, sizeof v, "TRACK %d", L.active + 1); popup_msg("MUTATED", v);
    }
    else if (key == KEY_FREEZE) { stutter_set(A.stutter, !A.freeze); popup_msg("FREEZE", ONOFF[A.freeze]); }
    else { S.tempo.follow ^= 1; popup_msg("CLOCK", S.tempo.follow ? "FOLLOW MIDI CLOCK" : "INTERNAL"); }   /* SYNC */
}

/* what voice i (key i, then the pads) plays under the settings now: app_voice.c keeps held notes on it */
int voice_notes(int i, uint8_t *out)
{
    if (i < N_KEYS) {
        out[0] = (uint8_t)(TH.keymap == KEYMAP_SPREAD ? spread_key_note(&TH, i, S.play.octave)
                                                      : map_key_note(&TH, 48 + 12 * S.play.octave + i));
        return 1;
    }
    int pad = i - N_KEYS;
    if (S.play.pad_mode == PADS_NOTES) { out[0] = (uint8_t)clampi(PAD_NOTE0 + pad + 12 * S.play.pad_octave, 0, 127); return 1; }
    if (S.play.pad_mode == PADS_CHORDS) return pad_chord(pad, out, NULL);
    return 0;                                         /* CC, PROGRAM: no notes */
}

static void key_on(int key, uint8_t vel)
{
    if (A.shift) { key_label(key); return; }
    if (A.rpt_held && key < KEY_MODE0) {         /* NOTE REPEAT held + division key: repeat rate */
        A.rpt_used = true; S.play.repeat_rate = (uint8_t)key; popup_list("REPEAT RATE", ARP_RATE_NAMES[key]); return;
    }
    if (A.arp_held && key < KEY_MODE0) { A.arp_used = true; ARP.rate = (uint8_t)key; popup_list("ARP DIVISION", ARP_RATE_NAMES[key]); return; }
    uint8_t note; voice_notes(key, &note);
    if (S.play.full_level) vel = 127;
    A.last_note = note;
    if (A.step_edit) step_note(note, keys_held() > 0);
    voice_stop(&A.kv[key]);
    voice_start(&A.kv[key], &note, 1, vel, S.play.arp_on && !A.step_edit);
}

/* ------------------------------------------------------------------ pads */
static void pad_on(int pad, uint8_t vel)
{
    char b[20];
    if (A.enc_held) { A.enc_used = true; track_set(pad); return; }           /* push held + pad: jump to track */
    if (A.shift && !A.bank_slots && !A.save_armed && !A.tracks_view && !A.step_edit) {   /* printed SHIFT labels */
        static const int8_t MODE[8] = { -1, PADS_PROGRAM, PADS_CC, PADS_NOTES, PADS_CHORDS, -1, -1, -1 };
        static const int8_t FOCUS[8] = { -1, -1, -1, -1, FOCUS_STYLE, FOCUS_FLAVOUR, FOCUS_SCALE, FOCUS_KEYMAP };
        if (MODE[pad] >= 0) {                     /* another kind of pad (notes, CC, program): held pads end */
            if (MODE[pad] != S.play.pad_mode) pads_release();
            S.play.pad_mode = (uint8_t)MODE[pad]; popup_msg("PADS", PAD_MODE_NAMES[MODE[pad]]);
        }
        if (FOCUS[pad] >= 0) {
            static const char *const F[FOCUS_COUNT] = { "SOUND", "CHORD STYLE", "SCALE CHORDS", "SCALE", "KEY MAP" };
            A.focus = (uint8_t)FOCUS[pad]; A.tracks_view = false;
            popup_msg("ENCODER", F[A.focus]);
        }
        return;
    }
    if (A.bank_slots || A.save_armed) {                                      /* pattern slots */
        if (A.save_armed) {
            A.save_armed = false;
            if (store_copy(pad)) { snprintf(b, sizeof b, "TO P%d", pad + 1); popup_msg("SAVED", b); }
            return;
        }
        if (A.loop_held) { A.loop_used = true; song_append(pad); return; }  /* LOOP held + slot: add to the song */
        pattern_select(pad);
        return;
    }
    if (A.step_edit) {
        uint16_t st = (uint16_t)(A.step_sel / N_PADS * N_PADS + pad);
        if (st < L.trk[L.active].steps) step_toggle(st);
        return;
    }
    if (A.tracks_view) {                                                     /* mixer: mute, SHIFT = solo */
        if (A.shift) looper_track_solo(&L, (uint8_t)pad, !L.trk[pad].solo);
        else looper_track_mute(&L, (uint8_t)pad, !L.trk[pad].mute);
        return;
    }
    if (S.play.full_level) vel = 127;
    voice_stop(&A.pv[pad]);
    switch (S.play.pad_mode) {
    case PADS_NOTES: {
        uint8_t n; voice_notes(N_KEYS + pad, &n);
        voice_start(&A.pv[pad], &n, 1, vel, false);
        break; }
    case PADS_CC:
        send3(active_dest(), 0xB0, (uint8_t)(PAD_CC0 + pad), 127);
        looper_input_cc(&L, (uint8_t)(PAD_CC0 + pad), 127);
        break;
    case PADS_PROGRAM: {
        uint8_t m[2] = { (uint8_t)(0xC0 | dest_ch(active_dest())), (uint8_t)pad };
        midi_send(dest_outs(active_dest()), m, 2);
        snprintf(b, sizeof b, "%d", pad + 1); popup_msg("PROGRAM", b);
        break; }
    default: {
        uint8_t notes[8];
        int n = voice_notes(N_KEYS + pad, notes);
        voice_start(&A.pv[pad], notes, n, vel, S.play.arp_on);
        A.chord_pad = (int8_t)pad; A.chord_serial++; A.chord_ms = g_ms;
        break; }
    }
}

static void pad_off(int pad)
{
    if (S.play.pad_mode == PADS_CC && !A.bank_slots && !A.step_edit && !A.tracks_view && A.pv[pad].n == 0) {
        send3(active_dest(), 0xB0, (uint8_t)(PAD_CC0 + pad), 0);
        looper_input_cc(&L, (uint8_t)(PAD_CC0 + pad), 0);
    }
    if (A.pv[pad].held && S.play.pad_mode == PADS_CHORDS) A.chord_ms = g_ms;
    voice_stop(&A.pv[pad]);
}

/* ------------------------------------------------------------------ knobs
 * The input layer reports ticks of the endless knobs (2 degrees of turn each) with the time per tick. One curve for
 * every parameter: turning slowly, a step takes knob_tps(range) ticks, from the parameter's number of values: one for
 * a 0-127 value, more for short lists (about 16 / sqrt(range): 2 for the 79 scales and styles, 5 for the 12 keys, 12
 * for on/off), so a list moves one entry at a time. Turning faster multiplies the ticks, up to KNOB_ACCEL times at a
 * tick every KNOB_FAST_MS, so a quick turn still crosses a long range. */
#define KNOB_SLOW_MS 25                        /* a tick every 25 ms or slower (80 degrees/s): exact, no acceleration */
#define KNOB_FAST_MS 4                         /* a tick every 4 ms (500 degrees/s): full acceleration */
#define KNOB_ACCEL   6
static struct { int ticks, ms; } kev;          /* the knob event being handled */
static int32_t knob_acc[N_KNOBS];              /* ticks toward the next step, Q8 */

static int isqrt(int v) { int r = 0; while ((r + 1) * (r + 1) <= v) r++; return r; }
static int knob_tps(int range)                 /* ticks per step at slow speed: round(16 / sqrt(range)), at least 1 */
{
    int s = isqrt(range * 256);
    int t = s ? (256 + s / 2) / s : 1;
    return t < 1 ? 1 : t;
}
static int turn(int k, int range)              /* steps the knob event moves a parameter of `range` values */
{
    int ms = kev.ms, a = ms >= KNOB_SLOW_MS ? 256 : ms <= KNOB_FAST_MS ? KNOB_ACCEL * 256
                       : 256 + (KNOB_SLOW_MS - ms) * (KNOB_ACCEL - 1) * 256 / (KNOB_SLOW_MS - KNOB_FAST_MS);
    if (ms >= KNOB_IDLE_MS || (int64_t)knob_acc[k] * kev.ticks < 0) knob_acc[k] = 0;   /* a new gesture or a reversal */
    knob_acc[k] += kev.ticks * a;
    int32_t per = knob_tps(range) * 256, st = knob_acc[k] / per;
    knob_acc[k] -= st * per;
    return (int)st;
}

static void knob_step_edit(int k)            /* K1-K7; K8 keeps its music-layer job (tempo) */
{
    static const char *const N[7] = { "NOTE", "VELOCITY", "GATE", "PROB", "RATCHET", "ACCENT", "SWING" };
    loop_step_t s; step_get(&s);
    bool had = s.n > 0;
    char t[8] = "";
    int v = 0, lo = 0, hi = 127;
    switch (k) {
    case 0: if (!had) { s.n = 1; s.note[0] = A.last_note; }
            { int dn = turn(k, 128); for (int i = 0; i < s.n; i++) s.note[i] = (uint8_t)clampi(s.note[i] + dn, 0, 127); }
            v = s.note[0]; snprintf(t, sizeof t, "%s%d", NOTE_NAMES[v % 12], v / 12 - 2); break;
    case 1: s.vel = (uint8_t)clampi(s.vel + turn(k, 127), 1, 127); v = s.vel; lo = 1; break;
    case 2: s.gate = (uint16_t)clampi(s.gate + turn(k, (int)looper_track_len(&L, L.active) - 1), 1, (int)looper_track_len(&L, L.active) - 1);
            v = s.gate * 100 / grid(); hi = 800; break;
    case 3: s.prob = (uint8_t)clampi(s.prob + turn(k, 101), 0, 100); v = s.prob; hi = 100; break;
    case 4: s.ratchet = (uint8_t)clampi(s.ratchet + turn(k, LOOP_MAX_RATCHET), 1, LOOP_MAX_RATCHET); v = s.ratchet; lo = 1; hi = LOOP_MAX_RATCHET; break;
    case 5: if (turn(k, 2)) s.accent = !s.accent; v = s.accent; hi = 1; strcpy(t, ONOFF[s.accent]); break;
    default: looper_track_swing(&L, L.active, (uint8_t)clampi(L.trk[L.active].swing + turn(k, 26), 50, 75));
             popup_knob(k + 1, N[k], L.trk[L.active].swing, 50, 75, NULL, "%"); return;
    }
    if (had || k == 0) looper_step_set(&L, L.active, A.step_sel, grid(), &s);
    popup_knob(k + 1, N[k], v, lo, hi, t[0] ? t : NULL, k == 3 ? "%" : k == 2 ? "%" : NULL);
}

static void knob(int k, int ticks, int ms)
{
    kev.ticks = ticks; kev.ms = ms;
    char t[8];
    if (A.step_edit && !A.shift && !A.arp_held && k < 7) { knob_step_edit(k); return; }
    if (A.arp_held) {                              /* ARP held: the printed labels DIVISION .. BPM */
        A.arp_used = true;
        switch (k) {
        case 0: ARP.rate = (uint8_t)clampi(ARP.rate + turn(k, ARP_RATE_COUNT), 0, ARP_RATE_COUNT - 1);
                popup_knob(1, "DIVISION", ARP.rate, 0, ARP_RATE_COUNT - 1, ARP_RATE_NAMES[ARP.rate], NULL); break;
        case 1: ARP.swing = (uint8_t)clampi(ARP.swing + turn(k, 26), 50, 75); popup_knob(2, "SWING", ARP.swing, 50, 75, NULL, "%"); break;
        case 2: ARP.mode = (arp_mode_t)clampi(ARP.mode + turn(k, ARP_MODE_COUNT), 0, ARP_MODE_COUNT - 1); ARP.dirty = true;
                { char m[8]; text_upper(m, sizeof m, ARP_MODE_NAMES[ARP.mode]); popup_knob(3, "MODE", ARP.mode, 0, ARP_MODE_COUNT - 1, m, NULL); } break;
        case 3: ARP.octaves = (uint8_t)clampi(ARP.octaves + turn(k, 4), 1, 4); ARP.dirty = true;
                popup_knob(4, "OCT", ARP.octaves, 1, 4, NULL, NULL); break;
        case 4: if (turn(k, 2)) { ARP.latch = !ARP.latch; if (!ARP.latch) arp_clear(&ARP); }
                popup_knob(5, "LATCH", ARP.latch, 0, 1, ONOFF[ARP.latch], NULL); break;
        case 5: if (turn(k, 2)) S.tempo.follow ^= 1;
                popup_knob(6, "SYNC", S.tempo.follow, 0, 1, S.tempo.follow ? "MIDI" : "INT", NULL); break;
        case 6: ARP.gate = (uint8_t)clampi(ARP.gate + turn(k, 96), 5, 100); popup_knob(7, "GATE", ARP.gate, 5, 100, NULL, "%"); break;
        default: S.tempo.bpm = (uint16_t)clampi(S.tempo.bpm + turn(k, ENGINE_BPM_MAX - ENGINE_BPM_MIN + 1), ENGINE_BPM_MIN, ENGINE_BPM_MAX);
                 popup_knob(8, "BPM", S.tempo.bpm, ENGINE_BPM_MIN, ENGINE_BPM_MAX, NULL, NULL); break;
        }
        return;
    }
    loop_sound_t snd = L.trk[L.active].sound;     /* the active track's effects (SHIFT layer, octaver, shadow) */
    fx_params_t *f = &snd.fx;
    if (A.shift) {                                 /* SHIFT: the effects bank */
        switch (k) {
        case 0: f->drift = (uint8_t)clampi(f->drift + turn(k, FX_DRIFT_MAX + 1), 0, FX_DRIFT_MAX);
                popup_knob(1, "DRIFT", f->drift, 0, FX_DRIFT_MAX, f->drift ? NULL : "OFF", NULL); break;
        case 1: f->shift = (int8_t)clampi(f->shift + turn(k, 2 * FX_SHIFT_MAX + 1), -FX_SHIFT_MAX, FX_SHIFT_MAX);
                popup_knob(2, "SCL SHIFT", f->shift, -FX_SHIFT_MAX, FX_SHIFT_MAX, f->shift ? NULL : "OFF", NULL); break;
        case 2: f->echo = (uint8_t)clampi(f->echo + turn(k, FX_ECHO_MAX + 1), 0, FX_ECHO_MAX);
                popup_knob(3, "ECHO", f->echo, 0, FX_ECHO_MAX, f->echo ? NULL : "OFF", NULL); break;
        case 3: f->strum_ms = (uint8_t)clampi(f->strum_ms + turn(k, FX_STRUM_MAX + 1), 0, FX_STRUM_MAX);
                popup_knob(4, "STRUM", f->strum_ms, 0, FX_STRUM_MAX, f->strum_ms ? NULL : "OFF", "MS"); break;
        case 4: f->gate = (uint8_t)clampi(f->gate + turn(k, GATE_PATTERNS), 0, GATE_PATTERNS - 1);
                text_upper(t, sizeof t, GATE_NAMES[f->gate]); popup_knob(5, "GATE", f->gate, 0, GATE_PATTERNS - 1, t, NULL); break;
        case 5: f->ratchet = (uint8_t)clampi(f->ratchet + turn(k, FX_RATCHET_MAX + 1), 0, FX_RATCHET_MAX);
                snprintf(t, sizeof t, "X%d", f->ratchet + 1); popup_knob(6, "RATCHET", f->ratchet, 0, FX_RATCHET_MAX, f->ratchet ? t : "OFF", NULL); break;
        case 6: stutter_set((uint8_t)clampi(A.stutter + turn(k, N_STUTTER), 0, N_STUTTER - 1), A.freeze);
                popup_knob(7, "STUTTER", A.stutter, 0, N_STUTTER - 1, STUTTER_NAMES[A.stutter], NULL); break;
        default: A.speed = (uint8_t)clampi(A.speed + turn(k, 3), 0, 2);
                 popup_knob(8, "SPEED", A.speed, 0, 2, SPEED_NAMES[A.speed], NULL); break;
        }
        looper_track_sound(&L, L.active, &snd);
        return;
    }
    if (A.cc_knobs) {                              /* PLUGIN/DAW: plain controllers on the active track */
        char n[10];
        A.cc_val[k] = (uint8_t)clampi(A.cc_val[k] + turn(k, 128), 0, 127);
        send3(active_dest(), 0xB0, (uint8_t)(KNOB_CC0 + k), A.cc_val[k]);
        looper_input_cc(&L, (uint8_t)(KNOB_CC0 + k), A.cc_val[k]);
        snprintf(n, sizeof n, "CC %d", KNOB_CC0 + k);
        popup_knob(k + 1, n, A.cc_val[k], 0, 127, NULL, NULL);
        return;
    }
    switch (k) {                                   /* the music layer */
    case 0: TH.root = (uint8_t)wrapi(TH.root + turn(k, 12), 12);
            popup_knob(1, "KEY", TH.root, 0, 11, NOTE_NAMES[TH.root], NULL); break;
    case 1: { int s = clampi(sound_index() + turn(k, sound_count()), 0, sound_count() - 1);
              if (s != sound_index()) sound_set(s);
              popup_list(S.play.style == STYLE_NONE ? "SCALE" : "STYLE", sound_name(sound_index())); } break;
    case 2: S.play.voicing = (uint8_t)clampi(S.play.voicing + turn(k, VOICE_COUNT), 0, VOICE_COUNT - 1);
            text_upper(t, sizeof t, VOICE_NAMES[S.play.voicing]); popup_knob(3, "PAD VOICE", S.play.voicing, 0, VOICE_COUNT - 1, t, NULL); break;
    case 3: f->octaver = (uint8_t)clampi(f->octaver + turn(k, OCT_COUNT), 0, OCT_COUNT - 1);
            looper_track_sound(&L, L.active, &snd);
            text_upper(t, sizeof t, OCTAVER_NAMES[f->octaver]); popup_knob(4, "OCTAVER", f->octaver, 0, OCT_COUNT - 1, t, NULL); break;
    case 4: { int ch = clampi(L.trk[L.active].ch + turn(k, 16), 0, 15);
              if (ch != L.trk[L.active].ch) { arp_clear(&ARP); looper_track_channel(&L, L.active, (uint8_t)ch); }
              popup_knob(5, "CHANNEL", ch + 1, 1, 16, NULL, NULL); } break;
    case 5: f->harmony = (uint8_t)clampi(f->harmony + turn(k, HARM_COUNT), 0, HARM_COUNT - 1);
            looper_track_sound(&L, L.active, &snd);
            text_upper(t, sizeof t, HARMONY_NAMES[f->harmony]); popup_knob(6, "SHADOW", f->harmony, 0, HARM_COUNT - 1, t, NULL); break;
    case 6: { int i = 0; while (i < N_LOOP_LENS - 1 && LOOP_LENS[i] < L.length) i++;
              i = clampi(i + turn(k, N_LOOP_LENS), 0, N_LOOP_LENS - 1);
              if (LOOP_LENS[i] != L.length) looper_set_length(&L, LOOP_LENS[i]);
              if (L.length % LOOP_BAR) snprintf(t, sizeof t, "1/2"); else snprintf(t, sizeof t, "%d", L.length / LOOP_BAR);
              popup_knob(7, "LOOP LEN", i, 0, N_LOOP_LENS - 1, t, "BAR"); } break;
    default: S.tempo.bpm = (uint16_t)clampi(S.tempo.bpm + turn(k, ENGINE_BPM_MAX - ENGINE_BPM_MIN + 1), ENGINE_BPM_MIN, ENGINE_BPM_MAX);
             popup_knob(8, "TEMPO", S.tempo.bpm, ENGINE_BPM_MIN, ENGINE_BPM_MAX, NULL, "BPM"); break;
    }
}

/* ------------------------------------------------------------------ menu rows (app_menu.c groups them into tabs) */
static const char *const MENU_NAMES[MI_COUNT] = {
    "THEME", "TRACK CHANNEL", "TRACK OUTPUT", "TRACK MUTE", "TRACK SOLO", "TRACK LENGTH", "TRACK SWING",
    "CLEAR TRACK", "CLEAR PATTERN", "KEY MAP", "SCALE CHORDS", "PAD OCTAVE", "QUANTIZE", "ARP GATE", "ARP ACCENT",
    "ARP RATCHET", "REPEAT RATE", "CLOCK", "CLOCK OUT", "CLICK CHANNEL", "SONG", "BEND RANGE", "GLIDE DEPTH",
    "HARDWARE TEST" };
static int quant_index(void) { for (int i = 0; i < N_QUANT; i++) if (QUANT[i] == L.quant) return i; return 0; }

void menu_row(int i, char *name, int nn, char *v, int nv)
{
    const loop_track_t *t = &L.trk[L.active];
    snprintf(name, (size_t)nn, "%s", MENU_NAMES[i]);
    switch (i) {
    case MI_THEME: snprintf(v, (size_t)nv, "%s", THEMES[S.dev.theme % N_THEMES]->name); break;
    case MI_TRK_CH: snprintf(v, (size_t)nv, "T%d CH %d", L.active + 1, t->ch + 1); break;
    case MI_TRK_OUT: snprintf(v, (size_t)nv, "%s", OUT_NAMES[t->outs & DEST_ALL]); break;
    case MI_TRK_MUTE: snprintf(v, (size_t)nv, "%s", ONOFF[t->mute]); break;
    case MI_TRK_SOLO: snprintf(v, (size_t)nv, "%s", ONOFF[t->solo]); break;
    case MI_TRK_LEN: snprintf(v, (size_t)nv, "%d STEPS", t->steps); break;
    case MI_TRK_SWING: snprintf(v, (size_t)nv, "%d%%", t->swing); break;
    case MI_KEYMAP: snprintf(v, (size_t)nv, "%s", KEYMAP_NAMES[TH.keymap]); break;
    case MI_FLAVOUR: text_upper(v, (size_t)nv, FLAVOUR_NAMES[S.play.flavour]); break;
    case MI_PAD_OCT: snprintf(v, (size_t)nv, "%+d", S.play.pad_octave); break;
    case MI_QUANT: snprintf(v, (size_t)nv, "%s", QUANT_NAMES[quant_index()]); break;
    case MI_ARP_GATE: snprintf(v, (size_t)nv, "%d%%", ARP.gate); break;
    case MI_ARP_ACCENT: snprintf(v, (size_t)nv, "%s", ONOFF[ARP.accent]); break;
    case MI_ARP_RATCHET: snprintf(v, (size_t)nv, "X%d", ARP.ratchet); break;
    case MI_REPEAT: snprintf(v, (size_t)nv, "%s", ARP_RATE_NAMES[S.play.repeat_rate]); break;
    case MI_CLOCK: snprintf(v, (size_t)nv, "%s", S.tempo.follow ? "FOLLOW" : "INTERNAL"); break;
    case MI_CLOCK_OUT: snprintf(v, (size_t)nv, "%s", OUT_NAMES[S.tempo.clock_out & DEST_ALL]); break;
    case MI_CLICK_CH: snprintf(v, (size_t)nv, "%d", S.tempo.click_ch + 1); break;
    case MI_SONG: snprintf(v, (size_t)nv, S.song.n ? "%d STEPS" : "EMPTY", S.song.n); break;
    case MI_BEND_RANGE: snprintf(v, (size_t)nv, "%d ST", S.wheel.range); break;
    case MI_GLIDE_DEPTH: snprintf(v, (size_t)nv, "%d ST", S.wheel.glide); break;
    default: snprintf(v, (size_t)nv, "PUSH"); break;
    }
}

bool menu_action(int i)                  /* push on an action row; true = it was one */
{
    char b[20];
    switch (i) {
    case MI_CLEAR_TRACK: looper_clear_track(&L, L.active); snprintf(b, sizeof b, "TRACK %d", L.active + 1); popup_msg("CLEARED", b); return true;
    case MI_CLEAR_PATTERN: looper_clear(&L); snprintf(b, sizeof b, "PATTERN %d", S.play.pattern + 1); popup_msg("CLEARED (UNDO)", b); return true;
    case MI_SONG: S.song.n = 0; song_stop(&SONG); popup_msg("SONG", "CLEARED"); return true;
    case MI_HWTEST: all_notes_off(); A.menu = false; A.hwtest = true; diag_open(); return true;
    default: return false;
    }
}

void menu_adjust(int i, int d)
{
    loop_track_t *t = &L.trk[L.active];
    switch (i) {
    case MI_THEME: S.dev.theme = (uint8_t)wrapi(S.dev.theme + d, N_THEMES); break;
    case MI_TRK_CH: arp_clear(&ARP); looper_track_channel(&L, L.active, (uint8_t)clampi(t->ch + d, 0, 15)); break;
    case MI_TRK_OUT: looper_track_outputs(&L, L.active, (uint8_t)clampi(t->outs + d, DEST_USB, DEST_ALL)); break;
    case MI_TRK_MUTE: looper_track_mute(&L, L.active, d > 0); break;
    case MI_TRK_SOLO: looper_track_solo(&L, L.active, d > 0); break;
    case MI_TRK_LEN: looper_track_steps(&L, L.active, (uint16_t)clampi(t->steps + d, 1, LOOP_MAX_LEN / grid())); break;
    case MI_TRK_SWING: looper_track_swing(&L, L.active, (uint8_t)clampi(t->swing + d, 50, 75)); break;
    case MI_KEYMAP: TH.keymap = (keymap_t)clampi(TH.keymap + d, 0, KEYMAP_COUNT - 1); break;
    case MI_FLAVOUR: S.play.flavour = (uint8_t)clampi(S.play.flavour + d, 0, F_COUNT - 1); break;
    case MI_PAD_OCT: S.play.pad_octave = (int8_t)clampi(S.play.pad_octave + d, ENGINE_OCT_MIN, ENGINE_OCT_MAX); break;
    case MI_QUANT: L.quant = QUANT[clampi(quant_index() + d, 0, N_QUANT - 1)]; break;
    case MI_ARP_GATE: ARP.gate = (uint8_t)clampi(ARP.gate + d, 5, 100); break;
    case MI_ARP_ACCENT: ARP.accent = d > 0; break;
    case MI_ARP_RATCHET: ARP.ratchet = (uint8_t)clampi(ARP.ratchet + d, 1, 4); break;
    case MI_REPEAT: S.play.repeat_rate = (uint8_t)clampi(S.play.repeat_rate + d, 0, ARP_RATE_COUNT - 1); break;
    case MI_CLOCK: S.tempo.follow = d > 0; break;
    case MI_CLOCK_OUT: S.tempo.clock_out = (uint8_t)clampi(S.tempo.clock_out + d, 0, DEST_ALL); break;
    case MI_CLICK_CH: S.tempo.click_ch = (uint8_t)clampi(S.tempo.click_ch + d, 0, 15); break;
    case MI_BEND_RANGE:
        S.wheel.range = (uint8_t)clampi(S.wheel.range + d, WFX_RANGE_MIN, WFX_RANGE_MAX);
        if (S.wheel.glide > S.wheel.range) S.wheel.glide = S.wheel.range;
        break;
    case MI_GLIDE_DEPTH: S.wheel.glide = (uint8_t)clampi(S.wheel.glide + d, 1, S.wheel.range); break;
    default: break;
    }
}


/* ------------------------------------------------------------------ encoder */
static void encoder(int d)
{
    char b[20];
    if (A.menu) { menu_encoder(d); return; }
    if (A.loop_held) {                           /* LOOP held + encoder: loop length in bars (or half a bar) */
        A.loop_used = true;
        int bars = L.length / LOOP_BAR, nb = clampi((L.length < LOOP_BAR ? 0 : bars) + d, 0, LOOP_MAX_LEN / LOOP_BAR);
        looper_set_length(&L, (uint16_t)(nb ? nb * LOOP_BAR : LOOP_BAR / 2));
        if (L.length < LOOP_BAR) snprintf(b, sizeof b, "1/2"); else snprintf(b, sizeof b, "%d", L.length / LOOP_BAR);
        popup_knob(0, "LOOP LEN", L.length, LOOP_BAR / 2, LOOP_MAX_LEN, b, "BAR");
        return;
    }
    if (A.arp_held) {                            /* ARP screen: the arp modes */
        A.arp_used = true;
        ARP.mode = (arp_mode_t)clampi(ARP.mode + d, 0, ARP_MODE_COUNT - 1); ARP.dirty = true;
        popup_list("ARP MODE", ARP_MODE_NAMES[ARP.mode]);
        return;
    }
    if (A.step_edit && A.shift) {                /* step edit, SHIFT + encoder: the track's length in steps */
        looper_track_steps(&L, L.active, (uint16_t)clampi(L.trk[L.active].steps + d, 1, LOOP_MAX_LEN / grid()));
        popup_knob(0, "TRACK LENGTH", L.trk[L.active].steps, 1, LOOP_MAX_LEN / grid(), NULL, "ST");
        return;
    }
    if (A.step_edit) { A.step_sel = (uint16_t)wrapi(A.step_sel + d, L.trk[L.active].steps); A.page_manual = true; return; }
    if (A.tracks_view) { track_set(L.active + d); return; }
    switch (A.focus) {                           /* HOME */
    case FOCUS_STYLE: {
        int s = clampi((S.play.style == STYLE_NONE ? -1 : S.play.style) + d, -1, PACK_COUNT - 1);
        if (s < 0) { sound_set(TH.scale % (SCALE_COUNT - 1)); popup_list("CHORD STYLE", "SCALE CHORDS"); }
        else { sound_set(SCALE_COUNT - 1 + s); popup_list("CHORD STYLE", PACKS[s].name); }
        break; }
    case FOCUS_FLAVOUR:
        S.play.flavour = (uint8_t)clampi(S.play.flavour + d, 0, F_COUNT - 1);
        popup_list("SCALE CHORDS", FLAVOUR_NAMES[S.play.flavour]); break;
    case FOCUS_SCALE:
        sound_set(clampi(TH.scale + d, 0, SCALE_COUNT - 2)); popup_list("SCALE", SCALES[TH.scale].name); break;
    case FOCUS_KEYMAP:
        TH.keymap = (keymap_t)clampi(TH.keymap + d, 0, KEYMAP_COUNT - 1);
        popup_list("KEY MAP", KEYMAP_NAMES[TH.keymap]); break;
    default: {
        int s = clampi(sound_index() + d, 0, sound_count() - 1);
        if (s != sound_index()) sound_set(s);
        popup_list(S.play.style == STYLE_NONE ? "SCALE" : "STYLE", sound_name(sound_index()));
        break; }
    }
}

static void encoder_push(void)                 /* released without a pad pressed meanwhile */
{
    if (A.menu) { menu_push(); return; }
    if (A.step_edit) { step_toggle(A.step_sel); return; }
    if (A.focus != FOCUS_SOUND) { A.focus = FOCUS_SOUND; popup_msg("ENCODER", "SOUND"); return; }
    A.tracks_view = !A.tracks_view;
}

/* ------------------------------------------------------------------ buttons */
static bool oct_dn_held, oct_up_held;

static void btn_down(int b)
{
    char v[20];
    switch (b) {
    case BTN_SHIFT: A.shift = true; wheel_shift(true); break;
    case BTN_ENC_PUSH: A.enc_held = true; A.enc_used = false; break;
    case BTN_ARP:
        if (A.shift) { menu_open(TAB_ARP, MI_ARP_GATE); break; }     /* CONFIG */
        A.arp_held = true; A.arp_used = false; break;
    case BTN_REPEAT:
        if (A.shift) { menu_open(TAB_ARP, MI_REPEAT); break; }       /* CONFIG */
        A.rpt_held = true; A.rpt_used = false; break;
    case BTN_LATCH:
        if (A.shift) { S.play.full_level = !S.play.full_level; popup_msg("FULL LEVEL", ONOFF[S.play.full_level]); break; }
        ARP.latch = !ARP.latch; if (!ARP.latch) { arp_clear(&ARP); voice_unlatch_all(); }   /* off: all latched let go */
        popup_msg("LATCH", ONOFF[ARP.latch]); break;
    case BTN_TAP:
        if (A.shift) { S.tempo.click = !S.tempo.click; popup_msg("METRONOME", ONOFF[S.tempo.click]); break; }
        { int bpm = tempo_tap();
          if (bpm >= ENGINE_BPM_MIN && bpm <= ENGINE_BPM_MAX) S.tempo.bpm = (uint16_t)bpm;
          popup_knob(0, "TAP TEMPO", S.tempo.bpm, ENGINE_BPM_MIN, ENGINE_BPM_MAX, NULL, "BPM"); }
        break;
    case BTN_OCT_DN: case BTN_OCT_UP:
        if (A.shift) {
            if (b == BTN_OCT_DN) menu_open(TAB_TRACKS, -1);                         /* PROG EDIT: the tracks */
            else { A.save_armed = !A.save_armed; popup_msg("SAVE", A.save_armed ? "PICK A SLOT PAD" : "CANCELLED"); }
            break;
        }
        if (b == BTN_OCT_DN) oct_dn_held = true; else oct_up_held = true;
        if (oct_dn_held && oct_up_held) S.play.octave = 0;
        else S.play.octave = (int8_t)clampi(S.play.octave + (b == BTN_OCT_UP ? 1 : -1), ENGINE_OCT_MIN, ENGINE_OCT_MAX);
        snprintf(v, sizeof v, "%+d", S.play.octave);
        popup_knob(0, "OCTAVE", S.play.octave, ENGINE_OCT_MIN, ENGINE_OCT_MAX, v, NULL); break;
    case BTN_BANK:
        A.bank_slots = !A.bank_slots; A.save_armed = false;
        popup_msg("PADS", A.bank_slots ? "PATTERN SLOTS" : PAD_MODE_NAMES[S.play.pad_mode]); break;
    case BTN_MINUS: case BTN_PLUS: {
        int dir = b == BTN_PLUS ? 1 : -1;
        if (A.menu) menu_step(dir);                                /* the menu: slots and tabs */
        else if (A.shift) pattern_select(pattern_target() + dir);
        else if (A.step_edit) step_page(A.step_sel / N_PADS + dir, true);   /* step edit: the pads' page */
        else track_set(L.active + dir);
        break; }
    case BTN_DAW:
        if (A.shift) { song_toggle(); break; }                     /* USER PRESETS: the song of patterns */
        A.cc_knobs = !A.cc_knobs; popup_msg("KNOBS", A.cc_knobs ? "MIDI CC 24-31" : "MUSIC"); break;
    case BTN_UNDO:
        if (A.shift) { if (looper_can_redo(&L)) { looper_redo(&L); popup_msg("REDO", ""); } else popup_msg("REDO", "NOTHING TO REDO"); }
        else if (looper_can_undo(&L) || L.recording || L.rec_auto) { looper_undo(&L); popup_msg("UNDO", ""); }
        else popup_msg("UNDO", "NOTHING TO UNDO");
        break;
    case BTN_LOOP:
        if (A.shift) { menu_open(TAB_GLOBAL, -1); break; }          /* GLOBAL */
        A.loop_held = true; A.loop_used = false; break;
    case BTN_PLAY:
        if (A.shift) { if (!L.playing) { play_start(true, false); popup_msg("CONTINUE", ""); } break; }
        if (L.playing) { play_stop(); song_queue(&SONG, -1); }
        else play_start(false, A.armed);                /* armed: PLAY starts the recording right away */
        break;
    case BTN_REC: case BTN_OVERDUB:
        if (A.shift) {
            if (b == BTN_REC) {                         /* CLEAR: the active track, as one undoable take */
                looper_clear_track(&L, L.active);
                snprintf(v, sizeof v, "TRACK %d (UNDO)", L.active + 1); popup_msg("CLEARED", v);
            } else {
                if (!L.rec_auto && !L.playing) play_start(false, false);
                looper_record_auto(&L, !L.rec_auto); popup_msg("AUTOMATION", L.rec_auto ? "RECORDING" : "OFF");
            }
            break;
        }
        if (L.recording || A.armed || A.punch) {        /* either button ends recording or what is armed */
            looper_record(&L, false); A.armed = A.punch = false;
            popup_msg("RECORD", "OFF"); break;
        }
        if (!L.playing) { A.armed = true; popup_msg("RECORD", "ARMED: PLAY OR A NOTE"); break; }
        if (b == BTN_OVERDUB) { A.punch = true; popup_msg("OVERDUB", "FROM THE NEXT BAR"); break; }
        record_start();
        break;
    default: break;
    }
}

static void btn_up(int b)
{
    switch (b) {
    case BTN_SHIFT: A.shift = false; wheel_shift(false); break;
    case BTN_ENC_PUSH: A.enc_held = false; if (!A.enc_used) encoder_push(); break;
    case BTN_ARP:
        if (!A.arp_held) break;
        A.arp_held = false;
        if (!A.arp_used) { all_notes_off(); S.play.arp_on = !S.play.arp_on; popup_msg("ARPEGGIATOR", ONOFF[S.play.arp_on]); }
        break;
    case BTN_REPEAT:
        if (!A.rpt_held) break;
        A.rpt_held = false;
        if (!A.rpt_used) { S.play.repeat_on = !S.play.repeat_on; popup_list("NOTE REPEAT", S.play.repeat_on ? ARP_RATE_NAMES[S.play.repeat_rate] : "OFF"); }
        break;
    case BTN_LOOP:
        if (!A.loop_held) break;
        A.loop_held = false;
        if (!A.loop_used) {
            if (A.menu) menu_close();
            else { char b2[8]; if (L.length < LOOP_BAR) strcpy(b2, "1/2"); else snprintf(b2, sizeof b2, "%d", L.length / LOOP_BAR);
                   popup_knob(0, "LOOP LEN", L.length, LOOP_BAR / 2, LOOP_MAX_LEN, b2, "BAR"); }
        }
        break;
    case BTN_OCT_DN: oct_dn_held = false; break;
    case BTN_OCT_UP: oct_up_held = false; break;
    default: break;
    }
}

/* ------------------------------------------------------------------ wheels (the mod wheel's effects: app_wheel.c) */
static void wheel(int w, int v)
{
    if (w == WHEEL_PITCH) { A.bend = (int16_t)v; looper_input_bend(&L, (uint16_t)(v + 8192)); return; }
    wheel_move((uint8_t)v);
}

/* ------------------------------------------------------------------ MIDI in: clock and transport */
void app_midi_realtime(uint8_t c)
{
    if (!S.tempo.follow) return;
    switch (c) {
    case 0xF8: tempo_midi_clock(); break;
    case 0xFA: case 0xFB:                          /* Start / Continue */
        if (c == 0xFA) { tempo_ext_start(); arp_reset_phase(&ARP); set_pos(0); }
        else if (resume_on_start) set_pos(stop_pos);
        if (L.playing || resume_on_start || c == 0xFA) {
            resume_on_start = false;
            looper_play(&L, true);
            looper_jump(&L, (uint16_t)((pos_q8 >> 8) % L.length));
            await_clock = true;
        }
        clock_out(c);
        break;
    case 0xFC:                                     /* Stop: pause; the next Start or Continue resumes */
        if (L.playing) { stop_pos = (uint16_t)(pos_q8 >> 8); looper_play(&L, false); resume_on_start = true; store_save(); }
        clock_out(c);
        break;
    default: break;
    }
}

void app_midi_song_position(uint16_t spp)
{
    if (!S.tempo.follow) return;
    tempo_song_position(spp);
    set_pos((uint32_t)spp * 24u);                  /* 16ths -> 96 PPQN */
    stop_pos = (uint16_t)((pos_q8 >> 8) % L.length);
    if (L.playing) { looper_jump(&L, stop_pos); await_clock = true; }
}

/* ------------------------------------------------------------------ clock ticks */
static uint8_t repeat_tick;
static uint32_t click_off_ms; static uint8_t click_note;

static void on_tick(uint32_t tc)
{
    if (tc % 24 == 0) {                            /* a beat (its LED flash: the timer, board.h) */
        if (S.tempo.click && L.playing) {
            if (click_note) send3(dest_make(S.tempo.click_ch, DEST_ALL), 0x80, click_note, 0);
            bool bar = loop_pos96() % LOOP_BAR < LOOP_PPQN;
            click_note = bar ? 76 : 77;            /* GM high / low wood block, louder on the bar */
            send3(dest_make(S.tempo.click_ch, DEST_ALL), 0x90, click_note, bar ? 127 : 90);
            click_off_ms = g_ms + CLICK_MS;
        }
    }
    if (tc % 6 == 0) fx_step16((uint8_t)((tc / 6) & 15), g_ms);
    wheel_tick(tc);                                /* before the arp: a stutter slice restarts its pattern */
    if (S.play.arp_on) arp_tick(&ARP, g_ms);
    if (S.play.repeat_on && ++repeat_tick >= ARP_RATE_TICKS[S.play.repeat_rate]) {
        repeat_tick = 0;
        for (int p = 0; p < N_PADS; p++) if (A.pv[p].held && !A.pv[p].to_arp) {
            voice_restrike(&A.pv[p]);
            record_notes(&A.pv[p], 0); record_notes(&A.pv[p], A.pv[p].vel);
        }
    }
}

/* ------------------------------------------------------------------ events */
static void event(const input_ev_t *e)
{
    switch (e->type) {
    case EV_KEY_ON: key_on(e->a, e->b); break;
    case EV_KEY_OFF: voice_stop(&A.kv[e->a]); break;
    case EV_PAD_ON: pad_on(e->a, e->b); break;
    case EV_PAD_OFF: pad_off(e->a); break;
    case EV_KNOB: knob(e->a, e->d, e->v); break;
    case EV_ENC: encoder(e->d); break;
    case EV_BTN_DOWN:
        if (A.enc_held && e->a != BTN_ENC_PUSH) A.enc_used = true;
        btn_down(e->a); break;
    case EV_BTN_UP: btn_up(e->a); break;
    case EV_WHEEL: wheel(e->a, e->d); break;
    case EV_PEDAL: {                               /* sustain (pull-up: a closed pedal pulls the pin low) */
        uint8_t v = e->b ? 0 : 127;
        send3(active_dest(), 0xB0, 64, v);
        looper_input_cc(&L, 64, v);
        break; }
    default: break;
    }
}

/* A flash sector erase stops the main loop for up to ERASE_MAX_US and holds the USB interrupt (storage.c); the timer
 * keeps running: clock bytes and staged notes on DIN are never late. An erase starts only when it delays nothing else:
 *   - nothing waits for USB (a byte queued behind a busy endpoint leaves only after the erase: the 40.03 late tick)
 *   - not following a MIDI clock (an incoming clock and its DIN thru would wait out the erase)
 *   - ERASE_WINDOW_US before the next USB clock byte (written when the timer emits its tick), and while playing before
 *     the engine handles the next tick and the next loop event; no click to end, no effect or arp scheduled; the
 *     player is not touching the unit
 * With USB clock out that needs a tick period longer than the window (about 130 BPM stopped, 120 BPM playing);
 * faster, erases wait. Only when the store has no erased sector left (a save waits for one) and the transport is
 * stopped does an erase go in the next gap with USB idle: DIN stays exact, the stopped USB clock may be one tick late,
 * and the save is not lost to a power cut. */
#define ERASE_MAX_US 16000                     /* AT32F405 datasheet: 2 KiB sector erase, max */
#define ERASE_WINDOW_US (ERASE_MAX_US + 2000)  /* + the engine pass after the erase that writes what is due */
bool app_quiet(void)
{
    if (!storage_pending() || inputs_idle_ms() < KNOB_IDLE_MS || fx_scheduled() || ARP.nheld || L.nsnd || A.hwtest) return false;
    if (tempo_external() || !midi_usb_idle()) return false;
    if (click_note && (int32_t)(click_off_ms - g_ms) * 1000 < ERASE_WINDOW_US) return false;
    if (L.playing) {
        uint64_t due_us = (uint64_t)looper_next_due(&L) * tempo_us_per_tick(S.tempo.bpm) / SPEED_UNITS[A.speed];
        if (due_us < ERASE_WINDOW_US || tempo_us_to_next() < ERASE_WINDOW_US) return false;
    }
    bool starved = !L.playing && storage_stats().free == 0;
    if ((clock_outs() & DEST_USB) && !starved && tempo_us_to_out() < ERASE_WINDOW_US) return false;
    return true;
}

/* Everything with a deadline: clock ticks, the looper, the arp, the effects' scheduler, the mod wheel, MIDI out.
 * Runs once per main-loop pass and, while a frame renders, from the board's timed service (view_poll), so MIDI timing
 * does not depend on drawing. Touches only engine state, never the view model or the framebuffer. The engine runs
 * tempo_lead_us() ahead of the clock out: what a tick sends is staged for the tick's time, the rest of the clock-driven
 * output (between ticks) for now + the lead (midi.h). */
void app_service(void)
{
    static uint32_t last;
    uint32_t c = cycles();
    if (last) diag_midi_wait(cycles_us(c - last));
    last = c;
    int ticks = tempo_poll(S.tempo.bpm, S.tempo.follow, clock_din());
    uint32_t lead_t = tempo_lead_us() / 20u, eng_now = g_ticks + lead_t;
    uint32_t at = (int32_t)(eng_now - eng_prev) < 50000 ? eng_prev : eng_now;   /* (a run a second ago: from now) */
    midi_clock_usb((clock_outs() & DEST_USB) && !tempo_external());
    ARP.tick_ms = tempo_us_per_tick(S.tempo.bpm) / 1000;
    if (!ARP.tick_ms) ARP.tick_ms = 1;
    for (int t = 0; t < ticks; t++) {
        uint32_t k = tempo_tick_count() - (uint32_t)(ticks - 1 - t), due = tempo_tick_due(k);
        if (lead_t) midi_stage(true, due);
        if ((int32_t)(due - at) > 0) at = due;
        if (await_clock) { await_clock = false; interp_last = clk_q8; }   /* this clock is the position MIDI set */
        else clk_q8 += SPEED_UNITS[A.speed] * 256u;
        on_tick(k);
    }
    /* the rest is what the engine time passed since its last run released: due from there (a tick handled now: from
     * the tick) */
    if (lead_t) midi_stage(true, at);
    eng_prev = eng_now;
    if (click_note && (int32_t)(g_ms - click_off_ms) >= 0) {
        send3(dest_make(S.tempo.click_ch, DEST_ALL), 0x80, click_note, 0); click_note = 0;
    }
    wheel_poll();
    voices_poll();
    loop_update();
    arp_poll(&ARP, g_ms);
    FX.echo_ms = ARP.tick_ms * 18;                 /* dotted 1/8 */
    FX.ratchet_ms = ARP.tick_ms * 3;               /* 1/32 */
    FX.shimmer_ms = ARP.tick_ms * 12;              /* 1/8 */
    fx_poll(g_ms);
    midi_stage(false, 0);
    midi_flush();
}

void app_poll(void)
{
    input_ev_t e;
    app_service();                                 /* time first: a note played now records at now */
    while (inputs_pop(&e)) {
        if (A.hwtest) { if (!diag_event(&e)) A.hwtest = false; }
        else if (!view_boot_take(&e)) event(&e);
    }
    if (!L.playing && SONG.queued >= 0 && store_switch(SONG.queued) != 0) song_queue(&SONG, -1);   /* a delayed switch */
    step_follow();
    store_poll();
    view_poll();
    diag_poll();
}

void app_init(bool hext)
{
    diag_init(hext);
    engine_defaults(&S);
    FX.out = fx_out;
    fx_init(&FX);
    arp_init(&ARP, arp_out, NULL);
    looper_init(&L, loop_out, loop_wrap, NULL);
    song_init(&SONG, &S.song);
    A.chord_pad = -1;
    A.speed = 1;
    A.last_note = 60;
    store_init();                                  /* settings and the current pattern */
    engine_apply(&S, &TH, &ARP, &L);
    wheel_init();
    ARP.theory = &TH; FX.theory = &TH; FX.params = track_fx;
    store_ready();
    view_init();
}
