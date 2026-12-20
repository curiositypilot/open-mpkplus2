/* Host test of the Plus II pads through the real input layer (src/inputs.c) on a scripted board, with the eight hits
 * recorded on MB's unit (test/inputs/pad_hits.h). Regression for the silent-pads report of the v2 hands-on check
 * (2026-12-19, task t_6ca09524): every recorded hit, hard or soft, must give exactly one EV_PAD_ON for its own pad with
 * a usable velocity, then one EV_PAD_OFF when let go; no other pad may fire. The app half (those velocities become chord
 * notes on the active track's channel) is t_pad_replay in test/app/test_app.c.
 *   make BOARD=plus2 test */
#include "board.h"
#include "inputs.h"
#include "pad_hits.h"
#include <stdio.h>
#include <string.h>

volatile uint32_t g_ms, g_ticks;
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---- the board: nothing pressed, knobs and wheels at rest; pad p reads raw[p] */
static uint16_t raw[N_PADS];
bool matrix_pop(mx_event_t *e) { (void)e; return false; }
uint16_t knob_a(int k) { (void)k; return 2048; }
uint16_t knob_b(int k) { (void)k; return 2048; }
int32_t enc_count(void) { return 0; }
uint16_t pad_raw(int p) { return raw[p & 7]; }
uint16_t wheel_raw(int w) { return w == WHEEL_PITCH ? 2052 : 873; }
bool pedal_level(void) { return true; }
uint16_t adc_raw(int ch, int mux) { (void)ch; (void)mux; return 0; }

static int on_n[N_PADS], off_n[N_PADS], on_vel[N_PADS], on_ms[N_PADS];
static void run(int ms)                     /* the main loop: inputs_poll() each pass, analog once per ms */
{
    for (int i = 0; i < ms; i++) {
        g_ms++; g_ticks += 50;
        inputs_poll();
        input_ev_t e;
        while (inputs_pop(&e)) {
            if (e.type == EV_PAD_ON) { on_n[e.a]++; on_vel[e.a] = e.b; on_ms[e.a] = (int)g_ms; }
            if (e.type == EV_PAD_OFF) off_n[e.a]++;
        }
    }
}

static void t_recorded_hits(void)
{
    for (int p = 0; p < N_PADS; p++) {
        memset(on_n, 0, sizeof on_n); memset(off_n, 0, sizeof off_n);
        const pad_sample_t *s = PAD_HITS[p].s;
        int n = PAD_HITS[p].n, t0 = (int)g_ms;
        for (int i = 0; i < n; i++) {
            raw[p] = s[i].v;
            int until = i + 1 < n ? s[i + 1].ms : s[i].ms + 50;
            if (until > s[i].ms) run(until - s[i].ms);
        }
        raw[p] = 0; run(200);
        printf("  pad %d: %d on (velocity %3d, %2d ms after the first touch), %d off\n", p + 1, on_n[p], on_vel[p],
               on_ms[p] - t0 - s[1].ms, off_n[p]);
        CHECK(on_n[p] == 1 && off_n[p] == 1);
        CHECK(on_vel[p] == PAD_HIT_VEL[p]);
        CHECK(on_vel[p] >= 40 && on_vel[p] <= 127);         /* every recorded hit was a firm one */
        CHECK(on_ms[p] - t0 - s[1].ms <= 8);                /* sounds within a few ms of the touch */
        for (int q = 0; q < N_PADS; q++) if (q != p) CHECK(on_n[q] == 0 && off_n[q] == 0);
        CHECK(!pad_down(p));
    }
    /* the softest one and the hardest ones do not all collapse to one velocity */
    int lo = 127, hi = 0;
    for (int p = 0; p < N_PADS; p++) { if (PAD_HIT_VEL[p] < lo) lo = PAD_HIT_VEL[p]; if (PAD_HIT_VEL[p] > hi) hi = PAD_HIT_VEL[p]; }
    CHECK(hi - lo >= 40);
}

/* all eight pads hit together (the recorded hits overlaid): eight notes, each its own velocity */
static void t_all_together(void)
{
    memset(on_n, 0, sizeof on_n); memset(off_n, 0, sizeof off_n);
    int len = 0;
    for (int p = 0; p < N_PADS; p++) { int e = PAD_HITS[p].s[PAD_HITS[p].n - 1].ms; if (e > len) len = e; }
    int idx[N_PADS] = { 0 };
    for (int ms = 0; ms <= len + 50; ms++) {
        for (int p = 0; p < N_PADS; p++) {
            const pad_sample_t *s = PAD_HITS[p].s;
            while (idx[p] < PAD_HITS[p].n && s[idx[p]].ms <= ms) raw[p] = s[idx[p]++].v;
            if (idx[p] >= PAD_HITS[p].n && ms > s[PAD_HITS[p].n - 1].ms) raw[p] = 0;
        }
        run(1);
    }
    memset(raw, 0, sizeof raw); run(200);
    for (int p = 0; p < N_PADS; p++) {
        CHECK(on_n[p] == 1 && off_n[p] == 1);
        CHECK(on_vel[p] == PAD_HIT_VEL[p]);
    }
}

int main(void)
{
    inputs_init();
    run(10);                                                        /* the first readings */
    t_recorded_hits();
    t_all_together();
    if (fails) { printf("%d pad input checks FAILED\n", fails); return 1; }
    printf("all pad input tests passed (%d checks)\n", checks);
    return 0;
}
