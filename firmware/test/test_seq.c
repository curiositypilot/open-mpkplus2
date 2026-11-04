/* Host tests for the multi-track looper, the song chain and the RAM budget. */
#include <string.h>
#include <stdlib.h>
#include "check.h"
#include "looper.h"
#include "song.h"
#include "engine.h"
#include "blob.h"
#include "fx.h"
#include "arp.h"
#include "gen.h"

/* ------------------------------------------------------------------ harness */
static looper_t L;
typedef struct { uint8_t kind, trk, dest, d1, d2; uint32_t t; } msg_t;
static msg_t LOG[1 << 16]; static int nlog; static uint32_t T;   /* T = ticks since play started */
static void lout(const loop_msg_t *m, void *c) { (void)c; if (nlog < (int)(sizeof LOG / sizeof LOG[0])) LOG[nlog++] = (msg_t){ m->kind, m->trk, m->dest, m->d1, m->d2, T }; }
static void tick(looper_t *l) { looper_advance(l, l->from_start ? l->pos : (uint16_t)((l->pos + 1) % l->length)); T++; }
static void ticks(looper_t *l, int n) { while (n-- > 0) tick(l); }
static void until(looper_t *l, uint16_t pos)    /* at least one tick, at most two laps */
{
    int n = 2 * l->length;
    do tick(l); while (l->pos != pos && --n);
    CHECK(l->pos == pos);
}
static void start(looper_t *l) { looper_play(l, false); looper_play(l, true); nlog = 0; T = 0; tick(l); }   /* T 0 = pos 0 fired */
static int ons(int trk, int note) { int c = 0; for (int i = 0; i < nlog; i++) c += LOG[i].kind == LOOP_EV_NOTE && LOG[i].d2 && (trk < 0 || LOG[i].trk == trk) && (note < 0 || LOG[i].d1 == note); return c; }
static int offs(int trk, int note) { int c = 0; for (int i = 0; i < nlog; i++) c += LOG[i].kind == LOOP_EV_NOTE && !LOG[i].d2 && (trk < 0 || LOG[i].trk == trk) && (note < 0 || LOG[i].d1 == note); return c; }
static bool balanced(void)        /* every note-on the looper sent was ended, per track and note, at the same destination */
{
    static int bal[LOOP_TRACKS][128], dst[LOOP_TRACKS][128];
    memset(bal, 0, sizeof bal);
    for (int i = 0; i < nlog; i++) if (LOG[i].kind == LOOP_EV_NOTE) {
        int *b = &bal[LOG[i].trk][LOG[i].d1], *d = &dst[LOG[i].trk][LOG[i].d1];
        if (LOG[i].d2) { if (*b && *d != LOG[i].dest) return false; (*b)++; *d = LOG[i].dest; }
        else if (*b) { if (*d != LOG[i].dest) return false; (*b)--; }
        if (*b > 1) return false;                    /* never a second note-on before the first one ended */
    }
    for (int t = 0; t < LOOP_TRACKS; t++) for (int n = 0; n < 128; n++) if (bal[t][n]) return false;
    return true;
}
static loop_step_t step_of(uint8_t note, uint8_t vel, uint16_t gate)
{
    return (loop_step_t){ .n = 1, .note = { note }, .vel = vel, .gate = gate, .prob = 100, .ratchet = 1 };
}
static void fresh(uint16_t len) { looper_init(&L, lout, NULL, NULL); looper_set_length(&L, len); nlog = 0; T = 0; }
/* one recording pass on the active track: a note from `at` for `dur` ticks, then on to the end of the lap */
static void rec_note(looper_t *l, uint8_t note, uint16_t at, uint16_t dur)
{
    looper_record(l, true);
    until(l, at); looper_input(l, note, 100);
    until(l, (uint16_t)(at + dur)); looper_input(l, note, 0);
    until(l, (uint16_t)(l->length - 1));
    looper_record(l, false);
}

/* ------------------------------------------------------------------ tests */
static void t_budget(void)
{
    size_t looper = sizeof(looper_t), fx = fx_ram_bytes(), arp = sizeof(arp_t), song = sizeof(song_t) + sizeof(engine_settings_t);
    CHECK(looper <= CORE_RAM_LOOPER); CHECK(fx <= CORE_RAM_FX); CHECK(arp <= CORE_RAM_ARP); CHECK(song <= CORE_RAM_SONG);
    CHECK(looper + fx + arp + song + CORE_RAM_GEN <= CORE_RAM_BUDGET);
    printf("  RAM (host sizes, >= target): looper %zu, fx %zu, arp %zu, song+settings %zu = %zu of %d\n",
           looper, fx, arp, song, looper + fx + arp + song + CORE_RAM_GEN, CORE_RAM_BUDGET);
    printf("  blobs: pattern max %d bytes, settings max %d bytes\n", PATTERN_BLOB_MAX, SETTINGS_BLOB_MAX);
}

static void t_polymeter(void)
{
    fresh(LOOP_BAR);
    looper_track_steps(&L, 0, 4); looper_track_steps(&L, 1, 3);
    CHECK(looper_track_len(&L, 0) == 4 * L.step && looper_track_len(&L, 1) == 3 * L.step);
    loop_step_t a = step_of(60, 100, 12), b = step_of(62, 100, 12);
    looper_step_set(&L, 0, 0, L.step, &a); looper_step_set(&L, 1, 0, L.step, &b);
    start(&L); ticks(&L, 2 * LOOP_BAR - 1);
    uint32_t l0 = looper_track_len(&L, 0), l1 = looper_track_len(&L, 1);
    CHECK(ons(0, 60) == (int)((2 * LOOP_BAR + l0 - 1) / l0));
    CHECK(ons(1, 62) == (int)((2 * LOOP_BAR + l1 - 1) / l1));
    /* the short track keeps its own phase across the master boundary: every hit lands on a multiple of its length */
    bool phase = true;
    for (int i = 0; i < nlog; i++) if (LOG[i].trk == 1 && LOG[i].d2) phase &= LOG[i].t % l1 == 0;
    CHECK(phase);
    looper_play(&L, false); CHECK(balanced());
}

static void t_mute_solo(void)
{
    fresh(LOOP_BAR);
    loop_step_t a = step_of(60, 100, 2 * LOOP_PPQN), b = step_of(64, 100, 2 * LOOP_PPQN);
    looper_step_set(&L, 0, 0, L.step, &a); looper_step_set(&L, 1, 0, L.step, &b);
    start(&L); ticks(&L, 10);
    CHECK(ons(0, 60) == 1 && ons(1, 64) == 1);
    looper_track_mute(&L, 0, true);                   /* muting releases what the track was sounding */
    CHECK(offs(0, 60) == 1 && !looper_track_audible(&L, 0) && looper_track_audible(&L, 1));
    until(&L, 0); ticks(&L, 10);
    CHECK(ons(0, 60) == 1 && ons(1, 64) == 2);
    int ended = offs(1, 64);
    looper_track_mute(&L, 0, false); looper_track_solo(&L, 0, true);     /* soloing releases the other tracks */
    CHECK(offs(1, 64) == ended + 1 && looper_track_audible(&L, 0) && !looper_track_audible(&L, 1));
    until(&L, 0); ticks(&L, 10);
    CHECK(ons(0, 60) == 2 && ons(1, 64) == 2);
    looper_track_solo(&L, 0, false);
    until(&L, 0); CHECK(ons(1, 64) == 3);
    looper_play(&L, false); CHECK(balanced());
}

static uint8_t fx_dest_seen; static int fx_bal[16][128];
static fx_params_t no_params;
static const loop_sound_t no_sound;
static const fx_params_t *no_fx(uint8_t t) { (void)t; return &no_params; }
static void fx_capture(uint8_t dest, uint8_t n, uint8_t v) { fx_dest_seen = dest; fx_bal[dest_ch(dest)][n] = v ? 1 : 0; }

static void t_routing(void)
{
    fresh(LOOP_BAR);
    for (uint8_t t = 0; t < LOOP_TRACKS; t++) CHECK(L.trk[t].ch == t && L.trk[t].outs == DEST_ALL);   /* defaults */
    uint8_t ch = 9, outs = DEST_DIN;
    looper_track_channel(&L, 1, ch); looper_track_outputs(&L, 1, outs);
    loop_step_t a = step_of(60, 100, 12);
    looper_step_set(&L, 0, 0, L.step, &a); looper_step_set(&L, 1, 0, L.step, &a);
    start(&L); ticks(&L, 20);
    bool ok = nlog == 4;
    for (int i = 0; i < nlog; i++)
        ok &= LOG[i].dest == (LOG[i].trk == 1 ? dest_make(ch, outs) : dest_make(0, DEST_ALL));
    CHECK(ok);
    /* the destination survives the effects, and one note on two channels is two independent notes */
    theory_cfg_t kt = { 0 };
    fx_cfg_t fc = { .theory = &kt, .params = no_fx, .out = fx_capture };
    fx_init(&fc); memset(fx_bal, 0, sizeof fx_bal);
    uint8_t da = dest_make(ch, outs), db = dest_make(0, DEST_USB);
    fx_note(1, da, 60, 100, 0, FXS_LOOP); CHECK(fx_dest_seen == da);
    fx_note(0, db, 60, 100, 0, FXS_LOOP); CHECK(fx_bal[ch][60] && fx_bal[0][60]);
    fx_note(1, da, 60, 0, 1, FXS_LOOP); CHECK(!fx_bal[ch][60] && fx_bal[0][60] && fx_dest_seen == da);
    fx_note(0, db, 60, 0, 1, FXS_LOOP); CHECK(!fx_bal[0][60]);
    /* the same channel reached through two output sets: one note, its last off goes to both */
    fx_note(0, dest_make(3, DEST_USB), 50, 100, 2, FXS_LIVE); fx_note(0, dest_make(3, DEST_DIN), 50, 100, 2, FXS_LIVE);
    fx_note(0, dest_make(3, DEST_USB), 50, 0, 3, FXS_LIVE); CHECK(fx_bal[3][50]);
    fx_note(0, dest_make(3, DEST_DIN), 50, 0, 3, FXS_LIVE); CHECK(!fx_bal[3][50] && fx_dest_seen == dest_make(3, DEST_ALL));
    looper_play(&L, false); CHECK(balanced());
}

static void prob_run(uint32_t seed, uint32_t *hits)   /* bitmap of which of the 64 notes played */
{
    looper_seed(&L, seed); start(&L); ticks(&L, 4 * LOOP_BAR - 1);
    memset(hits, 0, 8);
    for (int i = 0; i < nlog; i++) if (LOG[i].d2) { uint32_t k = LOG[i].t / L.step; hits[k / 32] |= 1u << (k % 32); }
    looper_play(&L, false);
}
static void t_probability(void)
{
    fresh(LOOP_BAR);
    for (uint16_t s = 0; s < 16; s++) { loop_step_t a = step_of(60, 100, 6); a.prob = 50; looper_step_set(&L, 0, s, L.step, &a); }
    uint32_t h1[2], h2[2], h3[2];
    prob_run(77, h1); prob_run(77, h2); prob_run(78, h3);
    CHECK(!memcmp(h1, h2, sizeof h1));               /* same seed, same performance */
    CHECK(memcmp(h1, h3, sizeof h1) != 0);
    int n = __builtin_popcount(h1[0]) + __builtin_popcount(h1[1]);
    CHECK(n > 16 && n < 48);
    for (uint16_t s = 0; s < 16; s++) { loop_step_t a = step_of(60, 100, 6); a.prob = 0; looper_step_set(&L, 0, s, L.step, &a); }
    prob_run(77, h1); CHECK(!h1[0] && !h1[1]);
    CHECK(balanced());
}

static void t_ratchet_accent(void)
{
    fresh(LOOP_BAR);
    loop_step_t a = step_of(60, 90, LOOP_PPQN); a.ratchet = 4; a.accent = true;
    looper_step_set(&L, 0, 0, L.step, &a);
    start(&L); ticks(&L, LOOP_PPQN + 10);
    CHECK(ons(0, 60) == 4 && offs(0, 60) == 4);
    uint32_t want[4] = { 0, LOOP_PPQN / 4, LOOP_PPQN / 2, 3 * LOOP_PPQN / 4 }; int k = 0; bool ok = true;
    for (int i = 0; i < nlog; i++) if (LOG[i].d2) { ok &= k < 4 && LOG[i].t == want[k++] && LOG[i].d2 == 90 + LOOP_ACCENT; }
    CHECK(ok);
    looper_play(&L, false); CHECK(balanced());
}

static void t_undo_redo(void)
{
    fresh(LOOP_BAR);
    CHECK(!looper_can_undo(&L) && !looper_can_redo(&L));
    rec_note(&L, 60, 10, 20);
    rec_note(&L, 64, 100, 20);
    CHECK(looper_count(&L, 0) == 4 && looper_can_undo(&L));
    looper_undo(&L); CHECK(looper_count(&L, 0) == 2 && looper_can_redo(&L));
    looper_redo(&L); CHECK(looper_count(&L, 0) == 4 && !looper_can_redo(&L));
    looper_undo(&L); looper_undo(&L); CHECK(looper_empty(&L) && !looper_can_undo(&L));
    looper_redo(&L); CHECK(looper_count(&L, 0) == 2);
    rec_note(&L, 67, 200, 20);                        /* a new take drops what was left to redo */
    CHECK(!looper_can_redo(&L) && looper_count(&L, 0) == 4);
    /* erasing is a take too */
    looper_clear(&L); CHECK(looper_empty(&L));
    looper_undo(&L); CHECK(looper_count(&L, 0) == 4);
    looper_redo(&L); CHECK(looper_empty(&L)); looper_undo(&L);
    /* undo while recording empties the pass in progress; a pass that kept nothing leaves no undo step */
    looper_record(&L, true); until(&L, 50); looper_input(&L, 72, 100); ticks(&L, 5);
    looper_undo(&L); CHECK(looper_count(&L, 0) == 4 && L.recording && L.nheld == 0);
    looper_input(&L, 72, 0); looper_record(&L, false);
    looper_undo(&L); CHECK(looper_count(&L, 0) == 2);  /* undid the 67 pass, not the empty one */
    looper_redo(&L);
    /* deeper than the stack: the oldest takes are committed, the content stays */
    for (int i = 0; i < LOOP_UNDO_DEPTH + 4; i++) rec_note(&L, (uint8_t)(40 + i), (uint16_t)(5 + i * 10), 4);
    CHECK(looper_count(&L, 0) == 4 + 2 * (LOOP_UNDO_DEPTH + 4));
    int undos = 0; while (looper_can_undo(&L)) { looper_undo(&L); undos++; }
    CHECK(undos == LOOP_UNDO_DEPTH && looper_count(&L, 0) == 4 + 2 * 4);
    /* undo/redo never strands a sounding note */
    while (looper_can_redo(&L)) looper_redo(&L);
    start(&L); ticks(&L, 30); looper_undo(&L); ticks(&L, 30); looper_redo(&L); ticks(&L, LOOP_BAR);
    looper_play(&L, false); CHECK(balanced());
}

static int cc_at(int trk, int kind, int d1, uint32_t t)   /* value sent at tick t, -1 = none */
{
    for (int i = 0; i < nlog; i++) if (LOG[i].kind == kind && LOG[i].trk == trk && LOG[i].t == t && (kind == LOOP_EV_BEND || LOG[i].d1 == d1)) return LOG[i].d2;
    return -1;
}
static void t_automation(void)
{
    fresh(LOOP_BAR);
    uint8_t trk = 2, cc = 74; uint16_t bend = 8192 + 1000;
    looper_set_active(&L, trk);
    looper_record_auto(&L, true); CHECK(L.playing && !L.recording);
    until(&L, 10); looper_input_cc(&L, cc, 20); looper_input_cc(&L, cc, 21);   /* two moves on one tick: the last */
    until(&L, 100); looper_input_cc(&L, cc, 90);
    until(&L, 200); looper_input_bend(&L, bend);
    looper_input(&L, 60, 100);                        /* notes are not recorded by an automation pass */
    until(&L, LOOP_BAR - 1); looper_record_auto(&L, false);
    CHECK(looper_count(&L, trk) == 3);
    nlog = 0; T = 0; until(&L, LOOP_BAR - 1);         /* T counts from pos 0 again */
    CHECK(cc_at(trk, LOOP_EV_CC, cc, 10) == 21 && cc_at(trk, LOOP_EV_CC, cc, 100) == 90);
    int bi = -1; for (int i = 0; i < nlog; i++) if (LOG[i].kind == LOOP_EV_BEND) bi = i;
    CHECK(bi >= 0 && LOG[bi].t == 200 && (LOG[bi].d1 | LOG[bi].d2 << 7) == bend && LOG[bi].dest == looper_dest(&L, trk));
    /* an overdub of the lane replaces what the playhead passes once it is touched; other lanes stay */
    looper_record_auto(&L, true); until(&L, 50); looper_input_cc(&L, cc, 60); until(&L, LOOP_BAR - 1);
    looper_record_auto(&L, false);
    nlog = 0; T = 0; until(&L, LOOP_BAR - 1);
    CHECK(cc_at(trk, LOOP_EV_CC, cc, 10) == 21 && cc_at(trk, LOOP_EV_CC, cc, 50) == 60 && cc_at(trk, LOOP_EV_CC, cc, 100) == -1);
    CHECK(cc_at(trk, LOOP_EV_BEND, 0, 200) >= 0);
    looper_undo(&L);
    nlog = 0; T = 0; until(&L, LOOP_BAR - 1);
    CHECK(cc_at(trk, LOOP_EV_CC, cc, 100) == 90 && cc_at(trk, LOOP_EV_CC, cc, 50) == -1);
    looper_track_mute(&L, trk, true);
    nlog = 0; T = 0; until(&L, LOOP_BAR - 1); CHECK(nlog == 0);
    looper_play(&L, false);
}

/* song: patterns live as blobs (as they would in flash); the wrap hook loads the next one */
static uint8_t bank[2][256]; static uint32_t bank_len[2];
static song_t SONG; static engine_settings_t ES; static int cur_pat;
static void song_wrap(looper_t *l, void *c)
{
    (void)c;
    int p = song_boundary(&SONG, cur_pat);
    if (p >= 0 && pattern_blob_load(l, bank[p], bank_len[p], &no_sound) == BLOB_OK) cur_pat = p;
}
/* the next thing playback sends, for the platform's "is a pause of the main loop heard" question */
static void t_next_due(void)
{
    fresh(LOOP_BAR);
    CHECK(looper_next_due(&L) == LOOP_MAX_LEN);                  /* stopped */
    loop_step_t a = step_of(60, 100, 12);
    looper_step_set(&L, 2, 4, L.step, &a);                        /* on at 96, off at 108 */
    /* the latest note-on at or before a position, back round the loop (the wheel's STUTTER slices there) */
    CHECK(looper_last_on(&L, 2, 100) == 96 && looper_last_on(&L, 2, 96) == 96 && looper_last_on(&L, 2, 50) == 96 &&
          looper_last_on(&L, 0, 50) == LOOP_NO_POS);
    start(&L);
    CHECK(looper_next_due(&L) == 4u * L.step);
    until(&L, 96); CHECK(looper_next_due(&L) == 12);
    until(&L, 108); CHECK(looper_next_due(&L) == LOOP_BAR - 12);
    looper_track_mute(&L, 2, true); CHECK(looper_next_due(&L) == LOOP_MAX_LEN);
    looper_play(&L, false);
}

static void t_song(void)
{
    uint8_t note[2] = { 60, 72 };
    for (int p = 0; p < 2; p++) {
        fresh(LOOP_BAR);
        loop_step_t a = step_of(note[p], 100, 12); looper_step_set(&L, 0, 0, L.step, &a);
        bank_len[p] = pattern_blob_size(&L);
        CHECK(bank_len[p] <= sizeof bank[p]);
        pattern_blob_read(&L, 0, bank[p], bank_len[p]);
    }
    engine_defaults(&ES);
    ES.song.n = 2; ES.song.step[0] = (song_step_t){ 0, 2 }; ES.song.step[1] = (song_step_t){ 1, 1 };
    song_init(&SONG, &ES.song);
    looper_init(&L, lout, song_wrap, NULL);
    cur_pat = song_start(&SONG); CHECK(cur_pat == 0);
    CHECK(pattern_blob_load(&L, bank[cur_pat], bank_len[cur_pat], &no_sound) == BLOB_OK);
    start(&L); ticks(&L, 6 * LOOP_BAR - 1);
    int want[6] = { 60, 60, 72, 60, 60, 72 }, k = 0; bool ok = true;
    for (int i = 0; i < nlog; i++) if (LOG[i].d2) { ok &= k < 6 && LOG[i].d1 == want[k] && LOG[i].t == (uint32_t)k * LOOP_BAR; k++; }
    CHECK(ok && k == 6);
    /* the player's queued pattern takes the next boundary */
    song_stop(&SONG); song_queue(&SONG, 0);
    nlog = 0; ticks(&L, 2 * LOOP_BAR);
    CHECK(ons(0, 60) == 2 && ons(0, 72) == 0 && cur_pat == 0);
    looper_play(&L, false); CHECK(balanced());
}

static void t_step_edit(void)
{
    fresh(2 * LOOP_BAR);
    uint16_t grid = L.step, step = 5;
    loop_step_t s = { .n = 3, .note = { 60, 64, 67 }, .vel = 88, .gate = 30, .offset = 3, .prob = 70, .ratchet = 2, .accent = true }, g;
    looper_step_set(&L, 1, step, grid, &s);
    CHECK(looper_step_get(&L, 1, step, grid, &g));
    CHECK(g.n == 3 && g.vel == 88 && g.gate == 30 && g.offset == 3 && g.prob == 70 && g.ratchet == 2 && g.accent);
    bool all = true; for (int i = 0; i < 3; i++) { bool f = false; for (int j = 0; j < 3; j++) f |= g.note[j] == s.note[i]; all &= f; }
    CHECK(all);
    CHECK(!looper_step_get(&L, 1, step + 1, grid, &g) && !looper_step_get(&L, 0, step, grid, &g));
    /* a coarser grid sees the same events */
    CHECK(looper_step_get(&L, 1, step * grid / (4 * grid), 4 * grid, &g) && g.n == 3 && g.offset == step * grid % (4 * grid) + 3);
    /* the looper plays what step edit wrote */
    s.prob = 100; s.ratchet = 1; s.accent = false; s.n = 1;
    looper_step_set(&L, 1, step, grid, &s);
    start(&L); ticks(&L, 2 * LOOP_BAR - 1);
    int on = -1, off = -1; for (int i = 0; i < nlog; i++) if (LOG[i].trk == 1) { if (LOG[i].d2) on = (int)LOG[i].t; else off = (int)LOG[i].t; }
    CHECK(ons(1, 60) == 1 && on == step * grid + 3 && off == on + 30);
    looper_play(&L, false);
    /* step edit reads recorded notes too, and edits keep their timing */
    fresh(LOOP_BAR); rec_note(&L, 50, 2 * L.step + 5, 40);
    CHECK(looper_step_get(&L, 0, 2, L.step, &g) && g.n == 1 && g.note[0] == 50 && g.offset == 5 && g.gate == 40 && g.vel == 100);
    /* a knob sweep on one step is one undo */
    uint8_t before = L.nundo;
    for (int v = 1; v <= 127; v++) { g.vel = (uint8_t)v; looper_step_set(&L, 0, 2, L.step, &g); }
    CHECK(L.nundo == before + 1 && looper_count(&L, 0) == 2);
    looper_step_get(&L, 0, 2, L.step, &g); CHECK(g.vel == 127 && g.offset == 5);
    looper_undo(&L); looper_step_get(&L, 0, 2, L.step, &g); CHECK(g.vel == 100);
    looper_redo(&L); looper_step_clear(&L, 0, 2, L.step); CHECK(!looper_step_get(&L, 0, 2, L.step, &g) && looper_empty(&L));
    looper_undo(&L); CHECK(looper_step_get(&L, 0, 2, L.step, &g) && g.vel == 127);
}

static void t_euclid(void)
{
    fresh(LOOP_BAR);
    loop_step_t other = step_of(38, 100, 6), kick = step_of(36, 110, 6);
    looper_step_set(&L, 0, 1, L.step, &other);
    looper_euclid_fill(&L, 0, 3, 8, 0, &kick);
    int hits = 0; loop_step_t g;
    for (uint16_t s = 0; s < L.trk[0].steps; s++) if (looper_step_get(&L, 0, s, L.step, &g) && g.note[0] == 36) {
        hits++; CHECK(arp_euclid_hit(3, 8, s % 8)); }
    CHECK(hits == 3 * L.trk[0].steps / 8);
    looper_euclid_fill(&L, 0, 5, 8, 2, &kick);          /* refill replaces the kick, keeps the other pitch */
    hits = 0;
    for (uint16_t s = 0; s < L.trk[0].steps; s++) if (looper_step_get(&L, 0, s, L.step, &g)) for (int k = 0; k < g.n; k++) hits += g.note[k] == 36;
    CHECK(hits == 5 * L.trk[0].steps / 8);
    CHECK(looper_step_get(&L, 0, 1, L.step, &g) && (g.note[0] == 38 || g.note[1] == 38));
    looper_undo(&L);
    hits = 0;
    for (uint16_t s = 0; s < L.trk[0].steps; s++) if (looper_step_get(&L, 0, s, L.step, &g)) for (int k = 0; k < g.n; k++) hits += g.note[k] == 36;
    CHECK(hits == 3 * L.trk[0].steps / 8);
}

static void t_swing(void)
{
    fresh(LOOP_BAR);
    uint8_t sw = 75;
    looper_track_swing(&L, 0, sw);
    for (uint16_t s = 0; s < 3; s++) { loop_step_t a = step_of((uint8_t)(60 + s), 100, 6); looper_step_set(&L, 0, s, L.step, &a); }
    start(&L); ticks(&L, 3 * L.step);
    uint32_t t[3] = { 0 }; for (int i = 0; i < nlog; i++) if (LOG[i].d2) t[LOG[i].d1 - 60] = LOG[i].t;
    uint32_t pair = 2u * L.step;
    CHECK(t[0] == 0 && t[1] == pair * sw / 100 && t[2] == pair);
    /* recording on a swung track stores straight time, so it plays back where it was heard */
    looper_play(&L, false); looper_clear_track(&L, 0);
    looper_record(&L, true); ticks(&L, 1 + (int)(pair * sw / 100)); looper_input(&L, 70, 100); ticks(&L, 4); looper_input(&L, 70, 0);
    until(&L, LOOP_BAR - 1); looper_record(&L, false);
    loop_step_t g; CHECK(looper_step_get(&L, 0, 1, L.step, &g) && g.note[0] == 70 && g.offset == 0);
}

/* everything at once through the effects: nothing may be left sounding */
static int stress_bal[16][128], stress_dups, stress_orphans;
static fx_params_t stress_fx;
static const fx_params_t *stress_params(uint8_t t) { (void)t; return &stress_fx; }
static void stress_fx_out(uint8_t dest, uint8_t n, uint8_t v)
{
    int *b = &stress_bal[dest_ch(dest)][n];
    if (v) stress_dups += *b; else stress_orphans += !*b;
    *b = v ? 1 : 0;
}
static uint32_t ms;
static void stress_out(const loop_msg_t *m, void *c) { lout(m, c); if (m->kind == LOOP_EV_NOTE) fx_note(m->trk, m->dest, m->d1, m->d2, ms, FXS_LOOP); }
static void t_stress(void)
{
    theory_cfg_t kt = { .root = 0, .scale = SC_MAJOR };
    stress_fx = (fx_params_t){ .echo = 3, .harmony = HARM_3RD, .ratchet = 1 };
    fx_cfg_t fc = { .theory = &kt, .params = stress_params, .echo_ms = 90, .ratchet_ms = 25, .out = stress_fx_out };
    fx_init(&fc); memset(stress_bal, 0, sizeof stress_bal);
    looper_init(&L, stress_out, NULL, NULL); looper_set_length(&L, 2 * LOOP_BAR); looper_seed(&L, 5);
    srand(11); nlog = 0; T = 0; ms = 0;
    bool held[128] = { 0 };
    looper_play(&L, true);
    for (int i = 0; i < 40000; i++) {
        int r = rand() % 1000;
        if (r < 60) { int n = 48 + rand() % 24; looper_input(&L, (uint8_t)n, held[n] ? 0 : (uint8_t)(60 + rand() % 60)); held[n] = !held[n]; }
        else if (r < 63) looper_record(&L, !L.recording);
        else if (r < 66) looper_set_active(&L, (uint8_t)(rand() % LOOP_TRACKS));
        else if (r < 68) looper_track_mute(&L, (uint8_t)(rand() % LOOP_TRACKS), rand() % 4 == 0);
        else if (r < 69) looper_track_solo(&L, (uint8_t)(rand() % LOOP_TRACKS), rand() % 4 == 0);
        else if (r < 71) looper_undo(&L);
        else if (r < 72) looper_redo(&L);
        else if (r < 80) { loop_step_t a = step_of((uint8_t)(36 + rand() % 40), 100, (uint16_t)(1 + rand() % 200));
                           a.ratchet = (uint8_t)(1 + rand() % LOOP_MAX_RATCHET); a.prob = (uint8_t)(rand() % 101);
                           looper_step_set(&L, (uint8_t)(rand() % LOOP_TRACKS), (uint16_t)(rand() % 32), L.step, &a); }
        else if (r < 81) looper_track_channel(&L, (uint8_t)(rand() % LOOP_TRACKS), (uint8_t)(rand() % 16));
        else if (r < 82) looper_track_steps(&L, (uint8_t)(rand() % LOOP_TRACKS), (uint16_t)(1 + rand() % 40));
        else if (r < 83) looper_track_swing(&L, (uint8_t)(rand() % LOOP_TRACKS), (uint8_t)(50 + rand() % 26));
        else if (r < 84) looper_jump(&L, (uint16_t)(rand() % L.length));
        else if (r < 85) gen_mutate(&L, &kt, (uint8_t)(rand() % LOOP_TRACKS), 40, (uint32_t)i);
        else if (r < 87) { looper_record_auto(&L, !L.rec_auto); looper_input_cc(&L, 1, (uint8_t)(rand() % 128)); }
        else if (r < 88 && rand() % 8 == 0) looper_clear_track(&L, (uint8_t)(rand() % LOOP_TRACKS));
        tick(&L); ms += 2; fx_poll(ms);
        if (i % 12 == 0) fx_step16((uint8_t)(i / 12 % 16), ms);
    }
    for (int n = 0; n < 128; n++) if (held[n]) looper_input(&L, (uint8_t)n, 0);
    looper_play(&L, false);
    for (uint32_t end = ms + 5000; ms < end; ms++) fx_poll(ms);
    int stuck = 0; for (int c = 0; c < 16; c++) for (int n = 0; n < 128; n++) stuck += stress_bal[c][n];
    CHECK(stuck == 0 && stress_dups == 0 && stress_orphans == 0);   /* whole notes (QA 40.02 #29) */
    CHECK(balanced());
    CHECK(L.n <= LOOP_MAX_EVENTS && looper_count(&L, LOOP_ANY_TRACK) <= L.n);
    CHECK(ons(-1, -1) > 1000);                        /* the run really played */
}

void test_seq(void)
{
    t_budget(); t_polymeter(); t_mute_solo(); t_routing(); t_probability(); t_ratchet_accent(); t_undo_redo();
    t_automation(); t_next_due(); t_song(); t_step_edit(); t_euclid(); t_swing(); t_stress();
}
