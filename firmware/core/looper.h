/* OPEN MPK4 — multi-track overdub looper, grown from the OPENMPK3 looper. It is also the step sequencer: step edit,
 * Euclidean fills and automation read and write the same events the looper plays.
 *
 * A pattern holds LOOP_TRACKS tracks sharing one event pool. Positions are in 96 PPQN units; one bar = 384.
 * The pattern has a master length (its loop: the boundary where pattern and song switches happen); each track has its
 * own length in steps (polymeter) and keeps its own phase across master boundaries. Live input records into the active
 * track. Each track plays on its own MIDI channel and outputs (dest.h).
 *
 * Takes: every recording pass and every edit (clear, erase, step edit, fill, generate, mutate) is a take with an id.
 * Each event remembers the take that wrote it (`born`) and the take that erased it (`dead`), so undo/redo only moves
 * take ids between two stacks and costs no copy of the pattern. A new take drops the redo history; the oldest take is
 * committed when the stack is full (or when the pool needs the room its erased events hold). */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "core_config.h"
#include "dest.h"
#include "fx.h"

#define LOOP_PPQN 96
#define LOOP_BAR (LOOP_PPQN * 4)
#define LOOP_MAX_LEN (16 * LOOP_BAR)
#define LOOP_DEFAULT_LEN LOOP_BAR  /* a new pattern: one bar, so every track is 16 steps of 1/16 */
#define LOOP_ANY_TRACK 0xFF
#define LOOP_ACCENT 24          /* velocity an accented step gains */

enum { LOOP_EV_NOTE = 0, LOOP_EV_CC, LOOP_EV_BEND };

typedef struct {
    uint16_t pos;          /* in its track, 96 PPQN units */
    uint8_t  d1, d2;       /* NOTE: note, velocity (0 = off) · CC: number, value · BEND: LSB, MSB */
    uint8_t  born, dead;   /* take that wrote it / erased it (0 = committed / not erased) */
    uint8_t  meta;         /* bits 0-2 track, 3-4 kind, 5-7 ratchet hits - 1 */
    uint8_t  prob;         /* bits 0-6 probability 0..100 %, bit 7 accent */
} loop_ev_t;

_Static_assert(LOOP_TRACKS <= 8 && LOOP_MAX_RATCHET <= 8, "loop_ev_t.meta packs the track and ratchet in 3 bits each");

static inline uint8_t ev_track(const loop_ev_t *e)       { return e->meta & 7u; }
static inline uint8_t ev_kind(const loop_ev_t *e)        { return (e->meta >> 3) & 3u; }
static inline uint8_t ev_ratchet(const loop_ev_t *e)     { return (uint8_t)((e->meta >> 5) + 1u); }
static inline uint8_t ev_probability(const loop_ev_t *e) { return e->prob & 0x7Fu; }
static inline bool    ev_accent(const loop_ev_t *e)      { return (e->prob >> 7) != 0; }
static inline uint8_t ev_meta(uint8_t trk, uint8_t kind, uint8_t ratchet)
{ return (uint8_t)((trk & 7u) | (kind & 3u) << 3 | ((unsigned)(ratchet ? ratchet - 1 : 0) & 7u) << 5); }
static inline uint8_t ev_prob(uint8_t probability, bool accent)
{ return (uint8_t)((probability > 100 ? 100 : probability) | (accent ? 0x80u : 0u)); }

/* a track's sound: its MIDI effects (fx.h) and the mod-wheel effect it plays (wheelfx.h WFX_*). Saved with the
 * pattern; a new pattern's tracks start with no effects and the catalogue's first wheel effect */
typedef struct { fx_params_t fx; uint8_t wheel; } loop_sound_t;

typedef struct {
    uint8_t  ch;           /* MIDI channel 0..15 */
    uint8_t  outs;         /* DEST_USB | DEST_DIN */
    bool     mute, solo;
    uint16_t steps;        /* length in pattern steps (polymeter) */
    uint8_t  swing;        /* 50 (straight) .. 75 %: share of a pair of steps taken by its first step */
    loop_sound_t sound;
} loop_track_t;

/* what playback sends: notes go through the effects (fx_note with `dest`), CC and bend straight to the outputs */
typedef struct { uint8_t kind, trk, dest, d1, d2; } loop_msg_t;
typedef struct looper looper_t;
typedef struct { uint8_t trk, note, vel, left; uint16_t at, iv; } loop_ratchet_t;   /* hits left, next at, interval */
typedef void (*loop_out_fn)(const loop_msg_t *m, void *ctx);
/* Called on every master loop boundary, before the new lap's events fire. The app may load another pattern here
 * (queued pattern, song mode); whatever the playhead is then, playback continues from it on this boundary. */
typedef void (*loop_wrap_fn)(looper_t *l, void *ctx);

struct looper {
    loop_ev_t ev[LOOP_MAX_EVENTS];
    uint16_t n;
    uint16_t length;              /* master loop, 96 PPQN units */
    uint16_t step;                /* one pattern step, 96 PPQN units: track lengths and swing count in it */
    uint16_t pos;                 /* master playhead */
    uint16_t tpos[LOOP_TRACKS];   /* each track's playhead with the clock */
    uint8_t own, own_incl;        /* tracks whose heard playhead the app moves (looper_track_move); of those, the ones
                                     whose next move also fires what sits exactly on the playhead (bit per track) */
    uint16_t hpos[LOOP_TRACKS];   /* their heard playheads */
    uint16_t jumps;               /* bumped when every playhead jumps (play, stop, jump, a pattern loaded) */
    loop_track_t trk[LOOP_TRACKS];
    uint8_t active;               /* track live input records into */
    bool playing, recording;
    bool rec_auto;                /* knob/wheel motion is recorded as automation */
    bool from_start;              /* the next advance also fires events sitting exactly on the playhead */
    uint8_t quant;                /* record quantize grid in 96 PPQN units, 0 = off */
    bool full;                    /* ran out of event memory */
    uint16_t edits;               /* bumped on every content change (for auto-save) */
    /* takes */
    uint8_t undo[LOOP_UNDO_DEPTH], nundo, redo[LOOP_UNDO_DEPTH], nredo;
    uint8_t cur;                  /* take new events go to (0 = none yet) */
    uint32_t cur_key;             /* edits with the same nonzero key extend the current take (a knob sweep on a step) */
    uint8_t applied[32];          /* bitmap of take ids in effect; id 0 always is */
    uint8_t touched[17];          /* automation lanes written in this take (CC 0..127, bit 128 = bend) */
    /* notes sounding from playback, for clean stop/mute/undo */
    struct { uint8_t trk, note; } snd[LOOP_MAX_SOUNDING]; uint8_t nsnd;
    /* notes held while recording (to close them when recording stops), with their quantize shift */
    struct { uint8_t trk, note; int16_t shift; } held[LOOP_MAX_HELD]; uint8_t nheld;
    /* ratcheted notes still repeating, in their track's (swung) time */
    loop_ratchet_t rat[LOOP_MAX_RATCHETS]; uint8_t nrat;
    uint32_t rng;                 /* probability dice: same seed, same performance */
    loop_out_fn out; loop_wrap_fn wrap; void *ctx;
};

void looper_init(looper_t *l, loop_out_fn out, loop_wrap_fn wrap, void *ctx);
void looper_reset(looper_t *l);                   /* empty pattern of the default length, default tracks (track n on
                                                     channel n), no undo history (pattern load) */
void looper_seed(looper_t *l, uint32_t seed);
void looper_set_length(looper_t *l, uint16_t len);  /* master length; every track follows it */
void looper_play(looper_t *l, bool on);           /* start from 0 / stop (sounding notes released) */
void looper_record(looper_t *l, bool on);         /* overdub notes on/off; starts playback if needed */
void looper_record_auto(looper_t *l, bool on);    /* record knob/wheel automation on/off; starts playback if needed */
void looper_input(looper_t *l, uint8_t note, uint8_t vel);    /* live note on the active track (vel 0 = off) */
void looper_input_cc(looper_t *l, uint8_t cc, uint8_t val);   /* live CC (knob, mod wheel) on the active track */
void looper_input_bend(looper_t *l, uint16_t val);            /* live pitch bend 0..16383 on the active track */
void looper_advance(looper_t *l, uint16_t new_pos);  /* move the master playhead (wraps), firing what it passes */
void looper_jump(looper_t *l, uint16_t pos);       /* move the playhead without firing, releasing sounding notes;
                                                      events exactly at `pos` fire on the next advance */
/* A track the app moves itself (a speed or slice of its own, the mod wheel's): its clock playhead (tpos) runs on with
 * the others, its heard playhead only moves by looper_track_move (forward, firing what it passes) and
 * looper_track_jump (a jump, releasing its notes). Off: back on the clock, its notes released. Play / stop, a pattern
 * reset end it. */
void looper_track_own(looper_t *l, uint8_t trk, bool on);
void looper_track_move(looper_t *l, uint8_t trk, uint16_t pos);
void looper_track_jump(looper_t *l, uint8_t trk, uint16_t pos);
uint16_t looper_heard(const looper_t *l, uint8_t trk);   /* where the track plays: the heard playhead, else tpos */
#define LOOP_NO_POS 0xFFFF
/* the heard position of the track's latest note-on at or before `heard` (going back round the loop), LOOP_NO_POS when
 * the track has none */
uint16_t looper_last_on(const looper_t *l, uint8_t trk, uint16_t heard);
void looper_undo(looper_t *l);                    /* undo the latest take (while recording: empty the current one) */
void looper_redo(looper_t *l);
bool looper_can_undo(const looper_t *l);
bool looper_can_redo(const looper_t *l);
void looper_clear(looper_t *l);                   /* erase everything (undoable) */
void looper_clear_track(looper_t *l, uint8_t trk);
void looper_erase_note(looper_t *l, uint8_t note, uint8_t trk);   /* trk = LOOP_ANY_TRACK for every track */
bool looper_empty(const looper_t *l);
/* 96 PPQN units of the master playhead until playback next sends something (an event or a ratchet hit on an audible
 * track); LOOP_MAX_LEN when stopped or nothing will. Tells the platform when a pause of the main loop goes unheard. */
uint32_t looper_next_due(const looper_t *l);
uint16_t looper_count(const looper_t *l, uint8_t trk);   /* events in effect (LOOP_ANY_TRACK = all tracks) */

/* tracks */
void looper_set_active(looper_t *l, uint8_t trk);
void looper_track_channel(looper_t *l, uint8_t trk, uint8_t ch);
void looper_track_outputs(looper_t *l, uint8_t trk, uint8_t outs);
void looper_track_mute(looper_t *l, uint8_t trk, bool on);
void looper_track_solo(looper_t *l, uint8_t trk, bool on);
void looper_track_steps(looper_t *l, uint8_t trk, uint16_t steps);
void looper_track_swing(looper_t *l, uint8_t trk, uint8_t swing);
void looper_track_sound(looper_t *l, uint8_t trk, const loop_sound_t *s);   /* the track's sound (a change is an edit) */
uint16_t looper_track_len(const looper_t *l, uint8_t trk);   /* 96 PPQN units */
bool looper_track_audible(const looper_t *l, uint8_t trk);   /* after mute/solo */
uint8_t looper_dest(const looper_t *l, uint8_t trk);         /* the track's channel + outputs */

/* step edit: step `step` of a track on a grid of `grid` 96 PPQN units */
typedef struct {
    uint8_t  n;                       /* notes in the step, 0 = empty */
    uint8_t  note[LOOP_STEP_NOTES];
    uint8_t  vel;                     /* 1..127 */
    uint16_t gate;                    /* note length, 96 PPQN units */
    uint16_t offset;                  /* start inside the step (recorded timing), 96 PPQN units */
    uint8_t  prob;                    /* 0..100 % */
    uint8_t  ratchet;                 /* 1..LOOP_MAX_RATCHET hits */
    bool     accent;
} loop_step_t;
bool looper_step_get(const looper_t *l, uint8_t trk, uint16_t step, uint16_t grid, loop_step_t *out);
void looper_step_set(looper_t *l, uint8_t trk, uint16_t step, uint16_t grid, const loop_step_t *s);
void looper_step_clear(looper_t *l, uint8_t trk, uint16_t step, uint16_t grid);
/* Euclidean fill: k hits spread over n pattern steps (rotated by rot), repeated along the track; every hit plays the
 * template's notes. Replaces the notes of the template's pitches on the track; other pitches stay. */
void looper_euclid_fill(looper_t *l, uint8_t trk, uint8_t k, uint8_t n, uint8_t rot, const loop_step_t *tpl);

/* for editing tools (generator): open a take, then insert or erase events in it */
void looper_take_begin(looper_t *l, uint32_t key);   /* key 0 = always a new take */
bool looper_visible(const looper_t *l, const loop_ev_t *e);   /* in effect (not undone, not erased) */
bool looper_insert(looper_t *l, uint8_t trk, uint16_t pos, uint8_t note, uint8_t vel);   /* a note event */
bool looper_insert_ev(looper_t *l, loop_ev_t e);   /* any event; its take fields are set here */
void looper_kill(looper_t *l, int i);              /* erase event i in the current take (indices stay valid);
                                                      a note sounding from it is released */
int  looper_pair_off(const looper_t *l, int i);    /* the note-off ending the note-on at index i, or -1. Every take
                                                      writes whole notes, so the pair is the next off of its take */
