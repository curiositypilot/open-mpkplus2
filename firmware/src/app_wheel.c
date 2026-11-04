/* OPEN MPK4: the mod wheel. Every track has its own effect (core/wheelfx.h, looper.h loop_sound_t.wheel); the active
 * track's turns the wheel into a request every main-loop pass and this file applies it, on that track only (its live
 * notes and its loop playback), through what the engine already has: the fx.c stage's wheel group (layers, repeats,
 * strum, the loop's voicing; on the active track), the voicing app_voice.c gives what is held and the arp, the arp
 * division boost, the active track's own loop speed and slice (looper_track_own), CC 11 on its channel and the
 * velocity of its notes. Switching track hands the wheel over: the old track is let go (its loop back on the clock,
 * its notes released, its bend and expression back at rest: every other track's wheel amount rests at 0) and the new
 * track's own effect engages.
 *
 * Pitch bend has one owner per channel, here: what goes out on a channel is the pitch wheel (on the active track's
 * channel) plus the effect's bend (same channel) plus the loop's recorded bend automation on that channel, clamped.
 *
 * Picking: hold SHIFT and move the wheel; the travel is one zone per effect (WFX order, bottom to top). While SHIFT is
 * held the wheel drives no effect. Let go of SHIFT after moving the wheel and the zone's effect plays at once: an
 * effect engaging (picked, or the wheel handed to another track) eases its amount from 0 to where the wheel is over
 * WHEEL_ENGAGE_MS, so nothing jumps and nothing waits (QA 40.02 #31). SHIFT without a wheel move keeps its meaning.
 * The looper records the playing, not the effect. */
#include "app_int.h"
#include "board.h"
#include "app.h"
#include "midi.h"
#include <stdio.h>
#include <string.h>

#define WHEEL_SHOW_MS 1500           /* the effect's view stays up this long after the wheel last moved */
#define WHEEL_ENGAGE_MS 120          /* an effect engaging eases in from 0 to the wheel over this long */
#define BEND_MS       5              /* the effect's own bend moves: at most a message per 5 ms per channel ... */
#define BEND_STEP     16             /* ... and only when it moved this much (the player's wheel always goes at once) */
#define CC11_MS       3              /* SWELL: expression messages at most this often */
#define SWEEP_MS      12             /* picker preview: one wheel step per 12 ms, up and down (3 s) */
#define CLOCK_PPQN    24             /* clock ticks per beat (tempo.h) */
#define NONE          0xFF

static wfx_state_t st;
static wfx_out_t out;                /* the request in effect */
static uint32_t last_ms;
static uint8_t eff;                  /* the wheel position driving the effect */
static uint32_t engage_ms;           /* when the effect playing engaged */
static bool shift_down, picking;
static uint8_t pick, shift_mod;      /* the zone under the wheel; the wheel when SHIFT went down */
static uint8_t wtrk = NONE;          /* the track the effect acts on, as applied */
static uint8_t wch = NONE;           /* ... its channel */
static uint8_t wdest;                /* ... its destination (outputs) */

static uint8_t wfx_on = NONE;        /* ... and the effect, as applied */

static uint8_t wheel_fx(void) { return L.trk[L.active].sound.wheel; }   /* the active track's effect */
static void engage(void)                              /* the effect starts from rest, easing in; the debug stream told */
{
    wfx_reset(&st); engage_ms = g_ms; wfx_on = wheel_fx();
    uint32_t v[] = { L.active, wfx_on };
    static const uint8_t w[] = { 1, 1 };
    midi_debug(DBG_WHEELFX, v, w, 2);
}
static uint8_t engaged(uint8_t w)                     /* the wheel w as the effect engaging takes it: ease-out */
{
    uint32_t t = g_ms - engage_ms;
    if (t >= WHEEL_ENGAGE_MS) return w;
    uint32_t r = WHEEL_ENGAGE_MS - t;                 /* w * (1 - (r / T)^2) */
    return (uint8_t)(w - w * r * r / (WHEEL_ENGAGE_MS * WHEEL_ENGAGE_MS));
}

/* ------------------------------------------------------------------ picking */
static void play(uint8_t fx)
{
    loop_sound_t s = L.trk[L.active].sound;
    s.wheel = fx;
    looper_track_sound(&L, L.active, &s);
    engage();
    A.pop = POP_FX; A.pop_ms = g_ms;
}

void wheel_shift(bool down)
{
    shift_down = down;
    if (down) { shift_mod = A.mod; picking = false; return; }
    if (picking) { picking = false; play(pick); }
}

void wheel_move(uint8_t v)
{
    if (v != A.mod) A.mod_ms = g_ms;                  /* moved (not the first reading at power-up) */
    A.mod = v;
    if (shift_down) {
        if (!picking && (v > shift_mod ? v - shift_mod : shift_mod - v) >= WFX_PICK_HYST) { picking = true; pick = wfx_zone_of(v); }
        if (picking) pick = wfx_zone(v, pick);
    }
}

/* ------------------------------------------------------------------ rhythm on held notes, on the clock: held notes
 * have no attacks of their own, so the repeats the wheel asks for (ratchet, shimmer) come from them as the wheel
 * engages and then on the beat (DENSITY: every division it doubled to), and a stutter slice strikes them again (and
 * restarts the arp's pattern) every slice */
void wheel_tick(uint32_t tc)
{
    if ((out.shimmer || out.ratchet) && tc % (CLOCK_PPQN >> out.rate) == 0) fx_pulse(g_ms);
    uint32_t slice = (uint32_t)out.slice * CLOCK_PPQN / LOOP_PPQN;
    if (!slice || tc % slice) return;
    voices_restrike(active_dest());
    if (S.play.arp_on) arp_reset_phase(&ARP);
}

/* ------------------------------------------------------------------ the active track's loop: its own speed (GLIDE)
 * and slice (STUTTER). Its heard position runs at the effect's speed from where the clock had it; a slice repeats the
 * slice-grid cell holding the track's last note-on (the last thing heard: a slice between two notes would repeat
 * silence, QA 40.02 #33). Back at the clock's speed with no slice, the track rejoins the clock. */
static uint8_t own = NONE;           /* the track moved here */
static uint16_t own_jumps;           /* L.jumps when it started (every playhead jumping ends it) */
static uint32_t vq8;                 /* its heard position before the slice, 96 PPQN units x 256 */
static uint8_t slice_on; static uint16_t slice_at;

void wheel_loop(uint32_t d)
{
    bool want = L.playing && (out.speed != 65536 || out.slice);
    uint8_t t = L.active;
    if (own != NONE && (own != t || !want || L.jumps != own_jumps)) { looper_track_own(&L, own, false); own = NONE; }
    if (!want) return;
    uint32_t len = looper_track_len(&L, t);
    if (own == NONE) {
        looper_track_own(&L, t, true);
        own = t; own_jumps = L.jumps; vq8 = (uint32_t)L.tpos[t] << 8; slice_on = 0;
    }
    vq8 = (uint32_t)((vq8 + ((uint64_t)d * out.speed >> 16)) % (len << 8));
    uint16_t v = (uint16_t)(vq8 >> 8);
    if (out.slice != slice_on) {                      /* a new slice starts on its grid where we are; none: back there */
        slice_on = out.slice;
        if (slice_on) {
            uint16_t on = looper_last_on(&L, t, v);
            slice_at = (uint16_t)((on == LOOP_NO_POS ? v : on) / slice_on * slice_on);
        }
        else looper_track_jump(&L, t, v);
    }
    uint16_t p = slice_on ? (uint16_t)((slice_at + (v + len - slice_at) % len % slice_on) % len) : v, h = looper_heard(&L, t);
    if (slice_on && p < h && (uint32_t)(h - p) < len / 2) looper_track_jump(&L, t, slice_at);   /* the slice again from its start */
    looper_track_move(&L, t, p);
}

/* ------------------------------------------------------------------ pitch bend: one owner per channel */
static int16_t auto_bend[16];        /* the loop's bend automation, per channel */
static uint8_t outs_of[16];          /* outputs each channel's bends went to */
static int16_t sent[16];
static uint32_t sent_ms[16];
static bool force[16];               /* a contributor jumped: its next value goes out at once */
static int16_t player;               /* the pitch wheel as last applied */
static bool was_playing;

void wheel_auto_bend(uint8_t dest, uint16_t v)
{
    uint8_t ch = dest_ch(dest);
    auto_bend[ch] = (int16_t)(v - 8192); outs_of[ch] |= dest_outs(dest); force[ch] = true;
}

static void bends(void)
{
    if (was_playing && !L.playing)                    /* stopped: the automation lets go */
        for (int c = 0; c < 16; c++) if (auto_bend[c]) { auto_bend[c] = 0; force[c] = true; }
    was_playing = L.playing;
    uint8_t ach = dest_ch(active_dest());
    if (A.bend != player) { player = A.bend; force[ach] = true; }
    outs_of[ach] |= dest_outs(active_dest());
    for (int c = 0; c < 16; c++) {
        int v = auto_bend[c] + (c == ach ? A.bend + out.bend : 0);
        v = v < -8192 ? -8192 : v > 8191 ? 8191 : v;
        if (v == sent[c] || !outs_of[c]) { force[c] = false; continue; }
        int d = v - sent[c];
        bool gliding = c == ach && (out.bend || out.settling);   /* the effect's bend in motion: smooth, not every step */
        if (!force[c] && gliding && (g_ms - sent_ms[c] < BEND_MS || (d < BEND_STEP && -d < BEND_STEP))) continue;
        force[c] = false; sent[c] = (int16_t)v; sent_ms[c] = g_ms;
        uint16_t b = (uint16_t)(v + 8192);
        send3(dest_make((uint8_t)c, outs_of[c]), 0xE0, b & 0x7F, (uint8_t)(b >> 7));
    }
}

/* ------------------------------------------------------------------ SWELL: expression (CC 11) on the active track's
 * channel swells in after each new attack (a note-on a sixteenth or more after the one before), new notes softer */
static uint32_t swell_t0, last_on;
static int16_t cc11 = -1;            /* expression sent on wch, -1 = never (the synth's own) */
static uint32_t cc11_ms;

static void expression(uint8_t v)
{
    if (wch == NONE || cc11 == v) return;
    cc11 = v; cc11_ms = g_ms;
    send3(wdest, 0xB0, 11, v);
}

uint8_t wheel_note_out(uint8_t dest, uint8_t vel)
{
    if (!vel || !out.swell || dest_ch(dest) != wch) return vel;
    if (g_ms - last_on >= ARP.tick_ms * (CLOCK_PPQN / 4)) { swell_t0 = g_ms; expression(0); }   /* before the note */
    last_on = g_ms;
    int v = vel * out.vel / 128;
    return (uint8_t)(v < 1 ? 1 : v);
}

static void swell_poll(void)
{
    if (!out.swell) { if (cc11 >= 0 && cc11 != 127) expression(127); return; }
    uint32_t len = out.swell * ARP.tick_ms * CLOCK_PPQN / LOOP_PPQN, since = g_ms - swell_t0;
    uint32_t k = !len || since >= len ? 65536 : since * 65536 / len;
    uint8_t e = (uint8_t)((uint64_t)127 * k * k >> 32);
    if (cc11 < 0 && e == 127) return;                 /* nothing struck since: the synth's own expression stands */
    if (e == 127 || g_ms - cc11_ms >= CC11_MS) expression(e);
}

/* ------------------------------------------------------------------ every pass */
static void handover(void)                            /* the effect moves to the active track: the old one at rest */
{
    if (wch != NONE && cc11 >= 0 && cc11 != 127) send3(wdest, 0xB0, 11, 127);
    cc11 = -1;
    if (wtrk != L.active) engage();                   /* another track: its own effect engages */
    wtrk = L.active; wdest = active_dest(); wch = dest_ch(wdest);
}

void wheel_poll(void)
{
    uint32_t dt = g_ms - last_ms; last_ms = g_ms;
    if (dt > 50) dt = 50;
    if (L.active != wtrk || active_dest() != wdest) handover();
    if (wheel_fx() != wfx_on) engage();               /* the track's effect changed (a pattern loaded) */
    if (!shift_down) eff = engaged(A.mod);            /* SHIFT held: the wheel picks, the effect stays where it was */
    wfx_run(wheel_fx(), eff, dt, &S.wheel, &st, &out);
    bool repeating = FX.wheel.ratchet || FX.wheel.shimmer;
    FX.wheel.trk = wtrk; FX.wheel.ratchet = out.ratchet; FX.wheel.shimmer = out.shimmer; FX.wheel.bloom = out.bloom;
    FX.wheel.rise = out.rise; FX.wheel.spread = out.spread; FX.wheel.roll_alt = out.alt;
    FX.wheel.roll_ms = (uint16_t)(out.roll * ARP.tick_ms * (CLOCK_PPQN / 8) / 127);   /* up to a 1/32 per string */
    if (!repeating) fx_pulse(g_ms);                   /* repeats asked for: from what is held now, then on the clock */
    ARP.boost = out.rate;
    swell_poll();
    bends();
}

void wheel_voicing(uint8_t *rise, uint8_t *spread) { *rise = out.rise; *spread = out.spread; }
app_status_t app_status(void) { return (app_status_t){ L.active, wheel_fx(), eff }; }
bool wheel_view_up(void) { return picking || (A.mod_ms && g_ms - A.mod_ms < WHEEL_SHOW_MS) || out.settling; }

void wheel_init(void) { wheel_check(&S.wheel); wfx_reset(&st); last_ms = g_ms; }

/* ------------------------------------------------------------------ the screen */
static void fill(ui_wheel_t *w, uint8_t fx, uint8_t value, const wfx_out_t *o)
{
    memset(w, 0, sizeof *w);
    w->fx = fx; w->value = value;
    snprintf(w->name, sizeof w->name, "%s", WFX[fx].name);
    w->speed = o->speed; w->bend = o->glide; w->wow = o->wow; w->range = S.wheel.range; w->depth = S.wheel.glide;
    w->bloom = o->bloom; w->shimmer = o->shimmer; w->swell = o->swell; w->vel = (uint8_t)(o->vel * 100 / 128);
    w->expr = (uint8_t)(o->swell && cc11 >= 0 ? cc11 : 127);
    w->roll = (uint16_t)(o->roll * ARP.tick_ms * (CLOCK_PPQN / 8) / 127); w->alt = o->alt;
    w->rise = o->rise; w->spread = o->spread; w->rate = o->rate; w->ratchet = o->ratchet; w->slice = o->slice;
    /* the chord RISE / SPREAD voice: the arp's, else a held chord pad's, else the keys held, else the last chord played */
    uint8_t c[UI_TONES]; int n = 0;
    if (S.play.arp_on && ARP.nheld) { n = ARP.nheld < UI_TONES ? ARP.nheld : UI_TONES; memcpy(c, ARP.held, (size_t)n); }
    if (!n) { uint8_t t[16]; n = voices_chord(t); n = n < UI_TONES ? n : UI_TONES; memcpy(c, t, (size_t)n); }
    if (!n && A.chord_pad >= 0) { uint8_t t[8]; n = pad_chord(A.chord_pad, t, NULL); n = n < UI_TONES ? n : UI_TONES; memcpy(c, t, (size_t)n); }
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && c[j] < c[j - 1]; j--) { uint8_t x = c[j]; c[j] = c[j - 1]; c[j - 1] = x; }
    w->n = (uint8_t)n;
    memcpy(w->base, c, (size_t)n);
    for (int i = 0; i < n; i++) w->notes[i] = (uint8_t)wfx_map(c, n, o->rise, o->spread, c[i]);
}

void wheel_model(ui_model_t *m)                       /* the effect playing, or the picker over the zone's effect */
{
    m->mod = A.mod;
    m->pick.on = picking; m->pick.sel = pick; m->pick.cur = wheel_fx();
    for (int i = 0; i < WFX_COUNT; i++) snprintf(m->pick.names[i], sizeof m->pick.names[i], "%s", WFX[i].name);
    if (!picking) { fill(&m->wheel, wheel_fx(), eff, &out); return; }
    uint32_t ph = g_ms / SWEEP_MS % 254;              /* the zone's effect previewed sweeping by itself, settled */
    uint8_t v = (uint8_t)(ph < 127 ? ph : 254 - ph);
    wfx_state_t s; wfx_out_t o; wfx_reset(&s);
    wfx_run(pick, v, WFX_GLIDE_SETTLE_MS, &S.wheel, &s, &o);
    fill(&m->wheel, pick, v, &o);
}
