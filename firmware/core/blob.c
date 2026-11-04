/* OPEN MPK4 — pattern and settings blobs (see blob.h for the format rules). */
#include "blob.h"
#include "packs.h"
#include <string.h>

static const uint8_t PATTERN_MAGIC[4] = { 'O', 'M', '4', 'P' }, SETTINGS_MAGIC[4] = { 'O', 'M', '4', 'S' };

/* CRC-32 (zlib polynomial), a nibble at a time: a pattern is checksummed on the device while music plays */
static uint32_t crc32_byte(uint32_t c, uint8_t b)
{
    static const uint32_t T[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C };
    c ^= b;
    c = (c >> 4) ^ T[c & 15];
    return (c >> 4) ^ T[c & 15];
}
static uint32_t crc32(const uint8_t *p, uint32_t n) { uint32_t c = ~0u; while (n--) c = crc32_byte(c, *p++); return ~c; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

static void header(uint8_t *h, const uint8_t magic[4], uint16_t hdr_len, uint32_t total, uint32_t crc)
{
    memcpy(h, magic, 4); h[4] = BLOB_MAJOR; h[5] = BLOB_MINOR;
    wr16(h + 6, hdr_len); wr32(h + 8, total); wr32(h + 12, crc);
}
/* the common checks; on success *total and *hdr_len are the blob's own */
static blob_result_t check(const uint8_t *b, uint32_t len, const uint8_t magic[4], uint32_t *total, uint32_t *hdr_len)
{
    if (len < BLOB_HDR) return BLOB_SHORT;
    if (memcmp(b, magic, 4)) return BLOB_MAGIC;
    if (b[4] != BLOB_MAJOR) return BLOB_VERSION;
    *hdr_len = rd16(b + 6); *total = rd32(b + 8);
    if (*total > len) return BLOB_SHORT;
    if (*hdr_len < BLOB_HDR || *hdr_len > *total) return BLOB_INVALID;
    if (crc32(b + BLOB_HDR, *total - BLOB_HDR) != rd32(b + 12)) return BLOB_CRC;
    return BLOB_OK;
}

/* ------------------------------------------------------------------ pattern */
/* The pattern is produced as a byte stream; a reader picks the window it wants, so no RAM copy is ever needed. */
typedef struct { uint32_t at, from, to, crc; uint8_t *out; bool whole; } stream_t;   /* whole: run to the end (CRC) */
static void put(stream_t *s, uint8_t b)
{
    if (s->whole && s->at >= BLOB_HDR) s->crc = crc32_byte(s->crc, b);
    if (s->at >= s->from && s->at < s->to) s->out[s->at - s->from] = b;
    s->at++;
}
static void put16(stream_t *s, uint16_t v) { put(s, (uint8_t)v); put(s, (uint8_t)(v >> 8)); }

/* a track's sound in the record (blob.h): each field in the bits its range needs, in this order */
#define SOUND_BYTES (PATTERN_TRACK_REC - PATTERN_TRACK_SOUND)
#define SOUND_FIELDS 12
static const uint8_t SOUND_BITS[SOUND_FIELDS] = { 3, 4, 3, 3, 3, 6, 3, 4, 7, 3, 1, 4 };
_Static_assert(FX_DRIFT_MAX < 1 << 3 && 2 * FX_SHIFT_MAX < 1 << 4 && FX_ECHO_MAX < 1 << 3 && HARM_COUNT <= 1 << 3 &&
               OCT_COUNT <= 1 << 3 && FX_STRUM_MAX < 1 << 6 && FX_RATCHET_MAX < 1 << 3 && GATE_PATTERNS <= 1 << 4 &&
               100 < 1 << 7 && EUCLID_PRESETS <= 1 << 3 && WFX_COUNT <= 1 << 4, "a sound field outgrew its bits");
_Static_assert(3 + 4 + 3 + 3 + 3 + 6 + 3 + 4 + 7 + 3 + 1 + 4 <= 8 * SOUND_BYTES, "the sound fits its bytes");
static void sound_bytes(const loop_sound_t *d, uint8_t b[SOUND_BYTES])
{
    const fx_params_t *f = &d->fx;
    const uint8_t v[SOUND_FIELDS] = { f->drift, (uint8_t)(f->shift + FX_SHIFT_MAX), f->echo, f->harmony, f->octaver,
                                      f->strum_ms, f->ratchet, f->gate, f->thin, f->euclid, f->accent, d->wheel };
    uint64_t acc = 0; int at = 0;
    for (int i = 0; i < SOUND_FIELDS; i++) { acc |= (uint64_t)(v[i] & ((1u << SOUND_BITS[i]) - 1)) << at; at += SOUND_BITS[i]; }
    for (int i = 0; i < SOUND_BYTES; i++) b[i] = (uint8_t)(acc >> (8 * i));
}
static bool sound_of(const uint8_t b[SOUND_BYTES], loop_sound_t *d)   /* false: a setting out of bounds */
{
    uint64_t acc = 0; uint8_t v[SOUND_FIELDS]; int at = 0;
    for (int i = 0; i < SOUND_BYTES; i++) acc |= (uint64_t)b[i] << (8 * i);
    for (int i = 0; i < SOUND_FIELDS; i++) { v[i] = (uint8_t)(acc >> at & ((1u << SOUND_BITS[i]) - 1)); at += SOUND_BITS[i]; }
    fx_params_t *f = &d->fx;
    f->drift = v[0]; f->shift = (int8_t)(v[1] - FX_SHIFT_MAX); f->echo = v[2]; f->harmony = v[3]; f->octaver = v[4];
    f->strum_ms = v[5]; f->ratchet = v[6]; f->gate = v[7]; f->thin = v[8]; f->euclid = v[9]; f->accent = v[10];
    d->wheel = v[11] < WFX_COUNT ? v[11] : 0;          /* an effect of a newer catalogue: the first */
    return fx_params_valid(f);
}

static void emit_body(const looper_t *l, stream_t *s, uint16_t nev)
{
    put16(s, l->length); put16(s, l->step);
    put(s, LOOP_TRACKS); put(s, PATTERN_TRACK_REC); put(s, PATTERN_EVENT_REC); put16(s, nev);
    for (int t = 0; t < LOOP_TRACKS; t++) {
        const loop_track_t *k = &l->trk[t];
        uint8_t b[SOUND_BYTES];
        put(s, k->ch); put(s, k->outs); put(s, (uint8_t)(k->mute | k->solo << 1)); put16(s, k->steps); put(s, k->swing);
        sound_bytes(&k->sound, b);
        for (int i = 0; i < SOUND_BYTES; i++) put(s, b[i]);
    }
    for (int i = 0; i < l->n && (s->whole || s->at < s->to); i++) {
        const loop_ev_t *e = &l->ev[i];
        if (!looper_visible(l, e)) continue;
        put16(s, e->pos); put(s, e->d1); put(s, e->d2); put(s, e->meta); put(s, e->prob);
    }
}

uint32_t pattern_blob_size(const looper_t *l)
{
    return PATTERN_HDR + LOOP_TRACKS * PATTERN_TRACK_REC + (uint32_t)looper_count(l, LOOP_ANY_TRACK) * PATTERN_EVENT_REC;
}

void pattern_blob_read(const looper_t *l, uint32_t offset, uint8_t *out, uint32_t n)
{
    uint16_t nev = looper_count(l, LOOP_ANY_TRACK);
    uint32_t total = PATTERN_HDR + LOOP_TRACKS * PATTERN_TRACK_REC + (uint32_t)nev * PATTERN_EVENT_REC, crc = 0;
    if (offset < BLOB_HDR && offset + n > 12) {       /* the window holds the checksum: run the body once for it */
        stream_t c = { .at = BLOB_HDR, .crc = ~0u, .whole = true };
        emit_body(l, &c, nev);
        crc = ~c.crc;
    }
    uint8_t h[BLOB_HDR];
    header(h, PATTERN_MAGIC, PATTERN_HDR, total, crc);
    memset(out, 0, n);                                /* past the end reads as zeros */
    stream_t s = { .from = offset, .to = offset + n, .out = out };
    for (int i = 0; i < BLOB_HDR; i++) put(&s, h[i]);
    emit_body(l, &s, nev);
}

/* a blob in memory, for pattern_blob_load */
static void mem_reader(void *ctx, uint32_t off, uint8_t *out, uint32_t n) { memcpy(out, (const uint8_t *)ctx + off, n); }

blob_result_t pattern_blob_load(looper_t *l, const uint8_t *b, uint32_t len, const loop_sound_t *older)
{
    return pattern_blob_load_from(l, mem_reader, (void *)(uintptr_t)b, len, older);
}

/* Records are read through `rd` one at a time (at most PATTERN_TRACK_REC / PATTERN_EVENT_REC bytes each: the fields
 * this version knows), so a blob stored in pieces needs no RAM copy. Everything is checked before the looper changes. */
blob_result_t pattern_blob_load_from(looper_t *l, blob_reader_fn rd, void *ctx, uint32_t len, const loop_sound_t *older)
{
    uint8_t h[PATTERN_HDR];
    if (len < BLOB_HDR) return BLOB_SHORT;
    rd(ctx, 0, h, BLOB_HDR);
    if (memcmp(h, PATTERN_MAGIC, 4)) return BLOB_MAGIC;
    if (h[4] != BLOB_MAJOR) return BLOB_VERSION;
    uint32_t hl = rd16(h + 6), total = rd32(h + 8);
    if (total > len) return BLOB_SHORT;
    if (hl < BLOB_HDR || hl > total) return BLOB_INVALID;
    uint32_t c = ~0u;
    for (uint32_t off = BLOB_HDR; off < total; ) {    /* checksum in small pieces */
        uint8_t piece[64]; uint32_t n = total - off < sizeof piece ? total - off : (uint32_t)sizeof piece;
        rd(ctx, off, piece, n);
        for (uint32_t i = 0; i < n; i++) c = crc32_byte(c, piece[i]);
        off += n;
    }
    if (~c != rd32(h + 12)) return BLOB_CRC;
    if (hl < PATTERN_HDR) return BLOB_INVALID;        /* the structure fields exist since the first version */
    rd(ctx, BLOB_HDR, h + BLOB_HDR, PATTERN_HDR - BLOB_HDR);
    uint16_t length = rd16(h + 16), step = rd16(h + 18), nev = rd16(h + 23);
    uint8_t nt = h[20], trec = h[21], erec = h[22];
    if (!nt || nt > LOOP_TRACKS || erec < 5 || nev > LOOP_MAX_EVENTS || !step || length < step || length > LOOP_MAX_LEN ||
        total != hl + (uint32_t)nt * trec + (uint32_t)nev * erec) return BLOB_INVALID;
    uint32_t tr = hl, ev = tr + (uint32_t)nt * trec;
    uint8_t tk = trec < PATTERN_TRACK_REC ? trec : PATTERN_TRACK_REC, ek = erec < PATTERN_EVENT_REC ? erec : PATTERN_EVENT_REC;
    /* track fields an older writer lacks keep the defaults */
    uint8_t trk[LOOP_TRACKS][PATTERN_TRACK_REC];
    uint16_t tlen[LOOP_TRACKS];
    loop_sound_t sound[LOOP_TRACKS];
    for (int t = 0; t < nt; t++) {
        uint8_t *p = trk[t];
        rd(ctx, tr + (uint32_t)t * trec, p, tk);
        uint16_t steps = trec >= 5 ? rd16(p + 3) : (uint16_t)(length / step);
        if ((trec >= 1 && p[0] > 15) || (trec >= 2 && p[1] > DEST_ALL) || !steps || (uint32_t)steps * step > LOOP_MAX_LEN ||
            (trec >= 6 && (p[5] < 50 || p[5] > 75))) return BLOB_INVALID;
        tlen[t] = (uint16_t)(steps * step);
        if (trec < PATTERN_TRACK_REC) sound[t] = *older;   /* saved before tracks had a sound of their own */
        else if (!sound_of(p + PATTERN_TRACK_SOUND, &sound[t])) return BLOB_INVALID;
    }
    for (uint32_t i = 0; i < nev; i++) {
        uint8_t p[PATTERN_EVENT_REC];
        rd(ctx, ev + i * erec, p, ek);
        loop_ev_t e = { .pos = rd16(p), .meta = p[4] };
        if (ev_track(&e) >= nt || ev_kind(&e) > LOOP_EV_BEND || e.pos >= tlen[ev_track(&e)] || p[2] > 127 || p[3] > 127 ||
            (erec >= 6 && ev_probability(&(loop_ev_t){ .prob = p[5] }) > 100)) return BLOB_INVALID;
    }
    /* valid: replace the pattern */
    looper_reset(l);
    l->step = step;
    looper_set_length(l, length);
    for (int t = 0; t < nt; t++) {
        const uint8_t *p = trk[t];
        loop_track_t *k = &l->trk[t];
        if (trec >= 1) k->ch = p[0];
        if (trec >= 2) k->outs = p[1];
        if (trec >= 3) { k->mute = p[2] & 1; k->solo = (p[2] >> 1) & 1; }
        k->steps = (uint16_t)(tlen[t] / step);
        if (trec >= 6) k->swing = p[5];
        k->sound = sound[t];
    }
    for (uint32_t i = 0; i < nev; i++) {
        uint8_t p[PATTERN_EVENT_REC];
        rd(ctx, ev + i * erec, p, ek);
        l->ev[i] = (loop_ev_t){ .pos = rd16(p), .d1 = p[2], .d2 = p[3], .meta = p[4], .prob = erec >= 6 ? p[5] : ev_prob(100, false) };
    }
    l->n = nev;
    return BLOB_OK;
}

/* ------------------------------------------------------------------ settings */
/* body: u8 fixed length, the fixed fields, u8 song length, song entries (pattern, repeats) */
static void fixed_fields(const engine_settings_t *s, uint8_t f[SETTINGS_FIXED])
{
    const uint8_t v[SETTINGS_FIXED] = {
        s->theory.root, s->theory.scale, (uint8_t)s->theory.keymap, (uint8_t)s->theory.chord_type,
        (uint8_t)s->theory.inversion, s->theory.spread,
        s->arp.mode, s->arp.rate, s->arp.gate, s->arp.swing, s->arp.octaves, s->arp.ratchet, s->arp.euclid_k,
        s->arp.euclid_n, s->arp.latch, s->arp.accent,
        s->older.fx.drift, (uint8_t)s->older.fx.shift, s->older.fx.echo, s->older.fx.harmony, s->older.fx.octaver,
        s->older.fx.strum_ms, s->older.fx.ratchet, s->older.fx.gate, s->older.fx.thin, s->older.fx.euclid,
        s->older.fx.accent,
        s->quant,
        s->play.style, s->play.flavour, s->play.voicing, (uint8_t)s->play.octave, (uint8_t)s->play.pad_octave,
        s->play.pad_mode, s->play.arp_on, s->play.repeat_on, s->play.full_level, s->play.repeat_rate, s->play.pattern,
        (uint8_t)s->tempo.bpm, (uint8_t)(s->tempo.bpm >> 8), s->tempo.follow, s->tempo.clock_out, s->tempo.click,
        s->tempo.click_ch,
        s->dev.theme,
        s->older.wheel, s->wheel.range, s->wheel.glide };
    memcpy(f, v, SETTINGS_FIXED);
}

uint32_t settings_blob_write(const engine_settings_t *s, uint8_t *out, uint32_t cap)
{
    uint8_t n = s->song.n > SONG_MAX_STEPS ? SONG_MAX_STEPS : s->song.n;
    uint32_t total = BLOB_HDR + 1 + SETTINGS_FIXED + 1 + 2u * n;
    if (cap < total) return 0;
    uint8_t *p = out + BLOB_HDR;
    *p++ = SETTINGS_FIXED;
    fixed_fields(s, p); p += SETTINGS_FIXED;
    *p++ = n;
    for (int i = 0; i < n; i++) { *p++ = s->song.step[i].pat; *p++ = s->song.step[i].reps; }
    header(out, SETTINGS_MAGIC, BLOB_HDR, total, crc32(out + BLOB_HDR, total - BLOB_HDR));
    return total;
}

blob_result_t settings_blob_load(engine_settings_t *s, const uint8_t *b, uint32_t len)
{
    uint32_t total, hl;
    blob_result_t r = check(b, len, SETTINGS_MAGIC, &total, &hl);
    if (r) return r;
    const uint8_t *p = b + hl, *end = b + total;
    if (p >= end || p + 1 + *p >= end) return BLOB_INVALID;
    const uint8_t *fixed = p + 1;
    uint8_t flen = *p++, f[SETTINGS_FIXED];
    engine_settings_t d; engine_defaults(&d);
    fixed_fields(&d, f);                              /* fields an older writer lacks keep the defaults */
    memcpy(f, p, flen < SETTINGS_FIXED ? flen : SETTINGS_FIXED);
    p += flen;
    uint8_t n = *p++;
    if (n > SONG_MAX_STEPS || p + 2u * n > end) return BLOB_INVALID;
    fx_params_t fx = { .drift = f[16], .shift = (int8_t)f[17], .echo = f[18], .harmony = f[19], .octaver = f[20],
                       .strum_ms = f[21], .ratchet = f[22], .gate = f[23], .thin = f[24], .euclid = f[25], .accent = f[26] };
    if (f[1] >= SCALE_COUNT || f[2] >= KEYMAP_COUNT || f[3] >= CHORD_TYPE_COUNT || f[6] >= ARP_MODE_COUNT ||
        f[7] >= ARP_RATE_COUNT || !fx_params_valid(&fx)) return BLOB_INVALID;
    int8_t oct = (int8_t)f[31], poct = (int8_t)f[32];
    uint16_t bpm = (uint16_t)(f[39] | f[40] << 8);
    if ((f[28] != STYLE_NONE && f[28] >= PACK_COUNT) || f[29] >= F_COUNT || f[30] >= VOICE_COUNT ||
        oct < ENGINE_OCT_MIN || oct > ENGINE_OCT_MAX || poct < ENGINE_OCT_MIN || poct > ENGINE_OCT_MAX ||
        f[37] >= ARP_RATE_COUNT || f[38] >= CORE_PATTERNS || bpm < ENGINE_BPM_MIN || bpm > ENGINE_BPM_MAX ||
        f[41] > 1 || f[42] > DEST_ALL || f[44] > 15) return BLOB_INVALID;
    for (int i = 0; i < n; i++) if (p[2 * i] >= CORE_PATTERNS || !p[2 * i + 1]) return BLOB_INVALID;
    d.theory.root = f[0] % 12; d.theory.scale = f[1]; d.theory.keymap = (keymap_t)f[2]; d.theory.chord_type = (chord_type_t)f[3];
    d.theory.inversion = (int8_t)f[4]; d.theory.spread = f[5];
    d.arp.mode = f[6]; d.arp.rate = f[7]; d.arp.gate = f[8]; d.arp.swing = f[9]; d.arp.octaves = f[10]; d.arp.ratchet = f[11];
    d.arp.euclid_k = f[12]; d.arp.euclid_n = f[13]; d.arp.latch = f[14]; d.arp.accent = f[15];
    d.older.fx = fx;
    d.quant = f[27];
    d.play.style = f[28]; d.play.flavour = f[29]; d.play.voicing = f[30]; d.play.octave = oct; d.play.pad_octave = poct;
    d.play.pad_mode = f[33]; d.play.arp_on = f[34] != 0; d.play.repeat_on = f[35] != 0; d.play.full_level = f[36] != 0;
    d.play.repeat_rate = f[37]; d.play.pattern = f[38];
    d.tempo.bpm = bpm; d.tempo.click = f[43] != 0; d.tempo.click_ch = f[44];
    if (b[5] >= BLOB_MINOR_CLOCK) { d.tempo.follow = f[41]; d.tempo.clock_out = f[42]; }   /* else: the defaults */
    d.dev.theme = f[45];
    if (b[5] >= BLOB_MINOR_WHEEL) { d.older.wheel = f[46]; d.wheel.range = f[47]; d.wheel.glide = f[48]; }
    else if (flen >= 46 + 7) {                        /* minor 2-3: 4 slots (assigned first), the active one, bend, CC */
        /* that bank's catalogue: TAPE, RISE, SPREAD, DENSITY, ECHO, STUTTER, FILTER, and what each became */
        static const uint8_t WAS[7] = { WFX_GLIDE, WFX_RISE, WFX_SPREAD, WFX_DENSITY, WFX_SHIMMER, WFX_STUTTER, WFX_SWELL };
        int n = 0;
        while (n < 4 && fixed[46 + n] < sizeof WAS) n++;
        if (n) d.older.wheel = WAS[fixed[46 + (fixed[50] < n ? fixed[50] : 0)]];   /* the slot the wheel played */
        d.wheel.range = fixed[51];                    /* TAPE BEND was the synths' bend range */
    }
    wheel_check(&d.wheel);                            /* a range out of bounds: the defaults */
    if (d.older.wheel >= WFX_COUNT) d.older.wheel = 0;   /* an effect of a newer catalogue: the first */
    d.song.n = n;
    for (int i = 0; i < n; i++) { d.song.step[i].pat = p[2 * i]; d.song.step[i].reps = p[2 * i + 1]; }
    *s = d;
    return BLOB_OK;
}
