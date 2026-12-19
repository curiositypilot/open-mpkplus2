/* OPEN MPK4 diagnostics (see diag.h). The hardware test page is the 40.01 bring-up readout, kept so every hardware
 * assumption can be rechecked on a unit running the real firmware. */
#include "diag.h"
#include "board.h"
#include "midi.h"
#include "app.h"
#include "gfx.h"
#include "tusb.h"
#include "at32f402_405.h"
#include <stdio.h>
#include <string.h>

#define NOTE_KEY0   48               /* key 0 (lowest C) = C3, the stock default octave: the KEY event's note field */
#define LEDTEST_MS  250

static bool hext, hello_due, open_;
static uint32_t reset_flags, uptime_s, sec_t, blk_last, blk_rate, frames;
static struct { uint32_t frame, midi, looper, storage; } worst;   /* us, this second */

void tud_mount_cb(void) { hello_due = true; }

static void dbg(uint8_t type, int n, const uint32_t *v, const uint8_t *w) { midi_debug(type, v, w, n); }

static void send_hello(void)
{
    char sn[17] = { 0 }; unit_serial(sn);
    uint32_t v[5 + 16] = { FW_VERSION_BCD, *(volatile uint32_t *)0xE0042000u, *(volatile uint16_t *)0x1FFFF7E0u,
                           hext, reset_flags };
    uint8_t w[5 + 16] = { 3, 5, 2, 1, 5 };
    for (int i = 0; i < 16; i++) { v[5 + i] = (uint8_t)sn[i]; w[5 + i] = 1; }
    dbg(DBG_HELLO, 21, v, w);
}

static uint32_t fps;
static void send_status(void)
{
    app_status_t a = app_status();
    uint32_t v[] = { uptime_s, fps, blk_rate, inputs_dropped(), matrix_dropped(), midi_usb_dropped(),
                     worst.frame, worst.midi, worst.looper, worst.storage, a.track, a.wheel_fx, a.wheel_amount,
                     midi_note_fixes() };
    static const uint8_t w[] = { 3, 2, 3, 3, 3, 3, 3, 3, 3, 3, 1, 1, 1, 3 };
    dbg(DBG_STATUS, (int)(sizeof w / sizeof w[0]), v, w);
    memset(&worst, 0, sizeof worst);
}

static void max_in(uint32_t *m, uint32_t v) { if (v > *m) *m = v; }
void diag_midi_wait(uint32_t us) { max_in(&worst.midi, us); }
void diag_storage_time(uint32_t us) { max_in(&worst.storage, us); }
void diag_looper_time(uint32_t us) { max_in(&worst.looper, us); }
void diag_frame(uint32_t us) { max_in(&worst.frame, us); frames++; }

void diag_init(bool hext_ok)
{
    hext = hext_ok;
    reset_flags = g_reset_flags;
    sec_t = g_ms;
}

void diag_poll(void)
{
    if (g_ms - sec_t >= 1000) {
        sec_t += 1000; uptime_s++;
        fps = frames; frames = 0;
        uint32_t b = adc_blocks(); blk_rate = b - blk_last; blk_last = b;
        send_status();
        if (uptime_s % 5 == 0) hello_due = true;
    }
    if (hello_due) { hello_due = false; send_hello(); }
}

/* ================================================================== hardware test page */
static int page;
enum { PAGE_MATRIX, PAGE_KNOBS, PAGE_PADS, PAGE_ADC, PAGE_SYSTEM, N_PAGES };
static const char *const PAGE_NAMES[N_PAGES] = { "MATRIX", "KNOBS", "PADS", "ADC", "SYSTEM" };
static int32_t knob_count[N_KNOBS], enc_total;
static int16_t wheel_out[2]; static uint16_t wheel_filt[2];
static bool pedal;
static char last_ev[44];

/* LED test: every pad slot, then every button LED, from the board's LED map */
typedef struct { uint8_t led, group, index, slot; } ledstep_t;   /* group 0 = pad, 1 = button */
static ledstep_t steps[8 * 3 + N_BUTTONS * 2];
static int n_steps, step = -1;
static uint32_t step_t;

static void ledtest_start(void)
{
    n_steps = 0;
    for (int p = 0; p < 8; p++) for (int s = 0; s < 3; s++) steps[n_steps++] = (ledstep_t){ PAD_LEDS[p][s], 0, (uint8_t)p, (uint8_t)s };
    for (int b = 0; b < N_BUTTONS; b++) for (int s = 0; s < 2; s++)
        if (BTN_LEDS[b][s] != NO_LED) steps[n_steps++] = (ledstep_t){ BTN_LEDS[b][s], 1, (uint8_t)b, (uint8_t)s };
    for (int n = 0; n < LED_COUNT; n++) led_set(n, 0);
    step = 0; step_t = g_ms - LEDTEST_MS;
}

static void leds(void)
{
    if (step >= 0) {
        if (g_ms - step_t < LEDTEST_MS) return;
        if (step > 0) led_set(steps[step - 1].led, 0);
        if (step == n_steps) { step = -1; return; }
        const ledstep_t *s = &steps[step];
        led_set(s->led, LED_MAX);
        uint32_t v[] = { (uint32_t)step, s->led, s->group, s->index, s->slot }; uint8_t w[] = { 1, 1, 1, 1, 1 };
        dbg(DBG_LEDTEST, 5, v, w);
        step_t = g_ms; step++;
        return;
    }
    for (int p = 0; p < 8; p++) for (int s = 0; s < 3; s++) led_set(PAD_LEDS[p][s], pad_down(p) ? LED_MAX : 0);
    for (int b = 0; b < N_BUTTONS; b++) for (int s = 0; s < 2; s++)
        if (BTN_LEDS[b][s] != NO_LED) led_set(BTN_LEDS[b][s], button_down(b) ? LED_MAX : 0);
}

void diag_open(void)
{
    open_ = true; page = 0;
    inputs_raw(true);
    for (int n = 0; n < LED_COUNT; n++) led_set(n, 0);
    strcpy(last_ev, "TURN: PAGE  PUSH: EXIT");
}

bool diag_event(const input_ev_t *e)
{
    switch (e->type) {
    case EV_MATRIX: {
        uint32_t v[] = { e->a, e->b, e->v }; uint8_t w[] = { 1, 2, 2 };
        dbg(DBG_MATRIX, 3, v, w);
        break; }
    case EV_KEY_ON: case EV_KEY_OFF: {
        bool on = e->type == EV_KEY_ON;
        uint32_t v[] = { e->a, (uint32_t)(NOTE_KEY0 + e->a), on, e->b, e->v, (uint32_t)e->d }; uint8_t w[] = { 1, 1, 1, 1, 2, 1 };
        dbg(DBG_KEY, 6, v, w);
        if (on) snprintf(last_ev, sizeof last_ev, "KEY %d V%d DT %d.%02dMS%s", e->a, e->b, e->v / 50, e->v % 50 * 2,
                         e->d ? " ODD1ST" : "");
        break; }
    case EV_BTN_DOWN: case EV_BTN_UP: {
        bool down = e->type == EV_BTN_DOWN;
        uint32_t v[] = { e->a, down }; uint8_t w[] = { 1, 1 };
        dbg(DBG_BUTTON, 2, v, w);
        if (down) snprintf(last_ev, sizeof last_ev, "BTN %d %s", e->a, BTN_NAMES[e->a][0] ? BTN_NAMES[e->a] : "UNMAPPED");
        if (!down && e->a == BTN_ENC_PUSH) {
            if (button_down(BTN_SHIFT)) ledtest_start();                 /* SHIFT + push: LED test */
            else { open_ = false; inputs_raw(false); step = -1; return false; }   /* push: back to the app */
        }
        break; }
    case EV_KNOB: {
        knob_count[e->a] += e->d;
        int32_t c = knob_count[e->a]; c = c < 0 ? 0 : c > 127 ? 127 : c;
        uint32_t v[] = { e->a, (uint32_t)(e->d + 8192), (uint32_t)(knob_count[e->a] + (1 << 20)), (uint32_t)c };
        uint8_t w[] = { 1, 2, 3, 1 };
        dbg(DBG_KNOB, 4, v, w);
        snprintf(last_ev, sizeof last_ev, "K%d %+d COUNT %ld", e->a + 1, e->d, (long)knob_count[e->a]);
        break; }
    case EV_ENC: {
        enc_total += e->d;
        page = ((page + e->d) % N_PAGES + N_PAGES) % N_PAGES;
        uint32_t v[] = { (uint32_t)(e->d + 8192), (uint32_t)(enc_total + (1 << 20)), enc_ab() }; uint8_t w[] = { 2, 3, 1 };
        dbg(DBG_ENC, 3, v, w);
        snprintf(last_ev, sizeof last_ev, "ENC %+d = %ld", e->d, (long)enc_total);
        break; }
    case EV_PAD_ON: case EV_PAD_OFF: {
        bool on = e->type == EV_PAD_ON;
        uint32_t v[] = { e->a, on, e->b, e->v }; uint8_t w[] = { 1, 1, 1, 2 };
        dbg(DBG_PAD, 4, v, w);
        if (on) snprintf(last_ev, sizeof last_ev, "PAD %d V%d PEAK %d", e->a + 1, e->b, e->v);
        break; }
    case EV_WHEEL: {
        wheel_out[e->a] = e->d; wheel_filt[e->a] = e->v;
        uint32_t v[] = { e->a, e->v, (uint32_t)(e->d + 8192) }; uint8_t w[] = { 1, 2, 2 };
        dbg(DBG_WHEEL, 3, v, w);
        break; }
    case EV_PEDAL: {
        pedal = e->b;
        uint32_t v[] = { e->b }; uint8_t w[] = { 1 };
        dbg(DBG_PEDAL, 1, v, w);
        snprintf(last_ev, sizeof last_ev, "PEDAL PIN %s", e->b ? "HIGH" : "LOW");
        break; }
    case EV_ADC: {
        uint32_t v[] = { e->a, e->b, e->v }; uint8_t w[] = { 1, 1, 2 };
        dbg(DBG_ADC, 3, v, w);
        break; }
    }
    return true;
}

/* ---------------- drawing (EMBER, the bring-up look) */
static const theme_t *T = &EMBER;
static char tb[48];
#define TXT(x, y, c, ...) (snprintf(tb, sizeof tb, __VA_ARGS__), gfx_text(tb, x, y, c, 1))

static void draw_matrix(void)
{
    for (int l = 0; l < MX_LINES; l++) {
        uint8_t st = matrix_state(l);
#ifdef BOARD_PLUS2
        for (int b = 0; b < 8; b++) gfx_rect(3 + l * 6, 11 + b * 7, 5, 6, st >> b & 1 ? T->accent : T->line);
    }
    gfx_text("R0-9 KEYS 10-12 BTN", 3, 67, T->dim, 1);
#else
        for (int b = 0; b < 8; b++) gfx_rect(3 + l * 7, 11 + b * 7, 6, 6, st >> b & 1 ? T->accent : T->line);
    }
    gfx_text("L0-7 KEYS 8-10 BTN", 3, 67, T->dim, 1);
#endif
    int y = 11;
    TXT(84, y, T->ink, "ENC %ld AB %d", (long)enc_total, enc_ab()); y += 8;
    TXT(84, y, T->ink, "PUSH %d SHIFT %d", button_down(BTN_ENC_PUSH), button_down(BTN_SHIFT)); y += 8;
    TXT(84, y, T->ink, "PEDAL PIN %d", pedal); y += 8;
    int n = 0; for (int k = 0; k < N_KEYS; k++) n += key_down(k);
    TXT(84, y, T->ink, "KEYS DOWN %d", n); y += 8;
    for (int b = 0; b < N_BUTTONS; b++) if (button_down(b)) { TXT(84, y, T->accent, "%s", BTN_NAMES[b][0] ? BTN_NAMES[b] : "UNMAPPED"); break; }
}

static void draw_knobs(void)
{
    for (int k = 0; k < N_KNOBS; k++) TXT(3 + (k / 4) * 78, 11 + (k % 4) * 7, T->ink, "K%d %+5ld", k + 1, (long)knob_count[k]);
    TXT(3, 41, T->ink, "PITCH RAW %4d BEND %+d", wheel_filt[WHEEL_PITCH], wheel_out[WHEEL_PITCH]);
    TXT(3, 48, T->ink, "MOD   RAW %4d OUT %d", wheel_filt[WHEEL_MOD], wheel_out[WHEEL_MOD]);
    for (int w = 0; w < 2; w++)
        TXT(3, 55 + w * 7, T->dim, "CAL %s %d/%d/%d", w ? "MOD" : "PB", g_wheel_cal[w].min, g_wheel_cal[w].centre, g_wheel_cal[w].max);
}

static void draw_pads(void)
{
    for (int p = 0; p < 8; p++) {
        int x = 3 + p * 19, v = pad_raw(p) >> 2, h = v * 40 / 1023;
        gfx_rect(x, 11, 14, 40, T->surf);
        gfx_rect(x, 51 - h, 14, h, pad_down(p) ? T->accent : T->dim);
        TXT(x, 54, T->ink, "P%d", p + 1);
        TXT(x, 61, T->ink, "%d", v);
    }
}

static void draw_adc(void)
{
    for (int m = 0; m < MUX_N; m++) TXT(18 + m * 17, 10, T->dim, "Y%d", m);
    for (int c = 0; c < ADC_CH; c++) {
        TXT(3, 17 + c * 7, T->dim, "A%d", c);
        for (int m = 0; m < MUX_N; m++) TXT(18 + m * 17, 17 + c * 7, T->ink, "%d", adc_raw(c, m));
    }
    TXT(3, 61, T->dim, "BLOCKS/S %lu", (unsigned long)blk_rate);
}

static void draw_system(void)
{
    char sn[17] = { 0 }; unit_serial(sn);
    int y = 11;
    TXT(3, y, T->ink, "IDCODE %08lX", (unsigned long)*(volatile uint32_t *)0xE0042000u); y += 7;
    TXT(3, y, T->ink, "FLASH %dK  HEXT %s", *(volatile uint16_t *)0x1FFFF7E0u, hext ? "OK" : "FAIL"); y += 7;
    TXT(3, y, T->ink, "RESET FLAGS %08lX", (unsigned long)reset_flags); y += 7;
    TXT(3, y, T->ink, "USB %s  SN %s", tud_mounted() ? "MOUNTED" : "NOT MOUNTED", sn[0] ? sn : "NONE"); y += 7;
    TXT(3, y, T->ink, "UP %lus  FPS %lu", (unsigned long)uptime_s, (unsigned long)fps); y += 7;
    TXT(3, y, T->dim, "DROP EV %lu MX %lu USB %lu", (unsigned long)inputs_dropped(), (unsigned long)matrix_dropped(),
        (unsigned long)midi_usb_dropped()); y += 7;
    gfx_text("SHIFT+PUSH: LED TEST", 3, y, T->dim, 1);
}

void diag_draw(uint16_t *fb)
{
    leds();
    gfx_begin(fb);
    gfx_ghost(false, 0);
    gfx_rect(0, 0, LCD_W, LCD_H, T->bg);
    gfx_frame(0, 0, LCD_W, LCD_H, T->accent);          /* all four edges visible = window and row offset right */
    TXT(3, 2, T->ink, "HARDWARE TEST %X.%02X", FW_VERSION_BCD >> 8, FW_VERSION_BCD & 0xFF);
    snprintf(tb, sizeof tb, "%d/%d %s %luFPS", page + 1, N_PAGES, PAGE_NAMES[page], (unsigned long)fps);
    gfx_text(tb, LCD_W - 3 - gfx_text_w(tb, 1), 2, T->dim, 1);
    gfx_rect(1, 8, LCD_W - 2, 1, T->line);
    switch (page) {
    case PAGE_MATRIX: draw_matrix(); break;
    case PAGE_KNOBS: draw_knobs(); break;
    case PAGE_PADS: draw_pads(); break;
    case PAGE_ADC: draw_adc(); break;
    default: draw_system(); break;
    }
    gfx_rect(1, 71, LCD_W - 2, 1, T->line);
    if (step > 0) {
        const ledstep_t *s = &steps[step - 1];
        if (s->group == 0) TXT(3, 73, T->warn, "LED TEST PAD%d SLOT%d BIT%02X", s->index + 1, s->slot, s->led);
        else TXT(3, 73, T->warn, "LED TEST %s%s", BTN_NAMES[s->index], s->slot ? " 2ND" : "");
    } else gfx_text(last_ev, 3, 73, T->accent, 1);
}
