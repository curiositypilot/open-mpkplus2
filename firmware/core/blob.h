/* OPEN MPK4 — persistence boundary: a pattern (the looper's content) and the engine settings as versioned,
 * checksummed byte blobs of a fixed maximum size. No flash code here; the platform stores the bytes.
 *
 * Every blob starts with the same 16-byte header (little endian):
 *   0 magic[4]  4 major  5 minor  6 u16 header length  8 u32 total length  12 u32 CRC-32 of bytes 16..total-1
 * Records carry their own sizes. A reader accepts any minor of its major: fields an older writer didn't have take
 * their defaults (upgrade), fields a newer writer added are skipped. Another major is rejected. */
#pragma once
#include <stdint.h>
#include "looper.h"
#include "engine.h"

typedef enum { BLOB_OK = 0, BLOB_SHORT, BLOB_MAGIC, BLOB_VERSION, BLOB_CRC, BLOB_INVALID } blob_result_t;

#define BLOB_MAJOR 1
#define BLOB_MINOR 4            /* 1: settings gained the play, tempo and device groups; 2: the mod-wheel bank;
                                   3: same layout; minor <= 2 settings (40.02 / 40.03, whose clock defaults were wrong:
                                   FOLLOW, clock out off) load with the clock defaults of engine_defaults();
                                   4: the wheel's bank (4 slots, active, bend, CC) became the effect picked, the bend
                                   range and the glide depth; minor 2-3 settings upgrade (blob.c). Patterns: the
                                   track record's size says what it holds (PATTERN_TRACK_REC) */
#define BLOB_MINOR_CLOCK 3
#define BLOB_MINOR_WHEEL 4
#define BLOB_HDR 16
#define PATTERN_HDR (BLOB_HDR + 9)     /* + u16 length, u16 step, u8 tracks, u8 track record, u8 event record, u16 events */
#define PATTERN_TRACK_REC 12           /* ch, outs, flags (mute, solo), u16 steps, swing; from PATTERN_TRACK_SOUND the
                                          track's sound, 48 bits little endian: the 11 effect settings in fx_params_t
                                          order (shift + FX_SHIFT_MAX), then the wheel effect, each in the bits its
                                          range needs (blob.c SOUND_BITS; a full pattern still fits a storage slot).
                                          Records of 6 bytes (40.02-40.06) have no sound: their tracks take the
                                          settings' older sound (engine.h) */
#define PATTERN_TRACK_SOUND 6
#define PATTERN_EVENT_REC 6            /* u16 pos, d1, d2, meta, prob */
#define PATTERN_BLOB_MAX (PATTERN_HDR + LOOP_TRACKS * PATTERN_TRACK_REC + LOOP_MAX_EVENTS * PATTERN_EVENT_REC)
#define SETTINGS_FIXED (46 + 3)   /* bytes of fixed fields in this version (minor 0 had 28, 1 had 46, 2-3 had 53) */
#define SETTINGS_BLOB_MAX (BLOB_HDR + 1 + SETTINGS_FIXED + 1 + SONG_MAX_STEPS * 2)

/* Pattern: written in pieces so flash code needs no RAM copy. Events in effect are saved; undo history is not.
 * Stop recording before saving (held notes are closed when recording stops). */
uint32_t pattern_blob_size(const looper_t *l);
void pattern_blob_read(const looper_t *l, uint32_t offset, uint8_t *out, uint32_t n);   /* bytes [offset, offset+n) */
/* replaces the looper's pattern (playback goes on from the start of the loaded pattern); on error the looper is
 * left untouched. `blob` can point straight into memory-mapped flash. Tracks saved without a sound take `older`. */
blob_result_t pattern_blob_load(looper_t *l, const uint8_t *blob, uint32_t len, const loop_sound_t *older);
/* the same from a blob that is not one block of memory (e.g. stored in pieces): rd copies bytes [off, off+n) */
typedef void (*blob_reader_fn)(void *ctx, uint32_t off, uint8_t *out, uint32_t n);
blob_result_t pattern_blob_load_from(looper_t *l, blob_reader_fn rd, void *ctx, uint32_t len, const loop_sound_t *older);

uint32_t settings_blob_write(const engine_settings_t *s, uint8_t *out, uint32_t cap);   /* size, 0 if cap too small */
blob_result_t settings_blob_load(engine_settings_t *s, const uint8_t *blob, uint32_t len);   /* untouched on error */
