/* OPEN MPK4: UI engine core. Status strip, footer, popups (track switch, knob), value chasing, mod-wheel meter,
 * phosphor afterglow and the frame pacing; the screens are in ui_screens.c. Line for line the screen lab's renderer. */
#include <string.h>
#include "ui_int.h"

const theme_t *T = &EMBER;
uint32_t ui_chord_flash;

/* Popup: enter 140 ms ease-out cubic, hold 800 ms after the last touch, exit 110 ms ease-in. */
enum { ENTER_MS = 140, HOLD_MS = 800, EXIT_MS = 110 };
/* knob ring chase: share of the remaining distance covered in dt ms, Q16 (x += (t - x) * 0.35 per 60 Hz frame) */
static const uint16_t CHASE[51] = {
    0, 1672, 3302, 4890, 6437, 7945, 9415, 10847, 12242, 13602, 14927, 16218, 17477, 18703, 19898, 21062, 22197,
    23303, 24381, 25431, 26454, 27451, 28423, 29370, 30293, 31192, 32068, 32922, 33755, 34565, 35356, 36126, 36876,
    37607, 38320, 39015, 39691, 40351, 40993, 41620, 42230, 42824, 43404, 43969, 44519, 45055, 45578, 46087, 46583,
    47067, 47538,
};

static struct {
    int      theme;              /* theme of the last frame, -1 = none yet */
    bool     started, drawn_any;
    uint32_t last, drawn;        /* last call, last drawn frame */
    uint8_t  ov_kind;            /* open popup, POP_NONE = closed */
    uint32_t ov_t0, ov_last;
    uint32_t seen;               /* popup touch already taken */
    int32_t  disp;               /* knob ring position, Q12 of the range, -1 = not set */
    int      serial;             /* chord serial already seen, -1 = none */
} U;
static uint8_t glow[W * H / 4];  /* afterglow frames left, 2 bits per pixel */

void ui_init(void)
{
    U.theme = -1; U.started = false; U.drawn_any = false;
    U.ov_kind = POP_NONE; U.seen = 0; U.disp = -1; U.serial = -1;
}

void ui_note_name(char *b, int midi)
{
    static const char *const N[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    sprintf(b, "%s%d", N[midi % 12], midi / 12 - 2);
}

/* ---------------------------------------------------------------- shared chrome */
static void status(const ui_model_t *m, uint32_t now)
{
    static const char *const NAMES[SCR_COUNT] = { "HOME", "TRACKS", "CHORD", "WHEEL", "STEP", "ARP", "MENU" };
    char b[16];
    gfx_rect(0, 0, W, 7, T->bg);
    snprintf(b, sizeof b, "%02d", m->screen + 1); gfx_text(b, 2, 1, T->dim, 1);
    gfx_text(m->screen == SCR_WHEEL ? m->wheel.name : NAMES[m->screen], 12, 1, T->ink, 1);   /* the wheel: its effect */
    snprintf(b, sizeof b, "T%d %s", m->track + 1, m->tracks[m->track].name); gfx_text(b, 46, 1, tk(1), 1);
    int x = W - 2 - gfx_text_w("BPM", 1);
    gfx_text("BPM", x, 1, T->dim, 1);
    snprintf(b, sizeof b, "%d", (int)(((uint64_t)m->bpm10 * m->speed + 327680) / 655360));   /* tempo as played */
    x -= 2 + gfx_text_w(b, 1); gfx_text(b, x, 1, T->ink, 1);
    int beat = m->pos >> 16 & 3;
    bool early = (m->pos & 0xFFFF) < 16384;
    x -= 18;
    for (int i = 0; i < 4; i++)
        gfx_rect(x + i * 4, 2, 3, 3, i == beat && m->playing && early ? (i == 0 ? T->accent : T->ink) : T->line);
    bool writing = m->recording || m->overdub;
    if (writing ? now / 400 % 2 == 0 : m->armed) gfx_rect(x - 6, 2, 3, 3, T->accent);
    /* the clock: INT, EXT (following), WAIT (FOLLOW set, no clock coming); ">" while clock goes out */
    static const char *const CLK[3] = { "INT", "EXT", "WAIT" };
    int c = m->clock < 3 ? m->clock : CLK_INT, cx = x - 8;
    if (m->clock_out) { cx -= gfx_text_w(">", 1); gfx_text(">", cx, 1, T->accent, 1); cx -= 1; }
    cx -= gfx_text_w(CLK[c], 1);
    gfx_text(CLK[c], cx, 1, c == CLK_WAIT ? T->warn : c == CLK_EXT ? T->ink : T->dim, 1);
    gfx_rect(0, UI_STATUS_H - 1, W, 1, T->line);
}

void ui_footer(const char *l0, const char *v0, const char *l1, const char *v1,
               const char *l2, const char *v2, const char *l3, const char *v3)
{
    const char *c[4][2] = { { l0, v0 }, { l1, v1 }, { l2, v2 }, { l3, v3 } };
    gfx_rect(0, 71, W, 1, T->line);
    for (int i = 0; i < 4; i++) {
        int x = i * 40 + 2;
        gfx_text(c[i][0], x, 74, T->dim, 1);
        gfx_text(c[i][1], x + gfx_text_w(c[i][0], 1) + 3, 74, tk(i), 1);
    }
}

/* ---------------------------------------------------------------- popups (takeover of the hero zone), progress Q15 */

/* frame timestamps can precede a touch's timestamp, so progress is clamped and only the finished exit closes it */
static int32_t overlay_progress(uint32_t now)
{
    int32_t since = (int32_t)(now - U.ov_last);
    if (since < HOLD_MS) {
        int32_t d = (int32_t)(now - U.ov_t0);
        d = d < 0 ? 0 : d > ENTER_MS ? ENTER_MS : d;
        return ui_ease_out(d * 32768 / ENTER_MS);
    }
    int32_t d = since - HOLD_MS;
    return d >= EXIT_MS ? -1 : 32768 - ui_ease_in(d * 32768 / EXIT_MS);
}

static void overlay(const ui_model_t *m, uint32_t now)
{
    static const char *const OUT_LONG[] = { "USB", "DIN", "USB+DIN" };
    if (U.ov_kind == POP_NONE) return;
    int32_t p = overlay_progress(now);
    if (p < 0) { U.ov_kind = POP_NONE; return; }
    if (p == 0) return;
    gfx_clip(0, 8, (W * p + 16384) >> 15, 71);              /* revealed from the left */
    int ox = (6 * (32768 - p) + 16384) >> 15;               /* while sliding in 6 px */
    char b[24];
    gfx_rect(0, 8, W, 63, T->bg);
    if (U.ov_kind == POP_TRACK) {
        const ui_track_t *t = &m->tracks[m->track];
        snprintf(b, sizeof b, "%d", m->track + 1); gfx_text(b, 8 + ox, 15, tk(1), 9);
        gfx_text(t->name, 50 + ox, 16, T->ink, 3);
        snprintf(b, sizeof b, "CH %02d  %s", t->ch, OUT_LONG[t->out % 3]); gfx_text(b, 50 + ox, 37, T->dim, 1);
        for (int i = 0; i < UI_TRACKS; i++)
            gfx_rect(50 + ox + i * 8, 50, 6, 6, i == m->track ? T->accent : m->tracks[i].mute ? T->line : T->dim);
    } else if (U.ov_kind == POP_FX) {                     /* the effect picked: its zone number, name, icon, the zones */
        int f = m->pick.cur % UI_FX;
        snprintf(b, sizeof b, "%d", f + 1); gfx_text(b, 8 + ox, 15, tk(1), 9);
        gfx_text(m->pick.names[f], 50 + ox, 16, T->ink, 3);
        snprintf(b, sizeof b, "EFFECT %d OF %d", f + 1, UI_FX); gfx_text(b, 50 + ox, 37, T->dim, 1);
        ui_wheel_icon((uint8_t)f, 137 + ox, 34);
        for (int i = 0; i < UI_FX; i++) gfx_rect(50 + ox + i * 8, 50, 6, 6, i == f ? T->accent : T->dim);
    } else if (U.ov_kind == POP_MSG) {
        gfx_text(m->msg[0], 8 + ox, 13, T->dim, 1);
        int sc = 4;                                         /* largest size that fits the width */
        while (sc > 1 && 8 + gfx_text_w(m->msg[1], sc) > W - 4) sc--;
        gfx_text(m->msg[1], 8 + ox, 22, T->ink, sc);
    } else {
        char id[5], v[12];
        if (m->knob.num) snprintf(id, sizeof id, "K%d", m->knob.num); else id[0] = 0;
        if (m->knob.text[0]) snprintf(v, sizeof v, "%s", m->knob.text); else snprintf(v, sizeof v, "%ld", (long)m->knob.value);
        for (int i = 0; i < 24; i++) {
            int x, y; gfx_ring_pt(30 + ox, 40, 19, 24, 24576, 49152, i, &x, &y);
            gfx_rect(x - 1, y - 1, 2, 2, i * 4096 <= U.disp * 23 ? T->accent : T->line);
        }
        gfx_text(id, 30 + ox - (gfx_text_w(id, 1) >> 1), 38, T->dim, 1);
        if (id[0]) snprintf(b, sizeof b, "%s %s", id, m->knob.name); else snprintf(b, sizeof b, "%s", m->knob.name);
        gfx_text(b, 62 + ox, 13, T->dim, 1);
        int sc = 6, len = (int)strlen(v);                   /* largest size that fits with its unit */
        while (sc > 1 && 62 + len * 4 * sc + 1 + gfx_text_w(m->knob.unit, 1) > W - 2) sc--;
        int e = gfx_text(v, 62 + ox, 22, T->ink, sc);
        gfx_text(m->knob.unit, e + 1, 22 + 5 * sc - 6, T->dim, 1);
    }
    gfx_clip(0, 0, W, H);
}

/* phosphor afterglow: a pixel leaving ink/accent fades through dim, dim, line before reaching the background */
static void afterglow(uint16_t *fb)
{
#define BE(c) ((uint16_t)(((c) >> 8) | ((c) << 8)))
    const uint16_t ink = BE(T->ink), acc = BE(T->accent), bg = BE(T->bg), dim = BE(T->dim), line = BE(T->line);
    for (int q = 0; q < W * H / 4; q++) {                   /* 4 pixels per glow byte */
        uint16_t *p = fb + q * 4;
        unsigned g = glow[q], ng = 0;
        if (!g) {                                            /* nothing fading here: only lit pixels start a glow */
            for (int k = 0; k < 4; k++) if (p[k] == ink || p[k] == acc) ng |= 3u << (k * 2);
        } else for (int k = 0; k < 4; k++) {
            unsigned c = p[k], v = g >> (k * 2) & 3;
            if (c == ink || c == acc) v = 3;
            else if (v && c == bg) { p[k] = v > 1 ? dim : line; v--; }
            else v = 0;
            ng |= v << (k * 2);
        }
        glow[q] = (uint8_t)ng;
    }
#undef BE
}

/* ---------------------------------------------------------------- frame */
bool ui_frame(const ui_model_t *m, uint32_t now, uint16_t *fb)
{
    if (m->theme != U.theme) {
        U.theme = m->theme; T = THEMES[m->theme % N_THEMES];
        for (unsigned i = 0; i < sizeof glow; i++) glow[i] = 0;
    }
    int32_t dt = U.started ? (int32_t)(now - U.last) : 0;
    dt = dt < 0 ? 0 : dt > 50 ? 50 : dt;
    U.started = true; U.last = now;
    if (m->popup.kind != POP_NONE && m->popup.touch != U.seen) {
        U.seen = m->popup.touch;
        if (U.ov_kind == m->popup.kind) U.ov_last = m->popup.touch;
        else { U.ov_kind = m->popup.kind; U.ov_t0 = U.ov_last = m->popup.touch; }
    }
    int32_t span = m->knob.max - m->knob.min, v = 0;
    if (span > 0) { v = (int32_t)((int64_t)(m->knob.value - m->knob.min) * 4096 / span); v = v < 0 ? 0 : v > 4096 ? 4096 : v; }
    if (U.disp < 0) U.disp = v;
    else { int32_t s = (v - U.disp) * CHASE[dt] / 65536; U.disp = CHASE[dt] && !s ? v : U.disp + s; }
    if (m->chord.serial != U.serial) { U.serial = m->chord.serial; ui_chord_flash = now; }
    if (T->fps && U.drawn_any && (now - U.drawn) * T->fps < 1000) return false;
    U.drawn_any = true; U.drawn = now;

    gfx_begin(fb);
    gfx_ghost(T->ghost, T->line);
    uint32_t bt = now - m->boot.t0;
    bool boot = m->boot.on && bt < UI_BOOT_MS;
    if (!boot || ui_boot_reveal(bt)) {                       /* the live screen (under the boot layer as it dissolves) */
        gfx_rect(0, 0, W, H, T->bg);
        if (m->pick.on) ui_picker(m, fb);
        else switch (m->screen) {
        case SCR_HOME:   ui_home(m); break;
        case SCR_TRACKS: ui_tracks(m); break;
        case SCR_CHORD:  ui_chord(m, now); break;
        case SCR_WHEEL:  ui_wheel(m); break;
        case SCR_STEP:   ui_step(m); break;
        case SCR_ARP:    ui_arp(m); break;
        default:         ui_menu(m); break;
        }
        status(m, now);
        overlay(m, now);
        if (m->mod > 0) {                                    /* mod wheel: 2 px meter on the left edge, by the wheels */
            gfx_rect(0, 8, 2, 63, T->line);
            int h = (m->mod * 126 + 127) / 254;
            gfx_rect(0, 71 - h, 2, h, T->accent);
        }
    }
    if (boot) ui_boot(bt);
    if (T->glow) afterglow(fb);
    return true;
}
