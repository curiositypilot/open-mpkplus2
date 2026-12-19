/* OPEN MPK4, Plus II port: probe mode (probe.h has the stream format and the ways in). Board layer + TinyUSB only. */
#ifdef PROBE_MODE
#include "probe.h"
#include "board.h"
#include "gfx.h"
#include "tusb.h"
#include "at32f402_405.h"
#include <stdlib.h>
#include <string.h>

void usb_init(void);

enum { T_HELLO = 1, T_MATRIX, T_ADC, T_ENC, T_PEDAL, T_ADCSNAP, T_MXSNAP };
enum { CMD_LED = 0x10, CMD_THRESH = 0x12 };
#define PROBE_PROTOCOL 1
#ifdef BOARD_PLUS2
#define PROBE_BOARD 2
#else
#define PROBE_BOARD 1
#endif

static bool requested;
void probe_request(void) { requested = true; }
bool probe_requested(void) { return requested; }

#ifdef PROBE_ALWAYS
bool probe_wanted(void) { return true; }
#else
static void wait_ms(uint32_t ms) { uint32_t t0 = g_ms; while (g_ms - t0 < ms) wdt_feed(); }

bool probe_wanted(void)
{
    /* a full matrix scan takes well under a millisecond: three looks, 20 ms apart, must all see something closed */
    wait_ms(40);
    for (int pass = 0; pass < 3; pass++) {
        uint8_t any = 0;
        for (int l = 0; l < MX_LINES; l++) any |= matrix_state(l);
        if (!any) return false;
        wait_ms(20);
    }
    return true;
}
#endif

/* ---------------- output: whole messages into a ring, the ring into the MIDI endpoint as it takes them */
#define TXQ 4096
static uint8_t txq[TXQ]; static uint16_t tx_head, tx_tail; static uint32_t tx_drop;
static uint16_t tx_free(void) { return (uint16_t)((tx_tail + TXQ - tx_head - 1) % TXQ); }

static uint8_t msg[128]; static int mk;
static void m_begin_at(uint8_t type, uint32_t ticks)
{
    mk = 0; msg[mk++] = 0xF0; msg[mk++] = 0x7D; msg[mk++] = PROBE_SYSEX_ID0; msg[mk++] = PROBE_SYSEX_ID1; msg[mk++] = type;
    for (int g = 4; g >= 0; g--) msg[mk++] = (uint8_t)((ticks >> (7 * g)) & 0x7F);
}
static void m_begin(uint8_t type) { m_begin_at(type, g_ticks); }
static void m_put(uint32_t v, int groups) { for (int g = groups - 1; g >= 0; g--) msg[mk++] = (uint8_t)((v >> (7 * g)) & 0x7F); }
static bool m_end(uint16_t keep_free)                       /* keep_free: room left for more important messages */
{
    msg[mk++] = 0xF7;
    if (tx_free() < mk + keep_free) { tx_drop++; return false; }
    for (int i = 0; i < mk; i++) { txq[tx_head] = msg[i]; tx_head = (uint16_t)((tx_head + 1) % TXQ); }
    return true;
}
/* Periodic status (HELLO, the two snapshots) only repeats what the next one will say again, so while the host is
 * behind (half the ring waiting) it is skipped, not counted. Probe run 20261219-223831 lost 531 messages that way, all
 * at rest: the walk script sat at a prompt without reading, the ring filled with snapshots, and every later snapshot
 * counted as dropped. Now `dropped` counts only events (matrix, ADC, encoder, pedal) that never reached the host. */
static bool m_end_status(void)
{
    if (tx_free() < TXQ / 2) return false;
    return m_end(0);
}
static void tx_pump(void)
{
    if (!tud_midi_mounted()) { tx_tail = tx_head; return; }  /* nobody listens: keep only what is new */
    while (tx_tail != tx_head) {
        uint16_t run = (uint16_t)(tx_head > tx_tail ? tx_head - tx_tail : TXQ - tx_tail);
        uint32_t w = tud_midi_stream_write(0, txq + tx_tail, run);
        tx_tail = (uint16_t)((tx_tail + w) % TXQ);
        if (w < run) break;
    }
}

/* ---------------- what the screen shows */
static struct { uint8_t row, col, on, bits; bool any; } last_mx;
static struct { uint8_t ch, mux; uint16_t v; bool any; } last_adc;
static uint16_t adc_sent[ADC_CH][MUX_N]; static uint32_t adc_t[ADC_CH][MUX_N];
static uint16_t adc_thresh = 24;
static uint8_t enc_pins, ped; static int32_t enc_n;

static char *put_s(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *put_u(char *p, uint32_t v)
{
    char t[10]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    return p;
}

static void draw(void)
{
    const theme_t *T = &EMBER;
    char s[40], *p;
    gfx_begin(lcd_framebuffer());
    gfx_rect(0, 0, LCD_W, LCD_H, T->bg);
    gfx_text("PROBE", 2, 2, T->accent, 2);
    gfx_text(tud_midi_mounted() ? "USB" : "NO USB", 50, 2, tud_midi_mounted() ? T->ink : T->warn, 1);
    p = put_s(s, "MX ");
    if (last_mx.any) { p = put_s(p, "R"); p = put_u(p, last_mx.row); p = put_s(p, " C"); p = put_u(p, last_mx.col); p = put_s(p, last_mx.on ? " ON" : " OFF"); }
    else p = put_s(p, "--");
    *p = 0; gfx_text(s, 2, 18, T->ink, 2);
    p = put_s(s, "AD ");
    if (last_adc.any) { p = put_s(p, "C"); p = put_u(p, last_adc.ch); p = put_s(p, " M"); p = put_u(p, last_adc.mux); p = put_s(p, " "); p = put_u(p, last_adc.v); }
    else p = put_s(p, "--");
    *p = 0; gfx_text(s, 2, 34, T->ink, 2);
    p = put_s(s, "ENC "); p = put_u(p, enc_pins); p = put_s(p, " N "); p = put_u(p, (uint32_t)enc_n & 0xFFFF);
    p = put_s(p, "  PED "); p = put_u(p, ped); *p = 0; gfx_text(s, 2, 50, T->dim, 1);
    p = put_s(s, "T "); p = put_u(p, g_ms / 1000); p = put_s(p, "  DROP "); p = put_u(p, tx_drop + matrix_dropped());
    *p = 0; gfx_text(s, 2, 58, T->dim, 1);
    gfx_text("UNPLUG TO LEAVE", 2, 70, T->dim, 1);
    for (int r = 0; r < MX_LINES; r++) {                     /* every row as it is now: one line of 8 cells per row */
        uint8_t st = matrix_state(r);
        for (int b = 0; b < 8; b++) gfx_rect(120 + b * 5, 2 + r * 6, 4, 5, st >> b & 1 ? T->accent : T->line);
    }
    lcd_flush();
}

/* ---------------- host commands */
static void command(const uint8_t *s, int n)
{
    if (n >= 5 && s[1] == 0x47 && s[3] == AKAI_PRODUCT && s[4] == 0x74) NVIC_SystemReset();   /* Akai's update mode */
    if (n < 6 || s[1] != 0x7D || s[2] != PROBE_SYSEX_ID0 || s[3] != PROBE_SYSEX_ID1) return;
    if (s[4] == CMD_LED && n == 8) {
        uint8_t level = s[6] > LED_MAX ? LED_MAX : s[6];
        if (s[5] == 0x7F) for (int i = 0; i < LED_COUNT; i++) led_set(i, level);
        else if (s[5] < LED_COUNT) led_set(s[5], level);
    } else if (s[4] == CMD_THRESH && n == 8) {
        adc_thresh = (uint16_t)(s[5] << 7 | s[6]);
        if (adc_thresh < 4) adc_thresh = 4;
    }
}
static void rx_poll(void)
{
    static uint8_t sx[16]; static int sn = -1;
    uint8_t b[64]; uint32_t n;
    while ((n = tud_midi_stream_read(b, sizeof b)) > 0)
        for (uint32_t i = 0; i < n; i++) {
            uint8_t c = b[i];
            if (c >= 0xF8) continue;
            if (c == 0xF0) { sn = 0; sx[sn++] = c; continue; }
            if (c & 0x80) { if (c == 0xF7 && sn >= 0 && sn < (int)sizeof sx) { sx[sn++] = c; command(sx, sn); } sn = -1; continue; }
            if (sn >= 0) { if (sn < (int)sizeof sx) sx[sn++] = c; else sn = (int)sizeof sx; }
        }
}

/* ---------------- the loop */
static void snapshots(void)
{
    m_begin(T_ADCSNAP);
    for (int c = 0; c < ADC_CH; c++) for (int m = 0; m < MUX_N; m++) m_put(adc_raw(c, m), 2);
    m_end_status();
    m_begin(T_MXSNAP);
    for (int r = 0; r < MX_LINES; r++) m_put(matrix_state(r), 2);
    m_end_status();
}

void probe_run(bool usb_up)
{
    if (!usb_up) usb_init();
    for (int i = 0; i < LED_COUNT; i++) led_set(i, 0);
    enc_pins = enc_ab(); enc_n = enc_count(); ped = pedal_level();
    uint32_t t_ms = g_ms, t_snap = g_ms, t_hello = g_ms - 1000, t_draw = g_ms - 100;
    for (;;) {
        wdt_feed();
        tud_task();
        rx_poll();
        mx_event_t e;
        while (matrix_pop(&e)) {
            m_begin_at(T_MATRIX, e.ts); m_put(e.line, 1);   /* the scan's time, not the loop's */
            m_put(e.bits, 2); m_put(e.changed, 2); m_end(0);
            for (int b = 0; b < 8; b++) if (e.changed >> b & 1)
                last_mx = (typeof(last_mx)){ e.line, (uint8_t)b, (uint8_t)(e.bits >> b & 1), e.bits, true };
        }
        uint8_t ab = enc_ab(); int32_t en = enc_count();
        if (ab != enc_pins || en != enc_n) {
            enc_pins = ab; enc_n = en;
            m_begin(T_ENC); m_put(ab, 1); m_put((uint32_t)en & 0x3FFF, 2); m_end(0);
        }
        if (g_ms != t_ms) {                                  /* analog and pedal at 1 kHz (a mux sweep is 0.8 ms) */
            t_ms = g_ms;
            uint8_t pl = pedal_level();
            if (pl != ped) { ped = pl; m_begin(T_PEDAL); m_put(pl, 1); m_end(0); }
            for (int c = 0; c < ADC_CH; c++) for (int m = 0; m < MUX_N; m++) {
                uint16_t v = adc_raw(c, m);
                if (abs((int)v - adc_sent[c][m]) < adc_thresh || g_ms - adc_t[c][m] < 2) continue;
                m_begin(T_ADC); m_put((uint32_t)c, 1); m_put((uint32_t)m, 1); m_put(v, 2);
                if (!m_end(1024)) continue;                  /* a noisy input must not push matrix events out */
                adc_sent[c][m] = v; adc_t[c][m] = g_ms;
                last_adc = (typeof(last_adc)){ (uint8_t)c, (uint8_t)m, v, true };
            }
        }
        if (g_ms - t_hello >= 1000) {
            t_hello = g_ms;
            m_begin(T_HELLO); m_put(PROBE_PROTOCOL, 1); m_put(PROBE_BOARD, 1); m_put(MX_LINES, 1); m_put(ADC_CH, 1);
            m_put(MUX_N, 1); m_put((FW_VERSION_BCD >> 8) & 0x7F, 1); m_put(FW_VERSION_BCD & 0x7F, 1);
            m_put(tx_drop, 3); m_put(matrix_dropped(), 2); m_end_status();
        }
        if (g_ms - t_snap >= 500) { t_snap = g_ms; snapshots(); }
        tx_pump();
        if (g_ms - t_draw >= 100 && !lcd_busy()) { t_draw = g_ms; draw(); }
    }
}
#endif
