/* OPEN MPK4: patterns and settings in flash (storage.c slots, blob.h formats).
 *
 * When: a save happens at STOP (store_save), at a pattern switch (the outgoing pattern), and once the player has not
 * touched the unit for SAVE_IDLE_MS; never while recording. Flash sectors take 100 000 erases (AT32F405 datasheet,
 * table 20) and storage.c rotates writes over the 8-16 sectors no pattern holds. Saving after every edit (40.02) erased
 * about 280 sectors an hour of play: at 4 hours a day, 100 000 erases per sector in 2-4 years. Saving at these moments
 * writes about 40 an hour in the same kind of session (test/app t_saving): 14-28 years (docs/qa/40.02.md #3).
 * Patterns: the looper holds the current one; flash holds all 8. A changed pattern is serialised into the save buffer
 * in pieces, one per main-loop pass (a change meanwhile restarts the snapshot), then written by storage.c in the
 * background (a few words per pass; sector erases only when app_quiet()). A pattern switch (stopped, or at the loop
 * boundary) saves the outgoing pattern at once if it changed, then loads the new one straight from its flash sectors.
 * While a write is still running a switch waits (the next boundary, or the next pass when stopped). Storage full: the
 * pattern stays in the looper, the switch does not happen, the screen says so, and the copy already in flash is
 * untouched.
 * Settings: at the same moments they are serialised and compared with the copy last written; a difference is written.
 * No "dirty" flags to forget. */
#include "app_int.h"
#include "storage.h"
#include "blob.h"
#include "board.h"
#include "gfx.h"
#include <string.h>

_Static_assert(STORAGE_PATTERN_SLOTS == CORE_PATTERNS, "one storage slot per pattern");
_Static_assert(PATTERN_BLOB_MAX <= STORAGE_MAX_BLOB, "a full pattern fits a storage slot");
_Static_assert(SETTINGS_BLOB_MAX <= STORAGE_MAX_BLOB, "the settings fit a storage slot");

#define PIECE 1024                                  /* snapshot bytes per main-loop pass */
/* untouched this long: the player has stopped editing (a pause between tweaks is seconds), so the work is saved; a power
 * cut without STOP loses at most this much of the last edits */
#define SAVE_IDLE_MS 60000u

static uint8_t pbuf[PATTERN_BLOB_MAX];              /* the pattern being written (stays put until the write ends) */
static uint8_t sbuf[SETTINGS_BLOB_MAX], saved[SETTINGS_BLOB_MAX];
static uint32_t saved_n;
static enum { JOB_NONE, JOB_PATTERN, JOB_SETTINGS } job;
static int job_slot;
static uint16_t job_edits;
static uint32_t job_len;
static uint16_t saved_edits;                        /* L.edits when the looper last matched its slot in flash */
static uint16_t full_edits; static bool full;       /* storage was full for this content: no retry until it changes */
static struct { bool on; uint32_t len, off; uint16_t edits; } snap;
static bool save_req;                               /* STOP asked for a save of what changed */
void store_save(void) { save_req = true; }

static int pslot(int p) { return STORAGE_SLOT_PATTERN0 + p; }
bool store_dirty(void) { return L.edits != saved_edits; }
bool store_slot_used(int p) { return storage_len(pslot(p)) >= 0; }

static void reader(void *ctx, uint32_t off, uint8_t *out, uint32_t n) { storage_read_at((int)(intptr_t)ctx, off, out, n); }

static void storage_full(void)
{
    full = true; full_edits = L.edits;
    popup_msg("STORAGE FULL", "PATTERN NOT SAVED");
}

static void load(int p)
{
    int n = storage_len(pslot(p));
    blob_result_t r = n > 0 ? pattern_blob_load_from(&L, reader, (void *)(intptr_t)pslot(p), (uint32_t)n, &S.older)
                            : BLOB_SHORT;
    if (r != BLOB_OK) {                             /* empty (or unreadable): a new pattern, track n on channel n */
        looper_reset(&L);
        if (n > 0) popup_msg("PATTERN DAMAGED", "STARTS EMPTY");
    }
    S.play.pattern = (uint8_t)p;
    saved_edits = L.edits;
    snap.on = false;
}

/* 1 = queued (or nothing to write), 0 = a write is running, -1 = storage full */
static int save_now(int p)
{
    if (job != JOB_NONE || storage_busy()) return 0;
    if (L.recording) looper_record(&L, false);      /* closes held notes: a saved pattern has whole notes */
    if (L.rec_auto) looper_record_auto(&L, false);
    snap.on = false;
    if (looper_empty(&L)) {
        if (storage_erase(pslot(p)) != STORAGE_OK) return 0;
        if (p == S.play.pattern) saved_edits = L.edits;
        return 1;
    }
    uint32_t n = pattern_blob_size(&L);
    pattern_blob_read(&L, 0, pbuf, n);
    storage_result_t r = storage_write(pslot(p), pbuf, n);
    if (r == STORAGE_FULL) { storage_full(); return -1; }
    if (r != STORAGE_OK) return 0;
    job = JOB_PATTERN; job_slot = p; job_edits = L.edits;
    return 1;
}

int store_switch(int p)
{
    if (p == S.play.pattern) return 1;
    if (job != JOB_NONE || storage_busy()) return 0;   /* also never loads a slot whose new copy is being written */
    if (store_dirty()) {
        int r = save_now(S.play.pattern);
        if (r <= 0) return r;
        job_slot = -1;                              /* the outgoing pattern: done once written, nothing to mark */
    }
    load(p);
    return 1;
}

bool store_copy(int p)
{
    if (looper_empty(&L)) { popup_msg("SAVE", "PATTERN IS EMPTY"); return false; }
    int r = save_now(p);
    if (r == 0) { popup_msg("SAVE", "BUSY, AGAIN IN A MOMENT"); return false; }
    if (r < 0) return false;
    S.play.pattern = (uint8_t)p;                    /* the copy is the current pattern from now on */
    return true;
}

static void finish_job(void)
{
    storage_result_t r = storage_last();
    if (job == JOB_PATTERN) {
        if (r == STORAGE_OK && job_slot == S.play.pattern) saved_edits = job_edits;
        else if (r != STORAGE_OK && r != STORAGE_CHANGED) popup_msg("FLASH ERROR", "PATTERN NOT SAVED");
    } else if (r == STORAGE_OK) {
        memcpy(saved, sbuf, job_len); saved_n = job_len;
    }
    job = JOB_NONE;
}

/* the changed pattern, a piece per pass; the header (with the checksum of everything) last */
static void snapshot_step(void)
{
    if (!snap.on || snap.edits != L.edits) {
        snap = (typeof(snap)){ .on = true, .len = pattern_blob_size(&L), .off = BLOB_HDR, .edits = L.edits };
        return;
    }
    if (snap.off < snap.len) {
        uint32_t n = snap.len - snap.off < PIECE ? snap.len - snap.off : PIECE;
        pattern_blob_read(&L, snap.off, pbuf + snap.off, n);
        snap.off += n;
        return;
    }
    pattern_blob_read(&L, 0, pbuf, BLOB_HDR);
    snap.on = false;
    storage_result_t r = storage_write(pslot(S.play.pattern), pbuf, snap.len);
    if (r == STORAGE_FULL) storage_full();
    else if (r == STORAGE_OK) { job = JOB_PATTERN; job_slot = S.play.pattern; job_edits = snap.edits; }
}

void store_poll(void)
{
    if (job != JOB_NONE) { if (!storage_busy()) finish_job(); return; }
    if (storage_busy()) return;
    if (full && full_edits != L.edits) full = false;
    if (L.recording || L.rec_auto || (!save_req && inputs_idle_ms() < SAVE_IDLE_MS)) return;
    if (store_dirty() && !full) {
        if (looper_empty(&L)) { if (storage_erase(pslot(S.play.pattern)) == STORAGE_OK) saved_edits = L.edits; }
        else snapshot_step();
        return;
    }
    engine_capture(&S, &TH, &ARP, &L);
    uint32_t n = settings_blob_write(&S, sbuf, sizeof sbuf);
    if (!n || (n == saved_n && !memcmp(sbuf, saved, n))) { save_req = false; return; }   /* all saved */
    if (storage_write(STORAGE_SLOT_SETTINGS, sbuf, n) == STORAGE_OK) { job = JOB_SETTINGS; job_len = n; }
}

void store_init(void)
{
    storage_init();
    int n = storage_len(STORAGE_SLOT_SETTINGS);
    if (n > 0 && n <= (int)sizeof saved && storage_read(STORAGE_SLOT_SETTINGS, saved, sizeof saved) == n &&
        settings_blob_load(&S, saved, (uint32_t)n) == BLOB_OK) saved_n = (uint32_t)n;
    if (S.play.pad_mode >= PADS_MODE_COUNT) S.play.pad_mode = PADS_CHORDS;   /* fields the core leaves to the app */
    S.dev.theme %= N_THEMES;
    S.play.pattern %= CORE_PATTERNS;
    load(S.play.pattern);
}

void store_ready(void)
{
    if (saved_n) return;                            /* flash has settings: they are the saved copy */
    engine_capture(&S, &TH, &ARP, &L);              /* none yet: the defaults count as saved, nothing is written */
    saved_n = settings_blob_write(&S, saved, sizeof saved);
}
