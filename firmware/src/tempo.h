/* OPEN MPK4: tempo. The internal 24 PPQN clock runs in the 50 kHz tick (board.h, timed output): the tick emits each
 * clock byte exactly when it is due. The engine handles tick k TEMPO_LEAD_US before it is due, and what it sends for
 * the tick is staged for the tick's time (midi.h), so the notes of a tick leave right behind its clock byte however
 * long a main-loop pass takes. An incoming MIDI clock is followed (USB): each one is a tick, handled as it arrives.
 * MIDI Start / Song Position Pointer set where the next clock lands; tap tempo. */
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define TEMPO_LEAD_US 2000   /* the engine runs this far ahead of the clock it sends: above the longest gap between
                                two runs of the engine on the unit (MIDI wait, QA 40.02 #16 / #20) */

typedef enum { TEMPO_INT, TEMPO_EXT, TEMPO_WAIT } tempo_source_t;   /* internal; following; FOLLOW, no clock coming */

void     tempo_midi_clock(void);            /* 0xF8 received */
void     tempo_ext_start(void);             /* 0xFA received: the next clock is tick 0 */
void     tempo_song_position(uint16_t spp); /* 0xF2: the next clock is tick spp * 6 */
/* internal clock: tick `tick` goes out now and the engine handles it now, the next ones on the schedule (no effect
 * while following); din: clock bytes to DIN */
void     tempo_restart(uint16_t bpm, uint32_t tick, bool din);
int      tempo_poll(uint16_t bpm, bool follow, bool din);   /* ticks the engine handles now; din as above (followed
                                                               clocks go on to DIN) */
uint32_t tempo_tick_due(uint32_t k);        /* g_ticks when tick k goes out (a followed tick: when it came) */
bool     tempo_external(void);              /* following a MIDI clock right now */
tempo_source_t tempo_source(bool follow);
uint32_t tempo_tick_count(void);            /* the last tick the engine handled (wraps) */
uint32_t tempo_us_per_tick(uint16_t bpm);   /* current tick period, internal or measured */
uint32_t tempo_lead_us(void);               /* how far the engine runs ahead of the clock out (0 while following) */
uint32_t tempo_us_to_next(void);            /* until the engine handles the next internal tick (0 while following) */
uint32_t tempo_us_to_out(void);             /* until the timer sends the next internal tick (0 while following) */
uint32_t tempo_us_since_tick(void);         /* engine time since its last tick */
uint16_t tempo_bpm10(uint16_t bpm);         /* tempo shown, x 10: the set tempo, or the followed one, steadied */
int      tempo_tap(void);                   /* a tap; returns the tapped BPM once two or more taps agree, else 0 */
