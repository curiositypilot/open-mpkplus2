/* Host test of the Plus II wheels through the real input layer (src/inputs.c) on a scripted board, with the raw ADC
 * traces measured on MB's unit (probe run 20261219-223831, steps `pitch` and `mod`: every change of 32 counts or more
 * and the 2 Hz snapshots, held between samples). Regression for the v2 hands-on check (2026-12-20): with the mod wheel
 * at its bottom stop the default effect (GLIDE) must be off and pitch bend must be 0; the pitch wheel must reach full
 * scale both ways and rest at 0.
 *   make BOARD=plus2 test   (built and run there; the Mini IV reads its calibration from the settings page) */
#include "board.h"
#include "inputs.h"
#include "wheelfx.h"
#include <stdio.h>
#include <string.h>

volatile uint32_t g_ms, g_ticks;
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---- the board: nothing pressed, knobs and pads at rest; the wheels read raw[] */
static uint16_t raw[2] = { 2052, 873 };
bool matrix_pop(mx_event_t *e) { (void)e; return false; }
uint16_t knob_a(int k) { (void)k; return 2048; }
uint16_t knob_b(int k) { (void)k; return 2048; }
int32_t enc_count(void) { return 0; }
uint16_t pad_raw(int p) { (void)p; return 0; }
uint16_t wheel_raw(int w) { return raw[w & 1]; }
bool pedal_level(void) { return true; }
uint16_t adc_raw(int ch, int mux) { (void)mux; return ch >= 4 ? raw[ch - 4] : 0; }

/* ---- measured: (ms from the start of the trace, raw) */
typedef struct { uint16_t ms, v; } sample_t;
/* mod: from where it was left (about 2400) down to the stop (lands 7.4 ms after 933: 909, 905, settles to 873), held
 * there 5 s, then up to the top (3513-3516) */
static const sample_t MOD[] = {
    { 1, 2401 }, { 4, 2397 }, { 28, 2372 }, { 60, 2348 }, { 369, 2324 }, { 395, 2300 }, { 501, 2282 }, { 753, 2276 },
    { 794, 2252 }, { 834, 2228 }, { 859, 2204 }, { 902, 2180 }, { 947, 2156 }, { 993, 2132 }, { 1001, 2127 },
    { 1031, 2108 }, { 1081, 2084 }, { 1113, 2060 }, { 1183, 2036 }, { 1216, 2012 }, { 1234, 1987 }, { 1254, 1963 },
    { 1276, 1938 }, { 1296, 1914 }, { 1314, 1885 }, { 1335, 1860 }, { 1350, 1835 }, { 1369, 1810 }, { 1383, 1786 },
    { 1399, 1762 }, { 1423, 1738 }, { 1475, 1714 }, { 1501, 1707 }, { 1543, 1690 }, { 1586, 1666 }, { 1615, 1642 },
    { 1643, 1617 }, { 1679, 1593 }, { 1707, 1569 }, { 1772, 1545 }, { 1805, 1518 }, { 1843, 1494 }, { 1868, 1470 },
    { 1897, 1446 }, { 1933, 1422 }, { 1959, 1398 }, { 1982, 1374 }, { 2001, 1350 }, { 2040, 1326 }, { 2078, 1302 },
    { 2102, 1277 }, { 2125, 1253 }, { 2148, 1228 }, { 2173, 1203 }, { 2198, 1178 }, { 2214, 1154 }, { 2232, 1130 },
    { 2248, 1106 }, { 2271, 1082 }, { 2288, 1058 }, { 2315, 1031 }, { 2342, 1007 }, { 2362, 982 }, { 2383, 958 },
    { 2401, 933 }, { 2426, 909 }, { 2501, 905 }, { 3001, 894 }, { 3151, 885 }, { 3501, 878 }, { 4001, 877 },
    { 5001, 875 }, { 5501, 874 }, { 6001, 873 }, { 7001, 874 }, { 7390, 909 }, { 7401, 935 }, { 7409, 959 },
    { 7417, 985 }, { 7423, 1011 }, { 7428, 1038 }, { 7434, 1067 }, { 7439, 1094 }, { 7444, 1123 }, { 7448, 1149 },
    { 7452, 1174 }, { 7457, 1201 }, { 7461, 1227 }, { 7466, 1255 }, { 7470, 1280 }, { 7474, 1306 }, { 7480, 1332 },
    { 7485, 1356 }, { 7490, 1383 }, { 7494, 1409 }, { 7499, 1434 }, { 7501, 1444 }, { 7506, 1462 }, { 7513, 1488 },
    { 7518, 1513 }, { 7525, 1539 }, { 7532, 1563 }, { 7539, 1592 }, { 7546, 1621 }, { 7553, 1647 }, { 7559, 1674 },
    { 7565, 1703 }, { 7572, 1728 }, { 7579, 1756 }, { 7584, 1786 }, { 7589, 1813 }, { 7595, 1838 }, { 7600, 1865 },
    { 7606, 1894 }, { 7612, 1919 }, { 7618, 1945 }, { 7624, 1972 }, { 7629, 1998 }, { 7635, 2024 }, { 7642, 2054 },
    { 7648, 2079 }, { 7655, 2106 }, { 7660, 2130 }, { 7667, 2156 }, { 7675, 2181 }, { 7681, 2206 }, { 7686, 2234 },
    { 7693, 2258 }, { 7700, 2284 }, { 7705, 2309 }, { 7710, 2333 }, { 7717, 2357 }, { 7723, 2381 }, { 7729, 2408 },
    { 7735, 2436 }, { 7742, 2460 }, { 7748, 2489 }, { 7753, 2513 }, { 7758, 2538 }, { 7765, 2565 }, { 7770, 2589 },
    { 7777, 2614 }, { 7783, 2640 }, { 7789, 2667 }, { 7795, 2694 }, { 7800, 2718 }, { 7805, 2744 }, { 7810, 2768 },
    { 7817, 2795 }, { 7822, 2821 }, { 7827, 2845 }, { 7832, 2870 }, { 7837, 2895 }, { 7843, 2921 }, { 7849, 2950 },
    { 7854, 2974 }, { 7860, 3001 }, { 7865, 3026 }, { 7871, 3052 }, { 7877, 3077 }, { 7884, 3102 }, { 7891, 3127 },
    { 7898, 3151 }, { 7905, 3178 }, { 7912, 3202 }, { 7918, 3228 }, { 7924, 3252 }, { 7931, 3278 }, { 7937, 3302 },
    { 7944, 3326 }, { 7951, 3353 }, { 7957, 3379 }, { 7964, 3404 }, { 7970, 3429 }, { 7977, 3455 }, { 7982, 3480 },
    { 8001, 3490 }, { 8064, 3504 }, { 8501, 3515 }
};
/* pitch: centre, a nudge, fully down (849) and back, fully up (3357-3371), back, up, fully down again, back */
static const sample_t PITCH[] = {
    { 1, 2052 }, { 337, 2077 }, { 349, 2101 }, { 368, 2125 }, { 419, 2100 }, { 428, 2074 }, { 501, 2053 },
    { 502, 2050 }, { 512, 2026 }, { 519, 2001 }, { 526, 1975 }, { 532, 1951 }, { 537, 1924 }, { 544, 1900 },
    { 551, 1876 }, { 558, 1850 }, { 565, 1824 }, { 572, 1799 }, { 578, 1772 }, { 583, 1747 }, { 589, 1719 },
    { 594, 1690 }, { 599, 1664 }, { 604, 1635 }, { 609, 1608 }, { 614, 1584 }, { 623, 1557 }, { 627, 1530 },
    { 631, 1506 }, { 635, 1477 }, { 639, 1450 }, { 643, 1425 }, { 647, 1399 }, { 651, 1367 }, { 654, 1342 },
    { 658, 1313 }, { 661, 1287 }, { 665, 1258 }, { 668, 1233 }, { 672, 1205 }, { 676, 1181 }, { 680, 1156 },
    { 684, 1125 }, { 688, 1095 }, { 693, 1068 }, { 698, 1039 }, { 704, 1012 }, { 708, 982 }, { 712, 957 },
    { 716, 926 }, { 720, 898 }, { 736, 874 }, { 906, 849 }, { 1213, 875 }, { 1217, 901 }, { 1220, 931 },
    { 1223, 960 }, { 1226, 987 }, { 1229, 1016 }, { 1233, 1044 }, { 1237, 1071 }, { 1240, 1098 }, { 1243, 1133 },
    { 1246, 1166 }, { 1249, 1193 }, { 1251, 1217 }, { 1254, 1252 }, { 1256, 1276 }, { 1259, 1309 }, { 1261, 1336 },
    { 1263, 1360 }, { 1265, 1384 }, { 1267, 1409 }, { 1269, 1438 }, { 1271, 1464 }, { 1273, 1497 }, { 1275, 1529 },
    { 1277, 1560 }, { 1280, 1589 }, { 1282, 1623 }, { 1284, 1658 }, { 1286, 1689 }, { 1288, 1724 }, { 1290, 1756 },
    { 1292, 1793 }, { 1294, 1826 }, { 1296, 1862 }, { 1298, 1893 }, { 1300, 1926 }, { 1302, 1966 }, { 1304, 1999 },
    { 1307, 2024 }, { 1317, 2049 }, { 1321, 2073 }, { 1324, 2097 }, { 1327, 2122 }, { 1501, 2140 }, { 1768, 2146 },
    { 1795, 2170 }, { 1804, 2197 }, { 1812, 2221 }, { 1819, 2248 }, { 1824, 2276 }, { 1831, 2304 }, { 1836, 2329 },
    { 1842, 2356 }, { 1847, 2382 }, { 1852, 2409 }, { 1858, 2436 }, { 1862, 2463 }, { 1866, 2487 }, { 1869, 2513 },
    { 1873, 2537 }, { 1877, 2566 }, { 1880, 2592 }, { 1884, 2625 }, { 1887, 2650 }, { 1890, 2674 }, { 1894, 2704 },
    { 1897, 2733 }, { 1901, 2766 }, { 1905, 2799 }, { 1908, 2834 }, { 1912, 2864 }, { 1915, 2889 }, { 1918, 2924 },
    { 1921, 2953 }, { 1924, 2982 }, { 1927, 3014 }, { 1930, 3042 }, { 1933, 3073 }, { 1936, 3105 }, { 1939, 3131 },
    { 1942, 3165 }, { 1945, 3198 }, { 1948, 3225 }, { 1951, 3250 }, { 1953, 3277 }, { 1956, 3309 }, { 1960, 3333 },
    { 1967, 3357 }, { 2001, 3369 }, { 2501, 3371 }, { 2528, 3332 }, { 2530, 3299 }, { 2532, 3253 }, { 2534, 3206 },
    { 2536, 3140 }, { 2538, 3067 }, { 2540, 2991 }, { 2542, 2900 }, { 2544, 2822 }, { 2546, 2741 }, { 2548, 2658 },
    { 2550, 2575 }, { 2552, 2493 }, { 2554, 2416 }, { 2556, 2343 }, { 2558, 2270 }, { 2560, 2200 }, { 2609, 2176 },
    { 3001, 2177 }, { 3501, 2176 }, { 5501, 2175 }, { 6001, 2176 }, { 6683, 2200 }, { 6691, 2227 }, { 6697, 2254 },
    { 6702, 2282 }, { 6707, 2307 }, { 6712, 2332 }, { 6716, 2362 }, { 6721, 2389 }, { 6725, 2415 }, { 6729, 2442 },
    { 6733, 2470 }, { 6737, 2500 }, { 6740, 2524 }, { 6745, 2549 }, { 6748, 2581 }, { 6752, 2615 }, { 6756, 2642 },
    { 6760, 2671 }, { 6764, 2698 }, { 6767, 2726 }, { 6770, 2750 }, { 6773, 2777 }, { 6777, 2809 }, { 6780, 2838 },
    { 6784, 2863 }, { 6788, 2889 }, { 6791, 2919 }, { 6794, 2946 }, { 6799, 2977 }, { 6802, 3003 }, { 6806, 3032 },
    { 6809, 3056 }, { 6814, 3085 }, { 6817, 3110 }, { 6822, 3141 }, { 6826, 3171 }, { 6830, 3195 }, { 6836, 3222 },
    { 6842, 3248 }, { 6847, 3277 }, { 6853, 3302 }, { 6867, 3327 }, { 6942, 3351 }, { 7001, 3358 }, { 7260, 3324 },
    { 7263, 3292 }, { 7265, 3259 }, { 7267, 3230 }, { 7269, 3198 }, { 7271, 3148 }, { 7273, 3096 }, { 7275, 3031 },
    { 7277, 2958 }, { 7279, 2876 }, { 7281, 2794 }, { 7283, 2710 }, { 7285, 2629 }, { 7287, 2541 }, { 7289, 2458 },
    { 7291, 2381 }, { 7293, 2301 }, { 7295, 2226 }, { 7297, 2178 }, { 7501, 2172 }, { 7690, 2153 }, { 7702, 2129 },
    { 7711, 2105 }, { 7739, 2081 }, { 7764, 2056 }, { 7771, 2032 }, { 7777, 2008 }, { 7783, 1984 }, { 7791, 1958 },
    { 7799, 1933 }, { 7808, 1908 }, { 7820, 1881 }, { 7830, 1855 }, { 7836, 1831 }, { 7843, 1805 }, { 7849, 1776 },
    { 7854, 1749 }, { 7860, 1722 }, { 7865, 1694 }, { 7871, 1668 }, { 7876, 1638 }, { 7882, 1609 }, { 7887, 1585 },
    { 7894, 1560 }, { 7899, 1534 }, { 7903, 1504 }, { 7907, 1476 }, { 7912, 1449 }, { 7916, 1422 }, { 7921, 1394 },
    { 7926, 1365 }, { 7930, 1337 }, { 7935, 1306 }, { 7940, 1280 }, { 7944, 1253 }, { 7948, 1227 }, { 7953, 1198 },
    { 7958, 1170 }, { 7964, 1144 }, { 7968, 1118 }, { 7973, 1091 }, { 7979, 1066 }, { 7987, 1037 }, { 7994, 1013 },
    { 7997, 989 }, { 8001, 964 }, { 8006, 930 }, { 8009, 897 }, { 8014, 873 }, { 8054, 849 }, { 8309, 879 },
    { 8311, 912 }, { 8313, 963 }, { 8315, 1018 }, { 8317, 1062 }, { 8319, 1134 }, { 8321, 1207 }, { 8323, 1290 },
    { 8325, 1379 }, { 8327, 1473 }, { 8329, 1567 }, { 8331, 1658 }, { 8333, 1749 }, { 8335, 1844 }, { 8337, 1926 },
    { 8339, 2006 }, { 8341, 2038 }, { 8501, 2046 }
};
#define N(a) ((int)(sizeof a / sizeof a[0]))

static int out[2];                          /* the last EV_WHEEL output per wheel */
static void run(int ms)                     /* the main loop: inputs_poll() each pass, analog once per ms */
{
    for (int i = 0; i < ms; i++) {
        g_ms++; g_ticks += 50;
        inputs_poll();
        input_ev_t e;
        while (inputs_pop(&e)) if (e.type == EV_WHEEL) out[e.a] = e.d;
    }
}
/* plays a trace on wheel w; at(ms, d) sees the wheel's output after every ms */
static void play(int w, const sample_t *s, int n, void (*at)(int ms, uint16_t raw, int d))
{
    for (int i = 0; i < n; i++) {
        raw[w] = s[i].v;
        int until = i + 1 < n ? s[i + 1].ms : s[i].ms + 500;
        for (int ms = s[i].ms; ms < until; ms++) { run(1); if (at) at(ms, s[i].v, out[w]); }
    }
}

/* GLIDE (the default effect) settled at mod wheel w, after `from` held long enough to settle */
static wfx_out_t glide_at(uint8_t from, uint8_t w)
{
    wheel_cfg_t c; wheel_defaults(&c);
    wfx_state_t st; wfx_out_t o; wfx_reset(&st);
    for (int i = 0; i < 4000; i++) wfx_run(WFX_GLIDE, from, 1, &c, &st, &o);
    for (int i = 0; i < 4000; i++) wfx_run(WFX_GLIDE, w, 1, &c, &st, &o);
    return o;
}
static bool off(wfx_out_t o) { return o.bend == 0 && o.glide == 0 && o.wow == 0 && o.speed == 65536 && !o.settling; }

/* ---- the mod wheel at its stop reads 0 and GLIDE is off */
static int mod_max, mod_last_nonzero_raw, mod_bottom_bad;
static void mod_at(int ms, uint16_t r, int d)
{
    if (d > mod_max) mod_max = d;
    if (ms >= 2426 && ms < 7390 && d != 0) mod_bottom_bad++;        /* landed on the stop until it leaves */
    if (d && r < mod_last_nonzero_raw) mod_last_nonzero_raw = r;
}
static void t_mod_bottom(void)
{
    mod_last_nonzero_raw = 4096;
    play(WHEEL_MOD, MOD, N(MOD), mod_at);
    printf("  mod trace: 0 on the stop (%d ms not 0), lowest raw read as above 0: %d, top %d\n", mod_bottom_bad,
           mod_last_nonzero_raw, mod_max);
    CHECK(mod_bottom_bad == 0);
    CHECK(mod_max == 127 && out[WHEEL_MOD] == 127);                 /* the whole travel is still there */
    /* every raw value the stop gave (873 settled .. 909 on landing) and the margin above it, from any direction */
    for (int from = 0; from < 2; from++)
        for (uint16_t r = 860; r <= 980; r++) {
            raw[WHEEL_MOD] = from ? 3515 : 1500; run(5);
            raw[WHEEL_MOD] = r; run(60);                            /* the hysteresis follows a step of < 41 too */
            raw[WHEEL_MOD] = (uint16_t)(r + 15); run(5);            /* ... and noise on the stop is ignored */
            raw[WHEEL_MOD] = r; run(5);
            if (out[WHEEL_MOD] != 0) printf("  mod raw %u reads %d\n", r, out[WHEEL_MOD]);
            CHECK(out[WHEEL_MOD] == 0);
        }
    /* the effect: thrown from the top, then the measured stop's output: GLIDE off, pitch bend 0 */
    raw[WHEEL_MOD] = 3515; run(50); CHECK(out[WHEEL_MOD] == 127);
    raw[WHEEL_MOD] = 873; run(50);
    wfx_out_t o = glide_at(127, (uint8_t)out[WHEEL_MOD]);
    CHECK(out[WHEEL_MOD] == 0 && off(o));
    /* just above the dead zone the effect fades in (no jump: the first step is the smallest) */
    raw[WHEEL_MOD] = 1010; run(50);
    CHECK(out[WHEEL_MOD] == 1);
}

/* ---- the pitch wheel: full scale both ways, 0 at rest */
static int pb_min, pb_max, pb_rest_bad;
static void pitch_at(int ms, uint16_t r, int d)
{
    (void)ms;
    if (d < pb_min) pb_min = d;
    if (d > pb_max) pb_max = d;
    if (r >= 2040 && r <= 2210 && d != 0) pb_rest_bad++;
}
static void t_pitch_range(void)
{
    raw[WHEEL_PITCH] = 2052; run(10);
    play(WHEEL_PITCH, PITCH, N(PITCH), pitch_at);
    printf("  pitch trace: %d .. %+d, %d ms off 0 at rest\n", pb_min, pb_max, pb_rest_bad);
    CHECK(pb_min == -8192 && pb_max == 8191 && pb_rest_bad == 0);
    CHECK(out[WHEEL_PITCH] == 0);                                   /* back at the centre: 0 */
    /* the measured ends and resting points */
    static const struct { uint16_t raw; int want; } P[] = {
        { 849, -8192 }, { 874, -8192 }, { 898, -8192 }, { 3358, 8191 }, { 3369, 8191 }, { 3371, 8191 },
        { 2049, 0 }, { 2052, 0 }, { 2054, 0 }, { 2176, 0 }, { 2200, 0 } };
    for (int i = 0; i < N(P); i++) {
        raw[WHEEL_PITCH] = P[i].raw < 2115 ? 3000 : 1200; run(5);  /* from the other side */
        raw[WHEEL_PITCH] = P[i].raw; run(60);
        if (out[WHEEL_PITCH] != P[i].want) printf("  pitch raw %u reads %d\n", P[i].raw, out[WHEEL_PITCH]);
        CHECK(out[WHEEL_PITCH] == P[i].want);
    }
    /* monotonic over the travel */
    int prev = -8193, bad = 0;
    for (uint16_t r = 800; r <= 3450; r += 50) { raw[WHEEL_PITCH] = r; run(5); bad += out[WHEEL_PITCH] < prev; prev = out[WHEEL_PITCH]; }
    CHECK(bad == 0);
    raw[WHEEL_PITCH] = 2052; run(10);
}

int main(void)
{
    inputs_init();
    run(10);                                                        /* the first readings */
    t_mod_bottom();
    t_pitch_range();
    if (fails) { printf("%d wheel input checks FAILED\n", fails); return 1; }
    printf("all wheel input tests passed (%d checks)\n", checks);
    return 0;
}
