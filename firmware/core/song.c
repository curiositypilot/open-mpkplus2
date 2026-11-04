/* OPEN MPK4 — queued pattern switches and the song chain (see song.h). */
#include "song.h"

_Static_assert(CORE_PATTERNS <= 127, "pattern indices fit song_t.queued");

void song_init(song_t *s, const song_chain_t *chain) { *s = (song_t){ .chain = chain, .queued = -1 }; }

int song_start(song_t *s)
{
    if (!s->chain || !s->chain->n) return -1;
    s->on = true; s->idx = 0; s->rep = 0; s->queued = -1;
    return s->chain->step[0].pat;
}

void song_stop(song_t *s) { s->on = false; }

void song_queue(song_t *s, int pat) { s->queued = (int8_t)(pat >= 0 && pat < CORE_PATTERNS ? pat : -1); }

int song_boundary(song_t *s, int current)
{
    int next = -1;
    if (s->on && s->chain && s->chain->n) {
        if (s->idx >= s->chain->n) s->idx = 0;      /* the chain was shortened while playing */
        const song_step_t *st = &s->chain->step[s->idx];
        if (++s->rep >= (st->reps ? st->reps : 1)) {
            s->rep = 0; s->idx = (uint8_t)((s->idx + 1) % s->chain->n);
            next = s->chain->step[s->idx].pat;
        }
    }
    if (s->queued >= 0) { next = s->queued; s->queued = -1; }   /* the player's choice wins this boundary */
    return next == current ? -1 : next;
}
