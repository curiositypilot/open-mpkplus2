/* OPEN MPK4 — mod-wheel performance effects (see wheelfx.h). Integer maths only. */
#include "wheelfx.h"
#include "fx.h"
#include <string.h>

/* ------------------------------------------------------------------ fixed point: 2^-x (Q16), sine (Q15) */
static const uint32_t EXP2N[17] = { 65536, 62757, 60097, 57549, 55109, 52773, 50535, 48393, 46341, 44376, 42495,
                                    40693, 38968, 37316, 35734, 34219, 32768 };   /* 2^(-i/16) */
static const int16_t SINQ[17] = { 0, 3212, 6393, 9512, 12540, 15447, 18205, 20788, 23170, 25330, 27246, 28899, 30274,
                                  31357, 32138, 32610, 32767 };                   /* sin(i/16 of a quarter turn) */

static uint32_t exp2_neg(uint32_t x)            /* 2^(-x), x and result Q16 */
{
    uint32_t n = x >> 16, f = x & 0xFFFF, i = f >> 12, r = f & 0xFFF;
    if (n > 16) return 0;
    return (EXP2N[i] - (((EXP2N[i] - EXP2N[i + 1]) * r) >> 12)) >> n;
}
static int32_t sin_q15(uint32_t ph)             /* phase Q16 (65536 = one turn) */
{
    uint32_t q = ph >> 14 & 3, f = ph & 0x3FFF;
    if (q & 1) f = 0x4000 - f;
    uint32_t i = f >> 10, r = f & 0x3FF;
    int32_t v = i >= 16 ? SINQ[16] : SINQ[i] + (((SINQ[i + 1] - SINQ[i]) * (int32_t)r) >> 10);
    return q & 2 ? -v : v;
}

static uint32_t exp2_q16(int32_t x)             /* 2^x, x Q16 (at most 1), result Q16 */
{
    return x <= 0 ? exp2_neg((uint32_t)-x) : 2 * exp2_neg((uint32_t)(65536 - x));
}
static uint32_t log2_q16(uint32_t num, uint32_t den)   /* log2(num / den), num >= den > 0, Q16 */
{
    uint32_t r = 0;
    uint64_t x = ((uint64_t)num << 16) / den;
    while (x >= 2u << 16) { x >>= 1; r += 65536; }
    for (uint32_t b = 1u << 15; b; b >>= 1) { x = x * x >> 16; if (x >= 2u << 16) { x >>= 1; r += b; } }
    return r;
}

/* ------------------------------------------------------------------ the effects */
/* GLIDE: cinematic varispeed (wheelfx.h: the curve, the slew). The pitch sinks to the depth the wheel sets on its
 * perceptual curve, moving there as a damped spring; a slow wow rides on it, deeper the deeper it sinks, and the
 * loop's speed follows the pitch as tape does (speed = 2^(cents / 1200)). It never stops. */
#define TAU_PI2 6.283185307179586
static const int64_t SPRING = (int64_t)(TAU_PI2 * TAU_PI2 * 16777216.0 / ((double)WFX_GLIDE_SWOOP_MS * WFX_GLIDE_SWOOP_MS));
static const int64_t DAMPER = (int64_t)(2.0 * WFX_GLIDE_DAMP / 100.0 * TAU_PI2 * 16777216.0 / WFX_GLIDE_SWOOP_MS);   /* Q24 /ms */

int32_t wfx_glide_depth(uint8_t w, const wheel_cfg_t *c)
{
    int32_t full = c->range ? c->glide * 8192 / c->range : 0;
    if (full > 8192) full = 8192;
    if (w > 127) w = 127;
    if (!w || full <= 0) return 0;
    int32_t heard = WFX_GLIDE_HEARD * WFX_GLIDE_WOW_DIV * 8192 / (c->range * 100);   /* pitch whose wow is heard */
    if (heard >= full) return full * w / 127;          /* the whole depth under it: even steps */
    uint32_t l = log2_q16((uint32_t)full, (uint32_t)heard);
    if (w <= WFX_GLIDE_ONSET) return heard * w / WFX_GLIDE_ONSET;
    uint32_t k = exp2_neg((uint32_t)((uint64_t)(127 - w) * l / (127 - WFX_GLIDE_ONSET)));   /* (heard / full)^(1 - x) */
    return (int32_t)((uint64_t)full * k >> 16);
}

static void glide(uint8_t w, uint32_t dt, const wheel_cfg_t *c, wfx_state_t *st, wfx_out_t *o)
{
    int32_t target = -wfx_glide_depth(w, c) * 65536, g = st->glide, v = st->vel;
    if (dt >= WFX_GLIDE_SETTLE_MS) { g = target; v = 0; }
    for (uint32_t i = 0; i < dt && (g != target || v); i++) {   /* the spring, a ms at a time */
        int64_t a = (SPRING * ((int64_t)target - g) - DAMPER * v) >> 24;
        v += (int32_t)a; g += v;
        if ((g - target < 4 * 65536 && target - g < 4 * 65536) && v < 65536 / 4 && -v < 65536 / 4) { g = target; v = 0; }
    }
    st->glide = g; st->vel = v;
    st->wow += dt * 65536u / WFX_GLIDE_WOW_MS;
    int32_t pitch = g / 65536, depth = (pitch < 0 ? -pitch : pitch) / WFX_GLIDE_WOW_DIV;
    int32_t b = pitch + depth * sin_q15(st->wow) / 32768;
    o->glide = (int16_t)(pitch < -8192 ? -8192 : pitch > 8191 ? 8191 : pitch);
    o->wow = (uint16_t)depth;
    o->bend = (int16_t)(b < -8192 ? -8192 : b > 8191 ? 8191 : b);
    o->speed = exp2_q16((int32_t)((int64_t)pitch * c->range * 65536 / (8192 * 12)));
    o->settling = g != target || v;
}
/* the other effects follow the wheel directly: an even share of the travel per step */
static uint8_t steps(uint8_t w, int n) { return (uint8_t)(w * (n + 1) / 128); }
static void bloom(uint8_t w, uint32_t dt, const wheel_cfg_t *c, wfx_state_t *st, wfx_out_t *o)
{ (void)dt; (void)c; (void)st; o->bloom = steps(w, WFX_BLOOM_STEPS); }
static void rise(uint8_t w, uint32_t dt, const wheel_cfg_t *c, wfx_state_t *st, wfx_out_t *o)
{ (void)dt; (void)c; (void)st; o->rise = steps(w, WFX_RISE_STEPS); }
static void shimmer(uint8_t w, uint32_t dt, const wheel_cfg_t *c, wfx_state_t *st, wfx_out_t *o)
{ (void)dt; (void)c; (void)st; o->shimmer = steps(w, WFX_SHIMMER_MAX); }
/* SWELL: each new attack swells in over a time the wheel sets (none at the bottom, a bar at the top), and new notes
 * are struck softer, down to two thirds of their velocity at the top */
static void swell(uint8_t w, uint32_t dt, const wheel_cfg_t *c, wfx_state_t *st, wfx_out_t *o)
{ (void)dt; (void)c; (void)st; o->swell = (uint16_t)(w * WFX_SWELL_MAX / 127); o->vel = (uint8_t)(128 - w * 43 / 127); }
static void spread(uint8_t w, uint32_t dt, const wheel_cfg_t *c, wfx_state_t *st, wfx_out_t *o)
{ (void)dt; (void)c; (void)st; o->spread = steps(w, WFX_SPREAD_STEPS); }
static void strum(uint8_t w, uint32_t dt, const wheel_cfg_t *c, wfx_state_t *st, wfx_out_t *o)
{ (void)dt; (void)c; (void)st; o->roll = w; o->alt = w >= WFX_STRUM_ALT; }
static void density(uint8_t w, uint32_t dt, const wheel_cfg_t *c, wfx_state_t *st, wfx_out_t *o)
{ (void)dt; (void)c; (void)st; o->rate = steps(w, WFX_RATE_STEPS); o->ratchet = steps(w, FX_RATCHET_MAX); }
/* STUTTER: off at rest, then a quarter note halving each step up to the shortest slice */
#define SLICE_LONGEST 96                  /* 1/4 in 96 PPQN units */
#define SLICE_HALVINGS 3                  /* 1/4, 1/8, 1/16, 1/32 */
static void stutter(uint8_t w, uint32_t dt, const wheel_cfg_t *c, wfx_state_t *st, wfx_out_t *o)
{
    (void)dt; (void)c; (void)st;
    uint8_t k = steps(w, SLICE_HALVINGS + 1);
    o->slice = k ? (uint8_t)(SLICE_LONGEST >> (k - 1)) : 0;
}

const wfx_t WFX[WFX_COUNT] = {
    [WFX_GLIDE]   = { "GLIDE",   glide },
    [WFX_BLOOM]   = { "BLOOM",   bloom },
    [WFX_RISE]    = { "RISE",    rise },
    [WFX_SHIMMER] = { "SHIMMER", shimmer },
    [WFX_SWELL]   = { "SWELL",   swell },
    [WFX_SPREAD]  = { "SPREAD",  spread },
    [WFX_STRUM]   = { "STRUM",   strum },
    [WFX_DENSITY] = { "DENSITY", density },
    [WFX_STUTTER] = { "STUTTER", stutter },
};

/* ------------------------------------------------------------------ settings */
void wheel_defaults(wheel_cfg_t *c) { c->range = 2; c->glide = 1; }   /* the common synth bend range */

void wheel_check(wheel_cfg_t *c)
{
    wheel_cfg_t d; wheel_defaults(&d);
    if (c->range < WFX_RANGE_MIN || c->range > WFX_RANGE_MAX) c->range = d.range;
    if (c->glide < 1) c->glide = d.glide;
    if (c->glide > c->range) c->glide = c->range;
}

void wfx_reset(wfx_state_t *st) { st->glide = 0; st->vel = 0; st->wow = 0; }

void wfx_run(uint8_t fx, uint8_t wheel, uint32_t dt, const wheel_cfg_t *cfg, wfx_state_t *st, wfx_out_t *o)
{
    memset(o, 0, sizeof *o);
    o->speed = 65536; o->vel = 128;
    if (fx < WFX_COUNT) WFX[fx].apply(wheel > 127 ? 127 : wheel, dt, cfg, st, o);
}

uint8_t wfx_zone(uint8_t w, uint8_t cur)
{
    uint8_t z = wfx_zone_of(w);
    if (cur >= WFX_COUNT || z == cur) return z;
    if (z > cur && wfx_zone_of(w - WFX_PICK_HYST) <= cur) return cur;
    if (z < cur && wfx_zone_of(w + WFX_PICK_HYST) >= cur) return cur;
    return z;
}

/* ------------------------------------------------------------------ voicing */
void wfx_voice(const uint8_t *chord, int n, uint8_t rise, uint8_t spread, int8_t *shift)
{
    int cur[16];
    if (n <= 0) return;
    if (n > 16) n = 16;
    for (int i = 0; i < n; i++) cur[i] = chord[i];
    for (int k = 0; k < rise; k++) {                     /* lowest voice up an octave, while it fits */
        int lo = 0;
        for (int i = 1; i < n; i++) if (cur[i] < cur[lo]) lo = i;
        if (cur[lo] + 12 > 127) break;
        cur[lo] += 12;
    }
    if (spread && n > 1) {
        int rank[16];
        for (int i = 0; i < n; i++) {                    /* rank by pitch, ties by order */
            rank[i] = 0;
            for (int j = 0; j < n; j++) rank[i] += cur[j] < cur[i] || (cur[j] == cur[i] && j < i);
        }
        for (int i = 0; i < n; i++) {
            int v = cur[i] + 12 * (rank[i] * spread / (n - 1));
            while (v > 127) v -= 12;
            cur[i] = v;
        }
    }
    for (int i = 0; i < n; i++) shift[i] = (int8_t)(cur[i] - chord[i]);
}

int wfx_map(const uint8_t *chord, int n, uint8_t rise, uint8_t spread, int note)
{
    if (n <= 0 || (!rise && !spread)) return note;
    int8_t sh[16];
    if (n > 16) n = 16;
    wfx_voice(chord, n, rise, spread, sh);
    int k = -1;
    for (int i = 0; i < n && k < 0; i++) if (chord[i] == note) k = i;
    for (int i = 0; i < n && k < 0; i++) if ((chord[i] - note) % 12 == 0) k = i;
    if (k < 0) for (int i = 0; i < n; i++) if (chord[i] < note && (k < 0 || chord[i] > chord[k])) k = i;
    if (k < 0) return note;                              /* below the whole chord: unchanged */
    int v = note + sh[k];
    while (v > 127) v -= 12;
    return v;
}
