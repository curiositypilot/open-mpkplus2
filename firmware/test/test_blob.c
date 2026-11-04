/* Host tests for the persistence boundary: pattern and settings blobs. */
#include <string.h>
#include "check.h"
#include "blob.h"
#include "packs.h"

static looper_t A, B;
static void quiet(const loop_msg_t *m, void *c) { (void)m; (void)c; }
static uint8_t buf[PATTERN_BLOB_MAX + 64], buf2[PATTERN_BLOB_MAX + 256];

static uint32_t crc(const uint8_t *p, uint32_t n)
{
    uint32_t c = ~0u;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
    return ~c;
}
static void seal(uint8_t *b, uint32_t total)
{
    for (int i = 0; i < 4; i++) b[8 + i] = (uint8_t)(total >> (8 * i));
    uint32_t c = crc(b + BLOB_HDR, total - BLOB_HDR);
    for (int i = 0; i < 4; i++) b[12 + i] = (uint8_t)(c >> (8 * i));
}
/* rewrite a pattern blob as another minor version would: other record sizes (cut or padded), a longer header */
static uint32_t reencode(const uint8_t *src, uint8_t *dst, int trec, int erec, int extra_hdr, uint8_t minor)
{
    uint32_t hl = (uint32_t)(src[6] | src[7] << 8), p = 0;
    int nt = src[20], st = src[21], se = src[22], ne = src[23] | src[24] << 8;
    memcpy(dst, src, hl); p = hl;
    for (int i = 0; i < extra_hdr; i++) dst[p++] = 0xEE;
    dst[5] = minor; dst[6] = (uint8_t)(hl + extra_hdr); dst[7] = (uint8_t)((hl + extra_hdr) >> 8);
    dst[21] = (uint8_t)trec; dst[22] = (uint8_t)erec;
    const uint8_t *q = src + hl;
    for (int t = 0; t < nt; t++, q += st) for (int k = 0; k < trec; k++) dst[p++] = k < st ? q[k] : 0xEE;
    for (int e = 0; e < ne; e++, q += se) for (int k = 0; k < erec; k++) dst[p++] = k < se ? q[k] : 0xEE;
    seal(dst, p);
    return p;
}

/* the settings' older sound: what tracks of a pattern saved before tracks had their own take */
static const loop_sound_t OLDS = { { .drift = 3, .shift = -2, .echo = 1, .harmony = HARM_5TH, .octaver = OCT_UP1, .strum_ms = 20,
                                     .ratchet = 2, .gate = 3, .thin = 10, .euclid = 2, .accent = 1 }, WFX_SWELL };

static void build(looper_t *l)
{
    looper_init(l, quiet, NULL, NULL);
    looper_set_length(l, 4 * LOOP_BAR);
    looper_track_channel(l, 3, 11); looper_track_outputs(l, 3, DEST_DIN); looper_track_mute(l, 5, true);
    looper_track_solo(l, 6, true); looper_track_steps(l, 2, 13); looper_track_swing(l, 1, 63);
    for (uint16_t s = 0; s < 12; s++) {
        loop_step_t st = { .n = 2, .note = { (uint8_t)(40 + s), (uint8_t)(52 + s) }, .vel = (uint8_t)(20 + s * 7),
                           .gate = (uint16_t)(5 + s), .offset = (uint16_t)(s % 3), .prob = (uint8_t)(s * 9),
                           .ratchet = (uint8_t)(1 + s % LOOP_MAX_RATCHET), .accent = s & 1 };
        looper_step_set(l, (uint8_t)(s % LOOP_TRACKS), s, l->step, &st);
    }
    for (uint8_t t = 0; t < LOOP_TRACKS; t++) {       /* every track its own sound (QA 40.02 #30) */
        loop_sound_t s = { { .drift = t % (FX_DRIFT_MAX + 1), .shift = (int8_t)(t - 4), .echo = t % (FX_ECHO_MAX + 1),
                             .harmony = t % HARM_COUNT, .octaver = t % OCT_COUNT, .strum_ms = (uint8_t)(t * 7),
                             .ratchet = t % (FX_RATCHET_MAX + 1), .gate = t % GATE_PATTERNS, .thin = (uint8_t)(t * 12),
                             .euclid = t % EUCLID_PRESETS, .accent = t & 1 }, (uint8_t)(t % WFX_COUNT) };
        looper_track_sound(l, t, &s);
    }
    looper_set_active(l, 4);
    looper_record_auto(l, true);
    for (int i = 0; i < 300; i++) { looper_advance(l, (uint16_t)(l->pos + 1)); if (i % 30 == 0) looper_input_cc(l, 7, (uint8_t)i % 128); }
    looper_record_auto(l, false); looper_play(l, false);
    loop_step_t gone = { .n = 1, .note = { 99 }, .vel = 1, .gate = 1, .prob = 100, .ratchet = 1 };
    looper_step_set(l, 0, 15, l->step, &gone); looper_undo(l);   /* undone: must not be saved */
}

/* a blob in pieces of 37 bytes: every read crosses piece edges the way flash sector parts do */
static uint32_t reads, pieces_cap;
static void pieces(void *ctx, uint32_t off, uint8_t *out, uint32_t n)
{
    reads++;
    while (n) {
        uint32_t k = 37 - off % 37; if (k > n) k = n;
        memcpy(out, (const uint8_t *)ctx + off, k);
        out += k; off += k; n -= k;
    }
    CHECK(!pieces_cap || off <= pieces_cap);
}

static bool same_pattern(const looper_t *x, const looper_t *y)
{
    bool ok = x->length == y->length && x->step == y->step && looper_count(x, LOOP_ANY_TRACK) == looper_count(y, LOOP_ANY_TRACK);
    for (int t = 0; t < LOOP_TRACKS; t++) ok &= !memcmp(&x->trk[t], &y->trk[t], sizeof x->trk[t]);
    for (int t = 0; t < LOOP_TRACKS; t++) for (uint16_t s = 0; s < x->trk[t].steps; s++) {
        loop_step_t a, b;
        bool ha = looper_step_get(x, (uint8_t)t, s, x->step, &a), hb = looper_step_get(y, (uint8_t)t, s, y->step, &b);
        ok &= ha == hb && !memcmp(&a, &b, sizeof a);
    }
    return ok;
}

static void t_pattern_blob(void)
{
    build(&A);
    uint32_t n = pattern_blob_size(&A);
    CHECK(n <= PATTERN_BLOB_MAX);
    pattern_blob_read(&A, 0, buf, n);
    for (uint32_t off = 0; off < n; off += 7) {       /* read in pieces, as flash code would */
        uint8_t piece[7]; uint32_t k = n - off < 7 ? n - off : 7;
        pattern_blob_read(&A, off, piece, k);
        CHECK(!memcmp(piece, buf + off, k));
    }
    looper_init(&B, quiet, NULL, NULL);
    CHECK(pattern_blob_load(&B, buf, n, &OLDS) == BLOB_OK);
    CHECK(same_pattern(&A, &B));
    loop_step_t g; CHECK(!looper_step_get(&B, 0, 15, B.step, &g));            /* the undone step stayed out */
    CHECK(!looper_can_undo(&B) && looper_count(&B, 4) > 0);
    pattern_blob_read(&B, 0, buf2, n); CHECK(!memcmp(buf, buf2, n));           /* canonical */

    /* the same blob stored in odd-sized pieces (as flash sectors hold it), read through a reader */
    looper_init(&B, quiet, NULL, NULL);
    CHECK(pattern_blob_load_from(&B, pieces, buf, n, &OLDS) == BLOB_OK && same_pattern(&A, &B) && reads > 3);
    uint32_t r0 = reads; pieces_cap = n / 3;           /* a reader that only has the first third: refused as short */
    CHECK(pattern_blob_load_from(&B, pieces, buf, n / 3, &OLDS) == BLOB_SHORT && reads - r0 <= 1);
    pieces_cap = 0;

    /* damaged blobs are refused and leave the looper alone */
    uint16_t before = looper_count(&B, LOOP_ANY_TRACK);
    memcpy(buf2, buf, n); buf2[n / 2] ^= 0x10; CHECK(pattern_blob_load(&B, buf2, n, &OLDS) == BLOB_CRC);
    CHECK(pattern_blob_load(&B, buf, n - 1, &OLDS) == BLOB_SHORT);
    CHECK(pattern_blob_load(&B, buf, 10, &OLDS) == BLOB_SHORT);
    memcpy(buf2, buf, n); buf2[0] ^= 1; CHECK(pattern_blob_load(&B, buf2, n, &OLDS) == BLOB_MAGIC);
    memcpy(buf2, buf, n); buf2[4] = BLOB_MAJOR + 1; CHECK(pattern_blob_load(&B, buf2, n, &OLDS) == BLOB_VERSION);
    memcpy(buf2, buf, n); buf2[PATTERN_HDR + LOOP_TRACKS * PATTERN_TRACK_REC + 4] |= 7; buf2[20] = 1; seal(buf2, n);
    CHECK(pattern_blob_load(&B, buf2, n, &OLDS) == BLOB_INVALID);                     /* structure wrong, checksum right */
    CHECK(looper_count(&B, LOOP_ANY_TRACK) == before && same_pattern(&A, &B));

    /* an older minor without swing (track record 5) and probability (event record 5): defaults fill in */
    uint32_t m = reencode(buf, buf2, 5, 5, 0, 0);
    CHECK(pattern_blob_load(&B, buf2, m, &OLDS) == BLOB_OK);
    CHECK(B.trk[1].swing == 50 && B.trk[3].ch == 11 && B.trk[2].steps == 13);
    bool full_prob = true; for (int i = 0; i < B.n; i++) full_prob &= ev_probability(&B.ev[i]) == 100 && !ev_accent(&B.ev[i]);
    CHECK(full_prob && looper_count(&B, LOOP_ANY_TRACK) == looper_count(&A, LOOP_ANY_TRACK));
    /* 40.02-40.06 (track record 6, no sound): every track takes the older sound, everything else is kept */
    m = reencode(buf, buf2, PATTERN_TRACK_SOUND, PATTERN_EVENT_REC, 0, 4);
    CHECK(pattern_blob_load(&B, buf2, m, &OLDS) == BLOB_OK);
    bool older = true; for (int t = 0; t < LOOP_TRACKS; t++) older &= !memcmp(&B.trk[t].sound, &OLDS, sizeof OLDS);
    CHECK(older && B.trk[1].swing == 63 && B.trk[3].ch == 11 && looper_count(&B, LOOP_ANY_TRACK) == looper_count(&A, LOOP_ANY_TRACK));
    /* a sound out of bounds is refused; a wheel effect a newer catalogue has plays the first */
    memcpy(buf2, buf, n); buf2[PATTERN_HDR + PATTERN_TRACK_SOUND] |= 0x78; seal(buf2, n);   /* shift field 15: +8 */
    CHECK(pattern_blob_load(&B, buf2, n, &OLDS) == BLOB_INVALID);
    memcpy(buf2, buf, n); buf2[PATTERN_HDR + PATTERN_TRACK_REC - 1] |= 0x0F; seal(buf2, n);   /* track 1's wheel: 15 */
    CHECK(WFX_COUNT <= 15 && pattern_blob_load(&B, buf2, n, &OLDS) == BLOB_OK && B.trk[0].sound.wheel == 0 &&
          B.trk[1].sound.wheel == A.trk[1].sound.wheel);
    /* a newer minor with longer header and records: the extra fields are skipped */
    m = reencode(buf, buf2, PATTERN_TRACK_REC + 3, PATTERN_EVENT_REC + 2, 5, BLOB_MINOR + 1);
    CHECK(pattern_blob_load(&B, buf2, m, &OLDS) == BLOB_OK && same_pattern(&A, &B));

    /* an empty pattern is a valid pattern */
    looper_init(&A, quiet, NULL, NULL);
    n = pattern_blob_size(&A); pattern_blob_read(&A, 0, buf, n);
    CHECK(pattern_blob_load(&B, buf, n, &OLDS) == BLOB_OK && looper_empty(&B));
}

static void t_settings_blob(void)
{
    engine_settings_t s, d, r;
    engine_defaults(&d);
    arp_t a; arp_init(&a, NULL, NULL);
    CHECK(d.arp.rate == a.rate && d.arp.gate == a.gate && d.older.fx.echo == 0 && d.older.wheel == 0 && d.song.n == 0);
    s = d;
    s.theory.root = 7; s.theory.scale = SC_DORIAN; s.theory.keymap = KEYMAP_WHITE; s.theory.chord_type = CHORD_NINTH;
    s.arp.mode = ARP_RANDOM; s.arp.latch = true; s.older.fx.shift = -3; s.older.fx.harmony = HARM_TRIAD; s.older.fx.gate = 4; s.quant = 24;
    s.play.style = 5; s.play.flavour = F_9; s.play.voicing = VOICE_WIDE; s.play.octave = -2; s.play.pad_octave = 3;
    s.play.pad_mode = 2; s.play.arp_on = true; s.play.repeat_rate = 6; s.play.pattern = 7;
    s.tempo.bpm = 287; s.tempo.follow = 0; s.tempo.clock_out = DEST_DIN; s.tempo.click = true; s.tempo.click_ch = 15;
    s.dev.theme = 4;
    s.wheel = (wheel_cfg_t){ 12, 5 }; s.older.wheel = WFX_SWELL;
    s.song.n = 3; s.song.step[0] = (song_step_t){ 2, 4 }; s.song.step[1] = (song_step_t){ 0, 1 }; s.song.step[2] = (song_step_t){ 7, 2 };
    uint8_t b[SETTINGS_BLOB_MAX + 32], c[SETTINGS_BLOB_MAX + 32];
    CHECK(settings_blob_write(&s, b, 10) == 0);
    uint32_t n = settings_blob_write(&s, b, sizeof b);
    CHECK(n > 0 && n <= SETTINGS_BLOB_MAX);
    CHECK(settings_blob_load(&r, b, n) == BLOB_OK);
    CHECK(!memcmp(&r.theory, &s.theory, sizeof r.theory) && !memcmp(&r.arp, &s.arp, sizeof r.arp) &&
          !memcmp(&r.older, &s.older, sizeof r.older) && r.quant == s.quant && r.song.n == 3 &&
          !memcmp(r.song.step, s.song.step, 3 * sizeof s.song.step[0]) && !memcmp(&r.play, &s.play, sizeof r.play) &&
          !memcmp(&r.tempo, &s.tempo, sizeof r.tempo) && r.dev.theme == 4 && !memcmp(&r.wheel, &s.wheel, sizeof r.wheel));
    /* apply/capture move the same values through the runtime structs */
    theory_cfg_t t; looper_init(&A, quiet, NULL, NULL);
    engine_apply(&r, &t, &a, &A); engine_capture(&d, &t, &a, &A);
    d.song = r.song; d.play = r.play; d.tempo = r.tempo; d.wheel = r.wheel; d.dev = r.dev;   /* kept in place by the app */
    d.older = r.older;                                /* read only: patterns take it at load */
    CHECK(!memcmp(&d, &r, sizeof d));
    /* damaged */
    memcpy(c, b, n); c[20] ^= 0x40; CHECK(settings_blob_load(&r, c, n) == BLOB_CRC);
    memcpy(c, b, n); c[4]++; CHECK(settings_blob_load(&r, c, n) == BLOB_VERSION);
    memcpy(c, b, n); c[BLOB_HDR + 1 + 1] = SCALE_COUNT; seal(c, n); CHECK(settings_blob_load(&r, c, n) == BLOB_INVALID);
    memcpy(c, b, n); c[BLOB_HDR + 1 + 39] = 0; c[BLOB_HDR + 1 + 40] = 0; seal(c, n); CHECK(settings_blob_load(&r, c, n) == BLOB_INVALID);
    memcpy(c, b, n); c[BLOB_HDR + 1 + 28] = (uint8_t)PACK_COUNT; seal(c, n); CHECK(settings_blob_load(&r, c, n) == BLOB_INVALID);
    memcpy(c, b, n); c[BLOB_HDR + 1 + SETTINGS_FIXED + 1] = CORE_PATTERNS; seal(c, n); CHECK(settings_blob_load(&r, c, n) == BLOB_INVALID);
    /* an older minor with fewer fixed fields: the missing ones take defaults */
    uint8_t keep = 6;                                 /* only the harmony fields */
    uint32_t m = 0;
    memcpy(c, b, BLOB_HDR); m = BLOB_HDR;
    c[m++] = keep; memcpy(c + m, b + BLOB_HDR + 1, keep); m += keep;
    memcpy(c + m, b + BLOB_HDR + 1 + SETTINGS_FIXED, n - (BLOB_HDR + 1 + SETTINGS_FIXED)); m += n - (BLOB_HDR + 1 + SETTINGS_FIXED);
    seal(c, m);
    engine_defaults(&d);
    CHECK(settings_blob_load(&r, c, m) == BLOB_OK);
    CHECK(r.theory.root == 7 && r.theory.scale == SC_DORIAN && r.arp.mode == d.arp.mode && r.older.fx.shift == d.older.fx.shift && r.song.n == 3);
    CHECK(!memcmp(&r.play, &d.play, sizeof r.play) && !memcmp(&r.tempo, &d.tempo, sizeof r.tempo) && r.dev.theme == d.dev.theme);
    /* minor 1 (before the wheel bank, 46 fixed fields): everything kept, the wheel takes the defaults */
    m = 0; memcpy(c, b, BLOB_HDR); c[5] = 1; m = BLOB_HDR;
    c[m++] = 46; memcpy(c + m, b + BLOB_HDR + 1, 46); m += 46;
    memcpy(c + m, b + BLOB_HDR + 1 + SETTINGS_FIXED, n - (BLOB_HDR + 1 + SETTINGS_FIXED)); m += n - (BLOB_HDR + 1 + SETTINGS_FIXED);
    seal(c, m);
    CHECK(settings_blob_load(&r, c, m) == BLOB_OK);
    CHECK(r.dev.theme == 4 && r.tempo.bpm == 287 && r.song.n == 3 && !memcmp(&r.wheel, &d.wheel, sizeof r.wheel) &&
          r.older.wheel == 0);
    /* minor 2 (40.02 / 40.03): the clock source and clock out take the new defaults (QA 40.02 #18), the rest is kept */
    memcpy(c, b, n); c[5] = 2; seal(c, n);
    CHECK(settings_blob_load(&r, c, n) == BLOB_OK);
    CHECK(r.tempo.follow == d.tempo.follow && r.tempo.clock_out == d.tempo.clock_out && r.tempo.bpm == 287 &&
          r.tempo.click && r.tempo.click_ch == 15 && d.tempo.follow == 0 && d.tempo.clock_out == DEST_ALL);
    /* an effect this catalogue lacks (a newer firmware's): the first effect, the ranges kept */
    memcpy(c, b, n); c[BLOB_HDR + 1 + 46] = WFX_COUNT; seal(c, n);
    CHECK(settings_blob_load(&r, c, n) == BLOB_OK && r.older.wheel == 0 && r.wheel.range == 12 && r.wheel.glide == 5);
    /* an effect setting out of bounds: refused */
    memcpy(c, b, n); c[BLOB_HDR + 1 + 16] = FX_DRIFT_MAX + 1; seal(c, n); CHECK(settings_blob_load(&r, c, n) == BLOB_INVALID);
    /* minor 3 (40.04 / 40.05): the bank of 4 slots of the old catalogue (TAPE, RISE, SPREAD, DENSITY, ECHO, STUTTER,
     * FILTER), the active slot, the TAPE bend range and the FILTER CC. The effect of the slot the wheel played becomes
     * the effect picked (TAPE -> GLIDE, ECHO -> SHIMMER, FILTER -> SWELL, the kept ones themselves), the bend range
     * stays the bend range, the glide depth takes its default; everything else is kept */
    static const struct { uint8_t slot[4], active, expect; } OLD[] = {
        { { 0, 1, 4, 5 }, 0, WFX_GLIDE }, { { 0, 1, 4, 5 }, 1, WFX_RISE }, { { 0, 1, 4, 5 }, 2, WFX_SHIMMER },
        { { 0, 1, 4, 5 }, 3, WFX_STUTTER }, { { 6, 3, 0xFF, 0xFF }, 0, WFX_SWELL }, { { 6, 3, 0xFF, 0xFF }, 1, WFX_DENSITY },
        { { 2, 0xFF, 0xFF, 0xFF }, 0, WFX_SPREAD }, { { 6, 3, 0xFF, 0xFF }, 3, WFX_SWELL },   /* active past the assigned: the first */
        { { 0xFF, 0xFF, 0xFF, 0xFF }, 0, WFX_GLIDE },                                         /* an empty bank: the default */
    };
    for (unsigned k = 0; k < sizeof OLD / sizeof OLD[0]; k++) {
        m = 0; memcpy(c, b, BLOB_HDR); c[5] = 3; m = BLOB_HDR;
        c[m++] = 53; memcpy(c + m, b + BLOB_HDR + 1, 46); m += 46;
        memcpy(c + m, OLD[k].slot, 4); m += 4;
        c[m++] = OLD[k].active; c[m++] = 7; c[m++] = 74;
        memcpy(c + m, b + BLOB_HDR + 1 + SETTINGS_FIXED, n - (BLOB_HDR + 1 + SETTINGS_FIXED)); m += n - (BLOB_HDR + 1 + SETTINGS_FIXED);
        seal(c, m);
        CHECK(settings_blob_load(&r, c, m) == BLOB_OK);
        CHECK(r.older.wheel == OLD[k].expect && r.wheel.range == 7 && r.wheel.glide == d.wheel.glide && r.tempo.bpm == 287 &&
              r.dev.theme == 4 && r.song.n == 3 && r.tempo.follow == s.tempo.follow);
    }
    /* a newer minor with more fixed fields and a longer header: extras skipped */
    m = 0; memcpy(c, b, BLOB_HDR); c[6] = BLOB_HDR + 2; c[5] = BLOB_MINOR + 1; m = BLOB_HDR; c[m++] = 0xAA; c[m++] = 0xBB;
    c[m++] = SETTINGS_FIXED + 3; memcpy(c + m, b + BLOB_HDR + 1, SETTINGS_FIXED); m += SETTINGS_FIXED;
    c[m++] = 1; c[m++] = 2; c[m++] = 3;
    memcpy(c + m, b + BLOB_HDR + 1 + SETTINGS_FIXED, n - (BLOB_HDR + 1 + SETTINGS_FIXED)); m += n - (BLOB_HDR + 1 + SETTINGS_FIXED);
    c[m++] = 0x55;                                    /* a field appended after the song */
    seal(c, m);
    CHECK(settings_blob_load(&r, c, m) == BLOB_OK && r.older.fx.shift == -3 && r.quant == 24 && r.song.step[2].pat == 7);
}

void test_blob(void) { t_pattern_blob(); t_settings_blob(); }
