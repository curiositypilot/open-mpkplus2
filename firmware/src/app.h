/* OPEN MPK4 application: the controls, the music core, MIDI out, the screen and the LEDs. Control layout and every
 * behaviour: docs/MANUAL.md. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
void app_init(bool hext_ok);
void app_poll(void);                       /* every main-loop pass */
bool app_quiet(void);                      /* nothing would be heard if the main loop paused for a sector erase now */
void app_midi_realtime(uint8_t status);    /* 0xF8..0xFF received on USB */
void app_midi_song_position(uint16_t spp); /* 0xF2 received on USB, in 16ths */
typedef struct { uint8_t track, wheel_fx, wheel_amount; } app_status_t;
app_status_t app_status(void);             /* for the debug stream: the active track, its wheel effect and amount */
