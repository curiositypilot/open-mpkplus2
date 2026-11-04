/* OPEN MPK4 — every size of the music core in one place. The core's whole RAM (looper, effects, arp, song, settings)
 * must fit CORE_RAM_BUDGET on the target; each module asserts its share at compile time, and the host tests assert
 * the same budgets (host structs are never smaller than the target's, so a host pass implies a target pass). */
#pragma once

/* ---- looper / patterns ---- */
#define LOOP_TRACKS        8      /* tracks per pattern */
#define LOOP_MAX_EVENTS    2000   /* event pool shared by the tracks of the current pattern */
#define LOOP_UNDO_DEPTH    16     /* takes that can be undone */
#define LOOP_MAX_SOUNDING  64     /* notes sounding from playback at once */
#define LOOP_MAX_HELD      16     /* notes held while recording */
#define LOOP_MAX_RATCHETS  16     /* ratcheted notes repeating at once */
#define LOOP_MAX_RATCHET   8      /* hits per ratcheted note */
#define LOOP_STEP_NOTES    8      /* notes a step-edit step can hold (a full pad chord) */
#define CORE_PATTERNS      8      /* pattern slots the song can refer to */
#define SONG_MAX_STEPS     32     /* entries in the song chain */

/* ---- MIDI effects ---- */
#define FX_SOURCES         40     /* held notes the effects track */
#define FX_TRACKS          LOOP_TRACKS   /* tracks with settings of their own */
#define FX_SOURCE_OUTS     8      /* output notes per source (note + harmony + octaver + bloom); fits a uint8_t mask */
#define FX_QUEUE           96     /* scheduled notes (strum, echo, ratchet) */
#define FX_SOUNDING        96     /* distinct (channel, note) pairs sounding at the outputs */
#define FX_GROUP           16     /* notes in one strummed chord */

/* ---- arpeggiator ---- */
#define ARP_MAX_HELD       16
#define ARP_MAX_SEQ        64

/* ---- RAM budget (bytes, target sizes) ---- */
#define CORE_RAM_BUDGET    (20 * 1024)
#define CORE_RAM_LOOPER    (LOOP_MAX_EVENTS * 8 + 768)
#define CORE_RAM_FX        2688   /* the wheel's bloom layers: 8 outputs per source; each pitch its last attack */
#define CORE_RAM_ARP       192
#define CORE_RAM_SONG      160    /* song player + engine settings (incl. the song chain) */
#define CORE_RAM_GEN       8
_Static_assert(CORE_RAM_LOOPER + CORE_RAM_FX + CORE_RAM_ARP + CORE_RAM_SONG + CORE_RAM_GEN <= CORE_RAM_BUDGET,
               "core RAM shares exceed the budget");
