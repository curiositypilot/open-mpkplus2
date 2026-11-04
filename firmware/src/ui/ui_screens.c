/* OPEN MPK4: the screens (HOME, TRACKS, CHORD, STEP, ARP, MENU; the wheel's are in ui_wheel.c), line for line the
 * screen lab's renderer.
 * Hero zone y 8..70 between the status strip and the footer; one focal element each. */
#include "ui_int.h"

static int fdiv(int a, int b) { int q = a / b; return (a % b && (a < 0) != (b < 0)) ? q - 1 : q; }   /* floor */

/* ---------------------------------------------------------------- HOME: key, scale, style, bar ring, chord pads */
void ui_home(const ui_model_t *m)
{
    char b[24];
    int nx = 4 + gfx_text_w(m->key, 6) + 3;                 /* names start after the hero key */
    gfx_text(m->key, 4, 12, T->ink, 6);
    gfx_text(m->scale, nx, 12, T->ink, nx + gfx_text_w(m->scale, 2) <= 113 ? 2 : 1);   /* 113: clear of the bar ring */
    gfx_text(m->style, nx, 26, T->ink, 1);
    const ui_track_t *t = &m->tracks[m->track];
    gfx_rect(nx, 34, 11, 7, tk(1));
    snprintf(b, sizeof b, "T%d", m->track + 1); gfx_text(b, nx + 1, 35, T->bg, 1);
    snprintf(b, sizeof b, "%s  CH %02d", t->name, t->ch); gfx_text(b, nx + 15, 35, T->ink, 1);
    int step = (m->pos >> 14) & 15;
    uint32_t loop = m->loop_len ? m->loop_len : 1, lp = loop * 16384u;
    snprintf(b, sizeof b, "%d/%d", (int)((m->pos % lp) / 262144) + 1, (int)((loop + 15) / 16));
    for (int k = 0; k < 16; k++) {
        int x, y; gfx_ring_pt(134, 29, 18, 16, 49152, 65536, k, &x, &y);
        gfx_rect(x - 1, y - 1, 2, 2, k == step ? T->accent : k < step ? T->ink : T->line);
    }
    gfx_text(b, 134 - (gfx_text_w(b, 1) >> 1), 25, T->ink, 1);
    gfx_text("BAR", 134 - (gfx_text_w("BAR", 1) >> 1), 31, T->dim, 1);
    gfx_text(m->now, 4, 43, T->accent, 1);                 /* what is played now, under the key */
    bool pulse = m->playing && (m->pos & 0xFFFF) < 8192;
    for (int i = 0; i < UI_PADS; i++) {
        int x = i * 20 + 1;
        if (i == m->chord.pad) {
            gfx_rect(x, 50, 18, 18, T->surf); gfx_dither(x, 50, 18, 18, T->line);
            gfx_frame(x, 50, 18, 18, pulse ? T->accent : T->ink);
        } else gfx_frame(x, 50, 18, 18, T->line);
        gfx_text(m->pads[i], x + 9 - (gfx_text_w(m->pads[i], 1) >> 1), 57, i == m->chord.pad ? T->accent : T->dim, 1);
    }
    snprintf(b, sizeof b, "%+d", m->octave);
    ui_footer("KEY", m->key, "SCL", m->scale_short, "PAD", m->voicing, "OCT", b);
}

/* ---------------------------------------------------------------- TRACKS: 8 lanes of 32 steps */
static void lane(const ui_track_t *t, int y, bool act, bool playing, int step)
{
    uint32_t any = t->on | t->tie;
    int col = step % 32, hs = 32, he = -1;                  /* the note under the playhead */
    if (playing && (any >> col & 1)) {
        hs = col; while (hs > 0 && (t->tie >> hs & 1)) hs--;
        he = col; while (he < 31 && (t->tie >> (he + 1) & 1)) he++;
    }
    for (int s = 0; s < 32; s++) {
        if (!(any >> s & 1)) continue;
        int w = s < 31 && (t->tie >> (s + 1) & 1) ? 4 : 3;
        gfx_rect(20 + s * 4, y + 2, w, 3, t->mute ? T->line : s >= hs && s <= he ? T->accent : act ? T->ink : T->dim);
    }
}

void ui_tracks(const ui_model_t *m)
{
    static const char *const OUT_SHORT[] = { "USB", "DIN", "BOTH" };
    char b[8], c[8], l[8];
    for (int i = 0; i < UI_TRACKS; i++) {
        const ui_track_t *t = &m->tracks[i];
        int y = 8 + i * 8;
        bool act = i == m->track;
        snprintf(b, sizeof b, "T%d", i + 1);
        if (act) { gfx_rect(0, y, 16, 7, tk(1)); gfx_text(b, 2, y + 1, T->bg, 1); }
        else gfx_text(b, 2, y + 1, t->mute ? T->line : T->dim, 1);
        if (t->solo) gfx_text("S", 12, y + 1, T->accent, 1); else if (t->mute) gfx_text("M", 12, y + 1, T->warn, 1);
        lane(t, y, act, m->playing, (int)(t->head >> 8));
        snprintf(b, sizeof b, "%02d", t->ch); gfx_text(b, 151, y + 1, act ? T->ink : T->line, 1);
    }
    const ui_track_t *a = &m->tracks[m->track];
    uint32_t len = a->len ? a->len : 1;
    gfx_rect(20 + (int)((a->head >> 6) % 128), 8, 1, 63, T->accent);   /* the active track's own playhead */
    snprintf(b, sizeof b, "%d", m->track + 1);
    snprintf(c, sizeof c, "%02d", a->ch);
    if (len % 16) snprintf(l, sizeof l, "%dS", (int)len); else snprintf(l, sizeof l, "%dB", (int)len / 16);
    ui_footer("TRK", b, "CH", c, "OUT", OUT_SHORT[a->out % 3], "LEN", l);
}

/* ---------------------------------------------------------------- CHORD: name, next, 2-octave keyboard */
void ui_chord(const ui_model_t *m, uint32_t now)
{
    static const uint8_t WHITE[7] = { 0, 2, 4, 5, 7, 9, 11 }, BLACK[5] = { 0, 1, 3, 4, 5 };
    char b[16];
    int press = (int32_t)(now - ui_chord_flash) < 90 ? 1 : 0;
    int nx = 156 - gfx_text_w(m->chord.next, 2), nl = 156 - gfx_text_w("NEXT", 1);
    if (nl < nx) nx = nl;
    int sc = 4; while (sc > 2 && 4 + gfx_text_w(m->chord.name, sc) > nx - 4) sc--;
    gfx_text(m->chord.name, 4, 12, T->ink, sc);
    snprintf(b, sizeof b, "%-4s%s", m->chord.roman, m->chord.quality); gfx_text(b, 4, 34, T->dim, 1);
    gfx_text("NEXT", 156 - gfx_text_w("NEXT", 1), 12, T->dim, 1);
    gfx_text(m->chord.next, 156 - gfx_text_w(m->chord.next, 2), 19, T->dim, 2);
    const uint8_t *tones = m->chord.tones;
    int n = m->chord.n_tones < UI_TONES ? m->chord.n_tones : UI_TONES, lo = n ? 127 : 60;
    for (int i = 0; i < n; i++) if (tones[i] < lo) lo = tones[i];
    int base = lo - lo % 12, x0 = 3, y0 = 42;
    bool root_on = m->playing && (m->pos & 0xFFFF) * 5 < 65536;
    for (int w = 0; w < 14; w++) {
        int midi = base + w / 7 * 12 + WHITE[w % 7], x = x0 + w * 11;
        bool lit = false; for (int i = 0; i < n; i++) lit |= tones[i] == midi;
        int dy = lit ? press : 0;
        gfx_rect(x, y0 + dy, 10, 27 - dy, lit ? T->accent : T->surf);
        if (!lit) gfx_dither(x, y0, 10, 27, T->line);
        if (lit && midi == tones[0] && root_on) gfx_frame(x, y0 + dy, 10, 27 - dy, T->ink);
    }
    for (int k = 0; k < 5; k++) for (int o = 0; o < 2; o++) {
        int wi = BLACK[k], midi = base + o * 12 + WHITE[wi] + 1, x = x0 + (o * 7 + wi + 1) * 11 - 4;
        bool lit = false; for (int i = 0; i < n; i++) lit |= tones[i] == midi;
        gfx_rect(x, y0, 7, 16, lit ? T->accent : T->bg); gfx_frame(x, y0, 7, 16, lit ? T->accent : T->line);
    }
    char inv[6], oct[6];
    snprintf(inv, sizeof inv, "%d", m->inversion); snprintf(oct, sizeof oct, "%+d", m->octave);
    ui_footer("PAD", m->voicing, "INV", inv, "STY", m->style_short, "OCT", oct);
}

/* ---------------------------------------------------------------- STEP: 16 cells, pitch bars, selection; on top the
 * steps the pads edit, the track length and a dot per 8-step page */
void ui_step(const ui_model_t *m)
{
    const ui_step_t *st = m->steps;
    const ui_track_t *a = &m->tracks[m->track];
    int len = a->len ? a->len : 1, abs = (int)(a->head >> 8) - m->step_view;
    int ph = m->playing && abs >= 0 && abs < UI_STEPS ? abs : -1;
    int lo = 255; for (int i = 0; i < UI_STEPS; i++) if (st[i].on && st[i].note < lo) lo = st[i].note;
    char b[24];
    int first = m->step_view + m->pad_cell, last = first + UI_PAD_STEPS < len ? first + UI_PAD_STEPS : len;
    snprintf(b, sizeof b, "%d-%d/%d", first + 1, last, len); gfx_text(b, 2, 10, T->ink, 1);
    int pages = (len + UI_PAD_STEPS - 1) / UI_PAD_STEPS, sp = pages <= 16 ? 4 : 3, x0 = 158 - pages * sp;
    for (int p = 0; p < pages; p++) gfx_rect(x0 + p * sp, 11, sp - 1, 2, p == first / UI_PAD_STEPS ? T->accent : T->line);
    gfx_rect(m->pad_cell * 10, 62, UI_PAD_STEPS * 10 - 1, 1, T->dim);
    for (int i = 0; i < UI_STEPS && m->step_view + i < len; i++) {
        const ui_step_t *n = st[i].on ? &st[i] : 0;
        int x = i * 10, y = 48;
        if (n) {
            int h = 4 + (((n->note - lo) * 3) >> 1); if (h > 26) h = 26;
            uint16_t c = n->vel > 96 ? T->ink : T->dim;
            for (int j = 0; j < h; j += 2) gfx_rect(x + 2, 44 - j, 5, 1, i == ph ? T->accent : c);
        }
        if (i == ph) gfx_rect(x, y, 9, 12, T->accent);
        else if (n && n->prob < 100) { gfx_frame(x, y, 9, 12, T->ink); gfx_dither(x + 1, y + 1, 7, 10, T->ink); }
        else if (n && n->ratchet > 1) {
            int r = n->ratchet < 5 ? n->ratchet : 5, p = 10 / r;
            for (int k = 0; k < r; k++) gfx_rect(x + k * p, y, p - 1, 12, T->ink);
        }
        else if (n) gfx_rect(x, y, 9, 12, T->ink);
        else gfx_px(x + 4, y + 6, T->dim);
        if (n && n->accent) gfx_rect(x, y - 2, 9, 1, T->warn);
        if (i % 4 == 0) { snprintf(b, sizeof b, "%d", m->step_view + i + 1); gfx_text(b, x + 1, 64, T->dim, 1); }
    }
    static const int8_t BR[4][2] = { { -1, 46 }, { 8, 46 }, { -1, 61 }, { 8, 61 } };
    int sx = m->step_sel * 10;
    for (int k = 0; k < 4; k++) {
        int ox = BR[k][0], oy = BR[k][1];
        gfx_rect(sx + ox, oy, 2, 1, T->warn); gfx_rect(sx + ox + (ox < 0 ? 0 : 1), oy + (oy < 50 ? 0 : -1), 1, 2, T->warn);
    }
    const ui_step_t *n = &st[m->step_sel % UI_STEPS];
    if (!n->on) { ui_footer("NOTE", "--", "VEL", "--", "GATE", "--", "PRB", "--"); return; }
    char nn[6], v[6], g[6], p[6];
    ui_note_name(nn, n->note);
    snprintf(v, sizeof v, "%d", n->vel); snprintf(g, sizeof g, "%d", n->gate); snprintf(p, sizeof p, "%d%%", n->prob);
    ui_footer("NOTE", nn, "VEL", v, "GATE", g, "PRB", p);
}

/* ---------------------------------------------------------------- ARP: note ladder in octave bands, play path */
void ui_arp(const ui_model_t *m)
{
    int N = m->arp.len < UI_ARP_MAX ? m->arp.len : UI_ARP_MAX, O = m->arp.octaves > 1 ? m->arp.octaves : 1, bh = 63 / O;
    const uint8_t *seq = m->arp.seq;
    for (int b = 0; b < O; b++) if ((O - b - 1) & 1) gfx_dither(0, 8 + b * bh, W, bh, T->line);  /* top = highest */
    int R = 0;                                               /* distinct pitches */
    for (int k = 0; k < N; k++) { bool seen = false; for (int j = 0; j < k; j++) seen |= seq[j] == seq[k]; R += !seen; }
    int sp = N > 1 ? 133 / (N - 1) : 0, half = N > 1 ? ((sp - 2) >> 1 < 4 ? (sp - 2) >> 1 : 4) : 4;
    int sw = N > 1 ? fdiv((m->arp.swing - 50) * (sp - 1) * 2 + 50, 100) : 0;
    int xs[UI_ARP_MAX], ys[UI_ARP_MAX];
    for (int k = 0; k < N; k++) {
        int rank = 0;                                        /* distinct pitches below this one */
        for (int j = 0; j < N; j++) {
            bool first = true; for (int i = 0; i < j; i++) first &= seq[i] != seq[j];
            rank += first && seq[j] < seq[k];
        }
        xs[k] = 12 + (N > 1 ? k * 133 / (N - 1) : 0) + (k & 1 ? sw : 0);
        ys[k] = R > 1 ? 64 - (rank * 231 + 5 * (R - 1) - 1) / (5 * (R - 1)) : 64;
    }
    for (int k = 1; k < N; k++) gfx_line(xs[k - 1], ys[k - 1], xs[k], ys[k], T->dim, true);
    char b[8];
    for (int k = 0; k < N; k++) {
        bool on = k == m->arp.cur;
        gfx_rect(xs[k] - half, ys[k] - 1, 2 * half + 1, on ? 3 : 2, on ? T->accent : T->ink);
        if (on) { ui_note_name(b, seq[k]); gfx_text(b, xs[k] - (gfx_text_w(b, 1) >> 1), ys[k] - 8, T->accent, 1); }
    }
    for (int k = 0; k < O; k++) { snprintf(b, sizeof b, "OCT %d", O - k); gfx_text(b, 2, 10 + k * bh, T->dim, 1); }
    char s[6], o[6];
    snprintf(s, sizeof s, "%d", m->arp.swing); snprintf(o, sizeof o, "%d", m->arp.octaves);
    ui_footer("DIV", m->arp.div, "SWG", s, "MODE", m->arp.mode, "OCT", o);
}

/* ---------------------------------------------------------------- MENU: tabs along the footer (the open one inverted);
 * a 5-row list, the selection an ink bar, the value being changed in the accent colour; a scroll mark on the right edge */
static void tabs(const ui_model_t *m)
{
    gfx_rect(0, 71, W, 1, T->line);
    for (int i = 0; i < UI_MENU_TABS; i++) {
        const char *t = m->menu.tabs[i]; int x = i * 40 + 2;
        if (i == m->menu.tab) { gfx_rect(x - 2, 72, gfx_text_w(t, 1) + 4, 8, T->ink); gfx_text(t, x, 74, T->bg, 1); }
        else gfx_text(t, x, 74, T->dim, 1);
    }
}

void ui_menu(const ui_model_t *m)
{
    for (int r = 0; r < UI_MENU_ROWS; r++) {
        int i = m->menu.top + r, y = 10 + r * 12;
        if (i >= m->menu.count) break;
        bool sel = i == m->menu.sel;
        if (sel) gfx_rect(2, y - 2, W - 8, 11, T->ink);
        gfx_text(m->menu.name[r], 5, y, sel ? T->bg : T->dim, 1);
        int vx = W - 8 - gfx_text_w(m->menu.value[r], 1);
        if (sel && m->menu.edit) { gfx_rect(vx - 3, y - 2, W - 8 - vx + 3, 11, T->accent); gfx_text(m->menu.value[r], vx, y, T->bg, 1); }
        else gfx_text(m->menu.value[r], vx, y, sel ? T->bg : T->ink, 1);
    }
    int n = m->menu.count ? m->menu.count : 1, h = 60 * UI_MENU_ROWS / (n > UI_MENU_ROWS ? n : UI_MENU_ROWS);
    gfx_rect(W - 3, 9, 1, 60, T->line);
    gfx_rect(W - 3, 9 + 60 * m->menu.top / n, 1, h, T->accent);
    tabs(m);
}
