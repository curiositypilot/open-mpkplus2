/* OPEN MPK4 app internals shared by app.c (controls, engine, transport), app_view.c (screen model, LEDs, pads),
 * app_store.c (patterns and settings in flash), app_wheel.c (the mod-wheel effects) and app_menu.c (the menu). The
 * music core's state lives here once; nothing is duplicated. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "engine.h"
#include "looper.h"
#include "song.h"
#include "arp.h"
#include "fx.h"
#include "theory.h"
#include "packs.h"
#include "inputs.h"
#include "ui/ui_model.h"

/* ------------------------------------------------------------------ the engine */
extern engine_settings_t S;          /* persistent settings; the play/tempo/dev groups are worked on in place */
extern theory_cfg_t TH;
extern arp_t ARP;
extern fx_cfg_t FX;
extern looper_t L;
extern song_t SONG;

/* what the pads play (S.play.pad_mode); the printed SHIFT labels on pads 2-5 pick them */
enum { PADS_CHORDS = 0, PADS_NOTES, PADS_CC, PADS_PROGRAM, PADS_MODE_COUNT };
#define PAD_NOTE0  36                /* NOTES: the GM drum-map start, as stock */
#define PAD_CC0    16                /* CC: general-purpose controllers 16-23 */
#define KNOB_CC0   24                /* PLUGIN/DAW knob layer: CC 24-31, the stock knob numbers */

/* what the encoder edits on HOME (SHIFT + pad 5-8 picks it, push returns to SOUND) */
enum { FOCUS_SOUND = 0, FOCUS_STYLE, FOCUS_FLAVOUR, FOCUS_SCALE, FOCUS_KEYMAP, FOCUS_COUNT };

/* ------------------------------------------------------------------ app state */
/* a held key or pad (app_voice.c): the notes it plays under the settings now, what they sound as (`sent`, live
 * voices) and what was recorded at the press (`rec`); latched: released, its notes held on by LATCH (live: sounding,
 * to the arp: still in the arp's chord) */
typedef struct { uint8_t notes[8], sent[8], rec[8], n, nsent, nrec, trk, dest, vel; bool to_arp, held, latched; } voice_t;

typedef struct {
    /* held buttons and whether something used them while held (then their own press action is skipped) */
    bool shift, arp_held, arp_used, rpt_held, rpt_used, loop_held, loop_used, enc_held, enc_used;
    bool bank_slots;                 /* BANK B: pads are the pattern slots */
    bool cc_knobs;                   /* PLUGIN/DAW: K1-K8 send CC on the active track */
    uint8_t cc_val[8];
    bool step_edit;                  /* EDIT: pads and knobs edit steps of the active track */
    uint16_t step_sel;               /* selected step of the active track; the pads edit its page of N_PADS steps */
    bool page_manual;                /* the player paged: the page stops following the playhead */
    bool tracks_view;                /* base screen TRACKS instead of HOME (encoder push) */
    uint8_t focus;                   /* FOCUS_* */
    bool armed;                      /* stopped, REC / OVERDUB pressed: the first note or PLAY starts loop and recording */
    bool punch;                      /* playing, OVERDUB pressed: recording starts on the next bar */
    bool save_armed;                 /* SAVE: the next slot pad receives a copy of the pattern */
    uint8_t stutter;                 /* SHIFT + K7 stutter length index, 0 = off */
    bool freeze;                     /* FREEZE key: stutter hold */
    uint8_t speed;                   /* SHIFT + K8 loop speed: 0 half, 1 normal, 2 double */
    voice_t kv[N_KEYS], pv[N_PADS];
    uint8_t last_note;               /* last key note (step edit fills with it) */
    bool menu;                       /* the menu is open (app_menu.c) */
    bool hwtest;
    /* wheels */
    uint8_t mod;                     /* mod wheel 0..127 */
    uint32_t mod_ms;                 /* last mod wheel change */
    int16_t bend;                    /* pitch wheel -8192..8191 */
    uint32_t arp_ms;                 /* the arp's last note-on (the ARP screen shows while it plays) */
    /* chord shown */
    int8_t chord_pad;                /* pad of the last chord, -1 none */
    uint8_t chord_serial;
    uint32_t chord_ms;               /* last pad chord press or release */
    /* popups for the screen */
    uint8_t pop;                     /* POP_* */
    uint32_t pop_ms;
    struct { uint8_t num; char name[10]; int32_t value, min, max; char text[8], unit[4]; } knob;
    char msg[2][20];
} app_t;
extern app_t A;

/* ------------------------------------------------------------------ app.c, used by the view and the store */
void app_service(void);                                     /* the engine: ticks, looper, arp, effects, MIDI out */
uint8_t active_dest(void);
int pad_chord(int pad, uint8_t *out, char *name);          /* notes of a chord pad, its name */
int pad_root_semis(int pad);                                /* chord root above the key, semitones 0..11 */
uint16_t loop_pos96(void);                                  /* looper playhead incl. the part of the tick gone by */
uint32_t loop_speed_q16(void);                              /* loop playback rate (half / double time) */
uint32_t loop_beats_at(int32_t dt_us);   /* the heard position dt_us from now (engine time), beats Q16.16 in the loop */
uint8_t clock_outs(void);                /* DEST_* outputs clock and transport go to now */
void send3(uint8_t dest, uint8_t status, uint8_t a, uint8_t b);   /* a channel message to the dest's outputs */
/* menu rows: name and value text, a change while edited, the action of a push (true = it was an action row) */
enum { MI_THEME, MI_TRK_CH, MI_TRK_OUT, MI_TRK_MUTE, MI_TRK_SOLO, MI_TRK_LEN, MI_TRK_SWING, MI_CLEAR_TRACK,
       MI_CLEAR_PATTERN, MI_KEYMAP, MI_FLAVOUR, MI_PAD_OCT, MI_QUANT, MI_ARP_GATE, MI_ARP_ACCENT, MI_ARP_RATCHET,
       MI_REPEAT, MI_CLOCK, MI_CLOCK_OUT, MI_CLICK_CH, MI_SONG, MI_BEND_RANGE, MI_GLIDE_DEPTH, MI_HWTEST, MI_COUNT };
void menu_row(int i, char *name, int nn, char *value, int nv);
void menu_adjust(int i, int d);
bool menu_action(int i);
void popup_knob(int num, const char *name, int32_t v, int32_t lo, int32_t hi, const char *text, const char *unit);
void popup_msg(const char *line1, const char *line2);
void text_upper(char *d, size_t n, const char *s);          /* the screen font has capitals only */
extern const char *const ROMAN[12];                         /* chord root above the key in semitones, as a numeral */
int sound_count(void);
int sound_index(void);
const char *sound_name(int s);

/* ------------------------------------------------------------------ app_wheel.c */
void wheel_init(void);                                      /* after the settings are loaded */
void wheel_poll(void);                                      /* every pass: the effect applied, bends, expression */
void wheel_move(uint8_t v);                                 /* the mod wheel, 0..127 (picks while SHIFT is held) */
void wheel_shift(bool down);                                /* SHIFT pressed / released (a pick ends: it plays) */
void wheel_tick(uint32_t tc);                               /* every clock tick: the effects' rhythm on held notes */
void wheel_loop(uint32_t d);                                /* every loop pass, the clock d on (96 PPQN x 256): the
                                                               active track's own speed and slice */
void wheel_voicing(uint8_t *rise, uint8_t *spread);         /* the voicing RISE / SPREAD ask for now */
void wheel_auto_bend(uint8_t dest, uint16_t v);             /* the loop's bend automation (0..16383) */
uint8_t wheel_note_out(uint8_t dest, uint8_t vel);          /* every note-on going out: its velocity under the effect */
bool wheel_view_up(void);                                   /* the effect's view (or the picker) should be on screen */
void wheel_model(ui_model_t *m);                            /* mod, wheel (the effect playing or previewed), pick */

/* ------------------------------------------------------------------ app_voice.c */
int  voice_notes(int i, uint8_t *out);                      /* app.c: what voice i (key i, then the pads) plays now */
void voices_sync(void);                                     /* what sounds follows what is held and the state now */
void voices_poll(void);                                     /* every pass: a sync each ms something is held */
void voice_sound(voice_t *v);                               /* a live voice, held: it sounds */
void voice_silence(voice_t *v);                             /* ... released (held already false): it stops */
void voice_restrike(const voice_t *v);                      /* a held live voice struck again (not recorded) */
void voices_restrike(uint8_t dest);                         /* every held live voice playing to dest */
void voices_new_gesture(void);                              /* the latched arp is replaced: latched voices let go */
int  voices_chord(uint8_t *c);                              /* the chord RISE / SPREAD voice (up to 16 notes) */
void voice_arp_note(uint8_t trk, uint8_t dest, uint8_t n, uint8_t v);   /* an arp note to fx.c, voiced; v 0 = off */

/* ------------------------------------------------------------------ app_menu.c */
enum { TAB_TRACKS, TAB_ARP, TAB_GLOBAL, MENU_TABS };
void menu_open(int tab, int row);                           /* open at a tab (and row id, or -1); open: close */
void menu_close(void);
void menu_step(int d);                                      /* − / + */
void menu_encoder(int d);
void menu_push(void);
void menu_model(ui_model_t *m);

/* ------------------------------------------------------------------ app_view.c */
void view_init(void);                                       /* starts the boot animation */
void view_poll(void);                                       /* LEDs, pads and (when the LCD is free) a frame */
bool view_boot_take(const input_ev_t *e);                   /* a press skipping the boot animation: consumed */

/* ------------------------------------------------------------------ app_store.c */
void store_init(void);                                      /* settings and the current pattern from flash */
void store_ready(void);                                     /* after the settings are applied (app_init) */
void store_poll(void);                                      /* background saving (main.c runs storage_poll) */
void store_save(void);                                      /* save what changed now (STOP) */
/* save the current pattern if it changed, load `slot`: 1 done, 0 a write is running (try again later), -1 refused
 * (storage full: the pattern stays) */
int store_switch(int slot);
bool store_copy(int slot);                                  /* save the current pattern into `slot` and make it current */
bool store_slot_used(int slot);
bool store_dirty(void);                                     /* the pattern in the looper is not in flash yet */
