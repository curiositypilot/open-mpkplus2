/* OPEN MPK4: MIDI I/O. Out: complete messages to the USB port (cable 0) and/or the DIN socket, chosen per message by
 * the dest.h output bits of the track that sends it. In (USB): clock and transport go to the app, SysEx for identity,
 * update mode and the storage check; notes and controllers coming in are ignored. Debug SysEx stream to USB. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "dest.h"

void midi_send(uint8_t outs, const uint8_t *msg, int n);   /* outs: DEST_USB | DEST_DIN */
/* Notes: one rule for every note that leaves the unit, whoever sends it, applied here per output (USB, DIN). Each
 * output counts, per channel and note, the note-ons sounding there (its sources, up to 15). A note-on of a note already
 * sounding re-strikes it: its note-off goes first, then the note-on, one source more. A note-off takes one source away
 * and goes out only when the last one lets go; a note-off of a note nothing sounds is never sent. So a receiver sees,
 * per channel and note, on, off, on, off: nothing to count, nothing left hanging (QA 40.02 #29). The sources (fx.c)
 * play whole notes themselves; this is the guarantee, and midi_note_fixes() counts every time it had to act (a re-strike
 * it made, a note-off it dropped): 0 while every source is right (the app tests require it; STATUS reports it). */
uint32_t midi_note_fixes(void);
/* Continuous controllers (pitch bend, control change, pressure) are coalesced: each output keeps the latest value per
 * channel and controller and sends it once the output has caught up (USB: everything before it has gone to the host;
 * DIN: its queue has room beyond what notes need), so a fast wheel or a stalled host never fills a queue and the last
 * value always arrives. Notes, program changes, clock and SysEx are never held back (a value waiting on a note's
 * channel goes just before it). A note-off that finds its output full is never lost: it is owed and goes out as soon
 * as there is room (before a new note-on of that note; a note-on that finds no room is dropped), so a full queue
 * never leaves a note sounding. Call often (the engine does): it runs TinyUSB's task, then sends what is due. */
void midi_flush(void);
/* Timing. Clock bytes: the timer emits the internal clock (board.h); DIN sends them itself, USB writes one per emitted
 * tick at the next flush, before anything else of that flush. Staging: between midi_stage(true, t) and
 * midi_stage(false, 0), notes and other non-continuous channel messages are held until g_ticks reaches t (DIN: by the
 * timer, right behind the clock byte of the tick at t; USB: at the first flush from t, after its clock byte). A channel
 * message sent while staged ones of its channel still wait is held behind them, so the order per channel is kept.
 * Realtime messages and Song Position go to DIN ahead of its queue. */
void midi_stage(bool on, uint32_t t);
void midi_clock_usb(bool on);                    /* a clock byte to USB for every tick the timer emits */
bool midi_usb_idle(void);                        /* nothing waits for USB (staged, clock, coalesced, TinyUSB): a flash
                                                    erase, which holds the USB interrupt, delays nothing */
void midi_poll_in(void);                         /* every main-loop pass */
uint32_t midi_usb_dropped(void);                 /* messages lost because the host was not reading */

/* Debug stream, USB only: F0 7D 4F <type> <payload, 7-bit bytes> F7 (0x7D = non-commercial/educational ID, as the
 * OPENMPK3). Every value is sent as 7-bit groups, most significant first; tools/mpk4_inputs.py decodes them.
 * HELLO, STATUS and WHEELFX always; the input events while the hardware test page is open. */
enum {
    DBG_HELLO = 0x01,     /* version(3) idcode(5) flash_kb(2) hext_ok(1) ctrlsts(5) serial(16 ASCII) */
    DBG_STATUS = 0x02,    /* uptime_s(3) fps(2) adc_blocks_per_s(3) ev_dropped(3) mx_dropped(3) usb_tx_dropped(3)
                             ui_frame_us(3) midi_wait_us(3) looper_us(3) storage_us(3) track(1) wheel_fx(1)
                             wheel_amount(1) note_fixes(3): ui_frame .. storage are the worst case in the second
                             (render of one frame, the longest gap between two runs of the engine that sends MIDI
                             (app_service), one looper advance, one storage call incl. a sector erase); then the active
                             track (0-based), its wheel effect (wheelfx.h WFX_*) and the amount it plays at (0..127), and
                             midi_note_fixes() so far */
    DBG_MATRIX = 0x10,    /* line(1) bits(2) changed(2) */
    DBG_KEY = 0x11,       /* key(1) note(1) on(1) velocity(1) dt_ticks(2) odd_first(1) */
    DBG_BUTTON = 0x12,    /* idx(1) down(1) */
    DBG_KNOB = 0x13,      /* knob(1) delta(2, +8192) count(3, +2^20) cc_value(1) */
    DBG_ENC = 0x14,       /* delta(2, +8192) count(3, +2^20) ab(1) */
    DBG_PAD = 0x15,       /* pad(1) on(1) velocity(1) peak10(2) */
    DBG_WHEEL = 0x16,     /* wheel(1) raw(2) out(2, +8192) */
    DBG_PEDAL = 0x17,     /* level(1) */
    DBG_ADC = 0x18,       /* ch(1) mux(1) value(2) */
    DBG_LEDTEST = 0x19,   /* step(1) led(1) group(1: 0 pad, 1 button) index(1) slot(1) */
    DBG_STORAGE = 0x1A,   /* result(1) len(2) sectors(1) free(1) live(1) dirty(1) bad(1); result 0 = ok */
    DBG_WHEELFX = 0x1B,   /* track(1) wheel_fx(1): the effect the wheel plays changed (a pick, a track or pattern switch) */
};
void midi_debug(uint8_t type, const uint32_t *vals, const uint8_t *widths, int n);

/* Commands from the host, same header: F0 7D 4F <cmd> F7.
 * 0x40 storage check: write a two-sector test blob to the scratch slot, read it back, answer DBG_STORAGE with result
 *      0 = written and read back identical, 1..6 = -storage_result_t (storage.h), 7 = read back differs.
 * 0x41 storage clear: erase the scratch slot; DBG_STORAGE (len 0) once no sector waits to be erased. */
enum { DBG_CMD_STORAGE_CHECK = 0x40, DBG_CMD_STORAGE_CLEAR = 0x41 };
