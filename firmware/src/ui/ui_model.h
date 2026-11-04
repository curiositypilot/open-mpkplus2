/* OPEN MPK4: the UI's view model. The app fills one of these from the engine; the UI only reads it and never calls
 * the engine. Everything on screen comes from here: no screen holds a key, scale, style, chord or track name.
 * Strings are NUL-terminated and their buffer sizes are the layout's limits (the screens fit them at those sizes).
 * The screen lab (docs/ui/screen-lab/index.html) uses the same field names. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "../../core/wheelfx.h"   /* the effect ids (WFX_*) and their step counts; nothing of the engine is called */

#define UI_TRACKS     8
#define UI_STEPS      16         /* step-edit cells on screen: the bar holding the 8 steps the pads edit */
#define UI_PAD_STEPS  8          /* steps the pads edit (one pad page) */
#define UI_LANE       32         /* steps per track lane on TRACKS (1/16 notes, 2 bars) */
#define UI_PADS       8
#define UI_TONES      8
#define UI_ARP_MAX    32
#define UI_MENU_ROWS  5          /* rows of a menu tab on screen */
#define UI_MENU_TABS  3
#define UI_FX         WFX_COUNT  /* effects the wheel picks from */

enum { SCR_HOME, SCR_TRACKS, SCR_CHORD, SCR_WHEEL, SCR_STEP, SCR_ARP, SCR_MENU, SCR_COUNT };
enum { OUT_USB, OUT_DIN, OUT_BOTH };
enum { CLK_INT, CLK_EXT, CLK_WAIT };   /* clock: internal; following a MIDI clock; FOLLOW set, no clock coming */
enum { POP_NONE, POP_TRACK, POP_KNOB, POP_MSG, POP_FX };

typedef struct {
    char     name[9];
    uint8_t  ch;                 /* MIDI channel 1..16 */
    uint8_t  out;                /* OUT_* */
    bool     mute, solo;
    uint16_t len;                /* track length in steps (polymeter), >= 1 */
    uint32_t head;               /* this track's playhead in steps, Q8: the looper's own position of the track (it
                                    keeps its phase across loops when its length differs), the one its events play at */
    /* the 32-step lane page that holds this track's playhead (page = (head >> 8) / 32):
     * bit s of `on` = a note starts on step s, bit s of `tie` = the note before it still sounds on step s */
    uint32_t on, tie;
} ui_track_t;

typedef struct {
    bool     on, accent;
    uint8_t  note;               /* MIDI note */
    uint8_t  vel;                /* 1..127 */
    uint8_t  gate;               /* % */
    uint8_t  prob;               /* % (100 = always) */
    uint8_t  ratchet;            /* hits per step, 1 = none */
} ui_step_t;

/* a mod-wheel effect as its view draws it: the request the effect makes now (core/wheelfx.h wfx_out_t) */
typedef struct {
    uint8_t  fx;                 /* WFX_*: which view and icon */
    char     name[8];
    uint8_t  value;              /* wheel position driving it, 0..127 */
    uint32_t speed;              /* GLIDE: the active track's loop speed, Q16 (65536 = with the clock) */
    int16_t  bend;               /* GLIDE: the pitch it holds, bend units -8192..0 (without the wow) */
    uint16_t wow;                /* GLIDE: the wow's depth, bend units */
    uint8_t  range, depth;       /* GLIDE: the synths' bend range, the glide depth (semitones) */
    uint8_t  bloom;              /* BLOOM: layers 0..WFX_BLOOM_STEPS */
    uint8_t  shimmer;            /* SHIMMER: echoes per note */
    uint16_t swell;              /* SWELL: swell time, 96 PPQN units */
    uint8_t  expr, vel;          /* SWELL: expression now 0..127, velocity of new notes in % */
    uint16_t roll;               /* STRUM: ms per string */
    bool     alt;                /* STRUM: strokes alternate */
    uint8_t  rise, spread;       /* RISE / SPREAD steps */
    uint8_t  rate, ratchet;      /* DENSITY: arp division doublings, extra repeats per note */
    uint8_t  slice;              /* STUTTER: slice in 96 PPQN units, 0 = off */
    uint8_t  n;                  /* RISE / SPREAD: the chord they voice, 0 = none */
    uint8_t  base[UI_TONES];     /* as played, ascending */
    uint8_t  notes[UI_TONES];    /* base[i] as voiced now */
} ui_wheel_t;

typedef struct {
    struct { bool on; uint32_t t0; } boot;   /* the boot animation plays from t0 (same ms clock as ui_frame's `now`) */
    uint8_t  screen;             /* SCR_* */
    uint8_t  theme;              /* index into THEMES (gfx.h) */
    uint8_t  track;              /* active track 0..7 */

    /* transport */
    bool     playing, armed, recording, overdub;
    uint16_t bpm10;              /* tempo x 10 */
    uint8_t  clock;              /* CLK_* */
    bool     clock_out;          /* clock goes out (to USB and/or DIN) */
    uint32_t pos;                /* song position in beats, Q16.16, wraps; drives every clock-locked motion */
    uint32_t speed;              /* playback rate, Q16 (65536 = 1.0x): half / double time */
    uint16_t loop_len;           /* pattern loop length in steps (16 per bar) */

    /* harmony */
    char     key[3];             /* "D", "F#" */
    char     scale[16], scale_short[5];
    char     style[16], style_short[5];
    char     voicing[5];
    int8_t   inversion, octave;
    char     pads[UI_PADS][5];   /* what each chord pad plays, e.g. a roman numeral */
    char     now[28];            /* what is played right now: the chord and its notes, or the keys' notes; "" = nothing */
    struct {
        char    name[8], roman[5], quality[6], next[8];
        uint8_t tones[UI_TONES]; /* MIDI notes as voiced, root first */
        uint8_t n_tones;
        int8_t  pad;             /* pad that plays it, -1 none */
        uint8_t serial;          /* +1 on every chord trigger (the keys flash) */
    } chord;

    ui_track_t tracks[UI_TRACKS];

    /* step edit: UI_STEPS steps of the active track from step_view (a multiple of UI_STEPS) */
    ui_step_t steps[UI_STEPS];
    uint16_t step_view;          /* first step on screen */
    uint8_t  pad_cell;           /* first cell of the UI_PAD_STEPS steps the pads edit (0 or 8) */
    uint8_t  step_sel;           /* selected step, a cell 0..15 (always one the pads edit) */

    struct {
        uint8_t seq[UI_ARP_MAX]; /* the notes of one cycle in play order (MIDI) */
        uint8_t len;
        int8_t  cur;             /* index in seq sounding now, -1 = arp idle */
        uint8_t octaves, swing;  /* swing in % (50 = straight) */
        char    div[6], mode[6];
    } arp;

    /* mod wheel: the effect playing (SCR_WHEEL), or while picking the effect of the zone under the wheel */
    uint8_t  mod;                /* wheel 0..127 */
    ui_wheel_t wheel;
    struct {                     /* the picker (SHIFT held, the wheel moved): drawn over any screen while on */
        bool    on;
        uint8_t sel;             /* the zone (effect) under the wheel */
        uint8_t cur;             /* the effect playing (POP_FX shows it once picked) */
        char    names[UI_FX][8]; /* the catalogue in wheel order, bottom to top */
    } pick;

    /* popup request: the app sets kind and the touch time (same ms clock as ui_frame's `now`) on every touch */
    struct { uint8_t kind; uint32_t touch; } popup;
    struct {
        uint8_t num;             /* knob 1..8; 0 = another control (no knob number shown) */
        char    name[10];
        int32_t value, min, max;
        char    text[8];         /* shown instead of the number when set (e.g. "1/16") */
        char    unit[4];
    } knob;
    char     msg[2][20];         /* POP_MSG: what (small) and the message (as large as fits) */
    /* POP_FX: the effect picked, pick.cur */

    /* SCR_MENU: tabs, the open one's rows top .. top + UI_MENU_ROWS - 1 of `count` */
    struct {
        char    tabs[UI_MENU_TABS][8];
        uint8_t tab;
        uint8_t count, sel, top;
        bool    edit;            /* the selected row's value is being changed */
        char    name[UI_MENU_ROWS][14], value[UI_MENU_ROWS][12];
    } menu;
} ui_model_t;
