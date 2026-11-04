/* OPEN MPK4 diagnostics: the debug SysEx stream (HELLO, STATUS with timing figures, input events) and the hardware
 * test page reached from the global menu (the bring-up readout pages: raw matrix, knobs and wheels, pads, ADC, system,
 * and the LED test). Checklist for the readouts: docs/hardware/bringup-checklist.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "inputs.h"

void diag_init(bool hext_ok);
void diag_poll(void);                     /* every main-loop pass: HELLO / STATUS when due */
void diag_midi_wait(uint32_t us);         /* time since the engine (app_service) last ran: how late MIDI can be */
void diag_storage_time(uint32_t us);      /* one storage call */
void diag_looper_time(uint32_t us);       /* one looper advance */
void diag_frame(uint32_t us);             /* one frame rendered */

void diag_open(void);                     /* hardware test page on (raw input events, LEDs follow presses) */
bool diag_event(const input_ev_t *e);     /* while open: shows and streams the event; false = leave the page */
void diag_draw(uint16_t *fb);             /* the page into the framebuffer */
