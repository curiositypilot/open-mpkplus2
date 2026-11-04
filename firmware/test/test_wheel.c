/* Host tests of the mod-wheel effects (core/wheelfx.c) and their part of the fx.c stage: every effect's request is
 * bounded, at rest at the bottom and moves one way with the wheel; GLIDE eases without steps and never stops; the
 * picker's zones and their hysteresis; RISE / SPREAD keep chords in key; BLOOM, SHIMMER, STRUM and the wheel's ratchet
 * act on the wheel's channel only, stay in key, never rub and leave nothing sounding; the settings' bounds. */
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "wheelfx.h"
#include "theory.h"
#include "packs.h"
#include "fx.h"
#include "check.h"

/* steady-state request at wheel w (long enough for the glide to reach its target) */
static wfx_out_t at(uint8_t fx, uint8_t w, const wheel_cfg_t *c)
{
    wfx_state_t st; wfx_out_t o; wfx_reset(&st);
    for (int i = 0; i < 400; i++) wfx_run(fx, w, 50, c, &st, &o);
    return o;
}

static void t_catalogue(void)
{
    wheel_cfg_t c; wheel_defaults(&c);
    for (int fx = 0; fx < WFX_COUNT; fx++) {
        CHECK(WFX[fx].name && WFX[fx].name[0] && WFX[fx].apply);
        wfx_out_t prev = at((uint8_t)fx, 0, &c), rest = prev;
        /* at rest every effect asks for nothing */
        CHECK(rest.speed == 65536 && rest.bend == 0 && rest.glide == 0 && rest.wow == 0 && !rest.settling && !rest.bloom &&
              !rest.rise && !rest.shimmer && !rest.swell && rest.vel == 128 && !rest.spread && !rest.roll && !rest.alt &&
              !rest.rate && !rest.ratchet && !rest.slice);
        bool moved = false;
        for (int w = 1; w <= 127; w++) {
            wfx_out_t o = at((uint8_t)fx, (uint8_t)w, &c);
            /* bounded */
            CHECK(o.speed <= 65536 && o.speed > 0 && o.glide >= -8192 && o.glide <= 0 && o.bloom <= WFX_BLOOM_STEPS &&
                  o.rise <= WFX_RISE_STEPS && o.shimmer <= WFX_SHIMMER_MAX && o.swell <= WFX_SWELL_MAX && o.vel <= 128 &&
                  o.vel >= 128 * 2 / 3 && o.spread <= WFX_SPREAD_STEPS && o.rate <= WFX_RATE_STEPS &&
                  o.ratchet <= FX_RATCHET_MAX && o.slice <= 96);
            /* monotonic: more wheel never asks for less (slices only get shorter once on) */
            CHECK(o.speed <= prev.speed && o.glide <= prev.glide && o.bloom >= prev.bloom && o.rise >= prev.rise &&
                  o.shimmer >= prev.shimmer && o.swell >= prev.swell && o.vel <= prev.vel && o.spread >= prev.spread &&
                  o.roll >= prev.roll && (o.alt || !prev.alt) && o.rate >= prev.rate && o.ratchet >= prev.ratchet &&
                  (!prev.slice || (o.slice && o.slice <= prev.slice)));
            o.bend = 0; o.wow = 0;                      /* (the wow turns on its own) */
            moved |= memcmp(&o, &rest, sizeof o) != 0;
            prev = o;
        }
        CHECK(moved);                                   /* every effect does something over the travel */
        wfx_out_t top = at((uint8_t)fx, 127, &c);
        /* each reaches its full depth at the top of the travel */
        switch (fx) {
        case WFX_GLIDE: CHECK(top.glide == -c.glide * 8192 / c.range); break;
        case WFX_BLOOM: CHECK(top.bloom == WFX_BLOOM_STEPS); break;
        case WFX_RISE: CHECK(top.rise == WFX_RISE_STEPS); break;
        case WFX_SHIMMER: CHECK(top.shimmer == WFX_SHIMMER_MAX); break;
        case WFX_SWELL: CHECK(top.swell == WFX_SWELL_MAX && top.vel < 128); break;
        case WFX_SPREAD: CHECK(top.spread == WFX_SPREAD_STEPS); break;
        case WFX_STRUM: CHECK(top.roll == 127 && top.alt && !at(WFX_STRUM, WFX_STRUM_ALT - 1, &c).alt); break;
        case WFX_DENSITY: CHECK(top.rate == WFX_RATE_STEPS && top.ratchet == FX_RATCHET_MAX); break;
        case WFX_STUTTER: CHECK(top.slice == 12); break;           /* 1/32 */
        default: CHECK(0);
        }
    }
    wfx_out_t n; wfx_state_t st; wfx_reset(&st);
    wfx_run(WFX_COUNT, 127, 10, &c, &st, &n);
    CHECK(n.speed == 65536 && n.vel == 128 && !n.bloom && !n.rise && !n.slice);
}

/* GLIDE (QA 40.02 #32): the depth set at the top (as before), reached on a perceptual curve (silent at rest, the wow
 * heard from the end of the onset, then equal ratios per equal wheel step), the loop slowing as tape does; the pitch
 * moves as a damped spring: smooth behind a slow wheel, a swoop past the depth on a fast throw, no steps, back exactly
 * to rest, never a stop */
static void t_glide(void)
{
    wheel_cfg_t c; wheel_defaults(&c);
    CHECK(c.glide == 1 && c.range == 2);
    wfx_out_t o = at(WFX_GLIDE, 127, &c);
    CHECK(o.glide == -4096 && o.speed > 61700 && o.speed < 62000);   /* a semitone down: 2^(-1/12) = 0.9439 */
    CHECK(o.wow == 4096 / WFX_GLIDE_WOW_DIV);
    for (int range = WFX_RANGE_MIN; range <= WFX_RANGE_MAX; range++) for (int g = 1; g <= range; g++) {
        wheel_cfg_t k = { (uint8_t)range, (uint8_t)g };
        wfx_out_t t = at(WFX_GLIDE, 127, &k);
        int32_t full = g * 8192 / range, heard = WFX_GLIDE_HEARD * WFX_GLIDE_WOW_DIV * 8192 / (range * 100);
        CHECK(t.speed > 0 && t.bend >= -8192 && t.glide == -full);   /* never a stop */
        uint32_t want = (uint32_t)(65536.0 / pow(2.0, g / 12.0));
        CHECK(t.speed + 400 > want && t.speed < want + 400);
        /* the curve: 0 at rest, rising every step; the wow heard from the onset on; from there equal ratios */
        CHECK(wfx_glide_depth(0, &k) == 0 && wfx_glide_depth(127, &k) == full);
        double lo = 1e9, hi = 0;
        for (int w = 1; w <= 127; w++) {
            int32_t d = wfx_glide_depth((uint8_t)w, &k), p = wfx_glide_depth((uint8_t)(w - 1), &k);
            CHECK(d > p || (d == p && d == full));
            if (heard < full && w > WFX_GLIDE_ONSET + 1) { double r = (double)d / p; if (r < lo) lo = r; if (r > hi) hi = r; }
        }
        if (heard < full) {
            CHECK(wfx_glide_depth(WFX_GLIDE_ONSET, &k) == heard);   /* the wow just heard where the onset ends */
            double even = pow((double)full / heard, 1.0 / (127 - WFX_GLIDE_ONSET));
            CHECK(lo > even - 0.01 && hi < even + 0.01);
        }
    }
    /* the 40.06 user's case (1 semitone over +-2): the top's character over the travel: the wow at half the travel
     * is two thirds of the top's (40.06: half), audible a fifth of the way in (40.06: under the threshold) */
    int32_t top = wfx_glide_depth(127, &c);
    CHECK(wfx_glide_depth(64, &c) * 3 >= top * 2 && wfx_glide_depth(25, &c) / WFX_GLIDE_WOW_DIV * c.range * 100 / 8192 >= WFX_GLIDE_HEARD);
    /* thrown to the top and straight back: a glide (not a jump), a swoop past the depth, small steps; back at rest */
    wfx_state_t st; wfx_reset(&st);
    int prev = 0, worst = 0, t63 = -1, ms = 0, peak = 0;
    int32_t full = c.glide * 8192 / c.range;
    int32_t bound = (int32_t)(full * 6.2832 / WFX_GLIDE_SWOOP_MS) + full / WFX_GLIDE_WOW_DIV * 7 / WFX_GLIDE_WOW_MS + 2;
    for (; ms < WFX_GLIDE_SETTLE_MS; ms++) {
        wfx_run(WFX_GLIDE, 127, 1, &c, &st, &o);
        int d = o.bend - prev; d = d < 0 ? -d : d; if (d > worst) worst = d; prev = o.bend;
        if (t63 < 0 && o.glide <= -full * 63 / 100) t63 = ms;
        if (-o.glide > peak) peak = -o.glide;
        CHECK(o.bend >= o.glide - o.wow - 1 && o.bend <= o.glide + o.wow + 1);
    }
    printf("  glide: thrown to the top, 63 %% in %d ms, swoops %.1f %% past the depth\n", t63, (peak - full) * 100.0 / full);
    CHECK(t63 >= 150 && t63 <= 450);                   /* glided, not jumped */
    CHECK(peak > full * 103 / 100 && peak < full * 115 / 100 && !o.settling && o.glide == -full);   /* a swoop, settled */
    bool settled = false;
    for (ms = 0; ms < WFX_GLIDE_SETTLE_MS + 10 && !settled; ms++) {
        wfx_run(WFX_GLIDE, 0, 1, &c, &st, &o);
        int d = o.bend - prev; d = d < 0 ? -d : d; if (d > worst) worst = d; prev = o.bend;
        settled = !o.settling;
    }
    CHECK(worst <= bound);
    CHECK(settled && o.bend == 0 && o.glide == 0 && o.speed == 65536);   /* back exactly at rest */
    /* the wheel moved slowly (a step every 10 to 40 ms): the pitch glides along behind it, at most a cent or two past
     * it where the curve bends (a throw: ~9 %) */
    for (int per = 10; per <= 40; per += 10) {
        wfx_reset(&st); peak = 0;
        int past = 0;
        for (ms = 0; ms < 127 * per + WFX_GLIDE_SETTLE_MS; ms++) {
            uint8_t w = (uint8_t)(ms / per < 127 ? ms / per : 127);
            wfx_run(WFX_GLIDE, w, 1, &c, &st, &o);
            if (-o.glide > peak) peak = -o.glide;
            if (-o.glide - wfx_glide_depth(w, &c) > past) past = -o.glide - wfx_glide_depth(w, &c);
        }
        CHECK(past <= full * 3 / 100 && peak <= full * 103 / 100 && o.glide == -full && !o.settling);
    }
}

/* the picker: equal zones over the travel in catalogue order, a border crossed only WFX_PICK_HYST steps past it */
static void t_zones(void)
{
    int count[WFX_COUNT] = { 0 }, prev = 0;
    for (int w = 0; w <= 127; w++) { int z = wfx_zone_of(w); CHECK(z >= prev && z < WFX_COUNT); count[z]++; prev = z; }
    CHECK(wfx_zone_of(0) == 0 && wfx_zone_of(127) == WFX_COUNT - 1);
    for (int z = 0; z < WFX_COUNT; z++) CHECK(count[z] >= 128 / WFX_COUNT && count[z] <= 128 / WFX_COUNT + 1);
    /* sweeping up and down visits every zone, in order */
    uint8_t cur = 0; int seen = 1;
    for (int w = 0; w <= 127; w++) { uint8_t n = wfx_zone((uint8_t)w, cur); if (n != cur) { CHECK(n == cur + 1); seen++; } cur = n; }
    CHECK(seen == WFX_COUNT && cur == WFX_COUNT - 1);
    for (int w = 127; w >= 0; w--) { uint8_t n = wfx_zone((uint8_t)w, cur); if (n != cur) CHECK(n + 1 == cur); cur = n; }
    CHECK(cur == 0);
    /* a wheel shaking a step either side of every border never flickers once it has settled in a zone */
    for (int w = 1; w <= 127; w++) {
        if (wfx_zone_of(w) == wfx_zone_of(w - 1)) continue;          /* w: first step of a zone */
        uint8_t z = wfx_zone((uint8_t)(w + WFX_PICK_HYST), wfx_zone_of(w - 1));
        CHECK(z == wfx_zone_of(w));
        for (int j = -1; j <= 1; j++) CHECK(wfx_zone((uint8_t)(w + j), z) == z);
        uint8_t below = wfx_zone((uint8_t)(w - 1 - WFX_PICK_HYST), z);
        CHECK(below == wfx_zone_of(w - 1));
        for (int j = -1; j <= 1; j++) CHECK(wfx_zone((uint8_t)(w - 1 + j), below) == below);
    }
}

/* every note of the voiced chord has the pitch class of a chord note, so a chord in key stays in key */
static void t_voicing(void)
{
    for (int sc = 0; sc < SCALE_COUNT - 1; sc++) for (int root = 0; root < 12; root += 5) {
        theory_cfg_t th = { .root = (uint8_t)root, .scale = (uint8_t)sc };
        for (int deg = 0; deg < 7; deg++) for (int fl = 0; fl < F_COUNT; fl++) {
            uint8_t ch[8]; int n = scale_chord(sc, root, deg, fl, VOICE_SMOOTH, ch, NULL);
            int sum_prev = -1, sp_prev = -1;
            for (int r = 0; r <= WFX_RISE_STEPS; r++) {
                int8_t sh[8]; wfx_voice(ch, n, (uint8_t)r, 0, sh);
                int sum = 0;
                for (int i = 0; i < n; i++) {
                    int v = ch[i] + sh[i]; sum += v;
                    CHECK(v >= 0 && v <= 127 && sh[i] % 12 == 0);
                    if (in_scale(&th, ch[i])) CHECK(in_scale(&th, v));
                }
                CHECK(sum >= sum_prev);                 /* climbs (or holds at the top of the MIDI range) */
                sum_prev = sum;
            }
            for (int s = 0; s <= WFX_SPREAD_STEPS; s++) {
                int8_t sh[8]; wfx_voice(ch, n, 0, (uint8_t)s, sh);
                int lo = 127, hi = 0;
                for (int i = 0; i < n; i++) {
                    int v = ch[i] + sh[i];
                    CHECK(v >= 0 && v <= 127 && sh[i] % 12 == 0);
                    if (in_scale(&th, ch[i])) CHECK(in_scale(&th, v));
                    if (v < lo) lo = v; if (v > hi) hi = v;
                }
                CHECK(hi - lo >= sp_prev);              /* the span only opens */
                sp_prev = hi - lo;
            }
            /* single notes (an arp's octave copies, a scale walk) map in key too */
            for (int note = 36; note < 100; note++) {
                int v = wfx_map(ch, n, 3, 2, note);
                CHECK(v >= 0 && v <= 127 && (v - note) % 12 == 0);
            }
        }
    }
    /* C major triad: rise 1 = first inversion, 3 = the triad an octave up; spread opens the top voices */
    uint8_t c[3] = { 60, 64, 67 }; int8_t sh[3];
    wfx_voice(c, 3, 1, 0, sh); CHECK(sh[0] == 12 && sh[1] == 0 && sh[2] == 0);
    wfx_voice(c, 3, 3, 0, sh); CHECK(sh[0] == 12 && sh[1] == 12 && sh[2] == 12);
    wfx_voice(c, 3, 0, 2, sh); CHECK(sh[0] == 0 && sh[1] == 12 && sh[2] == 24);
    CHECK(wfx_map(c, 3, 1, 0, 60) == 72 && wfx_map(c, 3, 1, 0, 76) == 76 && wfx_map(c, 3, 1, 0, 84) == 96);
    CHECK(wfx_map(c, 3, 0, 0, 61) == 61);               /* no voicing: untouched */
    /* the top of the MIDI range: nothing above 127 */
    uint8_t h[3] = { 120, 124, 127 }; wfx_voice(h, 3, 8, 3, sh);
    for (int i = 0; i < 3; i++) CHECK(h[i] + sh[i] <= 127);
}

static void t_settings(void)
{
    wheel_cfg_t c; wheel_defaults(&c);
    CHECK(c.range == 2 && c.glide == 1);
    c.range = 0; c.glide = 9; wheel_check(&c);
    CHECK(c.range == 2 && c.glide == 2);                              /* the glide never deeper than the range */
    c.range = WFX_RANGE_MAX + 1; c.glide = 0; wheel_check(&c);
    CHECK(c.range == 2 && c.glide == 1);
}

/* ------------------------------------------------------------------ the wheel's part of the fx.c stage */
static uint8_t snd[16][128];                         /* what sounds at the synth, per channel */
static int ons_at[16][128], nons, stray;
static uint32_t now_ms;
typedef struct { uint8_t ch, note, vel; uint32_t t; } on_t;
static on_t onlog[256];
static fx_params_t P0;                               /* no effect settings: the wheel's parts alone */
static const fx_params_t *no_fx(uint8_t t) { (void)t; return &P0; }
static void out(uint8_t dest, uint8_t n, uint8_t v)
{
    int ch = dest_ch(dest);
    if (v) { stray += snd[ch][n]; snd[ch][n] = 1; ons_at[ch][n]++; if (nons < 256) onlog[nons] = (on_t){ (uint8_t)ch, n, v, now_ms }; nons++; }
    else { stray += !snd[ch][n]; snd[ch][n] = 0; }
}
static void run(uint32_t to) { for (; now_ms <= to; now_ms++) fx_poll(now_ms); now_ms = to; }
static int sounding(int ch) { int k = 0; for (int n = 0; n < 128; n++) k += snd[ch][n]; return k; }
static bool semitone(int a, int b) { int d = ((a - b) % 12 + 12) % 12; return d == 1 || d == 11; }

static void t_fx(void)
{
    theory_cfg_t th = { .root = 0, .scale = SC_MAJOR };
    fx_cfg_t f = { .theory = &th, .params = no_fx, .echo_ms = 150, .ratchet_ms = 40, .shimmer_ms = 120, .out = out };
    fx_init(&f);
    CHECK(f.wheel.trk == FX_NO_WHEEL);
    const uint8_t W = dest_make(1, DEST_ALL), O = dest_make(2, DEST_ALL);   /* the wheel's track 1 on channel 1, track 2 */
    static const uint8_t CHORDS[][4] = { { 60, 64, 67, 71 }, { 62, 65, 69, 72 }, { 64, 67, 71, 74 }, { 65, 69, 72, 76 },
                                         { 67, 71, 74, 77 }, { 57, 60, 64, 67 }, { 59, 62, 65, 69 } };   /* C major 7ths */
    /* BLOOM: layers over every note of the wheel's channel, in key, never a semitone against a chord tone they do not
     * already rub, released with their notes; the other channel untouched */
    for (uint8_t b = 0; b <= 3; b++) for (unsigned k = 0; k < sizeof CHORDS / sizeof CHORDS[0]; k++) {
        fx_init(&f); f.wheel.trk = 1; f.wheel.bloom = b; memset(snd, 0, sizeof snd); stray = 0; nons = 0; now_ms = 1000;
        for (int src = 0; src < 2; src++) {           /* live, then loop */
            uint8_t from = src ? FXS_LOOP : FXS_LIVE;
            fx_group_begin();
            for (int i = 0; i < 4; i++) { fx_note(1, W, CHORDS[k][i], 90, now_ms, from); fx_note(2, O, CHORDS[k][i], 90, now_ms, from); }
            fx_group_end(now_ms);
            run(now_ms + 5);
            CHECK(sounding(2) == 4 && sounding(1) >= 4 && (b == 0 ? sounding(1) == 4 : sounding(1) > 4));
            for (int n = 0; n < 128; n++) if (snd[1][n]) {
                CHECK(in_scale(&th, (uint8_t)n));
                bool tone = false; for (int i = 0; i < 4; i++) tone |= CHORDS[k][i] == n;
                if (tone) continue;                   /* a layer note: rubs nothing that its own source does not */
                CHECK(n > CHORDS[k][0]);
                for (int i = 0; i < 4; i++) {
                    bool src_rubs = false; for (int j = 0; j < 4; j++) src_rubs |= semitone(CHORDS[k][j], CHORDS[k][i]) && ((n - CHORDS[k][j]) % 12 == 0 || (n - CHORDS[k][j]) % 12 == 7 || (n - CHORDS[k][j]) % 12 == 2);
                    if (semitone(n, CHORDS[k][i])) CHECK(src_rubs);
                }
            }
            for (int i = 0; i < 4; i++) { fx_note(1, W, CHORDS[k][i], 0, now_ms, from); fx_note(2, O, CHORDS[k][i], 0, now_ms, from); }
            run(now_ms + 5);
            CHECK(sounding(1) == 0 && sounding(2) == 0 && stray == 0);
        }
    }
    /* BLOOM follows the wheel on held notes (the stage's live re-voice): up adds layers, down takes them away */
    fx_init(&f); f.wheel.trk = 1; memset(snd, 0, sizeof snd); stray = 0; now_ms = 2000;
    fx_note(1, W, 60, 90, now_ms, FXS_LIVE); run(now_ms + 2);
    int last = sounding(1);
    for (uint8_t b = 1; b <= 3; b++) { f.wheel.bloom = b; run(now_ms + 2); CHECK(sounding(1) >= last); last = sounding(1); }
    CHECK(last == 4 && snd[1][72] && snd[1][79] && snd[1][74]);   /* C: + C5, G5, D5 */
    f.wheel.bloom = 0; run(now_ms + 2); CHECK(sounding(1) == 1 && snd[1][60]);
    f.wheel.bloom = 2; run(now_ms + 2); f.wheel.trk = 2; run(now_ms + 2);   /* the track switched: the layers leave */
    CHECK(sounding(1) == 1);
    fx_note(1, W, 60, 0, now_ms, FXS_LIVE); run(now_ms + 2); CHECK(sounding(1) == 0 && stray == 0);
    /* BLOOM's sparkles at the top: soft, an octave or two over what plays, on the sixteenths, all released */
    fx_init(&f); f.wheel.trk = 1; f.wheel.bloom = WFX_BLOOM_STEPS; memset(snd, 0, sizeof snd); stray = 0; nons = 0; now_ms = 3000;
    fx_note(1, W, 64, 100, now_ms, FXS_LOOP); run(now_ms + 1);
    int base = nons;
    for (int st = 0; st < 64; st++) { fx_step16((uint8_t)(st & 15), now_ms); run(now_ms + 60); }
    CHECK(nons - base >= 8);
    for (int i = base; i < nons && i < 256; i++) if (onlog[i].vel < 90) CHECK(onlog[i].note > 64 && in_scale(&th, onlog[i].note) && onlog[i].ch == 1);
    fx_note(1, W, 64, 0, now_ms, FXS_LOOP); run(now_ms + 500); CHECK(sounding(1) == 0 && stray == 0);
    /* SHIMMER: echoes above the note, in key, softer each time, tempo-synced; none on the other channel */
    for (uint8_t n = 1; n <= WFX_SHIMMER_MAX; n++) {
        fx_init(&f); f.wheel.trk = 1; f.wheel.shimmer = n; memset(snd, 0, sizeof snd); stray = 0; nons = 0; now_ms = 5000;
        fx_note(1, W, 62, 110, now_ms, FXS_LIVE); fx_note(2, O, 62, 110, now_ms, FXS_LIVE); run(now_ms + 50);
        fx_note(1, W, 62, 0, now_ms, FXS_LIVE); fx_note(2, O, 62, 0, now_ms, FXS_LIVE); run(now_ms + 2000);
        int echoes = 0, lastv = 128;
        for (int i = 0; i < nons; i++) {
            if (onlog[i].note == 62) continue;
            CHECK(onlog[i].ch == 1 && onlog[i].note > 62 && in_scale(&th, onlog[i].note) && onlog[i].vel < lastv &&
                  (onlog[i].t - 5000) % f.shimmer_ms == 0);
            lastv = onlog[i].vel; echoes++;
        }
        CHECK(echoes >= 1 && echoes <= n && sounding(1) == 0 && sounding(2) == 0 && stray == 0);
    }
    /* STRUM: a chord on the wheel's channel rolls up a roll apart; alternating strokes go up, then down; the other
     * channel's notes start together */
    fx_init(&f); f.wheel.trk = 1; f.wheel.roll_ms = 25; memset(snd, 0, sizeof snd); stray = 0;
    for (int stroke = 0; stroke < 4; stroke++) {
        f.wheel.roll_alt = stroke >= 2; nons = 0; now_ms = 7000 + (uint32_t)stroke * 1000;
        fx_group_begin();
        for (int i = 0; i < 4; i++) { fx_note(1, W, CHORDS[0][i], 90, now_ms, FXS_LIVE); fx_note(2, O, CHORDS[0][i], 90, now_ms, FXS_LIVE); }
        fx_group_end(now_ms); run(now_ms + 200);
        int wt[4] = { 0 }, k = 0;
        for (int i = 0; i < nons; i++) {
            if (onlog[i].ch == 2) CHECK(onlog[i].t == 7000 + (uint32_t)stroke * 1000);
            else if (k < 4) wt[k++] = (int)onlog[i].t - (7000 + stroke * 1000);
        }
        bool down = stroke == 2;                      /* alternating: down, then up */
        CHECK(k == 4 && wt[0] == 0 && wt[1] == 25 && wt[2] == 50 && wt[3] == 75);
        int first = -1; for (int i = 0; i < nons && first < 0; i++) if (onlog[i].ch == 1) first = onlog[i].note;
        CHECK(first == (down ? 71 : 60));
        for (int i = 0; i < 4; i++) { fx_note(1, W, CHORDS[0][i], 0, now_ms + 300, FXS_LIVE); fx_note(2, O, CHORDS[0][i], 0, now_ms + 300, FXS_LIVE); }
        run(now_ms + 400); CHECK(sounding(1) == 0 && sounding(2) == 0);
    }
    /* the wheel's ratchet only on its channel */
    fx_init(&f); f.wheel.trk = 1; f.wheel.ratchet = 3; memset(snd, 0, sizeof snd); stray = 0; memset(ons_at, 0, sizeof ons_at); now_ms = 12000;
    fx_note(1, W, 60, 100, now_ms, FXS_LOOP); fx_note(2, O, 60, 100, now_ms, FXS_LOOP); run(now_ms + 300);
    fx_note(1, W, 60, 0, now_ms, FXS_LOOP); fx_note(2, O, 60, 0, now_ms, FXS_LOOP); run(now_ms + 300);
    CHECK(ons_at[1][60] == 4 && ons_at[2][60] == 1 && sounding(1) == 0 && sounding(2) == 0);   /* (repeats re-strike) */
    /* RISE / SPREAD voice the loop's chord on the wheel's channel, in key; held notes move when the wheel does */
    fx_init(&f); f.wheel.trk = 1; memset(snd, 0, sizeof snd); stray = 0; now_ms = 13000;
    fx_group_begin(); for (int i = 0; i < 3; i++) fx_note(1, W, CHORDS[0][i], 90, now_ms, FXS_LOOP); fx_group_end(now_ms);
    run(now_ms + 2);
    f.wheel.rise = 1; run(now_ms + 2);
    CHECK(snd[1][72] && snd[1][64] && snd[1][67] && !snd[1][60]);   /* first inversion */
    f.wheel.rise = 0; f.wheel.spread = 2; run(now_ms + 2);
    CHECK(snd[1][60] && snd[1][76] && snd[1][91]);
    f.wheel.spread = 0; run(now_ms + 2);
    for (int i = 0; i < 3; i++) fx_note(1, W, CHORDS[0][i], 0, now_ms, FXS_LOOP);
    run(now_ms + 2); CHECK(sounding(1) == 0 && stray == 0);
}

void test_wheel(void) { t_catalogue(); t_glide(); t_zones(); t_voicing(); t_settings(); t_fx(); }
