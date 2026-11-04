/* OPEN MPK4 — the engine's persistent settings: harmony, arp, recording, the song chain, how the player plays
 * (style, voicing, octaves, pads), the tempo, the mod-wheel effects' shared settings and the device preferences the
 * platform interprets (theme, clock out). Each track's effects are the pattern's (looper.h loop_sound_t); `older` is
 * only what patterns saved before that give their tracks.
 * The runtime structs (theory_cfg_t, arp_t, looper_t) stay the working copies of their parts; these
 * functions move the settings in and out of them, and blob.h turns them into bytes for flash. The `play`, `tempo`,
 * `wheel` and `dev` groups have no runtime struct in the core: the app works on them in place. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "theory.h"
#include "arp.h"
#include "fx.h"
#include "looper.h"
#include "song.h"
#include "wheelfx.h"

typedef struct {
    theory_cfg_t theory;
    struct { uint8_t mode, rate, gate, swing, octaves, ratchet, euclid_k, euclid_n; bool latch, accent; } arp;
    /* the sound every track of a pattern saved before tracks had their own takes (its track records carry none): the
     * effect settings and the wheel's effect, which were global until then (blob.h) */
    loop_sound_t older;
    uint8_t quant;                 /* looper record quantize grid, 96 PPQN units (0 = off) */
    song_chain_t song;
    struct {
        uint8_t style;             /* chord style (PACKS index), STYLE_NONE = the scale's own chords */
        uint8_t flavour;           /* chords of a plain scale: F_* (packs.h) */
        uint8_t voicing;           /* VOICE_* */
        int8_t  octave, pad_octave;   /* keys / pads, ENGINE_OCT_MIN..ENGINE_OCT_MAX */
        uint8_t pad_mode;          /* what the pads play; meaning belongs to the app */
        bool    arp_on, repeat_on, full_level;
        uint8_t repeat_rate;       /* note repeat: index in ARP_RATE_TICKS */
        uint8_t pattern;           /* current pattern slot 0..CORE_PATTERNS-1 */
    } play;
    struct {
        uint16_t bpm;              /* internal clock, ENGINE_BPM_MIN..ENGINE_BPM_MAX */
        uint8_t  follow;           /* 1 = follow an incoming MIDI clock, 0 = internal clock only */
        uint8_t  clock_out;        /* DEST_* outputs that get clock and transport, 0 = none */
        bool     click;            /* metronome */
        uint8_t  click_ch;         /* metronome MIDI channel 0..15 */
    } tempo;
    wheel_cfg_t wheel;             /* the mod-wheel effects' shared settings */
    struct { uint8_t theme; } dev; /* screen theme index (the platform's list) */
} engine_settings_t;

#define STYLE_NONE 0xFF
#define ENGINE_OCT_MIN (-3)
#define ENGINE_OCT_MAX 3
#define ENGINE_BPM_MIN 40
#define ENGINE_BPM_MAX 300

void engine_defaults(engine_settings_t *s);   /* what the modules start with after their init */
void engine_apply(const engine_settings_t *s, theory_cfg_t *t, arp_t *a, looper_t *l);
void engine_capture(engine_settings_t *s, const theory_cfg_t *t, const arp_t *a, const looper_t *l);
