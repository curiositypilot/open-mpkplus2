/* OPEN MPK4 — mod-wheel performance effects. The catalogue WFX lists the effects in the order of the wheel's travel
 * (the picker divides the travel into one zone per effect, bottom to top); every track names the effect its wheel
 * plays (looper.h loop_sound_t.wheel). That effect turns the wheel position into a request to the engine (wfx_out_t); the app applies it through
 * the mechanisms that already exist (loop speed and slice of the active track, pitch bend, the fx.c stage's layers,
 * repeats and strum, the arp division, CC out) and the UI draws each effect's own view from it.
 *
 * Every effect plays on the active track only: its live notes and its loop playback.
 *
 * Adding an effect: one entry in WFX (name + apply) and one in the UI's view table (ui_wheel.c), same index. An
 * effect's apply only writes the fields it drives; wfx_run() starts every call from the neutral request. */
#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { WFX_GLIDE, WFX_BLOOM, WFX_RISE, WFX_SHIMMER, WFX_SWELL, WFX_SPREAD, WFX_STRUM, WFX_DENSITY, WFX_STUTTER, WFX_COUNT };

/* the effect the wheel plays is each track's own (looper.h loop_sound_t.wheel, a WFX_* index; the catalogue's first
 * effect for a new track); these are the settings every effect shares */
typedef struct {
    uint8_t range;                       /* the synths' pitch-bend range in semitones (WFX_RANGE_MIN..MAX) */
    uint8_t glide;                       /* GLIDE: semitones down at the top of the travel, 1..range */
} wheel_cfg_t;
#define WFX_RANGE_MIN 1
#define WFX_RANGE_MAX 24

/* GLIDE (QA 40.02 #32). Its depth follows the wheel on a perceptual curve: nothing at rest; over the first
 * WFX_GLIDE_ONSET steps it fades in to the depth whose wow is just heard (WFX_GLIDE_HEARD cents); from there to the top
 * every equal step of the wheel multiplies the depth by the same ratio (equal ratios are heard as equal changes), up to
 * the full depth (GLIDE DEPTH) at the top, as before. With 1 semitone over +-2: 46 cents (wow 5.7) at the onset, 53 at
 * 20 % of the travel, 68 at 50 %, 86 at 80 %, 100 at the top (wow 12.5): the character the top had is there from the
 * first touch, deepening evenly. The pitch moves to it as a spring would (a slew of natural period WFX_GLIDE_SWOOP_MS,
 * damping WFX_GLIDE_DAMP %): the wheel moved slowly glides it smoothly behind, a fast throw swoops past the depth by
 * about a tenth and settles back. */
#define WFX_GLIDE_HEARD 6                /* GLIDE: cents of wow first heard on held notes (slow FM: a few tenths of a %) */
#define WFX_GLIDE_ONSET 8                /* GLIDE: wheel steps fading in from rest (a twitch at rest stays in tune) */
#define WFX_GLIDE_SWOOP_MS 1200          /* GLIDE: the slew's natural period */
#define WFX_GLIDE_DAMP 60                /* GLIDE: the slew's damping, % of critical (60: a fast throw overshoots ~9 %) */
#define WFX_GLIDE_SETTLE_MS 3000         /* GLIDE: longer than any glide takes to settle (a step this long is settled) */
#define WFX_GLIDE_WOW_MS 1700            /* GLIDE: one turn of the wow */
#define WFX_GLIDE_WOW_DIV 8              /* GLIDE: wow depth = the glide's depth / this */
#define WFX_BLOOM_STEPS 4                /* BLOOM: octave, fifth, ninth layers; then sparkles */
#define WFX_RISE_STEPS 8                 /* RISE: inversions climbed at the top of the travel */
#define WFX_SHIMMER_MAX 6                /* SHIMMER: echoes per note at the top of the travel */
#define WFX_SWELL_MAX 384                /* SWELL: swell time at the top of the travel, 96 PPQN units (a bar) */
#define WFX_SPREAD_STEPS 3               /* SPREAD: close .. widest voicing */
#define WFX_STRUM_ALT 96                 /* STRUM: from here up strokes alternate up and down */
#define WFX_RATE_STEPS 2                 /* DENSITY: arp divisions doubled at the top (1/16 -> 1/64 clamps to 1/32) */
#define WFX_PICK_HYST 2                  /* picker: wheel steps past a zone border before the zone changes */

typedef struct { int32_t glide, vel; uint32_t wow; } wfx_state_t;   /* GLIDE: pitch (bend units, Q16), its speed (Q16
                                                                       per ms), the wow's phase (Q16) */

typedef struct {                         /* what an effect asks of the engine; wfx_run() fills the neutral values */
    uint32_t speed;                      /* loop playback speed of the active track, Q16 (65536 = with the clock) */
    int16_t  bend;                       /* pitch bend on the active track: the glide plus the wow */
    int16_t  glide;                      /* GLIDE: the pitch without the wow, -8192..0 (a swoop back: a little above 0) */
    uint16_t wow;                        /* GLIDE: the wow's depth, bend units */
    bool     settling;                   /* the effect moves on its own (the glide gliding): keep its view up */
    uint8_t  bloom;                      /* BLOOM: layers 0..WFX_BLOOM_STEPS (fx.c) */
    uint8_t  rise;                       /* inversion steps up (wfx_voice) */
    uint8_t  shimmer;                    /* SHIMMER: echoes per note (fx.c) */
    uint16_t swell;                      /* SWELL: swell time after each attack, 96 PPQN units, 0 = none */
    uint8_t  vel;                        /* SWELL: velocity of new notes, Q7 (128 = as played) */
    uint8_t  spread;                     /* voicing spread (wfx_voice) */
    uint8_t  roll;                       /* STRUM: roll per string, share of the longest 0..127 */
    bool     alt;                        /* STRUM: strokes alternate up and down */
    uint8_t  rate;                       /* arp division doublings */
    uint8_t  ratchet;                    /* fx.c ratchet repeats per note, at least */
    uint8_t  slice;                      /* stutter slice, 96 PPQN units, 0 = none */
} wfx_out_t;

typedef void (*wfx_apply_fn)(uint8_t wheel, uint32_t dt_ms, const wheel_cfg_t *cfg, wfx_state_t *st, wfx_out_t *out);
typedef struct { const char *name; wfx_apply_fn apply; } wfx_t;
extern const wfx_t WFX[WFX_COUNT];

void wheel_defaults(wheel_cfg_t *c);     /* +-2 semitones; glide 1 semitone */
void wheel_check(wheel_cfg_t *c);        /* a value out of bounds takes the default */
void wfx_reset(wfx_state_t *st);
/* the request of effect `fx` (WFX_COUNT or more: neutral) for wheel 0..127, dt_ms after the previous call
 * (WFX_GLIDE_SETTLE_MS or more: settled where the wheel holds it) */
void wfx_run(uint8_t fx, uint8_t wheel, uint32_t dt_ms, const wheel_cfg_t *cfg, wfx_state_t *st, wfx_out_t *out);
int32_t wfx_glide_depth(uint8_t wheel, const wheel_cfg_t *cfg);   /* GLIDE's settled depth at wheel 0..127, bend units */
/* the picker: the zone (effect) under wheel 0..127, staying on `cur` until the wheel is WFX_PICK_HYST past a border */
uint8_t wfx_zone(uint8_t wheel, uint8_t cur);
static inline uint8_t wfx_zone_of(int wheel) { return (uint8_t)((wheel < 0 ? 0 : wheel > 127 ? 127 : wheel) * WFX_COUNT / 128); }

/* Voicing (RISE, SPREAD) of a chord, keeping every note's pitch class (so a chord in key stays in key): `rise` steps
 * each move the lowest voice an octave up (the chord climbs through its inversions); `spread` fans the voices out,
 * the i-th lowest of n moving up 12 * (i * spread / (n - 1)). shift[i] = semitones added to chord[i]. */
void wfx_voice(const uint8_t *chord, int n, uint8_t rise, uint8_t spread, int8_t *shift);
/* one note under that voicing of `chord`: its own voice's shift, else that of the chord tone of its pitch class (an
 * octave copy, as the arp plays), else of the nearest chord tone below */
int  wfx_map(const uint8_t *chord, int n, uint8_t rise, uint8_t spread, int note);
