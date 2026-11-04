/* OPENMPK3 — MIDI effects stage. Sits between every note source and MIDI out.
 * Note-on chain: [loop/arp only: Density, Euclidean filter] -> [loop only: wheel voicing, Scale shift] -> Pitch drift
 *                -> Harmony -> Octaver -> wheel Bloom layers -> Strum (chord groups) -> outputs -> Spiral echo + Ratchet
 *                + wheel Shimmer. Trance gate chops sustained outputs; wheel Bloom sparkles on the sixteenths.
 * Every track has its own settings (fx_params_t); the mod wheel's parts (the `wheel` group) act only on the notes of
 * one track: the active one. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "theory.h"
#include "dest.h"

enum { FXS_LIVE = 0, FXS_ARP = 1, FXS_LOOP = 2 };            /* where a note comes from */
/* or'd to a note-on's `from`: the note carries on what a voice already sounds, moved by a setting (a re-voice), not a
 * new attack: where its pitch sounds already it joins without being struck again, and it is not strummed */
#define FXS_JOIN 0x80
#define FX_NO_WHEEL 0xFF
enum { OCT_OFF = 0, OCT_UP1, OCT_DOWN1, OCT_UP2, OCT_DOWN2, OCT_BOTH, OCT_COUNT };
enum { GATE_PATTERNS = 9, EUCLID_PRESETS = 8 };
#define FX_ECHO_MAX    7    /* spiral echo repeats */
#define FX_RATCHET_MAX 4    /* extra repeats per note */
enum { HARM_OFF = 0, HARM_3RD, HARM_4TH, HARM_5TH, HARM_6TH, HARM_3RD_DN, HARM_4TH_DN, HARM_TRIAD, HARM_COUNT };
extern const char *const HARMONY_NAMES[HARM_COUNT];
extern const char *const OCTAVER_NAMES[OCT_COUNT];
extern const char *const GATE_NAMES[GATE_PATTERNS];
extern const char *const EUCLID_NAMES[EUCLID_PRESETS];

/* `dest` everywhere below is a dest.h destination (channel + outputs); notes keep it from input to output. `trk` is
 * the track a note belongs to: its settings (fx_params_t) shape it, and the wheel acts on one track's notes. */
typedef void (*fx_out_fn)(uint8_t dest, uint8_t note, uint8_t vel);   /* vel 0 = off */

/* a track's effect settings: every track has its own (looper.h keeps them with the track) */
typedef struct {
    uint8_t drift;      /* pitch drift: max scale steps 0..FX_DRIFT_MAX */
    int8_t  shift;      /* scale shift for loop notes: -FX_SHIFT_MAX..+FX_SHIFT_MAX scale steps */
    uint8_t echo;       /* spiral echo repeats 0..FX_ECHO_MAX */
    uint8_t harmony;    /* HARM_*: shadow voice(s) in the scale */
    uint8_t octaver;    /* OCT_* */
    uint8_t strum_ms;   /* 0..FX_STRUM_MAX per note */
    uint8_t ratchet;    /* extra repeats per note 0..FX_RATCHET_MAX */
    uint8_t gate;       /* trance gate pattern 0 (off)..GATE_PATTERNS - 1 */
    uint8_t thin;       /* density: % of loop/arp notes removed 0..100 */
    uint8_t euclid;     /* euclidean filter preset 0 (off)..EUCLID_PRESETS - 1 */
    uint8_t accent;     /* 0/1: accent pattern on loop/arp velocities: downbeats strong, 16ths ghosted */
} fx_params_t;
#define FX_DRIFT_MAX 7
#define FX_SHIFT_MAX 7
#define FX_STRUM_MAX 60
bool fx_params_valid(const fx_params_t *p);   /* every field within its bounds */

typedef struct {
    const theory_cfg_t *theory;
    const fx_params_t *(*params)(uint8_t trk);   /* the settings of track trk (0..FX_TRACKS - 1) */
    struct {            /* the mod wheel's request (wheelfx.h), on the notes of track `trk` only; not settings */
        uint8_t  trk;       /* the track, FX_NO_WHEEL = none */
        uint8_t  ratchet;   /* ratchet repeats per note, at least */
        uint8_t  bloom;     /* layers over each note: 1 octave, 2 + fifth, 3 + ninth, 4 + sparkles */
        uint8_t  shimmer;   /* high echoes per note */
        uint8_t  rise, spread;   /* voicing of the loop's notes (live notes come voiced) */
        uint16_t roll_ms;   /* strum per note of a chord */
        bool     roll_alt;  /* strokes alternate up and down (else always up) */
    } wheel;
    uint32_t echo_ms, ratchet_ms, shimmer_ms;   /* set by the app from the tempo */
    uint8_t step16;     /* current 1/16 step within the bar (0..15), set by the app */
    fx_out_fn out;
} fx_cfg_t;

void fx_init(fx_cfg_t *cfg);
void fx_note(uint8_t trk, uint8_t dest, uint8_t note, uint8_t vel, uint32_t now, uint8_t from);   /* vel 0 = off */
void fx_group_begin(void);                  /* notes until fx_group_end() form one chord (strummed) */
void fx_group_end(uint32_t now);
void fx_step16(uint8_t step, uint32_t now); /* call on every 1/16 boundary (trance gate) */
void fx_poll(uint32_t now);                 /* call often: fires scheduled notes */
/* the wheel's repeats (ratchet, shimmer) on what is held: every live note of the wheel's track still sounding gets
 * them again from now, as if struck now (held notes have no new attacks of their own) */
void fx_pulse(uint32_t now);
void fx_panic(void);                        /* release everything the stage started */
bool fx_scheduled(void);                    /* notes wait in the scheduler (strum, echo, ratchet) */
size_t fx_ram_bytes(void);                  /* RAM the stage holds (for the budget test) */
