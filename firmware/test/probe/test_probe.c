/* Host test of probe mode (src/probe.c): the real probe loop runs against a scripted board, and the bytes it sends
 * are written to a file that tools/plus2_probe.py decodes and checks (tools/plus2_probe.py check-stream FILE).
 * The script below and EXPECT in plus2_probe.py describe the same session; change them together.
 *   make BOARD=plus2 test-probe */
#include "board.h"
#include "probe.h"
#include "tusb.h"
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

/* STALL_TEST (make test-probe builds both): a 30 s run in which the host stops reading from 1 s to 25 s, as the walk
 * script did at its prompts in probe run 20261219-223831; the HELLO after it must report nothing dropped */
#ifdef STALL_TEST
#define RUN_MS 30000
#define STALLED() (g_ms >= 1000 && g_ms < 25000)
#else
#define RUN_MS 1500
#define STALLED() 0
#endif
volatile uint32_t g_ms, g_ticks;
static jmp_buf done;
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---- time: every wdt_feed() (one per loop pass) is 100 us */
void wdt_feed(void) { g_ticks += 5; g_ms = g_ticks / 50; if (g_ms >= RUN_MS) longjmp(done, 1); }

/* ---- matrix: (ms, row, column, closed) */
static const struct { uint32_t ms; uint8_t row, col, closed; } MX[] = {
    { 100, 2, 3, 1 }, { 103, 3, 3, 1 }, { 300, 3, 3, 0 }, { 301, 2, 3, 0 },      /* a key: position 11, both contacts */
    { 400, 11, 3, 1 }, { 450, 11, 3, 0 },                                        /* a button: idx 11 */
    { 500, 12, 7, 1 }, { 500, 12, 0, 1 }, { 520, 12, 7, 0 }, { 520, 12, 0, 0 } };
static unsigned mx_next; static uint8_t mx_now[MX_LINES];
bool matrix_pop(mx_event_t *e)
{
    if (mx_next >= sizeof MX / sizeof *MX || g_ms < MX[mx_next].ms) return false;
    uint8_t r = MX[mx_next].row, bit = (uint8_t)(1u << MX[mx_next].col);
    mx_now[r] = MX[mx_next].closed ? mx_now[r] | bit : mx_now[r] & (uint8_t)~bit;
    *e = (mx_event_t){ r, mx_now[r], bit, g_ticks };
    mx_next++;
    return true;
}
uint8_t matrix_state(int line) { return mx_now[line]; }
uint32_t matrix_dropped(void) { return 0; }

/* ---- analog: a pad hit on channel 0 mux 5, a knob sweep on channel 2 mux 1, everything else at rest */
uint16_t adc_raw(int ch, int mux)
{
    if (ch == 0 && mux == 5) return g_ms >= 600 && g_ms < 700 ? 2000 : 100;
    if (ch == 2 && mux == 1) return g_ms < 800 ? 0 : g_ms >= 1000 ? 4095 : (uint16_t)((g_ms - 800) * 4095 / 200);
    return (uint16_t)(1000 + ch * 100 + mux);
}

/* ---- encoder: two detents to the right at 1100 ms and 1110 ms; pedal pressed 1200-1300 ms */
uint8_t enc_ab(void) { return g_ms >= 1100 && g_ms < 1105 ? 1 : g_ms >= 1110 && g_ms < 1115 ? 2 : 3; }
int32_t enc_count(void) { return g_ms >= 1110 ? 2 : g_ms >= 1100 ? 1 : 0; }
bool pedal_level(void) { return !(g_ms >= 1200 && g_ms < 1300); }

/* ---- LEDs, screen, USB */
static uint8_t led[LED_COUNT]; static int led_calls;
void led_set(int n, uint8_t level) { if (n >= 0 && n < LED_COUNT) { led[n] = level; led_calls++; } }
static uint16_t fb[LCD_W * LCD_H]; static int frames, resets, usb_inits;
uint16_t *lcd_framebuffer(void) { return fb; }
bool lcd_busy(void) { return false; }
void lcd_flush(void) { frames++; }
void NVIC_SystemReset(void) { resets++; }
void usb_init(void) { usb_inits++; }
bool tud_midi_mounted(void) { return true; }
void tud_task(void) { }
static uint8_t out[1 << 20]; static uint32_t nout;
uint32_t tud_midi_stream_write(uint8_t cable, const uint8_t *buf, uint32_t n)
{
    (void)cable;
    if (STALLED()) return 0;                             /* the host is not reading: the endpoint takes nothing */
    if (n > 48) n = 48;                                  /* the endpoint takes a part: the rest must come later, in order */
    memcpy(out + nout, buf, n); nout += n;
    return n;
}
/* host commands: LED 5 to full at 1350 ms, the ADC threshold to 200 at 1360 ms, noise the unit must ignore before them */
static const uint8_t CMD1[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7, 0x90, 0x3C, 0x40, 0xF0, 0x7D, 0x50, 0x32, 0x10, 0x05, 0x20, 0xF7 };
static const uint8_t CMD2[] = { 0xF0, 0x7D, 0x50, 0x32, 0x12, 0x01, 0x48, 0xF7 };
uint32_t tud_midi_stream_read(void *buf, uint32_t n)
{
    static int sent;
    (void)n;
    if (sent == 0 && g_ms >= 1350) { sent = 1; memcpy(buf, CMD1, sizeof CMD1); return sizeof CMD1; }
    if (sent == 1 && g_ms >= 1360) { sent = 2; memcpy(buf, CMD2, sizeof CMD2); return sizeof CMD2; }
    return 0;
}

int main(int argc, char **argv)
{
    if (!setjmp(done)) probe_run(false);
    CHECK(usb_inits == 1);                               /* entered at power-on: probe mode starts USB itself */
    CHECK(resets == 0);
    CHECK(led[5] == LED_MAX && led_calls == LED_COUNT + 1);   /* all off at entry, then the one command */
    CHECK(frames >= 10);
    CHECK(nout > 0 && out[0] == 0xF0);
    int msgs = 0, open = 0;
    for (uint32_t i = 0; i < nout; i++) {                /* well-formed: F0 7D 50 32 type, data bytes below 0x80, F7 */
        if (out[i] == 0xF0) { CHECK(!open); open = 1; CHECK(i + 4 < nout && out[i + 1] == 0x7D && out[i + 2] == 0x50 && out[i + 3] == 0x32); }
        else if (out[i] == 0xF7) { CHECK(open); open = 0; msgs++; }
        else CHECK(open && out[i] < 0x80);
    }
#ifdef STALL_TEST
    {   /* the last HELLO: sent after the stall, dropped (3 x 7 bits at data offset 7) = 0 */
        int last = -1;
        for (uint32_t i = 0; i + 4 < nout; i++) if (out[i] == 0xF0 && out[i + 4] == 1) last = (int)i;
        CHECK(last >= 0);
        if (last >= 0) {
            const uint8_t *d = out + last + 10;
            uint32_t ts = 0, dropped = (uint32_t)d[7] << 14 | d[8] << 7 | d[9];
            for (int g = 0; g < 5; g++) ts = ts << 7 | out[last + 5 + g];
            printf("stall run: last HELLO at %u ms, dropped %u\n", ts / 50, dropped);
            CHECK(ts / 50 >= 25000 && dropped == 0);
        }
    }
#endif
    if (argc > 1) { FILE *f = fopen(argv[1], "wb"); if (f) { fwrite(out, 1, nout, f); fclose(f); } else { CHECK(!"cannot write the stream file"); } }
    printf("probe host run: %d ms simulated, %d messages, %u bytes, %d frames drawn%s\n", RUN_MS, msgs, nout, frames,
           fails ? "" : ", harness checks passed");
    return fails ? 1 : 0;
}
