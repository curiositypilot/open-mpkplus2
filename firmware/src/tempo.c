/* OPEN MPK4: tempo (see tempo.h). Times are in 20 us ticks of the 50 kHz timer (g_ticks); the internal schedule
 * (board.h clk_*) runs in Q8 of them so every tempo keeps its exact period. */
#include "tempo.h"
#include "board.h"

#define TICK_US 20u
#define LEAD_T (TEMPO_LEAD_US / TICK_US)
#define EXT_TIMEOUT (500000u / TICK_US)      /* no MIDI clock for 0.5 s: back to the internal clock */
#define EXT_MAX_GAP (200000u / TICK_US)      /* clocks further apart than 0.2 s do not count as a period */
#define BEHIND_MAX 4                         /* ticks the engine catches up at once after a stall; older ones skipped */
/* Followed tempo: the period is measured over the last 48 clocks (two beats), not clock to clock. A USB clock arrives
 * on the 1 ms frame grid and through the main loop, each one up to EXT_JITTER_US off, so one period is off by up to
 * 8 % at 120 BPM; over two beats that is under 0.2 BPM. The tempo shown is a whole BPM and moves only when the estimate
 * is further from it than half a BPM (an incoming 99.5 sits half way between two numbers) plus the estimate's own
 * uncertainty (EXT_JITTER_US over the span measured): a steady tempo shows one steady number, a real change of a BPM
 * shows within two beats, and the few clocks after a Start (the window starts afresh: a DAW's Start restarts its
 * clock's phase) cannot move it. Until the first estimate the set tempo is shown. */
#define EXT_N 49
#define EXT_SHOW_MIN 7                       /* clocks before a first tempo is shown */
#define EXT_JITTER_US 2000

static uint32_t next_k;                       /* next tick the engine handles */
static uint32_t last_q8;                      /* engine time of the last tick it handled, g_ticks << 8 (wraps) */
static uint32_t cur_p; static bool cur_din;   /* what the schedule was last given */
static bool running_ext;
static uint32_t ext_last;
static uint16_t ext_pending;
static uint32_t ext_t[EXT_N]; static uint8_t ext_n, ext_i;   /* arrival times, a ring */
static uint32_t ext_period_x16 = 16 * 1042;   /* 120 BPM until measured */
static uint16_t shown10;
static uint32_t taps[4]; static uint8_t ntaps;

static uint32_t period_q8(uint16_t bpm) { return 125000u * 256u / bpm; }   /* 50000 * 60 / (bpm * 24) ticks, Q8 */

bool tempo_external(void) { return running_ext; }
tempo_source_t tempo_source(bool follow) { return running_ext ? TEMPO_EXT : follow ? TEMPO_WAIT : TEMPO_INT; }
uint32_t tempo_tick_count(void) { return next_k - 1; }
uint32_t tempo_lead_us(void) { return running_ext ? 0 : TEMPO_LEAD_US; }

void tempo_ext_start(void) { ext_pending = 0; next_k = 0; ext_n = 0; }   /* a new run: its clock's phase is new */
void tempo_song_position(uint16_t spp) { ext_pending = 0; next_k = (uint32_t)spp * 6u; ext_n = 0; }

static uint32_t to_ticks(uint32_t q8)         /* a time in g_ticks << 8 (which wraps) back to g_ticks: the first */
{                                             /* tick at or after it, the one the timer emits it on */
    int32_t d = (int32_t)(q8 - (g_ticks << 8));
    return g_ticks + (uint32_t)(d >= 0 ? (d + 255) / 256 : -(-d / 256));
}

static uint32_t due_q8(uint32_t k)            /* the schedule's time for tick k */
{
    uint32_t q8, n; clk_next(&q8, &n);
    return q8 + (uint32_t)((int32_t)(k - n) * (int32_t)cur_p);
}

void tempo_restart(uint16_t bpm, uint32_t tick, bool din)
{
    if (running_ext) return;
    uint32_t at = g_ticks;                    /* the start tick goes out now, with whatever started it */
    cur_p = period_q8(bpm); cur_din = din;
    clk_run(at << 8, cur_p, tick, din);
    last_q8 = at << 8;
    next_k = tick + 1;                        /* the caller handles `tick` now */
}

uint32_t tempo_tick_due(uint32_t k) { return to_ticks(running_ext ? last_q8 : due_q8(k)); }

uint32_t tempo_us_per_tick(uint16_t bpm)
{
    if (running_ext) return ext_period_x16 * TICK_US / 16;
    return period_q8(bpm) * TICK_US / 256;
}

uint32_t tempo_us_to_next(void)
{
    if (running_ext) return 0;
    int32_t d = (int32_t)(due_q8(next_k) - ((g_ticks + LEAD_T) << 8)) / 256;
    return d > 0 ? (uint32_t)d * TICK_US : 0;
}

uint32_t tempo_us_to_out(void)
{
    if (running_ext || !clk_running()) return 0;
    uint32_t q8, n; clk_next(&q8, &n);
    int32_t d = (int32_t)(q8 - (g_ticks << 8)) / 256;
    return d > 0 ? (uint32_t)d * TICK_US : 0;
}

uint32_t tempo_us_since_tick(void)
{
    int32_t d = (int32_t)(((g_ticks + (running_ext ? 0 : LEAD_T)) << 8) - last_q8) / 256;
    return d > 0 ? (uint32_t)d * TICK_US : 0;
}

uint16_t tempo_bpm10(uint16_t bpm)
{
    return running_ext && shown10 ? shown10 : (uint16_t)(bpm * 10);
}

void tempo_midi_clock(void)
{
    uint32_t now = g_ticks;
    if (ext_n && now - ext_last >= EXT_MAX_GAP) ext_n = 0;          /* a pause: measure afresh */
    ext_t[ext_i] = now; ext_i = (uint8_t)((ext_i + 1) % EXT_N);
    if (ext_n < EXT_N) ext_n++;
    if (ext_n >= 2) {
        uint32_t span = now - ext_t[(ext_i + EXT_N - ext_n) % EXT_N];   /* oldest to newest, ext_n - 1 periods */
        if (span) {
            ext_period_x16 = span * 16u / (ext_n - 1u);
            int32_t est10 = (int32_t)(1250000u * (ext_n - 1u) / span);   /* 25e6 us / period us, x 10 BPM */
            int32_t d = est10 - shown10, band = 5 + (int32_t)((uint64_t)est10 * EXT_JITTER_US / (span * TICK_US));
            if (ext_n >= EXT_SHOW_MIN && (!shown10 || d > band || d < -band))
                shown10 = (uint16_t)((est10 + 5) / 10 * 10);
        }
    }
    ext_last = now;
    running_ext = true;                                     /* the caller only passes clocks it follows */
    ext_pending++;
}

int tempo_tap(void)
{
    uint32_t now = g_ms;
    if (ntaps && now - taps[(ntaps - 1) & 3] > 2000) ntaps = 0;
    taps[ntaps & 3] = now; ntaps++;
    if (ntaps < 2) return 0;
    int n = ntaps > 4 ? 4 : ntaps;
    uint32_t span = taps[(ntaps - 1) & 3] - taps[(ntaps - n) & 3];
    return span ? (int)(60000u * (uint32_t)(n - 1) / span) : 0;
}

int tempo_poll(uint16_t bpm, bool follow, bool din)
{
    uint32_t now = g_ticks;
    if (running_ext && (now - ext_last > EXT_TIMEOUT || !follow)) {
        running_ext = false;
        ext_n = 0; ext_pending = 0; shown10 = 0;
    }
    if (running_ext) {
        if (clk_running()) clk_stop();
        int n = ext_pending; ext_pending = 0;
        for (int i = 0; i < n; i++) clk_followed(next_k + (uint32_t)i, din);
        if (n) last_q8 = ext_last << 8;
        next_k += (uint32_t)n;
        return n;
    }
    uint32_t p = period_q8(bpm);
    if (!clk_running()) { cur_p = p; cur_din = din; clk_run((now + LEAD_T) << 8, p, next_k, din); }
    else if (p != cur_p || din != cur_din) { cur_p = p; cur_din = din; clk_period(p, din); }
    uint32_t q8, kn; clk_next(&q8, &kn);
    if ((int32_t)(kn - next_k) > BEHIND_MAX) next_k = kn - BEHIND_MAX;   /* stalled: the ticks long gone are skipped */
    uint32_t horizon = (now + LEAD_T) << 8;
    int n = 0;
    for (;;) {
        uint32_t due = q8 + (uint32_t)((int32_t)(next_k - kn) * (int32_t)p);
        if ((int32_t)(due - horizon) > 0) break;
        last_q8 = due;
        next_k++; n++;
    }
    return n;
}
