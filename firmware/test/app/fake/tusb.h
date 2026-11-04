/* Host stand-in for TinyUSB's MIDI device API (test/app): the fake USB port of fake_hw.c. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "tusb_config.h"
bool tud_midi_mounted(void);
uint32_t tud_midi_stream_write(uint8_t cable, const uint8_t *buf, uint32_t n);
uint32_t tud_midi_stream_read(void *buf, uint32_t n);
void tud_task(void);
