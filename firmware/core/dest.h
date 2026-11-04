/* OPEN MPK4 — a MIDI destination in one byte: channel (bits 0-3) + the physical outputs it goes to (bits 4-5).
 * Every note travels with its destination from the track that made it, through the effects, to the outputs. */
#pragma once
#include <stdint.h>

enum { DEST_USB = 1u << 0, DEST_DIN = 1u << 1, DEST_ALL = DEST_USB | DEST_DIN };

static inline uint8_t dest_make(uint8_t ch, uint8_t outs) { return (uint8_t)((ch & 15u) | (unsigned)(outs & DEST_ALL) << 4); }
static inline uint8_t dest_ch(uint8_t d)   { return d & 15u; }
static inline uint8_t dest_outs(uint8_t d) { return (uint8_t)((d >> 4) & DEST_ALL); }
