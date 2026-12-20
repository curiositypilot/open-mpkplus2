/* Fake board, input layer, USB, DIN, flash and diagnostics for the app-level host tests (harness.h). */
#include <string.h>
#include <stdio.h>
#include "harness.h"
#include "board.h"
#include "storage.h"
#include "diag.h"
#include "app.h"
#include "tusb.h"
#include "device/usbd_pvt.h"
#include "midi.h"
#include "at32f402_405.h"
#include "ui/ui.h"

volatile uint32_t g_ms, g_ticks;
uint32_t g_reset_flags;
/* pad p's red, green, blue are LEDs 3p .. 3p + 2 (the real chain order is not under test); no button LEDs */
#define P3(p) { 3 * (p), 3 * (p) + 1, 3 * (p) + 2 }
const uint8_t PAD_LEDS[8][3] = { P3(0), P3(1), P3(2), P3(3), P3(4), P3(5), P3(6), P3(7) };
#define NO2 { NO_LED, NO_LED }
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Woverride-init"
#ifdef __clang__
#pragma clang diagnostic ignored "-Winitializer-overrides"
#endif
const uint8_t BTN_LEDS[24][2] = { [0 ... 23] = NO2, [BTN_PLAY] = { LED_PLAY_, NO_LED } };
#pragma GCC diagnostic pop
uint8_t led_level[LED_COUNT], led_flash[LED_COUNT];
uint32_t passes_per_ms = 4;

uint32_t cycles(void) { return g_ticks * 4320u; }               /* 216 MHz / 50 kHz */
uint32_t cycles_us(uint32_t c) { return c / 216u; }
void led_set(int n, uint8_t level) { if (n >= 0 && n < LED_COUNT) led_level[n] = led_flash[n] = level; }
void led_beat(int n, uint8_t level, uint8_t flash) { if (n >= 0 && n < LED_COUNT) { led_level[n] = level; led_flash[n] = flash; } }
static uint16_t fb[LCD_W * LCD_H];
uint16_t *lcd_framebuffer(void) { return fb; }
static uint32_t lcd_free_at;                                   /* the frame's DMA (15.2 ms at 13.5 MHz SPI) */
uint32_t lcd_flushes[LCD_LOG_MAX]; int nlcd;            /* g_ticks of every frame sent */
bool lcd_busy(void) { return (int32_t)(g_ticks - lcd_free_at) < 0; }
void lcd_flush(void) { lcd_free_at = g_ticks + LCD_FLUSH_US / 20; if (nlcd < LCD_LOG_MAX) lcd_flushes[nlcd++] = g_ticks; }
void unit_serial(char out[17]) { strcpy(out, "TEST"); }
void NVIC_SystemReset(void) { }
uint32_t h_ms(void) { return g_ms; }

/* ------------------------------------------------------------------ MIDI out log */
mmsg_t MLOG[MLOG_MAX];
int nmlog;
/* the receivers: what sounds at each output, from every note message as it leaves (harness.h) */
uint8_t h_sounding[2][16][128];
int h_dups, h_orphans;
static void receive(uint8_t out, const uint8_t *m, int n)
{
    int st = m[0] & 0xF0, o = out == OUT_USB_ ? 0 : 1;
    if (n != 3 || (st != 0x90 && st != 0x80)) return;
    uint8_t *s = &h_sounding[o][m[0] & 15][m[1] & 127];
    if (st == 0x90 && m[2]) { h_dups += *s; *s = 1; }
    else { h_orphans += !*s; *s = 0; }
}
static int log_msg(uint8_t out, const uint8_t *m, int n, uint32_t t)
{
    receive(out, m, n);
    if (nmlog >= MLOG_MAX || n > 3) return -1;
    mmsg_t *x = &MLOG[nmlog];
    x->ms = g_ms; x->t = t; x->dl = 0; x->out = out; x->n = (uint8_t)n; memset(x->b, 0, 3); memcpy(x->b, m, (size_t)n);
    return nmlog++;
}

/* USB: TinyUSB's FIFO of CFG_TUD_MIDI_TX_BUFSIZE bytes, one 4-byte packet per message, and the MIDI IN endpoint: a
 * write arms a transfer (up to 16 packets, 64 bytes) when the endpoint is idle; the host takes an armed transfer at
 * the next 1 ms frame while it reads; the next transfer is armed only by tud_task (the main loop: during a flash
 * erase, whose stall holds the USB interrupt, nothing more leaves). A message's dl is when the host got it. */
#define USB_FIFO_PKTS (CFG_TUD_MIDI_TX_BUFSIZE / 4)
bool usb_host_reading = true;
uint32_t usb_fifo_drops;
static int ufifo[USB_FIFO_PKTS], uhead, ucount, uarmed;
static uint8_t in_q[4096]; static int in_h, in_t;
bool tud_midi_mounted(void) { return true; }
static void usb_arm(void) { if (!uarmed) uarmed = ucount < 16 ? ucount : 16; }
sysex_t SXLOG[SXLOG_MAX];
int nsxlog;
uint32_t tud_midi_stream_write(uint8_t cable, const uint8_t *buf, uint32_t n)
{
    (void)cable;
    uint32_t pk = buf[0] == 0xF0 ? (n + 2) / 3 : 1;
    if (ucount + (int)pk > USB_FIFO_PKTS) { usb_fifo_drops++; return 0; }
    if (buf[0] == 0xF0 && nsxlog < SXLOG_MAX && n <= sizeof SXLOG[0].b) {
        SXLOG[nsxlog].ms = g_ms; SXLOG[nsxlog].n = (uint8_t)n; memcpy(SXLOG[nsxlog].b, buf, n); nsxlog++;
    }
    int idx = log_msg(OUT_USB_, buf, (int)n, g_ticks);
    for (uint32_t k = 0; k < pk; k++) { ufifo[(uhead + ucount) % USB_FIFO_PKTS] = k ? -1 : idx; ucount++; }
    usb_arm();
    return n;
}
static void usb_frame(void)
{
    if (!uarmed || !usb_host_reading) return;
    for (int k = 0; k < uarmed; k++) { int i = ufifo[uhead]; if (i >= 0) MLOG[i].dl = g_ticks; uhead = (uhead + 1) % USB_FIFO_PKTS; ucount--; }
    uarmed = 0;
}
void tud_task(void) { usb_arm(); }
bool usbd_edpt_busy(uint8_t rhport, uint8_t ep) { (void)rhport; (void)ep; return uarmed > 0; }
uint32_t tud_midi_stream_read(void *buf, uint32_t n)
{
    uint32_t k = 0;
    while (k < n && in_t != in_h) { ((uint8_t *)buf)[k++] = in_q[in_t]; in_t = (in_t + 1) % (int)sizeof in_q; }
    return k;
}
void h_usb_in(uint8_t b) { in_q[in_h] = b; in_h = (in_h + 1) % (int)sizeof in_q; }

/* DIN: the board's timed output (timed.h, the real code) on a UART model: a byte takes 320 us (10 bits at 31250
 * baud, 16 ticks). Every byte is logged with the tick it starts on; a message is logged once its last byte is on the
 * wire (ms), t = the tick its first byte started. */
uint32_t din_drops;
dbyte_t DLOG[DLOG_MAX]; int ndlog;
static uint32_t tx_free;
static uint8_t dmsg[3], dn, dlen; static uint32_t dt0;
static void din_tx(uint8_t b)
{
    tx_free = g_ticks + 16;
    if (ndlog < DLOG_MAX) DLOG[ndlog++] = (dbyte_t){ g_ticks, b };
    if (b >= 0xF8) { log_msg(OUT_DIN_, &b, 1, g_ticks); return; }   /* realtime: anywhere in the stream */
    if (b & 0x80) { dn = 0; dt0 = g_ticks; dlen = b < 0xF0 ? ((b & 0xE0) == 0xC0 ? 2 : 3) : b == 0xF2 ? 3 : 1; }
    if (dn < 3) dmsg[dn++] = b;
    if (dn == dlen) { int i = log_msg(OUT_DIN_, dmsg, dn, dt0); if (i >= 0) MLOG[i].ms = (g_ticks + 16) / 50 - g_ticks / 50 + g_ms; dn = 0; dlen = 0; }
}
#define TIMED_TX_READY() ((int32_t)(g_ticks - tx_free) >= 0)
#define TIMED_TX(b) din_tx(b)
#define TIMED_DIN_DROP() (din_drops++)
static inline uint32_t timed_irq_off(void) { return 0; }
static inline void timed_irq_on(uint32_t m) { (void)m; }
#include "timed.h"
void board_service(void (*fn)(void)) { (void)fn; }

/* the 50 kHz tick: the timed output, the LED beat flash as the chain shows it, a USB frame every ms */
uint32_t flash_on_log[FLASH_LOG_MAX]; int nflash;
static bool flash_was;
static void tick_once(void)
{
    g_ticks++;
    if (g_ticks % 50 == 1) {                                    /* a new ms starts */
        g_ms++;
        usb_frame();
    }
    timed_tick(g_ticks);
    bool f = CK.flash != 0;
    if (f && !flash_was && nflash < FLASH_LOG_MAX) flash_on_log[nflash++] = g_ticks;
    flash_was = f;
}

/* ------------------------------------------------------------------ input layer */
#define EVQ 256
static input_ev_t evq[EVQ]; static int evh, evt;
static uint32_t t_motion; static int held;
static bool key_dn[N_KEYS], pad_dn[N_PADS], btn_dn[N_BUTTONS];
static void emit(ev_type_t t, uint8_t a, uint8_t b, int16_t d, uint16_t v)
{
    t_motion = g_ms;
    evq[evh] = (input_ev_t){ t, a, b, d, v }; evh = (evh + 1) % EVQ;
}
bool inputs_pop(input_ev_t *e) { if (evt == evh) return false; *e = evq[evt]; evt = (evt + 1) % EVQ; return true; }
uint32_t inputs_dropped(void) { return 0; }
uint32_t inputs_idle_ms(void) { return held ? 0 : g_ms - t_motion; }
void h_key(int k, bool down) { held += down ? 1 : -1; key_dn[k] = down; emit(down ? EV_KEY_ON : EV_KEY_OFF, (uint8_t)k, down ? 100 : 0, 0, 0); h_run(1); }
void h_btn(int b, bool down) { held += down ? 1 : -1; btn_dn[b] = down; emit(down ? EV_BTN_DOWN : EV_BTN_UP, (uint8_t)b, 0, 0, 0); h_run(1); }
void h_press(int b) { h_btn(b, true); h_run(30); h_btn(b, false); h_run(30); }
void h_pad_v(int p, bool down, int vel)
{
    held += down ? 1 : -1; pad_dn[p] = down;
    emit(down ? EV_PAD_ON : EV_PAD_OFF, (uint8_t)p, down ? (uint8_t)vel : 0, 0, 0); h_run(1);
}
void h_pad(int p, bool down) { h_pad_v(p, down, 100); }
void h_release_all(void)
{
    for (int k = 0; k < N_KEYS; k++) if (key_dn[k]) h_key(k, false);
    for (int p = 0; p < N_PADS; p++) if (pad_dn[p]) h_pad(p, false);
    for (int b = 0; b < N_BUTTONS; b++) if (btn_dn[b]) h_btn(b, false);
}
void h_enc(int d) { t_motion = g_ms; emit(EV_ENC, 0, 0, (int16_t)d, 0); h_run(1); }
void h_wheel(int w, int v) { t_motion = g_ms; emit(EV_WHEEL, (uint8_t)w, 0, (int16_t)v, 0); h_run(1); }
void h_knob(int k, int ticks, int ms)
{
    int dir = ticks < 0 ? -1 : 1, n = ticks * dir;
    uint32_t last = t_motion;
    for (int i = 0; i < n; i++) {
        uint32_t dt = i == 0 && g_ms - last > KNOB_IDLE_MS ? KNOB_IDLE_MS : (uint32_t)ms;
        t_motion = g_ms;
        emit(EV_KNOB, (uint8_t)k, 0, (int16_t)dir, (uint16_t)dt);
        h_run((uint32_t)ms);
    }
}

/* ------------------------------------------------------------------ flash: RAM slots; a write lands on the next poll.
 * A write leaves the sectors of the slot's old copy to erase; each erase (storage_poll with idle) stalls the main
 * loop for ERASE_TICKS while the tick runs on, as on the unit. */
uint32_t flash_sectors_written, flash_writes, flash_erases, flash_free = 8;
uint32_t flash_dirty;
uint32_t erase_ticks = 16 * 50;                                /* the datasheet's 16 ms */
static uint8_t slot_data[STORAGE_SLOTS][STORAGE_MAX_BLOB]; static int slot_len[STORAGE_SLOTS];
static const void *job_src; static int job_slot = -1; static uint32_t job_n;
void storage_init(void) { }
static uint32_t sectors(int n) { return n > 0 ? ((uint32_t)n + STORAGE_PART_BYTES - 1) / STORAGE_PART_BYTES : 1; }
storage_result_t storage_write(int slot, const void *data, uint32_t len)
{
    if (job_slot >= 0) return STORAGE_BUSY;
    if (slot < 0 || slot >= STORAGE_SLOTS || len > STORAGE_MAX_BLOB) return STORAGE_ARG;
    job_src = data; job_slot = slot; job_n = len;
    return STORAGE_OK;
}
storage_result_t storage_erase(int slot) { if (slot_len[slot] >= 0) flash_dirty += sectors(slot_len[slot]); slot_len[slot] = STORAGE_EMPTY; return STORAGE_OK; }
int storage_len(int slot) { return slot_len[slot]; }
int storage_read(int slot, void *buf, uint32_t max)
{
    if (slot_len[slot] < 0) return STORAGE_EMPTY;
    if ((uint32_t)slot_len[slot] > max) return STORAGE_ARG;
    memcpy(buf, slot_data[slot], (size_t)slot_len[slot]); return slot_len[slot];
}
void storage_read_at(int slot, uint32_t off, void *out, uint32_t n) { memcpy(out, slot_data[slot] + off, n); }
void storage_poll(bool idle)
{
    if (job_slot >= 0) {
        if (slot_len[job_slot] >= 0) flash_dirty += sectors(slot_len[job_slot]);
        memcpy(slot_data[job_slot], job_src, job_n); slot_len[job_slot] = (int)job_n;
        flash_writes++; flash_sectors_written += sectors((int)job_n);
        job_slot = -1;
        return;
    }
    if (!idle || !flash_dirty) return;
    flash_dirty--; flash_erases++;
    for (uint32_t i = 0; i < erase_ticks; i++) tick_once();   /* the main loop stops, the tick runs */
}
bool storage_busy(void) { return job_slot >= 0; }
bool storage_pending(void) { return job_slot >= 0 || flash_dirty > 0; }
storage_result_t storage_last(void) { return STORAGE_OK; }
storage_stats_t storage_stats(void) { return (storage_stats_t){ 16, (uint8_t)flash_free, 0, (uint8_t)flash_dirty, 0 }; }

/* ------------------------------------------------------------------ diagnostics: not under test */
void diag_init(bool h) { (void)h; }
void diag_poll(void) { }
uint32_t midi_wait_worst;
void diag_midi_wait(uint32_t us) { if (us > midi_wait_worst) midi_wait_worst = us; }
void diag_storage_time(uint32_t us) { (void)us; }
void diag_looper_time(uint32_t us) { (void)us; }
void diag_frame(uint32_t us) { (void)us; }
void diag_open(void) { }
bool diag_event(const input_ev_t *e) { (void)e; return false; }
void diag_draw(uint16_t *f) { (void)f; }

/* ------------------------------------------------------------------ the unit */
void h_power(bool wipe)
{
    if (wipe) for (int s = 0; s < STORAGE_SLOTS; s++) slot_len[s] = STORAGE_EMPTY;
    evh = evt = 0; held = 0; job_slot = -1; flash_dirty = 0;
    clk_stop();                                                  /* off: no clock */
    for (int i = 0; i < 1000 * 50; i++) tick_once();             /* a second off: the queues drain */
    nmlog = 0; ndlog = 0; nflash = 0; nlcd = 0; t_motion = 0; nsxlog = 0;
    memset(h_sounding, 0, sizeof h_sounding); h_dups = h_orphans = 0;   /* fresh receivers */
    memset(key_dn, 0, sizeof key_dn); memset(pad_dn, 0, sizeof pad_dn); memset(btn_dn, 0, sizeof btn_dn);
    in_h = in_t = 0;
    app_init(true);
}
void h_boot(bool wipe) { h_power(wipe); h_run(UI_BOOT_MS); }

/* main-loop passes, passes_per_ms of them per ms, as main.c runs them; the tick runs between them */
void h_run(uint32_t ms)
{
    for (uint32_t m = 0; m < ms; m++)
        for (uint32_t p = 0; p < passes_per_ms; p++) {
            uint32_t step = 50 / passes_per_ms + (p < 50 % passes_per_ms);
            for (uint32_t i = 0; i < step; i++) tick_once();
            midi_poll_in();
            app_poll();
            storage_poll(app_quiet());
        }
}
