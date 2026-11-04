/* OPEN MPK4: the mod-wheel effects' views and icons and the picker, line for line the screen lab's renderer ("WHEEL"
 * section). One entry per effect of core/wheelfx.h, in its order: the view draws the hero zone and footer from
 * m->wheel. */
#include <string.h>
#include "ui_int.h"

static const uint8_t WHITE[7] = { 0, 2, 4, 5, 7, 9, 11 }, WHITE_OF[12] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
static const uint8_t BLACK[5] = { 0, 1, 3, 4, 5 };

static int imin(int a, int b) { return a < b ? a : b; }
static void tenths(char *b, size_t n, int t)            /* -15 -> "-1.5" */
{
    int a = t < 0 ? -t : t;
    snprintf(b, n, "%s%d.%d", t < 0 ? "-" : "", a / 10, a % 10);
}
static void no_chord(void) { const char *s = "PLAY A CHORD"; gfx_text(s, 80 - (gfx_text_w(s, 1) >> 1), 36, T->dim, 1); }
static bool lit(const ui_wheel_t *w, int n, int mi) { for (int j = 0; j < n; j++) if (w->notes[j] == mi) return true; return false; }
static int ring_x(int cx, int r, uint32_t a) { return cx + ((r * gfx_cos(a) + 16384) >> 15); }
static int ring_y(int cy, int r, uint32_t a) { return cy + ((r * gfx_sin(a) + 16384) >> 15); }
static void plus(int x, int y, uint16_t c) { gfx_rect(x - 1, y, 3, 1, c); gfx_rect(x, y - 1, 1, 3, c); }

/* tape-style waveform along the bottom: its spacing stretches as the loop slows */
static void waveform(const ui_model_t *m, uint32_t speed)
{
    uint32_t sp = speed > 9830 ? speed : 9830;
    int32_t d = (int32_t)(4294967296ull / (3 * sp));
    for (int x = 1; x < W; x += 2) {
        uint32_t tt = m->pos * 8u + (uint32_t)((x - 80) * d);   /* 8 units per beat, Q16 */
        int32_t p = gfx_sin(tt * 9387u >> 16) * gfx_sin((tt * 2399u >> 16) + 10430), mm = (p < 0 ? -p : p) >> 15;
        int a = ((mm * 4 + 16384) >> 15) + ((tt >> 16 & 3) == 0);
        for (int y = -a; y <= a; y += 2) gfx_px(x, 64 + y, x < 80 ? T->dim : T->ink);
    }
}

/* ---------------------------------------------------------------- GLIDE: the pitch easing down, the wow along it */
static void v_glide(const ui_model_t *m)
{
    const ui_wheel_t *w = &m->wheel;
    int y0 = 18, full = w->range ? w->depth * 8192 / w->range : 1;
    full = full < 1 ? 1 : full > 8192 ? 8192 : full;
    int drop = -w->bend * 32 / full, rip = w->wow * 32 / full;   /* the curve spans the depth set */
    gfx_line(4, y0, 156, y0, T->line, true);
    uint32_t ph = m->pos >> 1 & 0xFFFF;                     /* the wow travels along the curve, one turn per 2 beats */
    int x0 = 4, yp = y0;
    for (int x = 4; x <= 148; x += 2) {
        int32_t e = (32768 - gfx_cos((uint32_t)((x - 4) * 32768 / 144))) >> 1;   /* half-cosine ease, Q15 */
        int y = y0 + ((drop * e) >> 15) + ((((rip * e) >> 15) * gfx_sin(ph + (uint32_t)x * 1365)) >> 15);
        if (x > 4) { gfx_line(x0, yp, x, y, T->ink, false); gfx_line(x0, yp + 1, x, y + 1, T->ink, false); }
        x0 = x; yp = y;
    }
    gfx_rect(x0, yp - 1, 4, 4, T->accent);
    waveform(m, w->speed);
    gfx_rect(80, 59, 1, 11, T->accent);
    char s[10], pt[8], dp[8], rg[8];
    int h = (int)(((uint64_t)w->speed * 100 + 32768) >> 16);
    snprintf(s, sizeof s, "%d.%02dX", h / 100, h % 100);
    tenths(pt, sizeof pt, (int32_t)w->bend * w->range * 10 / 8192);
    snprintf(dp, sizeof dp, "%dST", w->depth); snprintf(rg, sizeof rg, "%dST", w->range);
    ui_footer("SPD", s, "PIT", pt, "DEP", dp, "RNG", rg);
}

/* ---------------------------------------------------------------- BLOOM: a flower opening, sparkles at the top */
static const char *const BLOOM_NAMES[WFX_BLOOM_STEPS + 1] = { "OFF", "OCT", "5TH", "9TH", "SPRK" };
static void v_bloom(const ui_model_t *m)
{
    const ui_wheel_t *w = &m->wheel;
    const int cx = 80, cy = 34;
    int32_t rot = (int32_t)(m->pos >> 4 & 0xFFFF);
    gfx_rect(cx, cy + 4, 1, 63 - cy, T->dim);
    gfx_line(cx, 62, cx - 6, 57, T->dim, false); gfx_line(cx, 60, cx + 6, 55, T->dim, false);
    for (int k = 1; k <= 3; k++) {
        bool on = k <= w->bloom; uint16_t c = k == w->bloom ? T->accent : T->ink;
        for (int i = 0; i < 4 * k; i++) {
            int x, y; gfx_ring_pt(cx, cy, 2 + k * 5, 4 * k, k & 1 ? rot : 65536 - rot, 65536, i, &x, &y);
            if (on) gfx_disc(x, y, 0, k == 1 ? 2 : 1, c, false); else gfx_px(x, y, T->line);
        }
    }
    gfx_disc(cx, cy, 0, w->bloom ? 2 : 1, w->bloom ? T->ink : T->dim, false);
    if (w->bloom > 3) for (int k = 0; k < 10; k++) {
        int x, y, tw = (int)((m->pos >> 14) + (uint32_t)k * 3) & 3;   /* each twinkles on its own sixteenth */
        gfx_ring_pt(cx, cy, 23, 10, rot * 3, 65536, k, &x, &y);
        if (tw == 0) plus(x, y, T->accent); else if (tw == 2) gfx_px(x, y, T->dim);
    }
    char l[8], v[6];
    snprintf(l, sizeof l, "%d/%d", w->bloom, WFX_BLOOM_STEPS); snprintf(v, sizeof v, "%d", w->value);
    ui_footer("LYR", BLOOM_NAMES[w->bloom <= WFX_BLOOM_STEPS ? w->bloom : 0], "LVL", l, "WHL", v, "", "");
}

/* ---------------------------------------------------------------- RISE: inversion ladder, voices lifted off */
static void v_rise(const ui_model_t *m)
{
    const ui_wheel_t *w = &m->wheel;
    int n = w->n < UI_TONES ? w->n : UI_TONES;
    char b[12], v[6], r[6];
    gfx_rect(5, 12, 1, 56, T->dim); gfx_rect(17, 12, 1, 56, T->dim);
    for (int k = 0; k <= WFX_RISE_STEPS; k++)
        gfx_rect(6, 66 - k * 6, 11, k == w->rise ? 2 : 1, k == w->rise ? T->accent : k < w->rise ? T->ink : T->line);
    snprintf(r, sizeof r, "%d", w->rise); snprintf(v, sizeof v, "%d", w->value);
    if (!n) { no_chord(); ui_footer("INV", r, "TOP", "--", "NTS", "0", "WHL", v); return; }
    int lo = w->base[0], cw = imin(24, 128 / n), top = 0;
    for (int i = 1; i < n; i++) if (w->notes[i] > w->notes[top]) top = i;
    for (int i = 0; i < n; i++) {
        int x = 26 + i * cw, yb = 66 - imin(54, w->base[i] - lo), y = 66 - imin(54, w->notes[i] - lo);
        gfx_rect(x, yb, cw - 4, 1, T->line);
        for (int yy = y + 4; yy < yb; yy += 2) gfx_px(x + ((cw - 4) >> 1), yy, T->dim);
        gfx_rect(x, y, cw - 4, 3, i == top ? T->accent : T->ink);
    }
    ui_note_name(b, w->notes[top]);
    int ty = 66 - imin(54, w->notes[top] - lo) - 7;
    gfx_text(b, 26 + top * cw, ty > 9 ? ty : 9, T->accent, 1);
    char c[12]; snprintf(c, sizeof c, "%d", n);
    ui_footer("INV", r, "TOP", b, "NTS", c, "WHL", v);
}

/* ---------------------------------------------------------------- SHIMMER: sparkles rising off the note */
static void v_shimmer(const ui_model_t *m)
{
    static const char *const HI[4] = { "--", "+OCT", "+5TH", "+2OC" };
    const ui_wheel_t *w = &m->wheel;
    int n = w->shimmer, hi = n == 0 ? 0 : n <= 2 ? 1 : n <= 4 ? 2 : 3, rise = 16 * hi;
    gfx_rect(68, 63, 25, 3, T->ink);
    for (int k = 0; k < n; k++) {
        uint32_t p = ((m->pos >> 1) + (uint32_t)(k * 65536 / n)) & 0xFFFF;   /* one climb per 2 beats, spread over it */
        int y = 60 - (int)(p * (uint32_t)rise >> 16), x = 80 + ((gfx_sin(p * 2 + (uint32_t)k * 9000) * (6 + k * 3)) >> 15);
        uint16_t c = p < 21845 ? T->accent : p < 43690 ? T->ink : T->dim;
        if (p < 32768) plus(x, y, c); else gfx_px(x, y, c);
    }
    char r[6], v[6]; snprintf(r, sizeof r, "%d", n); snprintf(v, sizeof v, "%d", w->value);
    ui_footer("RPT", r, "HI", HI[hi], "WHL", v, "", "");
}

/* ---------------------------------------------------------------- SWELL: the swell over a bar, the level now */
static void v_swell(const ui_model_t *m)
{
    const ui_wheel_t *w = &m->wheel;
    int len = w->swell * 142 / 384, ye = 66 - w->expr * 44 / 127, yp = 0;
    for (int x = 8; x < 150; x++) {
        int32_t k = len && x - 8 < len ? (x - 8) * 32768 / len : 32768;
        int y = 66 - ((((k * k) >> 15) * 44) >> 15);
        gfx_dither(x, y + 1, 1, 66 - y, T->line);
        if (x > 8) gfx_line(x - 1, yp, x, y, T->ink, false);
        yp = y;
    }
    gfx_line(8, ye, 149, ye, T->dim, true);
    gfx_rect(152, ye, 4, 67 - ye, T->accent);
    char t[10], e[6], vl[6], v[6];
    tenths(t, sizeof t - 1, w->swell * 10 / 96); strcat(t, "B");
    snprintf(e, sizeof e, "%d", w->expr); snprintf(vl, sizeof vl, "%d%%", w->vel); snprintf(v, sizeof v, "%d", w->value);
    ui_footer("TIM", t, "EXP", e, "VEL", vl, "WHL", v);
}

/* ---------------------------------------------------------------- SPREAD: five octaves, the span bracket */
static void v_spread(const ui_model_t *m)
{
    const ui_wheel_t *w = &m->wheel;
    int n = w->n < UI_TONES ? w->n : UI_TONES, x0 = 10, y0 = 42;
    char sr[12]; snprintf(sr, sizeof sr, "%d", w->spread);
    if (!n) { no_chord(); ui_footer("SPR", sr, "SPN", "--", "LO", "--", "HI", "--"); return; }
    int base = w->base[0] - w->base[0] % 12;
    for (int k = 0; k < 35; k++) {
        int mi = base + k / 7 * 12 + WHITE[k % 7], x = x0 + k * 4; bool on = lit(w, n, mi);
        gfx_rect(x, y0, 3, 25, on ? T->accent : T->surf);
        if (!on) gfx_dither(x, y0, 3, 25, T->line);
    }
    for (int o = 0; o < 5; o++) for (int b = 0; b < 5; b++) {
        int wi = BLACK[b], mi = base + o * 12 + WHITE[wi] + 1;
        gfx_rect(x0 + (o * 7 + wi + 1) * 4 - 1, y0, 2, 14, lit(w, n, mi) ? T->accent : T->line);
    }
    int mn = 127, mx = 0;
    for (int i = 0; i < n; i++) { if (w->notes[i] < mn) mn = w->notes[i]; if (w->notes[i] > mx) mx = w->notes[i]; }
    int xs[2];
    for (int e = 0; e < 2; e++) {                           /* key centres of the lowest and highest voice */
        int d = imin(59, (e ? mx : mn) - base), o = d / 12, pc = d % 12, wi = o * 7 + WHITE_OF[pc];
        xs[e] = WHITE[WHITE_OF[pc]] == pc ? x0 + wi * 4 + 1 : x0 + (wi + 1) * 4;
    }
    gfx_rect(xs[0], 36, xs[1] - xs[0] + 1, 1, T->ink); gfx_rect(xs[0], 36, 1, 4, T->ink); gfx_rect(xs[1], 36, 1, 4, T->ink);
    char sp[12], l[6], h[6];
    snprintf(sp, sizeof sp, "%d", mx - mn);
    int sx = 80 - ((gfx_text_w(sp, 3) + 2 + gfx_text_w("ST", 1)) >> 1);
    gfx_text("ST", gfx_text(sp, sx, 19, T->ink, 3) + 2, 29, T->dim, 1);
    ui_note_name(l, mn); ui_note_name(h, mx);
    ui_footer("SPR", sr, "SPN", sp, "LO", l, "HI", h);
}

/* ---------------------------------------------------------------- STRUM: six strings struck a roll apart */
static void v_strum(const ui_model_t *m)
{
    const ui_wheel_t *w = &m->wheel;
    uint32_t beat = m->pos >> 16, ph = m->pos & 0xFFFF;
    bool down = w->alt && (beat & 1);
    int32_t roll = (int32_t)((uint64_t)w->roll * m->bpm10 * 65536 / 600000);   /* ms per string -> beats, Q16 */
    int cur = -1;
    for (int i = 0; i < 6; i++) {
        int y = 18 + i * 9, j = down ? i : 5 - i;
        int32_t age = (int32_t)ph - j * roll;
        if (age < 0) { gfx_rect(24, y, 127, 1, T->line); continue; }
        if (age < 8192) cur = i;
        int amp = 2 - (age >> 13); amp = amp < 0 ? 0 : amp;
        for (int x = 24; x < 151; x++) gfx_px(x, y + ((gfx_sin((uint32_t)x * 3000 + ph * 6) * amp) >> 15), T->ink);
    }
    if (cur >= 0) gfx_rect(30, 18 + cur * 9 - 2, 3, 5, T->accent);
    gfx_rect(12, 18, 1, 46, T->dim);                        /* the stroke's direction */
    if (down) { gfx_rect(10, 61, 5, 1, T->ink); gfx_rect(11, 62, 3, 1, T->ink); gfx_px(12, 63, T->ink); }
    else { gfx_rect(10, 18, 5, 1, T->ink); gfx_rect(11, 17, 3, 1, T->ink); gfx_px(12, 16, T->ink); }
    char r[10], v[6]; snprintf(r, sizeof r, "%dMS", w->roll); snprintf(v, sizeof v, "%d", w->value);
    ui_footer("RLL", r, "DIR", w->alt ? "ALT" : "UP", "WHL", v, "", "");
}

/* ---------------------------------------------------------------- DENSITY: 16 steps split into their hits */
static void v_density(const ui_model_t *m)
{
    const ui_wheel_t *w = &m->wheel;
    int hits = imin(8, (1 << w->rate) * (1 + w->ratchet)), step = (int)(m->pos >> 14 & 15), bw = 8 / hits;
    char b[16], dv[12], rt[12], v[12];
    snprintf(b, sizeof b, "X%d", hits); gfx_text(b, 4, 19, T->ink, 3);
    for (int i = 0; i < 16; i++) for (int k = 0; k < hits; k++) {
        int h = 30 - k * 24 / hits;
        gfx_rect(2 + i * 10 + k * bw, 66 - h, bw > 1 ? bw - 1 : 1, h,
                 i == step && m->playing ? T->accent : i % 4 == 0 ? T->ink : T->dim);
    }
    snprintf(dv, sizeof dv, "X%d", 1 << w->rate); snprintf(rt, sizeof rt, "X%d", 1 + w->ratchet);
    snprintf(b, sizeof b, "%d", hits); snprintf(v, sizeof v, "%d", w->value);
    ui_footer("DIV", dv, "RAT", rt, "HIT", b, "WHL", v);
}

/* ---------------------------------------------------------------- STUTTER: the bar as a ring, the slice lit */
static void v_stutter(const ui_model_t *m)
{
    const ui_wheel_t *w = &m->wheel;
    const int cx = 80, cy = 39;
    int u = (int)(m->pos % 262144u * 96u / 65536u), sl = w->slice, s0 = sl ? u - u % sl : 0;
    for (int k = 0; k < 32; k++) {
        int x, y, ku = k * 12; bool cur = u / 12 == k;
        gfx_ring_pt(cx, cy, 24, 32, 49152, 65536, k, &x, &y);
        gfx_rect(x - 1, y - 1, cur ? 3 : 2, cur ? 3 : 2, cur ? T->ink : sl && ku >= s0 && ku < s0 + sl ? T->accent : T->line);
    }
    if (sl) for (int b = 0; b < 384; b += sl) {
        uint32_t a = (uint32_t)(49152 + b * 65536 / 384);
        for (int r = 18; r <= 20; r++) gfx_px(ring_x(cx, r, a), ring_y(cy, r, a), T->dim);
    }
    char name[12], v[6];
    if (sl) snprintf(name, sizeof name, "1/%d", 384 / sl); else snprintf(name, sizeof name, "OFF");
    gfx_text(name, cx - (gfx_text_w(name, 2) >> 1), cy - 4, sl ? T->ink : T->dim, 2);
    snprintf(v, sizeof v, "%d", w->value);
    ui_footer("SLC", name, "WHL", v, "", "", "", "");
}

/* ---------------------------------------------------------------- icons, 15 x 15 at (x, y) */
static void i_glide(int x, int y)
{
    gfx_rect(x, y + 3, 5, 1, T->ink); gfx_line(x + 5, y + 3, x + 9, y + 9, T->ink, false);
    gfx_line(x + 9, y + 9, x + 13, y + 11, T->ink, false); gfx_rect(x + 13, y + 10, 2, 2, T->accent);
}
static void i_bloom(int x, int y)
{
    gfx_rect(x + 7, y + 7, 1, 8, T->ink);
    for (int k = 0; k < 5; k++) { int px, py; gfx_ring_pt(x + 7, y + 5, 4, 5, 49152, 65536, k, &px, &py); gfx_rect(px, py, 2, 2, T->ink); }
    gfx_rect(x + 7, y + 5, 2, 2, T->accent);
}
static void i_shimmer(int x, int y) { plus(x + 3, y + 12, T->ink); plus(x + 8, y + 7, T->ink); plus(x + 12, y + 2, T->accent); }
static void i_swell(int x, int y)
{
    gfx_line(x, y + 7, x + 14, y + 1, T->ink, false); gfx_line(x, y + 7, x + 14, y + 13, T->ink, false);
    gfx_rect(x + 13, y + 5, 2, 5, T->accent);
}
static void i_strum(int x, int y)
{
    for (int k = 0; k < 4; k++) gfx_rect(x, y + 1 + k * 4, 15, 1, T->ink);
    gfx_line(x + 4, y + 14, x + 10, y, T->accent, false);
}
static void i_rise(int x, int y) { for (int k = 0; k < 4; k++) gfx_rect(x + k * 4, y + 12 - k * 4, 3, 2, k == 3 ? T->accent : T->ink); }
static void i_spread(int x, int y)
{
    static const int8_t TX[3] = { 1, 7, 13 };
    for (int i = 0; i < 3; i++) { gfx_line(x + 7, y + 14, x + TX[i], y + 2, T->ink, false); gfx_rect(x + TX[i] - 1, y + 1, 2, 2, T->accent); }
}
static void i_density(int x, int y)
{
    for (int k = 0; k < 4; k++) for (int j = 0; j <= k; j++) gfx_rect(x + k * 4, y + 13 - j * 3, 3, 2, k == 3 ? T->accent : T->ink);
}
static void i_stutter(int x, int y)
{
    for (int k = 0; k < 16; k++) { int px, py; gfx_ring_pt(x + 7, y + 7, 6, 16, 0, 65536, k, &px, &py); gfx_px(px, py, k < 4 ? T->accent : T->ink); }
    gfx_rect(x + 6, y + 6, 3, 3, T->ink);
}

static const struct { void (*view)(const ui_model_t *); void (*icon)(int, int); } FX_UI[] = {
    [WFX_GLIDE]   = { v_glide,   i_glide },
    [WFX_BLOOM]   = { v_bloom,   i_bloom },
    [WFX_RISE]    = { v_rise,    i_rise },
    [WFX_SHIMMER] = { v_shimmer, i_shimmer },
    [WFX_SWELL]   = { v_swell,   i_swell },
    [WFX_SPREAD]  = { v_spread,  i_spread },
    [WFX_STRUM]   = { v_strum,   i_strum },
    [WFX_DENSITY] = { v_density, i_density },
    [WFX_STUTTER] = { v_stutter, i_stutter },
};
_Static_assert(sizeof FX_UI / sizeof FX_UI[0] == WFX_COUNT, "every wheel effect has a view and an icon");

/* the view of the effect playing (or previewed) */
void ui_wheel(const ui_model_t *m)
{
    const ui_wheel_t *w = &m->wheel;
    if (w->fx < WFX_COUNT) FX_UI[w->fx].view(m);
}
void ui_wheel_icon(uint8_t fx, int x, int y) { if (fx < WFX_COUNT) FX_UI[fx].icon(x, y); }

/* PICKER (SHIFT held, the wheel moved): the catalogue as a column in wheel order (top of the travel at the top), the
 * zone under the wheel inverted, the effect playing marked; the one under the wheel previewed at half size */
void ui_picker(const ui_model_t *m, const uint16_t *fb)
{
    static uint16_t small[80 * 32];
    ui_wheel(m);                                            /* the previewed view, full size, to scale down */
    const uint16_t bg = T->bg;
    for (int y = 0; y < 32; y++) for (int x = 0; x < 80; x++) {
        uint16_t c = bg;
        for (int k = 0; k < 4 && c == bg; k++) {
            uint16_t v = fb[(8 + 2 * y + (k >> 1)) * W + 2 * x + (k & 1)];
            c = (uint16_t)(v >> 8 | v << 8);                /* the framebuffer is big-endian */
        }
        small[y * 80 + x] = c;
    }
    gfx_rect(0, 8, W, H - 8, bg);
    for (int r = 0; r < UI_FX; r++) {
        int f = UI_FX - 1 - r, y = 9 + r * 7; bool sel = f == m->pick.sel;
        char b[4];
        if (sel) gfx_rect(3, y, 67, 7, T->ink);
        snprintf(b, sizeof b, "%d", f + 1); gfx_text(b, 5, y + 1, sel ? bg : T->dim, 1);
        gfx_text(m->pick.names[f], 13, y + 1, sel ? bg : f == m->pick.cur ? T->ink : T->dim, 1);
        if (f == m->pick.cur) for (int c = 0; c < 3; c++) gfx_rect(64 + c, y + 1 + c, 1, 5 - 2 * c, sel ? bg : T->accent);
    }
    gfx_frame(75, 11, 82, 34, T->line);
    for (int y = 0; y < 32; y++) for (int x = 0; x < 80; x++) gfx_px(76 + x, 12 + y, small[y * 80 + x]);
    const char *nm = m->pick.names[m->pick.sel % UI_FX];
    gfx_text(nm, 116 - (gfx_text_w(nm, 2) >> 1), 50, T->ink, 2);
    gfx_rect(0, 71, W, 1, T->line);
    gfx_text("RELEASE SHIFT TO PLAY", 2, 74, T->dim, 1);
    char z[8]; snprintf(z, sizeof z, "%d/%d", m->pick.sel + 1, UI_FX);
    gfx_text(z, W - 2 - gfx_text_w(z, 1), 74, T->accent, 1);
}
