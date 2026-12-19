/* OPEN MPK4: MIDI I/O (see midi.h). */
#include "midi.h"
#include "app.h"
#include "board.h"
#include "tusb.h"
#include "device/usbd_pvt.h"                     /* usbd_edpt_busy: is the MIDI IN endpoint still sending */
#include "storage.h"
#include "probe.h"
#include "at32f402_405.h"
#include <string.h>

static uint32_t usb_drop;
uint32_t midi_usb_dropped(void) { return usb_drop; }

static bool usb_write(const uint8_t *m, int n, bool count)
{
    if (!tud_midi_mounted()) return true;                                /* nobody to send to: done */
    if ((int)tud_midi_stream_write(0, m, (uint32_t)n) == n) return true;
    if (count) usb_drop++;                                               /* host not reading: count, never block */
    return false;
}

/* ---- coalescing of continuous controllers (midi.h), per output: 0 = USB, 1 = DIN. A waiting value goes out when the
 * output has caught up: USB once the MIDI IN endpoint is idle (TinyUSB's queue is empty, everything before it sent,
 * so a stalled host fills the queue with nothing but notes), DIN once its queue is empty (a note then waits behind
 * one controller message at most, 1 ms at 31250 baud). ---- */
#define CC_SLOTS    32              /* controllers moving at once per output (bends on 16 channels, knobs, expression) */
typedef struct { uint8_t m[3], n; bool wait; } cslot_t;
static cslot_t cs[2][CC_SLOTS];

static bool continuous(uint8_t st) { st &= 0xF0; return st == 0xE0 || st == 0xB0 || st == 0xD0 || st == 0xA0; }
static bool same_key(const uint8_t *a, const uint8_t *b)     /* bend and channel pressure: one value per channel */
{
    return a[0] == b[0] && ((a[0] & 0xF0) == 0xE0 || (a[0] & 0xF0) == 0xD0 || a[1] == b[1]);
}
static bool din_out(const uint8_t *m, int n)    /* realtime and Song Position go ahead of the queue (board.h) */
{
    if (m[0] < 0xF8 && m[0] != 0xF2) return din_write(m, n);
    for (int i = 0; i < n; i++) if (!din_realtime(m[i])) return false;
    return true;
}
static bool out_write(int o, const uint8_t *m, int n, bool count)
{
    return o == 0 ? usb_write(m, n, count) : din_out(m, n);
}
static bool caught_up(int o) { return o == 0 ? !tud_midi_mounted() || !usbd_edpt_busy(0, USB_MIDI_EP_IN) : !din_queued(); }
static void slot_send(int o, cslot_t *c, bool force)       /* force: a message of its channel follows, keep order */
{
    if ((force || caught_up(o)) && out_write(o, c->m, c->n, false)) c->wait = false;
}

/* ---- note-offs are never lost: one that does not fit its output (DIN queue full, USB host not reading, or its
 * channel's staged queue full while that channel has staged messages waiting) is owed and goes out as soon as there is
 * room and nothing staged before it waits on its channel, before a new note-on of the same note; a note-on that does
 * not fit is dropped, so nothing is left sounding ---- */
static uint8_t owed[2][16][16];                       /* per output: channel, note bit */
static uint16_t nowed[2];
static bool staged_waiting(int o, int ch);
static bool owes(int o, int ch, int nt) { return owed[o][ch][nt >> 3] >> (nt & 7) & 1; }
static void owe(int o, int ch, int nt, bool on)
{
    if (owes(o, ch, nt) == on) return;
    owed[o][ch][nt >> 3] ^= (uint8_t)(1u << (nt & 7));
    nowed[o] = (uint16_t)(nowed[o] + (on ? 1 : -1));
}
static bool pay(int o, int ch, int nt)                /* the note-off owed sent: true when nothing is owed any more */
{
    if (!owes(o, ch, nt)) return true;
    if (staged_waiting(o, ch)) return false;          /* it must not overtake the note it ends */
    uint8_t m[3] = { (uint8_t)(0x80 | ch), (uint8_t)nt, 0 };
    if (!out_write(o, m, 3, false)) return false;
    owe(o, ch, nt, false);
    return true;
}
static void pay_all(int o)                            /* every note-off owed, while there is room */
{
    for (int c = 0; c < 16 && nowed[o]; c++) {
        if (staged_waiting(o, c)) continue;           /* this channel's owed offs wait for what is staged there */
        for (int nt = 0; nt < 128 && nowed[o]; nt++) if (!pay(o, c, nt)) return;
    }
}
static bool note_write(int o, const uint8_t *msg)       /* false: a note-on dropped (no room) */
{
    int ch = msg[0] & 15, nt = msg[1] & 127;
    bool off = (msg[0] & 0xF0) == 0x80 || !msg[2];
    if (off) { if (!out_write(o, msg, 3, true)) owe(o, ch, nt, true); else owe(o, ch, nt, false); return true; }
    return pay(o, ch, nt) && out_write(o, msg, 3, true);   /* still owed (no room): the note-on is dropped */
}

/* ---- staging (midi.h): DIN keeps its own staged queue in the tick (board.h); USB's waits here ---- */
#define USQ 128
static struct { uint32_t t; uint8_t n, b[3]; } usq[USQ];
static uint8_t usq_head, usq_tail;
static bool staging; static uint32_t stage_t;
static uint32_t staged_until[2][16];                /* per output and channel: the latest staged time */
static uint8_t usq_pending[16];                     /* USB: staged messages per channel not yet written */
static bool usb_clock; static uint32_t usb_ticks;   /* clock bytes to USB; the tick count they have reached */

void midi_stage(bool on, uint32_t t) { staging = on; stage_t = t; }
static bool staged_waiting(int o, int ch)
{
    return o == 0 ? usq_pending[ch] > 0 : (int32_t)(staged_until[1][ch] - g_ticks) >= 0;
}
void midi_clock_usb(bool on) { usb_clock = on; }

static bool usb_stage(uint32_t t, const uint8_t *m, int n)
{
    uint8_t nh = (uint8_t)((usq_head + 1) % USQ);
    if (nh == usq_tail || n > 3) return false;
    usq[usq_head].t = t; usq[usq_head].n = (uint8_t)n;
    usq_pending[m[0] & 15]++;
    memcpy(usq[usq_head].b, m, (size_t)n);
    usq_head = nh;
    return true;
}

/* one message to output o (0 = USB, 1 = DIN): coalesced, staged, or written (midi.h). False: a note-on that found
 * no room and was dropped (a note-off is never lost) */
static bool send_out(int o, const uint8_t *msg, int n)
{
    bool off = n == 3 && ((msg[0] & 0xF0) == 0x80 || ((msg[0] & 0xF0) == 0x90 && !msg[2]));
    bool on = n == 3 && (msg[0] & 0xF0) == 0x90 && msg[2];
    if (n <= 3 && continuous(msg[0])) {
        cslot_t *c = NULL;
        for (int i = 0; i < CC_SLOTS && !c; i++) if (cs[o][i].wait && same_key(cs[o][i].m, msg)) c = &cs[o][i];
        for (int i = 0; i < CC_SLOTS && !c; i++) if (!cs[o][i].wait) c = &cs[o][i];
        if (c) {
            memcpy(c->m, msg, (size_t)n); c->n = (uint8_t)n; c->wait = true;
            slot_send(o, c, false);
            return true;
        }
    } else if (msg[0] < 0xF0) {                  /* a channel message: values waiting on its channel go first */
        bool staging_here;
        for (int i = 0; i < CC_SLOTS; i++) if (cs[o][i].wait && (cs[o][i].m[0] & 15) == (msg[0] & 15)) slot_send(o, &cs[o][i], true);
        /* staged: what the engine sends for a clock tick; also anything on a channel that has staged messages
         * still waiting (a live note-off never overtakes its staged note-on) */
        uint32_t *u = &staged_until[o][msg[0] & 15];
        uint32_t t = staging ? stage_t : *u;
        bool held = o == 0 ? usq_pending[msg[0] & 15] > 0 : (int32_t)(*u - g_ticks) >= 0;   /* DIN: the tick sends
                                                                 a due staged message before its queue */
        /* DIN: a message staged while others wait in the queue could overtake one of its channel (a note-off its
         * note-on): it queues behind them, unless its channel has staged messages waiting (then it goes after
         * those; nothing of its channel is in the queue then) */
        if (o == 1 && staging && !held && din_backlog()) staging_here = false; else staging_here = staging;
        if (staging_here || held) {
            int ch = msg[0] & 15, nt = msg[1] & 127;
            if (on && owes(o, ch, nt)) {               /* a note-off still owed for it goes first, staged before it */
                uint8_t m[3] = { (uint8_t)(0x80 | ch), (uint8_t)nt, 0 };
                if (!(o == 0 ? usb_stage(t, m, 3) : din_stage(t, m, 3))) return false;   /* no room: dropped */
                owe(o, ch, nt, false);
            }
            if (o == 0 ? usb_stage(t, msg, n) : din_stage(t, msg, n)) {
                if ((int32_t)(t - *u) > 0) *u = t;
                return true;
            }
            /* staged queue full: a note-off is owed (it goes after what waits there, never before), a note-on is
             * dropped (written now it would overtake what waits) */
            if (off) { owe(o, ch, nt, true); return true; }
            if (on) return false;
        }
    }
    if (on || off) return note_write(o, msg);
    out_write(o, msg, n, true);
    return true;
}

/* ---- the note rule (midi.h). Per output, channel and note, 4 bits: the sources sounding it (0..7) and whether the
 * receiver has it sounding (a note-on of it went out or waits staged, and no note-off since): a note-on dropped for
 * want of room leaves the receiver silent, so its note-off is not sent either ---- */
#define SRC_MAX 7
#define RX      8
static uint8_t ns[2][16][64];
static uint32_t fixes;
uint32_t midi_note_fixes(void) { return fixes; }
static int note_st(int o, int ch, int nt) { return ns[o][ch][nt >> 1] >> (nt & 1) * 4 & 15; }
static void note_set(int o, int ch, int nt, int v)
{
    uint8_t *b = &ns[o][ch][nt >> 1];
    *b = (uint8_t)((*b & ~(15 << (nt & 1) * 4)) | v << (nt & 1) * 4);
}
static void note_out(int o, const uint8_t *msg)
{
    int ch = msg[0] & 15, nt = msg[1] & 127, st = note_st(o, ch, nt), c = st & SRC_MAX, rx = st & RX;
    uint8_t off[3] = { (uint8_t)(0x80 | ch), (uint8_t)nt, 0 };
    if ((msg[0] & 0xF0) == 0x80 || !msg[2]) {
        if (!c) { fixes++; return; }                  /* nothing sounds it: never sent */
        if (c == 1 && rx) { send_out(o, off, 3); rx = 0; }   /* the last source let go */
        note_set(o, ch, nt, (c - 1) | rx);
        return;
    }
    if (c) fixes++;                                   /* sounding: struck again, its note-off first */
    if (rx) send_out(o, off, 3);
    rx = send_out(o, msg, 3) ? RX : 0;
    note_set(o, ch, nt, (c < SRC_MAX ? c + 1 : c) | rx);
}

void midi_send(uint8_t outs, const uint8_t *msg, int n)
{
    bool note = n == 3 && ((msg[0] & 0xF0) == 0x80 || (msg[0] & 0xF0) == 0x90);
    for (int o = 0; o < 2; o++) {
        if (!(outs & (o == 0 ? DEST_USB : DEST_DIN))) continue;
        if (note) note_out(o, msg); else send_out(o, msg, n);
    }
}

void midi_flush(void)
{
    tud_task();                                      /* first: finished transfers free the endpoint */
    uint32_t e = clk_emitted();                      /* clock bytes first: the ticks the timer emitted since */
    for (; usb_ticks != e; usb_ticks++) if (usb_clock) usb_write((const uint8_t[]){ 0xF8 }, 1, true);
    uint32_t now = g_ticks;                          /* then what was staged for them */
    for (int o = 0; o < 2; o++) pay_all(o);
    while (usq_tail != usq_head && (int32_t)(now - usq[usq_tail].t) >= 0) {
        const uint8_t *m = usq[usq_tail].b;
        if (usq[usq_tail].n == 3 && ((m[0] & 0xF0) == 0x80 || (m[0] & 0xF0) == 0x90)) note_write(0, m);
        else usb_write(m, usq[usq_tail].n, true);
        usq_pending[m[0] & 15]--;
        usq_tail = (uint8_t)((usq_tail + 1) % USQ);
    }
    for (int o = 0; o < 2; o++) {
        for (int i = 0; i < CC_SLOTS; i++) if (cs[o][i].wait) slot_send(o, &cs[o][i], false);
        for (int c = 0; c < 16; c++) if ((int32_t)(staged_until[o][c] - now) < 0) staged_until[o][c] = now - 1;   /* passed
                                                     (kept just behind now: at now it would read as still waiting) */
    }
}

bool midi_usb_idle(void)
{
    if (usq_tail != usq_head || usb_ticks != clk_emitted() || nowed[0]) return false;
    for (int i = 0; i < CC_SLOTS; i++) if (cs[0][i].wait) return false;
    return caught_up(0);
}

void midi_debug(uint8_t type, const uint32_t *vals, const uint8_t *widths, int n)
{
    uint8_t m[64]; int k = 0;
    m[k++] = 0xF0; m[k++] = 0x7D; m[k++] = 0x4F; m[k++] = type;
    for (int i = 0; i < n; i++)
        for (int g = widths[i] - 1; g >= 0 && k < (int)sizeof m - 1; g--) m[k++] = (uint8_t)((vals[i] >> (7 * g)) & 0x7F);
    m[k++] = 0xF7;
    usb_write(m, k, true);
}

/* ---- incoming SysEx ---- */
static void identity_reply(void)
{
    /* stock layout (device-probe.md): 47 | family 5D 00 | member 19 00 | version 4 bytes | 4 x 00 | serial 16 */
    uint8_t m[48]; int k = 0;
    static const uint8_t head[] = { 0xF0, 0x7E, 0x7F, 0x06, 0x02, 0x47, AKAI_PRODUCT, 0x00, 0x19, 0x00 };
    for (unsigned i = 0; i < sizeof head; i++) m[k++] = head[i];
    uint8_t maj = FW_VERSION_BCD >> 8, mnr = FW_VERSION_BCD & 0xFF;
    m[k++] = (uint8_t)((maj >> 4) * 10 + (maj & 15)); m[k++] = mnr >> 4; m[k++] = mnr & 15; m[k++] = 0;
    for (int i = 0; i < 4; i++) m[k++] = 0;
    char sn[17] = { 0 }; unit_serial(sn);
    for (int i = 0; i < 16; i++) m[k++] = (uint8_t)sn[i];          /* NUL-padded, as stock */
    m[k++] = 0xF7;
    usb_write(m, k, true);
}

/* ---- storage check (DBG_CMD_STORAGE_CHECK): two sectors' worth of a pattern that changes every run ---- */
static uint8_t chk_buf[STORAGE_PART_BYTES + 64];
static enum { CHK_IDLE, CHK_WRITING, CHK_CLEARING } chk_state;
static uint8_t chk_round;
static uint8_t chk_byte(uint32_t i) { return (uint8_t)(i * 167u + chk_round * 59u + (i >> 8)); }

static void chk_report(uint32_t result, uint32_t len)
{
    storage_stats_t t = storage_stats();
    uint32_t v[] = { result, len, t.sectors, t.free, t.live, t.dirty, t.bad };
    static const uint8_t w[] = { 1, 2, 1, 1, 1, 1, 1 };
    midi_debug(DBG_STORAGE, v, w, 7);
}

static void chk_start(uint8_t cmd)
{
    if (chk_state != CHK_IDLE) return;
    storage_result_t r;
    if (cmd == DBG_CMD_STORAGE_CLEAR) r = storage_erase(STORAGE_SLOT_SCRATCH);
    else {
        chk_round++;
        for (uint32_t i = 0; i < sizeof chk_buf; i++) chk_buf[i] = chk_byte(i);
        r = storage_write(STORAGE_SLOT_SCRATCH, chk_buf, sizeof chk_buf);
    }
    if (r != STORAGE_OK) chk_report((uint32_t)-r, 0);
    else chk_state = cmd == DBG_CMD_STORAGE_CLEAR ? CHK_CLEARING : CHK_WRITING;
}

static void chk_poll(void)
{
    if (chk_state == CHK_CLEARING && !storage_pending()) { chk_state = CHK_IDLE; chk_report(0, 0); }
    if (chk_state != CHK_WRITING || storage_busy()) return;
    chk_state = CHK_IDLE;
    storage_result_t r = storage_last();
    if (r != STORAGE_OK) { chk_report((uint32_t)-r, 0); return; }
    int n = storage_read(STORAGE_SLOT_SCRATCH, chk_buf, sizeof chk_buf);
    bool same = n == (int)sizeof chk_buf;
    for (int i = 0; same && i < n; i++) same = chk_buf[i] == chk_byte((uint32_t)i);
    chk_report(same ? 0 : 7, n < 0 ? 0 : (uint32_t)n);
}

static void sysex(const uint8_t *s, int n)
{
    /* universal identity request F0 7E <any id> 06 01 F7 */
    if (n == 6 && s[1] == 0x7E && s[3] == 0x06 && s[4] == 0x01) { identity_reply(); return; }
    /* Akai: F0 47 <dev, not checked, as stock> 5D 74 ... = reset into the bootloader's update mode */
    if (n >= 5 && s[1] == 0x47 && s[3] == AKAI_PRODUCT && s[4] == 0x74) NVIC_SystemReset();
    if (n == 5 && s[1] == 0x7D && s[2] == 0x4F && (s[3] == DBG_CMD_STORAGE_CHECK || s[3] == DBG_CMD_STORAGE_CLEAR))
        chk_start(s[3]);
#ifdef PROBE_MODE
    if (n == 6 && s[1] == 0x7D && s[2] == PROBE_SYSEX_ID0 && s[3] == PROBE_SYSEX_ID1 && s[4] == PROBE_CMD_ENTER) probe_request();
#endif
}

void midi_poll_in(void)
{
    static uint8_t sx[32]; static int sn = -1;    /* -1: not inside a SysEx */
    static uint8_t spp[2]; static int spn = -1;   /* Song Position Pointer data bytes, -1: none expected */
    uint8_t b[64];
    uint32_t n;
    while ((n = tud_midi_stream_read(b, sizeof b)) > 0)
        for (uint32_t i = 0; i < n; i++) {
            uint8_t c = b[i];
            if (c >= 0xF8) { app_midi_realtime(c); continue; }        /* clock and transport, anywhere in the stream */
            if (c == 0xF0) { sn = 0; spn = -1; sx[sn++] = c; continue; }
            if (c == 0xF2) { spn = 0; sn = -1; continue; }
            if (c & 0x80) {                                          /* any other status byte ends what was open */
                if (c == 0xF7 && sn >= 0 && sn < (int)sizeof sx) { sx[sn++] = c; sysex(sx, sn); }
                sn = spn = -1;
                continue;
            }
            if (spn >= 0) {
                spp[spn++] = c;
                if (spn == 2) { app_midi_song_position((uint16_t)(spp[0] | spp[1] << 7)); spn = -1; }
            } else if (sn >= 0) {
                if (sn < (int)sizeof sx) sx[sn++] = c;
                else sn = (int)sizeof sx;                            /* too long: ignored at F7 */
            }
        }
    chk_poll();
}
