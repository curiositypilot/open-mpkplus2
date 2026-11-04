/* OPEN MPK4 UI host harness: links the firmware gfx.c and ui sources with a fake view model, renders every screen in
 * every theme plus animation sequences, and writes
 *   out/<shot>.png        each shot at 4x
 *   out/sheet.png         screens x themes contact sheet at 2x
 *   out/frames.js         every shot's model sequence and C pixels, for the screen lab's ?compare page and compare.mjs
 * then times the renderer. Usage: ui_host <out dir>. Deterministic: time is an argument of ui_frame(). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ui/ui.h"
#include "gfx.h"
#include "board.h"
#include "wheelfx.h"

static const char *THEME_NAMES[N_THEMES] = { "ember", "opneon", "olive", "amber", "paper", "dmg", "green" };
static const char *SCREEN_NAMES[SCR_COUNT] = { "home", "tracks", "chord", "wheel", "step", "arp", "menu" };
static const char *FX_NAMES[WFX_COUNT] = { "glide", "bloom", "rise", "shimmer", "swell", "spread", "strum", "density", "stutter" };

/* ------------------------------------------------------------------ fake model (the screen lab's mock data) */
typedef struct { int s, len, note, vel, prob, acc, rat; } note_t;
static note_t notes[UI_TRACKS][32];
static int n_notes[UI_TRACKS];
static uint32_t seed;
static double rnd(void) { seed = seed * 1664525u + 1013904223u; return seed / 4294967296.0; }
static int dor(int p) { static const int I[7] = { 0, 2, 3, 5, 7, 9, 10 }; return 62 + I[p % 7] + 12 * (p / 7); }

/* the wheel as the app fills it: effect `fx` of the core catalogue at wheel position v (steady state), voicing the
 * chord in m->chord; the expression a SWELL has swollen to and the roll in ms are the app's (here: mock values) */
static void fake_wheel(ui_model_t *m, uint8_t fx, uint8_t v)
{
    wheel_cfg_t cfg; wheel_defaults(&cfg);
    wfx_state_t st; wfx_out_t o; wfx_reset(&st);
    wfx_run(fx, v, WFX_GLIDE_SETTLE_MS, &cfg, &st, &o);
    ui_wheel_t *w = &m->wheel;
    memset(w, 0, sizeof *w);
    w->fx = fx; snprintf(w->name, sizeof w->name, "%s", WFX[fx].name); w->value = v;
    w->speed = o.speed; w->bend = o.glide; w->wow = o.wow; w->range = cfg.range; w->depth = cfg.glide;
    w->bloom = o.bloom; w->shimmer = o.shimmer; w->swell = o.swell; w->vel = (uint8_t)(o.vel * 100 / 128);
    w->expr = (uint8_t)(o.swell ? 127 - v / 2 : 127);
    w->roll = (uint16_t)(o.roll * 60 / 127); w->alt = o.alt;
    w->rise = o.rise; w->spread = o.spread; w->rate = o.rate; w->ratchet = o.ratchet; w->slice = o.slice;
    w->n = m->chord.n_tones;
    memcpy(w->base, m->chord.tones, w->n);
    for (int i = 0; i < w->n; i++) w->notes[i] = (uint8_t)wfx_map(w->base, w->n, o.rise, o.spread, w->base[i]);
    m->mod = v;
}
static void fake_pick(ui_model_t *m)
{
    for (int i = 0; i < UI_FX; i++) snprintf(m->pick.names[i], sizeof m->pick.names[i], "%s", WFX[i].name);
    m->pick.on = false; m->pick.sel = 0; m->pick.cur = WFX_GLIDE;
}

static void fake_init(ui_model_t *m)
{
    static const char *names[UI_TRACKS] = { "DRUMS", "BASS", "KEYS", "LEAD", "PAD", "ARP", "PERC", "FX" };
    static const int ch[UI_TRACKS] = { 10, 2, 3, 4, 5, 6, 7, 8 };
    static const double dens[UI_TRACKS] = { .55, .35, .25, .3, .12, .5, .4, .15 };
    static const char *pads[UI_PADS] = { "I", "II", "III", "IV", "V", "VI", "VII", "I+" };
    static const uint8_t arp[8] = { 74, 77, 81, 84, 86, 89, 93, 96 };
    memset(m, 0, sizeof *m);
    for (int i = 0; i < UI_TRACKS; i++) {
        ui_track_t *t = &m->tracks[i];
        seed = (uint32_t)(i * 977 + 13); n_notes[i] = 0;
        for (int s = 0; s < 32; s++) if (rnd() < dens[i]) {
            int len = i == 4 ? 8 : 1 + (int)(rnd() * (i == 3 ? 3 : 2));
            note_t *n = &notes[i][n_notes[i]++];
            n->s = s; n->len = len; n->note = dor((int)(rnd() * 12)); n->vel = 50 + (int)(rnd() * 78);
            n->prob = rnd() < .2 ? 50 : 100; n->acc = rnd() < .2; n->rat = rnd() < .1;
            t->on |= 1u << s;
            for (int j = 1; j < len && s + j < 32; j++) t->tie |= 1u << (s + j);
            s += len - 1;
        }
        snprintf(t->name, sizeof t->name, "%s", names[i]);
        t->ch = (uint8_t)ch[i]; t->out = (uint8_t)((int[]){ OUT_DIN, OUT_USB, OUT_BOTH }[i % 3]);
        t->mute = i == 6; t->len = 32;
    }
    m->track = 1; m->playing = true; m->bpm10 = 1240; m->clock = CLK_INT; m->clock_out = true; m->speed = 65536; m->loop_len = 64;
    strcpy(m->key, "D"); strcpy(m->scale, "DORIAN"); strcpy(m->scale_short, "DOR");
    strcpy(m->style, "NEO SOUL 1"); strcpy(m->style_short, "NEO1"); strcpy(m->voicing, "SMTH");
    m->inversion = 1; m->octave = 0;
    for (int i = 0; i < UI_PADS; i++) strcpy(m->pads[i], pads[i]);
    memcpy(m->arp.seq, arp, sizeof arp); m->arp.len = 8; m->arp.octaves = 2; m->arp.swing = 55;
    strcpy(m->arp.div, "1/16"); strcpy(m->arp.mode, "UP");
    m->step_sel = 4;
    fake_pick(m);
    m->wheel.fx = WFX_GLIDE; strcpy(m->wheel.name, "GLIDE"); m->wheel.speed = 65536; m->wheel.range = 2; m->wheel.depth = 1;
    m->wheel.expr = 127; m->wheel.vel = 100;
    m->knob.num = 2; strcpy(m->knob.name, "SWING"); m->knob.value = 57; m->knob.min = 50; m->knob.max = 75;
    strcpy(m->knob.unit, "%");
    strcpy(m->msg[0], "NEXT PATTERN"); strcpy(m->msg[1], "P3 AT LOOP END");
    static const char *mn[8][2] = { { "THEME", "EMBER" }, { "TRACK CHANNEL", "T2 CH 2" }, { "TRACK OUTPUT", "USB" },
                                    { "TRACK MUTE", "OFF" }, { "CLOCK", "FOLLOW" }, { "CLOCK OUT", "DIN" },
                                    { "SONG", "3 STEPS" }, { "HARDWARE TEST", "PUSH" } };
    static const char *tabs[UI_MENU_TABS] = { "TRACKS", "ARP", "GLOBAL" };
    for (int i = 0; i < UI_MENU_TABS; i++) strcpy(m->menu.tabs[i], tabs[i]);
    m->menu.tab = 2; m->menu.count = 8; m->menu.sel = 1; m->menu.top = 0;
    for (int r = 0; r < UI_MENU_ROWS; r++) { strcpy(m->menu.name[r], mn[r][0]); strcpy(m->menu.value[r], mn[r][1]); }
}

/* what the app derives from the transport position: chord of the bar, step page, arp index */
static void fake_at(ui_model_t *m, double beats)
{
    static const struct { const char *n, *r, *q; uint8_t tones[4]; int pad; } CH[4] = {
        { "Dm7", "II", "MIN7", { 62, 65, 69, 72 }, 1 }, { "G7", "V", "DOM7", { 67, 71, 74, 77 }, 4 },
        { "CM7", "I", "MAJ7", { 60, 64, 67, 71 }, 0 },  { "Am7", "VI", "MIN7", { 69, 72, 76, 79 }, 5 } };
    m->pos = (uint32_t)(int64_t)(beats * 65536);
    int bar = (int)(beats / 4);
    snprintf(m->chord.name, sizeof m->chord.name, "%s", CH[bar % 4].n);
    snprintf(m->chord.roman, sizeof m->chord.roman, "%s", CH[bar % 4].r);
    snprintf(m->chord.quality, sizeof m->chord.quality, "%s", CH[bar % 4].q);
    snprintf(m->chord.next, sizeof m->chord.next, "%s", CH[(bar + 1) % 4].n);
    memcpy(m->chord.tones, CH[bar % 4].tones, 4); m->chord.n_tones = 4;
    m->chord.pad = (int8_t)CH[bar % 4].pad; m->chord.serial = (uint8_t)bar;
    {   /* what is played: the chord of the bar, its notes */
        static const char *const NN[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        int k = snprintf(m->now, sizeof m->now, "%s ", CH[bar % 4].n);
        for (int i = 0; i < 4; i++) { int t = CH[bar % 4].tones[i]; k += snprintf(m->now + k, sizeof m->now - (size_t)k, " %s%d", NN[t % 12], t / 12 - 2); }
        for (char *c = m->now; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
    }
    for (int i = 0; i < UI_TRACKS; i++)                      /* each track's playhead, in its own length */
        m->tracks[i].head = (uint32_t)((uint64_t)m->pos * 4 % ((uint64_t)m->tracks[i].len * 65536) >> 8);
    const ui_track_t *t = &m->tracks[m->track];
    int page = (int)(t->head >> 8) / 16;
    m->step_view = (uint16_t)(page * 16); m->pad_cell = (uint8_t)(m->step_sel & 8);
    memset(m->steps, 0, sizeof m->steps);
    for (int k = 0; k < n_notes[m->track]; k++) {
        const note_t *n = &notes[m->track][k];
        if (n->s / 16 != page) continue;
        ui_step_t *s = &m->steps[n->s % 16];
        s->on = true; s->note = (uint8_t)n->note; s->vel = (uint8_t)n->vel; s->gate = 50; s->prob = (uint8_t)n->prob;
        s->ratchet = n->rat ? 2 : 1; s->accent = n->acc;
    }
    m->arp.cur = m->playing && m->arp.len ? (int8_t)((m->pos >> 14) % m->arp.len) : -1;
}

/* ------------------------------------------------------------------ output: PNG (stored deflate), base64, JSON */
static uint32_t crc_tab[256];
static uint32_t crc(uint32_t c, const uint8_t *p, size_t n)
{
    if (!crc_tab[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t k = i; for (int j = 0; j < 8; j++) k = k & 1 ? 0xEDB88320u ^ k >> 1 : k >> 1; crc_tab[i] = k; }
    c = ~c; while (n--) c = crc_tab[(c ^ *p++) & 255] ^ c >> 8; return ~c;
}
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = (uint8_t)v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n)
{
    uint8_t h[8]; be32(h, n); memcpy(h + 4, type, 4); fwrite(h, 1, 8, f); fwrite(d, 1, n, f);
    uint32_t c = crc(crc(0, (const uint8_t *)type, 4), d, n); be32(h, c); fwrite(h, 1, 4, f);
}
static void png(const char *path, const uint8_t *rgb, int w, int h)
{
    size_t raw_n = (size_t)h * (w * 3 + 1), blocks = (raw_n + 65534) / 65535;
    uint8_t *raw = malloc(raw_n), *z = malloc(raw_n + blocks * 5 + 6);
    for (int y = 0; y < h; y++) { raw[y * (w * 3 + 1)] = 0; memcpy(raw + y * (w * 3 + 1) + 1, rgb + y * w * 3, w * 3); }
    size_t o = 0; z[o++] = 0x78; z[o++] = 1;
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < raw_n; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    for (size_t i = 0; i < raw_n; i += 65535) {
        size_t n = raw_n - i < 65535 ? raw_n - i : 65535;
        z[o++] = i + n == raw_n; z[o++] = n & 255; z[o++] = n >> 8; z[o++] = ~n & 255; z[o++] = (~n >> 8) & 255;
        memcpy(z + o, raw + i, n); o += n;
    }
    be32(z + o, b << 16 | a); o += 4;
    uint8_t ih[13]; be32(ih, w); be32(ih + 4, h); ih[8] = 8; ih[9] = 2; ih[10] = ih[11] = ih[12] = 0;
    FILE *f = fopen(path, "wb"); if (!f) { perror(path); exit(1); }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f); chunk(f, "IHDR", ih, 13); chunk(f, "IDAT", z, (uint32_t)o); chunk(f, "IEND", 0, 0);
    fclose(f); free(raw); free(z);
}
static void rgb8(uint16_t c, uint8_t *p)
{
    int r = c >> 11 & 31, g = c >> 5 & 63, b = c & 31;
    p[0] = (uint8_t)(r << 3 | r >> 2); p[1] = (uint8_t)(g << 2 | g >> 4); p[2] = (uint8_t)(b << 3 | b >> 2);
}
static uint16_t native(uint16_t be) { return (uint16_t)(be >> 8 | be << 8); }

static void js_str(FILE *f, const char *k, const char *s) { fprintf(f, "\"%s\":\"", k); for (; *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', f); fputc(*s, f); } fputs("\",", f); }
static void js_model(FILE *f, const ui_model_t *m)
{
    fprintf(f, "{\"boot\":{\"on\":%s,\"t0\":%u},", m->boot.on ? "true" : "false", m->boot.t0);
    fprintf(f, "\"screen\":%d,\"theme\":%d,\"track\":%d,\"playing\":%s,\"armed\":%s,\"recording\":%s,\"overdub\":%s,",
            m->screen, m->theme, m->track, m->playing ? "true" : "false", m->armed ? "true" : "false",
            m->recording ? "true" : "false", m->overdub ? "true" : "false");
    fprintf(f, "\"bpm10\":%u,\"clock\":%u,\"clock_out\":%s,\"pos\":%u,\"speed\":%u,\"loop_len\":%u,", m->bpm10, m->clock,
            m->clock_out ? "true" : "false", m->pos, m->speed, m->loop_len);
    js_str(f, "key", m->key); js_str(f, "scale", m->scale); js_str(f, "scale_short", m->scale_short);
    js_str(f, "style", m->style); js_str(f, "style_short", m->style_short); js_str(f, "voicing", m->voicing);
    js_str(f, "now", m->now);
    fprintf(f, "\"inversion\":%d,\"octave\":%d,\"pads\":[", m->inversion, m->octave);
    for (int i = 0; i < UI_PADS; i++) fprintf(f, "%s\"%s\"", i ? "," : "", m->pads[i]);
    fputs("],\"chord\":{", f);
    js_str(f, "name", m->chord.name); js_str(f, "roman", m->chord.roman); js_str(f, "quality", m->chord.quality);
    js_str(f, "next", m->chord.next);
    fputs("\"tones\":[", f);
    for (int i = 0; i < m->chord.n_tones; i++) fprintf(f, "%s%d", i ? "," : "", m->chord.tones[i]);
    fprintf(f, "],\"n_tones\":%d,\"pad\":%d,\"serial\":%d},\"tracks\":[", m->chord.n_tones, m->chord.pad, m->chord.serial);
    for (int i = 0; i < UI_TRACKS; i++) {
        const ui_track_t *t = &m->tracks[i];
        fprintf(f, "%s{", i ? "," : ""); js_str(f, "name", t->name);
        fprintf(f, "\"ch\":%d,\"out\":%d,\"mute\":%s,\"solo\":%s,\"len\":%d,\"head\":%u,\"on\":%u,\"tie\":%u}", t->ch,
                t->out, t->mute ? "true" : "false", t->solo ? "true" : "false", t->len, t->head, t->on, t->tie);
    }
    fputs("],\"steps\":[", f);
    for (int i = 0; i < UI_STEPS; i++) {
        const ui_step_t *s = &m->steps[i];
        fprintf(f, "%s{\"on\":%s,\"accent\":%s,\"note\":%d,\"vel\":%d,\"gate\":%d,\"prob\":%d,\"ratchet\":%d}", i ? "," : "",
                s->on ? "true" : "false", s->accent ? "true" : "false", s->note, s->vel, s->gate, s->prob, s->ratchet);
    }
    fprintf(f, "],\"step_view\":%d,\"pad_cell\":%d,\"step_sel\":%d,\"arp\":{\"seq\":[", m->step_view, m->pad_cell, m->step_sel);
    for (int i = 0; i < m->arp.len; i++) fprintf(f, "%s%d", i ? "," : "", m->arp.seq[i]);
    fprintf(f, "],\"len\":%d,\"cur\":%d,\"octaves\":%d,\"swing\":%d,", m->arp.len, m->arp.cur, m->arp.octaves, m->arp.swing);
    js_str(f, "div", m->arp.div); js_str(f, "mode", m->arp.mode);
    const ui_wheel_t *w = &m->wheel;
    fprintf(f, "\"_\":0},\"mod\":%d,\"wheel\":{\"fx\":%d,", m->mod, w->fx); js_str(f, "name", w->name);
    fprintf(f, "\"value\":%d,\"speed\":%u,\"bend\":%d,\"wow\":%d,\"range\":%d,\"depth\":%d,\"bloom\":%d,"
               "\"shimmer\":%d,\"swell\":%d,\"expr\":%d,\"vel\":%d,\"roll\":%d,\"alt\":%s,\"rise\":%d,\"spread\":%d,"
               "\"rate\":%d,\"ratchet\":%d,\"slice\":%d,\"n\":%d,\"base\":[",
            w->value, w->speed, w->bend, w->wow, w->range, w->depth, w->bloom, w->shimmer,
            w->swell, w->expr, w->vel, w->roll, w->alt ? "true" : "false", w->rise, w->spread, w->rate, w->ratchet,
            w->slice, w->n);
    for (int i = 0; i < UI_TONES; i++) fprintf(f, "%s%d", i ? "," : "", w->base[i]);
    fputs("],\"notes\":[", f);
    for (int i = 0; i < UI_TONES; i++) fprintf(f, "%s%d", i ? "," : "", w->notes[i]);
    fprintf(f, "]},\"pick\":{\"on\":%s,\"sel\":%d,\"cur\":%d,\"names\":[", m->pick.on ? "true" : "false", m->pick.sel,
            m->pick.cur);
    for (int i = 0; i < UI_FX; i++) fprintf(f, "%s\"%s\"", i ? "," : "", m->pick.names[i]);
    fputs("]},", f);
    fprintf(f, "\"popup\":{\"kind\":%d,\"touch\":%u},\"knob\":{\"num\":%d,", m->popup.kind, m->popup.touch, m->knob.num);
    js_str(f, "name", m->knob.name); js_str(f, "text", m->knob.text); js_str(f, "unit", m->knob.unit);
    fprintf(f, "\"value\":%d,\"min\":%d,\"max\":%d},\"msg\":[", (int)m->knob.value, (int)m->knob.min, (int)m->knob.max);
    for (int i = 0; i < 2; i++) { fprintf(f, "%s\"", i ? "," : ""); for (const char *c = m->msg[i]; *c; c++) { if (*c == '"' || *c == '\\') fputc('\\', f); fputc(*c, f); } fputc('"', f); }
    fprintf(f, "],\"menu\":{\"tabs\":[");
    for (int i = 0; i < UI_MENU_TABS; i++) fprintf(f, "%s\"%s\"", i ? "," : "", m->menu.tabs[i]);
    fprintf(f, "],\"tab\":%d,", m->menu.tab);
    fprintf(f, "\"count\":%d,\"sel\":%d,\"top\":%d,\"edit\":%s,\"name\":[", m->menu.count, m->menu.sel, m->menu.top,
            m->menu.edit ? "true" : "false");
    for (int i = 0; i < UI_MENU_ROWS; i++) fprintf(f, "%s\"%s\"", i ? "," : "", m->menu.name[i]);
    fputs("],\"value\":[", f);
    for (int i = 0; i < UI_MENU_ROWS; i++) fprintf(f, "%s\"%s\"", i ? "," : "", m->menu.value[i]);
    fputs("]}}", f);
}
static void b64(FILE *f, const uint8_t *p, size_t n)
{
    static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        fputc(A[v >> 18 & 63], f); fputc(A[v >> 12 & 63], f);
        fputc(i + 1 < n ? A[v >> 6 & 63] : '=', f); fputc(i + 2 < n ? A[v & 63] : '=', f);
    }
}

/* ------------------------------------------------------------------ shots: a sequence of (now, model), last frame kept */
#define MAX_SEQ 16
static const char *out_dir;
static FILE *js;
static int n_shots;
static uint16_t fb[LCD_W * LCD_H];
static uint16_t sheet_src[N_THEMES][SCR_COUNT][LCD_W * LCD_H];
static struct { uint32_t now; ui_model_t m; } seq[MAX_SEQ];
static int n_seq;

static void step_to(uint32_t now, const ui_model_t *m) { seq[n_seq].now = now; seq[n_seq].m = *m; n_seq++; }

static void shot(const char *name, uint16_t *keep)
{
    ui_init();
    for (int i = 0; i < n_seq; i++) ui_frame(&seq[i].m, seq[i].now, fb);   /* a capped theme keeps its last frame */
    static uint8_t rgb[LCD_W * 4 * LCD_H * 4 * 3], le[LCD_W * LCD_H * 2];
    for (int y = 0; y < LCD_H * 4; y++) for (int x = 0; x < LCD_W * 4; x++) rgb8(native(fb[(y / 4) * LCD_W + x / 4]), rgb + (y * LCD_W * 4 + x) * 3);
    for (int i = 0; i < LCD_W * LCD_H; i++) { uint16_t c = native(fb[i]); le[2 * i] = (uint8_t)c; le[2 * i + 1] = c >> 8; if (keep) keep[i] = c; }
    char path[512]; snprintf(path, sizeof path, "%s/%s.png", out_dir, name);
    png(path, rgb, LCD_W * 4, LCD_H * 4);
    fprintf(js, "%s{\"name\":\"%s\",\"seq\":[", n_shots++ ? ",\n" : "", name);
    for (int i = 0; i < n_seq; i++) { fprintf(js, "%s[%u,", i ? "," : "", seq[i].now); js_model(js, &seq[i].m); fputc(']', js); }
    fputs("],\"rgb565\":\"", js); b64(js, le, sizeof le); fputs("\"}", js);
    n_seq = 0;
}

static double secs(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

/* ------------------------------------------------------------------ animation mode: scripted scenes at 60 fps
 * ui_host --anim <out dir> writes, per scene, <name>.rgb565 (every frame, 160 x 80 RGB565 little-endian, back to
 * back) and a line "name width height fps frames" in scenes.txt; tools/make_media.py turns them into GIFs.
 * A scene is a script: a function of the elapsed time t (ms) that sets the model for that frame. The UI engine
 * keeps its own motion state across frames (popups, chasing values, afterglow), as on the device. */
#define ANIM_FPS 60
#define ANIM_BEAT (60000.0 / 124)                          /* ms per beat at the mock tempo */
static FILE *scenes;
static wheel_cfg_t anim_cfg;
static wfx_state_t anim_st;                                /* the wheel effect's own state (GLIDE's spring), per scene */

/* the wheel as the app fills it each frame: effect `fx` at wheel v, dt ms after the previous frame */
static void anim_wheel(ui_model_t *m, uint8_t fx, uint8_t v, uint32_t dt)
{
    wfx_out_t o; wfx_run(fx, v, dt, &anim_cfg, &anim_st, &o);
    ui_wheel_t *w = &m->wheel;
    memset(w, 0, sizeof *w);
    w->fx = fx; snprintf(w->name, sizeof w->name, "%s", WFX[fx].name); w->value = v;
    w->speed = o.speed; w->bend = o.glide; w->wow = o.wow; w->range = anim_cfg.range; w->depth = anim_cfg.glide;
    w->bloom = o.bloom; w->shimmer = o.shimmer; w->swell = o.swell; w->vel = (uint8_t)(o.vel * 100 / 128);
    w->expr = (uint8_t)(o.swell ? 127 - v / 2 : 127);
    w->roll = (uint16_t)(o.roll * 60 / 127); w->alt = o.alt;
    w->rise = o.rise; w->spread = o.spread; w->rate = o.rate; w->ratchet = o.ratchet; w->slice = o.slice;
    w->n = m->chord.n_tones;
    memcpy(w->base, m->chord.tones, w->n);
    for (int i = 0; i < w->n; i++) w->notes[i] = (uint8_t)wfx_map(w->base, w->n, o.rise, o.spread, w->base[i]);
    m->mod = v;
}

/* a wheel gesture: keyframes (ms, position) joined by an ease in-out, held after the last */
typedef struct { int t, v; } wkey_t;
static uint8_t gesture(const wkey_t *k, int n, int t)
{
    if (t <= k[0].t) return (uint8_t)k[0].v;
    for (int i = 1; i < n; i++) if (t < k[i].t) {
        double u = (double)(t - k[i - 1].t) / (k[i].t - k[i - 1].t);
        u = u * u * (3 - 2 * u);
        return (uint8_t)(k[i - 1].v + (k[i].v - k[i - 1].v) * u + .5);
    }
    return (uint8_t)k[n - 1].v;
}

typedef void (*scene_fn)(ui_model_t *m, int t, int dt);
static void scene(const char *name, int ms, void (*setup)(ui_model_t *), scene_fn at)
{
    char path[512]; snprintf(path, sizeof path, "%s/%s.rgb565", out_dir, name);
    FILE *f = fopen(path, "wb"); if (!f) { perror(path); exit(1); }
    ui_model_t m; fake_init(&m); setup(&m);
    wheel_defaults(&anim_cfg); wfx_reset(&anim_st);
    ui_init();
    int n = ms * ANIM_FPS / 1000, prev = 0;
    static uint8_t le[LCD_W * LCD_H * 2];
    for (int k = 0; k < n; k++) {
        int t = (int)((long)k * 1000 / ANIM_FPS);
        at(&m, t, k ? t - prev : WFX_GLIDE_SETTLE_MS); prev = t;
        ui_frame(&m, 1000 + (uint32_t)t, fb);              /* a capped theme keeps its last frame, as the LCD does */
        for (int i = 0; i < LCD_W * LCD_H; i++) { uint16_t c = native(fb[i]); le[2 * i] = (uint8_t)c; le[2 * i + 1] = c >> 8; }
        fwrite(le, 1, sizeof le, f);
    }
    fclose(f);
    fprintf(scenes, "%s %d %d %d %d\n", name, LCD_W, LCD_H, ANIM_FPS, n);
}

static double b0;                                          /* the transport's beat at t = 0 */
static void at_play(ui_model_t *m, int t) { fake_at(m, b0 + t / ANIM_BEAT); }

/* boot: the power-up animation over HOME, then HOME playing */
static void boot_setup(ui_model_t *m) { m->boot.on = true; m->boot.t0 = 1000 + 100; b0 = 0; }
static void boot_at(ui_model_t *m, int t, int dt) { (void)dt; m->boot.on = t < 100 + UI_BOOT_MS; at_play(m, t); }
/* HOME: two bars, the loop ring ticking, the chord cells moving with the bar's chord */
static void home_setup(ui_model_t *m) { b0 = 15.5; (void)m; }
static void home_at(ui_model_t *m, int t, int dt) { (void)dt; at_play(m, t); }
/* track switch: the encoder turned three times then back, each turn opening the track overlay */
static void trk_setup(ui_model_t *m) { m->track = 0; b0 = 8.3; }
static void trk_at(ui_model_t *m, int t, int dt)
{
    (void)dt;
    static const int T[] = { 400, 1500, 2600, 3700 }, TRK[] = { 1, 2, 3, 2 };
    for (int i = 0; i < 4; i++) if (t >= T[i]) { m->track = (uint8_t)TRK[i]; m->popup.kind = POP_TRACK; m->popup.touch = 1000 + (uint32_t)T[i]; }
    at_play(m, t);
}
/* the wheel views: a gesture on one effect, the effect's own state carried frame to frame */
static uint8_t wfx_scene;
static const wkey_t *keys; static int n_keys;
static void wheel_setup(ui_model_t *m) { m->screen = SCR_WHEEL; b0 = 4.1; }
static void wheel_at(ui_model_t *m, int t, int dt) { at_play(m, t); anim_wheel(m, wfx_scene, gesture(keys, n_keys, t), (uint32_t)dt); }
/* SHIFT + wheel: the picker over HOME, the wheel climbing through every zone, released on SHIMMER */
static uint8_t pick_zone;
static void pick_setup(ui_model_t *m) { b0 = 6.2; m->pick.cur = WFX_GLIDE; pick_zone = WFX_COUNT; }
static void pick_at(ui_model_t *m, int t, int dt)
{
    (void)dt;
    static const wkey_t K[] = { { 200, 6 }, { 3600, 124 }, { 4300, 124 }, { 5200, 50 } };
    const int release = 5600;
    at_play(m, t);
    uint8_t v = gesture(K, 4, t);
    if (t < release) {                                     /* picking: the zone's effect previewed sweeping by itself */
        pick_zone = wfx_zone(v, pick_zone);
        m->pick.on = true; m->pick.sel = pick_zone;
        uint32_t ph = (uint32_t)(1000 + t) / 12 % 254;        /* the app's preview: settled, one step per 12 ms */
        wfx_reset(&anim_st);
        anim_wheel(m, pick_zone, (uint8_t)(ph < 127 ? ph : 254 - ph), WFX_GLIDE_SETTLE_MS);
        m->mod = v;
    } else {                                               /* released: the confirmation over the picked effect */
        if (m->pick.on) { m->popup.kind = POP_FX; m->popup.touch = 1000 + (uint32_t)t; m->screen = SCR_WHEEL; }
        m->pick.on = false; m->pick.cur = pick_zone;
        anim_wheel(m, pick_zone, v, 17);
    }
}
/* STEP: the playhead running over the page, the selected step following a few steps behind */
static void step_setup(ui_model_t *m) { m->screen = SCR_STEP; m->track = 0; b0 = 0.02; }
static void step_at(ui_model_t *m, int t, int dt) { (void)dt; m->step_sel = (uint8_t)((int)((t + 600) / 900) % 16); at_play(m, t); }
/* themes: HOME, the same moment's screen in every theme in turn */
static void themes_setup(ui_model_t *m) { b0 = 12; (void)m; }
static void themes_at(ui_model_t *m, int t, int dt) { (void)dt; m->theme = (uint8_t)(t / 1000 % N_THEMES); at_play(m, t); }

static int anim_main(void)
{
    char path[512]; snprintf(path, sizeof path, "%s/scenes.txt", out_dir);
    scenes = fopen(path, "w"); if (!scenes) { perror(path); return 1; }
    scene("boot", 2000, boot_setup, boot_at);
    scene("home", (int)(8 * ANIM_BEAT), home_setup, home_at);
    scene("track-switch", 4600, trk_setup, trk_at);
    static const wkey_t GLIDE_K[] = { { 300, 0 }, { 900, 127 }, { 3200, 127 }, { 4200, 45 }, { 5600, 45 }, { 6100, 0 } };
    wfx_scene = WFX_GLIDE; keys = GLIDE_K; n_keys = 6; scene("glide", 7000, wheel_setup, wheel_at);
    static const wkey_t RAMP_K[] = { { 300, 0 }, { 2600, 127 }, { 3600, 127 }, { 4600, 0 } };
    for (int fx = 0; fx < WFX_COUNT; fx++) if (fx != WFX_GLIDE) {      /* every other effect: up, held, back down */
        wfx_scene = (uint8_t)fx; keys = RAMP_K; n_keys = 4; scene(FX_NAMES[fx], 5200, wheel_setup, wheel_at);
    }
    scene("wheel-picker", 6400, pick_setup, pick_at);
    scene("step", (int)(8 * ANIM_BEAT), step_setup, step_at);
    scene("themes", N_THEMES * 1000, themes_setup, themes_at);
    fclose(scenes);
    printf("scenes in %s\n", out_dir);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[1], "--anim")) { out_dir = argv[2]; return anim_main(); }
    out_dir = argc > 1 ? argv[1] : ".";
    char path[512]; snprintf(path, sizeof path, "%s/frames.js", out_dir);
    js = fopen(path, "w"); if (!js) { perror(path); return 1; }
    fputs("window.C_FRAMES = [\n", js);
    ui_model_t m; char name[64];
    const double BEAT = 60000.0 / 124;                       /* ms per beat at the fake tempo */

    /* every screen in every theme: two frames 200 ms apart (motion state settled, afterglow trails visible) */
    for (int th = 0; th < N_THEMES; th++) for (int s = 0; s < SCR_COUNT; s++) {
        fake_init(&m); m.theme = (uint8_t)th; m.screen = (uint8_t)s;
        fake_at(&m, 21.05 - 200 / BEAT);
        if (s == SCR_WHEEL) fake_wheel(&m, WFX_GLIDE, 64);
        step_to(4000, &m);
        fake_at(&m, 21.05); step_to(4200, &m);
        snprintf(name, sizeof name, "%s_%s", SCREEN_NAMES[s], THEME_NAMES[th]); shot(name, sheet_src[th][s]);
    }

    /* the clock state in the status strip: following (clock on to DIN), and FOLLOW set with no clock coming */
    for (int c = CLK_EXT; c <= CLK_WAIT; c++) for (int th = 0; th < N_THEMES; th++) {
        fake_init(&m); m.theme = (uint8_t)th; m.clock = (uint8_t)c; m.clock_out = c == CLK_EXT; m.track = 7;
        fake_at(&m, 21.05); step_to(4000, &m);
        snprintf(name, sizeof name, "clock_%s_%s", c == CLK_EXT ? "ext" : "wait", THEME_NAMES[th]); shot(name, 0);
    }

    /* track popup: enter, hold, exit (EMBER, over HOME) */
    static const int TRK_T[] = { 0, 35, 70, 140, 600, 840, 880, 910 };
    for (unsigned k = 0; k < sizeof TRK_T / sizeof *TRK_T; k++) {
        fake_init(&m); m.track = 4;
        fake_at(&m, 9.2); step_to(1000, &m);
        m.popup.kind = POP_TRACK; m.popup.touch = 1016;
        fake_at(&m, 9.2 + (16 + TRK_T[k]) / BEAT); step_to(1016 + (uint32_t)TRK_T[k], &m);
        snprintf(name, sizeof name, "anim_track_%03d", TRK_T[k]); shot(name, 0);
    }
    /* knob popup: value jumps 52 -> 68, the ring chases (GLIDE underneath, OP NEON) */
    static const int KNOB_T[] = { 16, 48, 96, 200 };
    for (unsigned k = 0; k < sizeof KNOB_T / sizeof *KNOB_T; k++) {
        fake_init(&m); m.theme = 1; m.screen = SCR_WHEEL; m.knob.value = 52;
        fake_at(&m, 9); step_to(1000, &m);
        m.knob.value = 68; m.popup.kind = POP_KNOB; m.popup.touch = 1005;
        for (int t = 16; t <= KNOB_T[k]; t += 16) { fake_at(&m, 9 + t / BEAT); step_to(1000 + (uint32_t)t, &m); }
        snprintf(name, sizeof name, "anim_knob_%03d", KNOB_T[k]); shot(name, 0);
    }
    /* chord change: keys pressed for 90 ms */
    for (int k = 0; k < 2; k++) {
        fake_init(&m); m.screen = SCR_CHORD;
        fake_at(&m, 7.95); step_to(1000, &m);
        fake_at(&m, 8.0); step_to(1010, &m);
        if (k) { fake_at(&m, 8.2); step_to(1010 + 100, &m); }
        shot(k ? "anim_chord_after" : "anim_chord_press", 0);
    }
    /* every wheel effect over its travel (EMBER), and in two more themes at 3/4 */
    static const uint8_t WV[] = { 0, 40, 90, 127 };
    for (int fx = 0; fx < WFX_COUNT; fx++) for (unsigned k = 0; k < sizeof WV; k++) {
        fake_init(&m); m.screen = SCR_WHEEL; fake_at(&m, 3.3); fake_wheel(&m, (uint8_t)fx, WV[k]);
        step_to(2000, &m); snprintf(name, sizeof name, "wheel_%s_%03d", FX_NAMES[fx], WV[k]); shot(name, 0);
    }
    for (int fx = 0; fx < WFX_COUNT; fx++) for (int th = 1; th <= 3; th += 2) {
        fake_init(&m); m.screen = SCR_WHEEL; m.theme = (uint8_t)th; fake_at(&m, 5.6); fake_wheel(&m, (uint8_t)fx, 96);
        step_to(2000, &m); step_to(2017, &m);
        snprintf(name, sizeof name, "wheel_%s_%s", FX_NAMES[fx], THEME_NAMES[th]); shot(name, 0);
    }
    /* glide: easing down mid-way (the settled request at a lower wheel), with a deeper glide on a wider range */
    fake_init(&m); m.screen = SCR_WHEEL; fake_at(&m, 3.3); fake_wheel(&m, WFX_GLIDE, 50); m.wheel.value = 127;
    step_to(2000, &m); shot("wheel_glide_easing", 0);
    fake_init(&m); m.screen = SCR_WHEEL; fake_at(&m, 7.7); fake_wheel(&m, WFX_GLIDE, 127);
    m.wheel.range = 12; m.wheel.depth = 5; m.wheel.bend = -3413; m.wheel.wow = 426; m.wheel.speed = 48700;
    step_to(2000, &m); shot("wheel_glide_deep", 0);
    /* strum mid-stroke (alternating, a down stroke), swell part-way */
    fake_init(&m); m.screen = SCR_WHEEL; fake_at(&m, 5.08); fake_wheel(&m, WFX_STRUM, 120); step_to(2000, &m); shot("wheel_strum_down", 0);
    fake_init(&m); m.screen = SCR_WHEEL; fake_at(&m, 4.1); fake_wheel(&m, WFX_SWELL, 100); m.wheel.expr = 31;
    step_to(2000, &m); shot("wheel_swell_attack", 0);
    /* the voicing views with no chord yet */
    for (int fx = WFX_RISE; fx <= WFX_SPREAD; fx += WFX_SPREAD - WFX_RISE) {
        fake_init(&m); m.screen = SCR_WHEEL; fake_at(&m, 3.3); m.chord.n_tones = 0; fake_wheel(&m, (uint8_t)fx, 60);
        step_to(2000, &m); snprintf(name, sizeof name, "wheel_%s_nochord", FX_NAMES[fx]); shot(name, 0);
    }
    /* the picker: every zone in turn (over HOME, the effect playing marked), in three themes; animating */
    for (int z = 0; z < WFX_COUNT; z++) {
        fake_init(&m); m.theme = (uint8_t)(z % 3 == 1 ? 1 : z % 3 == 2 ? 2 : 0); fake_at(&m, 2 + z * 0.37);
        fake_wheel(&m, (uint8_t)z, (uint8_t)(20 + z * 12)); m.mod = (uint8_t)(z * 14 + 7);
        m.pick.on = true; m.pick.sel = (uint8_t)z; m.pick.cur = WFX_BLOOM;
        step_to(1000, &m); fake_at(&m, 2 + z * 0.37 + 17 / BEAT); step_to(1017, &m);
        snprintf(name, sizeof name, "pick_%s", FX_NAMES[z]); shot(name, 0);
    }
    /* picked: the confirmation (enter / hold / exit) over the new effect's view, engaging */
    static const int FX_T[] = { 0, 50, 140, 600, 860, 930 };
    for (unsigned k = 0; k < sizeof FX_T / sizeof *FX_T; k++) {
        fake_init(&m); m.screen = SCR_WHEEL; fake_at(&m, 6); fake_wheel(&m, WFX_GLIDE, 20); step_to(1000, &m);
        fake_wheel(&m, WFX_SHIMMER, 0); m.mod = 70; m.pick.cur = WFX_SHIMMER;
        m.popup.kind = POP_FX; m.popup.touch = 1016;
        fake_at(&m, 6 + (16 + FX_T[k]) / BEAT); step_to(1016 + (uint32_t)FX_T[k], &m);
        snprintf(name, sizeof name, "anim_fx_%03d", FX_T[k]); shot(name, 0);
    }
    for (int t = 0; t < UI_MENU_TABS; t++) {
        fake_init(&m); m.screen = SCR_MENU; m.menu.tab = (uint8_t)t; m.theme = (uint8_t)(t == 1 ? 5 : 0);
        fake_at(&m, 2); step_to(1000, &m); snprintf(name, sizeof name, "menu_tab_%d", t); shot(name, 0);
    }
    /* afterglow: the TRACKS playhead moving in AMBER PHOSPHOR, 4 frames at 60 fps */
    fake_init(&m); m.theme = 3; m.screen = SCR_TRACKS;
    for (int k = 0; k < 4; k++) { fake_at(&m, 5 + k * 16.7 / BEAT); step_to(3000 + (uint32_t)(k * 17), &m); }
    shot("anim_glow_tracks", 0);

    /* boot animation (t0 = 1000): every phase in EMBER, single frames (assemble, sweep, dissolve) */
    static const int BOOT_T[] = { 0, 60, 150, 260, 400, 520, 600, 700, 800, 900, 960, 1040, 1120, 1199 };
    for (unsigned k = 0; k < sizeof BOOT_T / sizeof *BOOT_T; k++) {
        fake_init(&m); m.boot.on = true; m.boot.t0 = 1000;
        fake_at(&m, 2 + BOOT_T[k] / BEAT); step_to(1000 + (uint32_t)BOOT_T[k], &m);
        snprintf(name, sizeof name, "boot_%04d", BOOT_T[k]); shot(name, 0);
    }
    /* every other theme in each phase, 60 fps up to the shot (afterglow trails, ghost cells, the capped PAPER rate) */
    static const int BOOT_TH[] = { 200, 650, 1000 };
    for (int th = 1; th < N_THEMES; th++) for (unsigned k = 0; k < sizeof BOOT_TH / sizeof *BOOT_TH; k++) {
        fake_init(&m); m.theme = (uint8_t)th; m.boot.on = true; m.boot.t0 = 1000;
        for (int f = 4; f >= 0; f--) {
            int t = BOOT_TH[k] - f * 17;
            fake_at(&m, 2 + t / BEAT); step_to(1000 + (uint32_t)t, &m);
        }
        snprintf(name, sizeof name, "boot_%s_%04d", THEME_NAMES[th], BOOT_TH[k]); shot(name, 0);
    }
    /* skipped by a press at 300 ms: the live screen on the next frame (AMBER: the logo's afterglow fading over it) */
    fake_init(&m); m.theme = 3; m.boot.on = true; m.boot.t0 = 1000;
    for (int t = 249; t <= 300; t += 17) { fake_at(&m, 2 + t / BEAT); step_to(1000 + (uint32_t)t, &m); }
    m.boot.on = false; fake_at(&m, 2 + 317 / BEAT); step_to(1317, &m);
    shot("boot_skipped", 0);

    /* other data, to show nothing is tied to the mock: long names, polymeter, solo, ratchets, 3-octave arp */
    fake_init(&m); strcpy(m.key, "F#"); strcpy(m.scale, "MIXOLYDIAN"); strcpy(m.style, "GOSPEL 3");
    strcpy(m.tracks[1].name, "SUBBASS8"); m.octave = -1; m.loop_len = 48;
    fake_at(&m, 13.5); step_to(1000, &m); shot("data_home", 0);
    fake_init(&m); m.screen = SCR_CHORD; fake_at(&m, 2); strcpy(m.chord.name, "C#m7b5"); strcpy(m.chord.roman, "VII");
    strcpy(m.chord.quality, "HDIM7"); strcpy(m.chord.next, "F#7"); m.chord.n_tones = 5;
    memcpy(m.chord.tones, (uint8_t[]){ 61, 64, 67, 71, 74 }, 5); step_to(1000, &m); step_to(1200, &m); shot("data_chord", 0);
    fake_init(&m); m.screen = SCR_TRACKS; m.track = 3; m.tracks[3].len = 24; m.tracks[0].solo = true; m.tracks[5].len = 12;
    m.tracks[5].on = 0x249; m.tracks[5].tie = 0x492; fake_at(&m, 4.6); step_to(1000, &m); shot("data_tracks", 0);
    fake_init(&m); m.screen = SCR_STEP; m.track = 0; fake_at(&m, 5.1);
    m.steps[2].ratchet = 3; m.steps[2].on = true; m.steps[2].note = 50; m.steps[2].vel = 110; m.steps[2].prob = 100;
    m.steps[6].on = true; m.steps[6].note = 74; m.steps[6].vel = 100; m.steps[6].prob = 100; m.steps[6].ratchet = 4;
    m.step_sel = 6; step_to(1000, &m); shot("data_step", 0);
    fake_init(&m); m.screen = SCR_STEP; m.track = 0; m.tracks[0].len = 40; m.step_sel = 4;   /* a 40-step track, its last page */
    fake_at(&m, 8.5); step_to(1000, &m); shot("data_step_paged", 0);
    fake_init(&m); m.screen = SCR_STEP; m.track = 0; m.tracks[0].len = 256; m.step_sel = 3;   /* the longest track */
    fake_at(&m, 63); step_to(1000, &m); shot("data_step_long", 0);
    fake_init(&m); m.screen = SCR_ARP; m.arp.octaves = 3; m.arp.swing = 66; strcpy(m.arp.mode, "INCL"); strcpy(m.arp.div, "1/8T");
    m.arp.len = 12; memcpy(m.arp.seq, (uint8_t[]){ 60, 64, 67, 72, 76, 79, 84, 88, 91, 84, 76, 67 }, 12);
    fake_at(&m, 2.25); step_to(1000, &m); shot("data_arp", 0);
    fake_init(&m); m.knob.num = 5; strcpy(m.knob.name, "DIVISION"); strcpy(m.knob.text, "1/16T"); m.knob.unit[0] = 0;
    m.knob.value = 5; m.knob.min = 0; m.knob.max = 7; m.popup.kind = POP_KNOB; m.popup.touch = 900;
    fake_at(&m, 2); step_to(1000, &m); shot("data_knob_text", 0);
    /* message popup, a knob-less value popup, the menu scrolled with a value being edited */
    fake_init(&m); m.popup.kind = POP_MSG; m.popup.touch = 900; fake_at(&m, 2); step_to(1000, &m); shot("data_msg", 0);
    fake_init(&m); strcpy(m.msg[0], "STORAGE FULL"); strcpy(m.msg[1], "PATTERN NOT SAVED"); m.popup.kind = POP_MSG;
    m.popup.touch = 900; fake_at(&m, 2); step_to(1000, &m); shot("data_msg_long", 0);
    fake_init(&m); m.knob.num = 0; strcpy(m.knob.name, "LOOP LEN"); strcpy(m.knob.text, "4"); strcpy(m.knob.unit, "BAR");
    m.knob.value = 4; m.knob.min = 0; m.knob.max = 16; m.popup.kind = POP_KNOB; m.popup.touch = 900;
    fake_at(&m, 2); step_to(1000, &m); shot("data_knob_noid", 0);
    fake_init(&m); m.screen = SCR_MENU; m.theme = 2; m.menu.count = 22; m.menu.sel = 9; m.menu.top = 7; m.menu.edit = true;
    fake_at(&m, 2); step_to(1000, &m); shot("data_menu_edit", 0);
    fputs("\n];\n", js); fclose(js);

    /* contact sheet: screens across, themes down, 2x, 4 px gaps */
    int sw = SCR_COUNT * (LCD_W * 2 + 4) + 4, sh = N_THEMES * (LCD_H * 2 + 4) + 4;
    uint8_t *sheet = calloc((size_t)sw * sh * 3, 1);
    for (int th = 0; th < N_THEMES; th++) for (int s = 0; s < SCR_COUNT; s++)
        for (int y = 0; y < LCD_H * 2; y++) for (int x = 0; x < LCD_W * 2; x++)
            rgb8(sheet_src[th][s][(y / 2) * LCD_W + x / 2],
                 sheet + ((size_t)(4 + th * (LCD_H * 2 + 4) + y) * sw + 4 + s * (LCD_W * 2 + 4) + x) * 3);
    snprintf(path, sizeof path, "%s/sheet.png", out_dir); png(path, sheet, sw, sh); free(sheet);
    printf("%d shots in %s\n", n_shots, out_dir);

    /* timing: 2000 consecutive frames per screen (60 fps clock), plain and afterglow themes, with a popup open */
    printf("render time per frame on this host (us):\n%-8s %8s %8s %8s\n", "screen", "EMBER", "AMBER", "+popup");
    double worst = 0;
    for (int s = 0; s < SCR_COUNT; s++) {
        printf("%-8s", SCREEN_NAMES[s]);
        for (int v = 0; v < 3; v++) {
            fake_init(&m); m.screen = (uint8_t)s; m.theme = v == 1 ? 3 : 0;
            ui_init();
            double t = 0;
            for (int k = 0; k < 2000; k++) {
                uint32_t now = 1000 + (uint32_t)k * 17;
                if (v == 2) { m.popup.kind = POP_KNOB; m.popup.touch = now; m.knob.value = 50 + k % 25; }
                fake_at(&m, k * 17 / BEAT);
                if (s == SCR_WHEEL) fake_wheel(&m, (uint8_t)(k / 300 % WFX_COUNT), (uint8_t)(k % 128));
                double t0 = secs(); ui_frame(&m, now, fb); t += secs() - t0;
            }
            double us = t / 2000 * 1e6;
            if (us > worst) worst = us;
            printf(" %8.1f", us);
        }
        printf("\n");
    }
    printf("%-8s", "boot max");                              /* the animation over HOME at 60 fps: its worst frame */
    for (int v = 0; v < 2; v++) {
        fake_init(&m); m.theme = v ? 3 : 0; m.boot.on = true; m.boot.t0 = 1000;
        ui_init();
        double w = 0;
        for (uint32_t t = 0; t < UI_BOOT_MS; t += 17) {
            fake_at(&m, t / BEAT);
            double t0 = secs(); ui_frame(&m, 1000 + t, fb); double d = secs() - t0;
            if (d > w) w = d;
        }
        if (w * 1e6 > worst) worst = w * 1e6;
        printf(" %8.1f", w * 1e6);
    }
    printf("\n");
    printf("worst %.1f us\n", worst);
    return 0;
}
