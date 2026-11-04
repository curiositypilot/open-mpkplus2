/* OPENMPK3 — generative tools for the looper (inspired by rule-based sequencers like the Torso T1). */
#pragma once
#include <stdint.h>
#include "looper.h"
#include "theory.h"

typedef int (*gen_chord_fn)(int pad, uint8_t *out);   /* the current pad chords (style or scale) */

/* Overwrite a track's notes with a new idea: pad chords on a Euclidean rhythm + a melody walking the scale. One take. */
void gen_generate(looper_t *l, const theory_cfg_t *t, gen_chord_fn chord, uint8_t trk, uint32_t seed);
/* Change about `percent` % of a track's notes (LOOP_ANY_TRACK: all tracks): a scale step, a 1/16 nudge, or a new
 * velocity. One take. */
void gen_mutate(looper_t *l, const theory_cfg_t *t, uint8_t trk, int percent, uint32_t seed);
