/* OPEN MPK4 — pattern switching at the loop boundary: a pattern the player queued, or the song chain.
 * The looper calls its wrap hook on every master boundary; the app asks song_boundary() what to play next there and,
 * when it gets a pattern index, loads that pattern into the looper inside the hook. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "core_config.h"

typedef struct { uint8_t pat, reps; } song_step_t;          /* play pattern `pat` for `reps` loops (1..255) */
typedef struct { uint8_t n; song_step_t step[SONG_MAX_STEPS]; } song_chain_t;

typedef struct {
    const song_chain_t *chain;   /* the arrangement (kept in the engine settings) */
    bool on;                     /* song mode: the chain drives pattern changes */
    uint8_t idx, rep;            /* chain entry playing, loops of it done */
    int8_t queued;               /* pattern the player queued for the next boundary, -1 = none */
} song_t;

void song_init(song_t *s, const song_chain_t *chain);
int  song_start(song_t *s);                 /* song mode on from the first entry; returns its pattern (-1: empty chain) */
void song_stop(song_t *s);                  /* song mode off; the current pattern keeps looping */
void song_queue(song_t *s, int pat);        /* switch to `pat` at the next boundary (-1 cancels) */
int  song_boundary(song_t *s, int current); /* at a loop boundary: pattern to switch to, or -1 to keep `current` */
