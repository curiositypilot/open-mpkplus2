/* OPEN MPK4 app-level host tests (harness.h): what the player does on the unit, what comes out of the MIDI ports and
 * what the screen shows. One test per fixed behaviour; the QA item it covers is named (docs/qa/40.02.md). */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include "tempo.h"
#include <unistd.h>
#include <sys/wait.h>
#include "harness.h"
#include "app_int.h"
#include "board.h"
#include "gfx.h"
#include "midi.h"
#include "app.h"
#include "ui/ui.h"
#include "wheelfx.h"

int fails, checks;
#define TFX (L.trk[L.active].sound.fx)              /* the active track's effect settings */
#define WHEEL_FX (L.trk[L.active].sound.wheel)      /* ... and its wheel effect */
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ------------------------------------------------------------------ helpers */
static bool is_on(const mmsg_t *m) { return (m->b[0] & 0xF0) == 0x90 && m->b[2]; }
static int ons(int out, int ch, uint32_t t0, uint32_t t1)     /* note-ons on MIDI channel ch (1..16) in [t0, t1) */
{
    int c = 0;
    for (int i = 0; i < nmlog; i++) {
        const mmsg_t *m = &MLOG[i];
        c += m->out == out && m->ms >= t0 && m->ms < t1 && is_on(m) && (m->b[0] & 15) == ch - 1;
    }
    return c;
}
static int64_t first_on(int ch, int note, uint32_t t)       /* first USB note-on of `note` (-1 any) at or after t */
{
    for (int i = 0; i < nmlog; i++) {
        const mmsg_t *m = &MLOG[i];
        if (m->out == OUT_USB_ && m->ms >= t && is_on(m) && (m->b[0] & 15) == ch - 1 && (note < 0 || m->b[1] == note)) return m->ms;
    }
    return -1;
}
static uint32_t loop_ms(void) { return (uint32_t)((uint64_t)L.length * 60000u / (LOOP_PPQN * S.tempo.bpm)); }
static uint32_t step_ms(void) { return 60000u / (4u * S.tempo.bpm); }
#define KEY_FREEZE_ 23                                  /* SHIFT + this key: FREEZE (app.c KEY_FREEZE) */
static void tap_key(int k, int hold) { h_key(k, true); h_run((uint32_t)hold); h_key(k, false); }
static void shift_press(int b) { h_btn(BTN_SHIFT, true); h_press(b); h_btn(BTN_SHIFT, false); }
static bool key_has(int note) { return SCALES[TH.scale].mask >> ((note - TH.root + 120) % 12) & 1; }

/* the screen shown: the status strip prints its number at (2, 1) */
static int screen_shown(void)
{
    static uint16_t ref[LCD_W * LCD_H];
    const uint16_t *fb = lcd_framebuffer(), bg = fb[0];
    for (int s = 0; s < SCR_COUNT; s++) {
        char b[4]; snprintf(b, sizeof b, "%02d", s + 1);
        gfx_begin(ref); gfx_rect(0, 0, 12, 7, 0); gfx_text(b, 2, 1, 0xFFFF, 1);
        bool same = true;
        for (int y = 1; y < 6 && same; y++) for (int x = 2; x < 10 && same; x++)
            same = (fb[y * LCD_W + x] != bg) == (ref[y * LCD_W + x] != 0);
        if (same) return s;
    }
    return -1;
}
/* x of the TRACKS playhead line (a column of accent from the status strip to the footer), -1 none */
static int playhead_x(void)
{
    const uint16_t *fb = lcd_framebuffer(); uint16_t a = THEMES[S.dev.theme % N_THEMES]->accent;
    a = (uint16_t)(a >> 8 | a << 8);
    for (int x = 20; x < 148; x++) {
        bool col = true;
        for (int y = 8; y < 71 && col; y++) col = fb[y * LCD_W + x] == a;
        if (col) return x;
    }
    return -1;
}

/* ------------------------------------------------------------------ #4 loop start and playheads */
static void t_loop_start(void)
{
    h_boot(true);
    S.tempo.click = true;
    h_press(BTN_REC);                                   /* armed */
    h_run(500);
    uint32_t t0 = h_ms() + 1;
    tap_key(12, 100);                                   /* starts the loop and the recording */
    CHECK(first_on(S.tempo.click_ch + 1, -1, t0) == t0);   /* the downbeat clicks with the first note (40.02: a beat later) */
    CHECK(first_on(1, 60, t0) == t0);
    h_run(loop_ms() - 200);
    h_press(BTN_REC);                                   /* recording off, playing on */
    for (int lap = 1; lap <= 3; lap++) {
        uint32_t at = t0 + (uint32_t)lap * loop_ms();
        h_run(at + 50 - h_ms());
        CHECK(first_on(1, 60, at - 50) == at);          /* the recorded note plays exactly on the loop start */
    }
    h_press(BTN_PLAY); h_run(300);                      /* stopped and started again: the first event on the start */
    uint32_t t1 = h_ms() + 1;
    h_press(BTN_PLAY); h_run(100);
    CHECK(first_on(1, 60, t1) == t1);
}

/* every playhead on screen is the looper's own position of the track: a 12-step track in a 16-step loop has its line
 * on step 0 whenever its step-0 note sounds, also once the loops drift apart */
static void t_playheads(void)
{
    h_boot(true);
    looper_track_steps(&L, 0, 12);
    loop_step_t st = { .n = 1, .note = { 64 }, .vel = 100, .gate = 6, .prob = 100, .ratchet = 1 };
    looper_step_set(&L, 0, 0, L.step, &st);
    h_btn(BTN_ENC_PUSH, true); h_btn(BTN_ENC_PUSH, false);   /* TRACKS */
    h_run(50);
    CHECK(screen_shown() == SCR_TRACKS);
    h_press(BTN_PLAY);
    int hits = 0, right = 0;
    uint32_t end = h_ms() + 5 * loop_ms();
    while (h_ms() < end) {
        int n0 = nmlog; h_run(1);
        bool hit = false;
        for (int i = n0; i < nmlog; i++) hit |= MLOG[i].out == OUT_USB_ && is_on(&MLOG[i]) && MLOG[i].b[1] == 64;
        if (hit) { h_run(16); hits++; int x = playhead_x(); right += x >= 20 && x < 25; }   /* the next frame */
    }
    CHECK(hits >= 6 && right == hits);                  /* 40.02 drew the master position mod 12: off after a loop */
}

/* ------------------------------------------------------------------ #5 recording layers */
static void t_record_layers(void)
{
    h_boot(true);
    h_press(BTN_PLAY);
    h_press(BTN_REC); h_run(100); tap_key(12, 80); h_run(loop_ms() - 300); h_press(BTN_REC);   /* take 1 */
    h_press(BTN_REC); h_run(100); tap_key(14, 80); h_run(loop_ms() - 300); h_press(BTN_REC);   /* take 2 */
    uint32_t t = h_ms(); h_run(loop_ms());
    CHECK(ons(OUT_USB_, 1, t, h_ms()) == 2);            /* the second take layered on the first */
    CHECK(L.playing && !L.recording);                   /* REC again stops recording, playback goes on */
    shift_press(BTN_REC);                               /* SHIFT + REC: clear the track */
    t = h_ms(); h_run(loop_ms());
    CHECK(ons(OUT_USB_, 1, t, h_ms()) == 0);
    h_press(BTN_UNDO);                                  /* undoable */
    t = h_ms(); h_run(loop_ms());
    CHECK(ons(OUT_USB_, 1, t, h_ms()) == 2);
    /* OVERDUB: armed now, records from the next bar on */
    h_press(BTN_OVERDUB);
    CHECK(A.punch && !L.recording);
    uint16_t n0 = looper_count(&L, 0);
    while (!L.recording) { h_key(16, true); h_run(5); h_key(16, false); h_run(20); }
    CHECK(L.tpos[0] < 3 * L.step);                      /* it started on the bar line */
    CHECK(looper_count(&L, 0) == n0);                   /* nothing played before the bar was taken */
    tap_key(17, 50);
    CHECK(looper_count(&L, 0) == n0 + 2);
    h_press(BTN_OVERDUB);
    CHECK(!L.recording);
    /* stopped: REC arms, the first note starts loop and recording */
    h_press(BTN_PLAY); h_press(BTN_REC);
    CHECK(A.armed && !L.playing);
    tap_key(19, 50);
    CHECK(L.playing && L.recording);
}

/* ------------------------------------------------------------------ #6 several tracks */
static void t_multitrack(void)
{
    h_boot(true);
    h_press(BTN_PLAY);
    h_press(BTN_REC);                                   /* T1 */
    for (int i = 0; i < 4; i++) { tap_key(12, 100); h_run(loop_ms() / 4 - 101); }
    h_press(BTN_PLUS);                                  /* T2 while recording: recording follows at once */
    for (int i = 0; i < 4; i++) { tap_key(16, 100); h_run(loop_ms() / 4 - 101); }
    h_press(BTN_REC);
    h_btn(BTN_ENC_PUSH, true); h_pad(2, true); h_pad(2, false); h_btn(BTN_ENC_PUSH, false);   /* T3 (push + pad) */
    CHECK(L.active == 2);
    h_press(BTN_REC);
    for (int i = 0; i < 4; i++) { h_pad(i, true); h_run(200); h_pad(i, false); h_run(loop_ms() / 4 - 202); }
    h_press(BTN_REC);
    h_wheel(WHEEL_PITCH, 4000); h_run(300); h_wheel(WHEEL_PITCH, 0);   /* a bend on T3 */
    int a = 0, b = 0, c = 0;
    for (int lap = 0; lap < 4; lap++) {
        uint32_t t0 = h_ms(); h_run(loop_ms());
        int n1 = ons(OUT_USB_, 1, t0, h_ms()), n2 = ons(OUT_USB_, 2, t0, h_ms()), n3 = ons(OUT_USB_, 3, t0, h_ms());
        CHECK(n1 == ons(OUT_DIN_, 1, t0, h_ms()) && n2 == ons(OUT_DIN_, 2, t0, h_ms()) && n3 == ons(OUT_DIN_, 3, t0, h_ms()));
        if (lap == 0) { a = n1; b = n2; c = n3; }
        CHECK(n1 == a && n2 == b && n3 == c);
    }
    CHECK(a >= 2 && b >= 2 && c >= 6);
}

/* ------------------------------------------------------------------ #7 channels */
static void t_default_channels(void)
{
    h_boot(true);
    for (int t = 0; t < LOOP_TRACKS; t++) CHECK(L.trk[t].ch == t);
    looper_track_channel(&L, 0, 9);                     /* P1's T1 moved to channel 10, then a new pattern */
    tap_key(12, 50);
    h_press(BTN_BANK); h_pad(1, true); h_pad(1, false); h_press(BTN_BANK);
    CHECK(S.play.pattern == 1);
    for (int t = 0; t < LOOP_TRACKS; t++) CHECK(L.trk[t].ch == t);
    CHECK(L.length == LOOP_BAR && L.trk[0].steps == 16);
}

/* ------------------------------------------------------------------ #8 knobs */
static void t_knobs(void)
{
    h_boot(true);
    uint8_t root = TH.root;
    h_knob(0, 10, 40);                                  /* slow: 5 ticks a key */
    CHECK(TH.root == (root + 2) % 12);
    h_run(300);
    uint16_t bpm = S.tempo.bpm;
    h_knob(7, 10, 40);                                  /* slow, a long range: one per tick */
    CHECK(S.tempo.bpm == bpm + 10);
    h_run(300);
    bpm = S.tempo.bpm;
    h_knob(7, 10, 2);                                   /* fast: accelerated */
    CHECK(S.tempo.bpm >= bpm + 50);
    h_run(300);
    uint8_t ch = L.trk[0].ch;
    h_knob(4, 3, 40);                                   /* brushing the channel knob does not change it */
    CHECK(L.trk[0].ch == ch);
    h_run(300);
    int s = sound_index();
    h_knob(1, 10, 40);                                  /* the scale / style list: 2 ticks an entry */
    CHECK(sound_index() == s + 5);
    h_run(300);
    h_knob(1, -10, 40);
    CHECK(sound_index() == s);
}

/* ------------------------------------------------------------------ #10 ARP screen */
static void t_arp_screen(void)
{
    h_boot(true);
    h_press(BTN_ARP);
    CHECK(S.play.arp_on);
    h_run(1500);
    CHECK(screen_shown() == SCR_HOME);
    h_key(12, true); h_key(16, true); h_run(400);
    CHECK(screen_shown() == SCR_ARP);                   /* the arp plays: its screen */
    h_key(12, false); h_key(16, false); h_run(2000);
    CHECK(screen_shown() == SCR_HOME);                  /* and back */
}

/* ------------------------------------------------------------------ #11 step edit */
static void t_step_edit(void)
{
    h_boot(true);
    CHECK(L.trk[0].steps == 16);
    h_btn(BTN_SHIFT, true); h_key(21, true); h_key(21, false); h_btn(BTN_SHIFT, false);   /* EDIT */
    h_run(50);
    CHECK(A.step_edit && screen_shown() == SCR_STEP);
    h_pad(3, true); h_pad(3, false);
    loop_step_t s;
    CHECK(looper_step_get(&L, 0, 3, L.step, &s));
    h_press(BTN_PLUS);                                  /* page 2: steps 9-16 */
    h_pad(3, true); h_pad(3, false);
    CHECK(looper_step_get(&L, 0, 11, L.step, &s));
    CHECK(L.active == 0);                               /* -/+ page in step edit, the track stays */
    h_btn(BTN_SHIFT, true); h_enc(16); h_btn(BTN_SHIFT, false);   /* SHIFT + encoder: 32 steps */
    CHECK(L.trk[0].steps == 32);
    uint16_t bpm = S.tempo.bpm;
    h_knob(7, 10, 40);                                  /* K8 is tempo here too: the length stays */
    CHECK(L.trk[0].steps == 32 && S.tempo.bpm == bpm + 10);
    h_press(BTN_MINUS); h_press(BTN_MINUS);             /* back past page 1, wrapping to page 4 */
    CHECK(A.step_sel / N_PADS == 3);
    /* playing: the page follows the playhead until paged by hand */
    h_press(BTN_PLAY);
    h_run(step_ms() * 9 + 5);
    CHECK(A.step_sel / N_PADS == 1);
    h_press(BTN_MINUS);
    int page = A.step_sel / N_PADS;
    h_run(step_ms() * 16);
    CHECK(A.step_sel / N_PADS == page);
}

/* ------------------------------------------------------------------ #12 keys, chords and effects follow the key */
static int notes_since(int n0, uint8_t *out, int max)
{
    int k = 0;
    for (int i = n0; i < nmlog && k < max; i++) if (MLOG[i].out == OUT_USB_ && is_on(&MLOG[i])) out[k++] = MLOG[i].b[1];
    return k;
}
static void t_harmony(void)
{
    h_boot(true);
    h_knob(0, 10, 40); h_run(300);                      /* key: two up */
    h_knob(1, 2, 40); h_run(300);                       /* scale: the next in the list */
    CHECK(TH.root == 2 && TH.scale == 1);
    uint8_t n[64]; int k;
    for (int key = 0; key < N_KEYS; key++) {
        int n0 = nmlog; tap_key(key, 10);
        k = notes_since(n0, n, 64);
        CHECK(k == 1 && key_has(n[0]));
        if (key == 12) CHECK(n[0] % 12 == TH.root);      /* Spread: the middle key is the root */
    }
    for (int p = 0; p < 7; p++) {                       /* pads: the chords of the same key and scale, I..VII */
        int n0 = nmlog; h_pad(p, true); h_run(20); h_pad(p, false);
        k = notes_since(n0, n, 64);
        CHECK(k >= 3);
        for (int i = 0; i < k; i++) CHECK(key_has(n[i]));
        CHECK(pad_root_semis(p) == scale_degree_offset(TH.scale, p) % 12);
    }
    h_knob(3, 7, 40); h_run(300);                       /* K4 octaver (6 values: 7 ticks each): +1 octave */
    CHECK(TFX.octaver == OCT_UP1);
    int n0 = nmlog; tap_key(12, 10);
    k = notes_since(n0, n, 64);
    CHECK(k == 2 && n[1] == n[0] + 12);
    h_knob(3, -7, 40); h_run(300);
    h_knob(5, 6, 40); h_run(300);                       /* K6 shadow (8 values: 6 ticks each): a third above */
    CHECK(TFX.harmony == HARM_3RD);
    n0 = nmlog; h_pad(0, true); h_run(20); h_pad(0, false);
    k = notes_since(n0, n, 64);
    uint8_t pc[8]; int npc = pad_chord(0, pc, NULL);
    CHECK(k > npc && k <= 2 * npc);                     /* the chord and its shadows (one attack where they meet) */
    for (int i = 0; i < k; i++) CHECK(key_has(n[i]));
    h_run(300);
    int s = sound_index();
    h_knob(1, 2 * (SCALE_COUNT - 1 - s), 40); h_run(300);   /* the first style */
    CHECK(S.play.style == 0);
    for (int p = 0; p < 8; p++) {
        int m0 = nmlog; h_pad(p, true); h_run(20); h_pad(p, false);
        k = notes_since(m0, n, 64);
        CHECK(k >= 3);
        for (int i = 0; i < k; i++) CHECK(key_has(n[i]));
    }
}

/* ------------------------------------------------------------------ #1 a fast wheel never fills a queue */
static void t_coalesce(void)
{
    h_boot(true);
    usb_fifo_drops = din_drops = 0;
    uint32_t drop0 = midi_usb_dropped();
    usb_host_reading = false;                           /* the host stalls for a second while the wheel sweeps */
    int last = 0;
    for (int i = 0; i < 1000; i++) { last = (i * 37) % 16000 - 8000; h_wheel(WHEEL_PITCH, last); }
    tap_key(12, 20);                                    /* a note in the middle of it */
    usb_host_reading = true;
    h_run(50);
    CHECK(usb_fifo_drops == 0 && din_drops == 0 && midi_usb_dropped() == drop0);
    int bends = 0, lastv = -1;
    for (int i = 0; i < nmlog; i++) if (MLOG[i].out == OUT_USB_ && (MLOG[i].b[0] & 0xF0) == 0xE0) {
        bends++; lastv = (MLOG[i].b[1] | MLOG[i].b[2] << 7) - 8192;
    }
    CHECK(lastv == last);                               /* the latest value always arrives */
    CHECK(bends <= 60);                                 /* the stall coalesced: the queue held notes, not old bends */
    CHECK(first_on(1, 60, 0) >= 0);
    /* DIN at 31250 baud carries about one message per ms: the bends take what is left after the notes, so a note
     * played during the sweep still leaves at once */
    h_wheel(WHEEL_PITCH, 0);
    for (int i = 0; i < 200; i++) h_wheel(WHEEL_PITCH, (i * 53) % 16000 - 8000);
    uint32_t t = h_ms() + 1;
    int n0 = nmlog; tap_key(14, 20);
    int64_t at = -1;
    for (int i = n0; i < nmlog && at < 0; i++) if (MLOG[i].out == OUT_DIN_ && is_on(&MLOG[i])) at = MLOG[i].ms;
    CHECK(at >= 0 && at - t <= 2 && din_drops == 0);
}

/* ------------------------------------------------------------------ #3 saving */
static void t_saving(void)
{
    h_boot(true);
    h_press(BTN_PLAY); h_press(BTN_REC);
    uint32_t w0 = flash_writes;
    for (int i = 0; i < 24; i++) { tap_key(12, 50); h_run(5000); }   /* two minutes of recording */
    CHECK(flash_writes == w0);                          /* never while recording */
    h_press(BTN_REC);
    for (int i = 0; i < 10; i++) { h_knob(7, 2, 40); h_run(5000); }  /* tweaking while it plays */
    CHECK(flash_writes == w0);
    h_press(BTN_PLAY); h_run(100);                      /* STOP saves */
    CHECK(flash_writes == w0 + 2 && !store_dirty());    /* the pattern and the settings */
    h_press(BTN_PLAY); h_knob(7, 2, 40);
    h_run(59000);
    CHECK(flash_writes == w0 + 2);
    h_run(2000);                                        /* a minute untouched: saved */
    CHECK(flash_writes == w0 + 3);
    /* a session like the one logged on 40.02 (25 minutes: playing, recording a part and tweaking every few seconds,
     * stopping every few minutes); 40.02 erased 123 sectors in it */
    uint32_t s0 = flash_sectors_written;
    for (int m = 0; m < 25; m++) {
        if (m % 3 == 0) { h_press(BTN_REC); tap_key(12 + m % 8, 100); h_run(2000); h_press(BTN_REC); }
        for (int i = 0; i < 6; i++) { h_knob(i % 8, 3, 40); h_run(9000); }
        if (m % 3 == 2) { h_press(BTN_PLAY); h_run(500); h_press(BTN_PLAY); }
    }
    printf("  saving: %u sectors written in a 25-minute session (40.02: 123)\n", flash_sectors_written - s0);
    CHECK(flash_sectors_written - s0 <= 25);
}

/* ------------------------------------------------------------------ #14 / #15 the mod wheel's effects
 * What sounds, followed at the receivers (harness.h: h_sounding, h_dups, h_orphans): a note-on for a note already
 * sounding is a duplicate, a note-off for one not sounding an orphan. */
#define dups h_dups
#define orphans h_orphans
static int sounding_on(int ch, uint8_t *out)                 /* USB notes sounding on MIDI channel ch (1..16), rising */
{
    int k = 0;
    for (int n = 0; n < 128; n++) if (h_sounding[0][ch - 1][n]) out[k++] = (uint8_t)n;
    return k;
}
static int stuck_notes(void)
{
    int s = 0;
    for (int o = 0; o < 2; o++) for (int c = 0; c < 16; c++) for (int n = 0; n < 128; n++) s += h_sounding[o][c][n];
    return s;
}
static bool same_set(const uint8_t *a, int na, const uint8_t *b, int nb)   /* b rising, a any order (repeats count once) */
{
    int k = 0;
    for (int i = 0; i < 128; i++) {
        bool in_a = false; for (int j = 0; j < na; j++) in_a |= a[j] == i;
        bool in_b = false; for (int j = 0; j < nb; j++) in_b |= b[j] == i;
        if (in_a != in_b) return false;
        k += in_b;
    }
    return k == nb;
}
static wfx_out_t request(uint8_t fx, int w)                  /* what effect fx asks for at wheel w (settled) */
{
    wfx_state_t s; wfx_out_t o; wfx_reset(&s);
    for (int i = 0; i < 100; i++) wfx_run(fx, (uint8_t)w, 50, &S.wheel, &s, &o);
    return o;
}
static int msgs_since(int n0, int ch)                        /* channel messages on ch (1..16), either output */
{
    int c = 0;
    for (int i = n0; i < nmlog; i++) c += MLOG[i].b[0] >= 0x80 && MLOG[i].b[0] < 0xF0 && (MLOG[i].b[0] & 15) == ch - 1;
    return c;
}
static uint32_t beat_ms(void) { return 60000u / S.tempo.bpm; }
/* hold SHIFT, move the wheel to fx's zone, let go (it plays from there); then the wheel back to the bottom */
static uint8_t zone_mid(uint8_t fx) { return (uint8_t)((fx * 128 + 64) / WFX_COUNT); }
static void choose(uint8_t fx)
{
    h_btn(BTN_SHIFT, true); h_run(10);
    h_wheel(WHEEL_MOD, A.mod > 64 ? 0 : 127); h_run(10);   /* (a move, whatever the zone) */
    h_wheel(WHEEL_MOD, zone_mid(fx)); h_run(10);
    h_btn(BTN_SHIFT, false); h_run(10);
    h_wheel(WHEEL_MOD, 0); h_run(10);
}
static int bend_on(int ch)                                   /* the last pitch bend sent on ch (1..16), USB; 0 = none */
{
    for (int i = nmlog - 1; i >= 0; i--)
        if (MLOG[i].out == OUT_USB_ && MLOG[i].b[0] == (0xE0 | (ch - 1))) return (MLOG[i].b[1] | MLOG[i].b[2] << 7) - 8192;
    return 0;
}
static int cc_on(int ch, int cc)                             /* the last value of controller cc on ch, USB; -1 = none */
{
    for (int i = nmlog - 1; i >= 0; i--)
        if (MLOG[i].out == OUT_USB_ && MLOG[i].b[0] == (0xB0 | (ch - 1)) && MLOG[i].b[1] == cc) return MLOG[i].b[2];
    return -1;
}
static ui_model_t VM;
static const ui_model_t *view(void) { memset(&VM, 0, sizeof VM); wheel_model(&VM); return &VM; }

/* QA 40.02 #27: the picker. SHIFT held and the wheel moved: the zone under the wheel (one per effect, in catalogue
 * order, no flicker at the borders), the wheel driving no effect meanwhile; let go: that effect plays at once, easing
 * in (#31). SHIFT without a wheel move keeps its meaning; PROG EDIT opens TRACKS */
static void t_wheel_pick(void)
{
    h_boot(true);
    CHECK(WHEEL_FX == WFX_GLIDE);                     /* the first boot's effect */
    for (uint8_t fx = 0; fx < WFX_COUNT; fx++) {
        h_btn(BTN_SHIFT, true); h_run(10);
        int n0 = nmlog;
        for (int w = 0; w <= 127; w += 5) { h_wheel(WHEEL_MOD, w); h_run(3); }   /* a sweep while picking ... */
        h_wheel(WHEEL_MOD, zone_mid(fx)); h_run(20);
        CHECK(view()->pick.on && view()->pick.sel == fx && wheel_view_up());
        CHECK(msgs_since(n0, 1) == 0);                  /* ... sends nothing (GLIDE, playing until now, stays at rest) */
        /* QA 40.02 #31: let go, and the effect plays at once from where the wheel is: its amount eases in from 0 over
         * ~120 ms (no wait for the wheel to come down) */
        uint8_t w = zone_mid(fx);
        h_btn(BTN_SHIFT, false);
        CHECK(WHEEL_FX == fx && !view()->pick.on && A.pop == POP_FX && view()->pick.cur == fx);
        uint8_t v0 = view()->wheel.value;
        h_run(60); uint8_t v1 = view()->wheel.value;
        h_run(80);
        if (v0 >= v1 || v1 >= w || view()->wheel.value != w) printf("  %s engaging: %d, %d, %d (wheel %d)\n", WFX[fx].name, v0, v1, view()->wheel.value, w);
        CHECK(v0 < v1 && v1 < w && view()->wheel.value == w);
        if (fx == WFX_BLOOM) CHECK(FX.wheel.bloom == request(fx, w).bloom);
        h_wheel(WHEEL_MOD, 110); h_run(10);              /* from then on it follows the wheel */
        CHECK(view()->wheel.value == 110);
        h_wheel(WHEEL_MOD, 0); h_run(3500);             /* (GLIDE eases back) */
    }
    /* a wheel shaking across a zone border while picking never flickers */
    h_btn(BTN_SHIFT, true); h_wheel(WHEEL_MOD, 100); h_run(5);
    uint8_t b = 0; for (int w = 1; w < 128 && !b; w++) if (wfx_zone_of(w) != wfx_zone_of(w - 1) && wfx_zone_of(w) == 3) b = (uint8_t)w;
    h_wheel(WHEEL_MOD, b + WFX_PICK_HYST); h_run(5);
    uint8_t z = view()->pick.sel; int changes = 0;
    for (int i = 0; i < 40; i++) { h_wheel(WHEEL_MOD, b - 1 + i % 3); h_run(2); changes += view()->pick.sel != z; }
    CHECK(z == 3 && changes == 0);
    h_btn(BTN_SHIFT, false); h_wheel(WHEEL_MOD, 0); h_run(1500);
    /* SHIFT's own meanings while the wheel stays put: nothing picked */
    int pat = S.play.pattern;
    shift_press(BTN_PLUS); h_run(1600);                 /* SHIFT + +: the next pattern (its tracks, their effects) */
    CHECK(S.play.pattern != pat && A.pop != POP_FX && !view()->pick.on);
    uint8_t fx = WHEEL_FX;
    int drift = TFX.drift; h_btn(BTN_SHIFT, true); h_knob(0, 6, 30); h_wheel(WHEEL_MOD, 1); h_btn(BTN_SHIFT, false); h_run(20);
    CHECK(TFX.drift != drift && WHEEL_FX == fx && A.pop != POP_FX);   /* SHIFT + K1 (and a wheel twitch): DRIFT */
    shift_press(BTN_OCT_DN); CHECK(A.menu); h_enc(-20);  /* PROG EDIT: the menu at TRACKS */
    ui_model_t mm; memset(&mm, 0, sizeof mm); menu_model(&mm);
    CHECK(mm.menu.tab == TAB_TRACKS && !strcmp(mm.menu.tabs[0], "TRACKS") && !strcmp(mm.menu.name[0], "TRACK CHANNEL"));
    shift_press(BTN_OCT_DN); CHECK(!A.menu);
}

/* #15: RISE and SPREAD re-voice what is held as the wheel moves: notes that change pitch move (off, then on at the
 * press's velocity), the others are not struck again; nothing doubles, nothing sticks */
static void sweep_check(uint8_t fx, const uint8_t *played, int n, bool chord, uint8_t vel)
{
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i <= 127; i += 3) {
        int w = pass ? 127 - i : i;
        int n0 = nmlog; h_wheel(WHEEL_MOD, w); h_run(4);
        wfx_out_t o = request(fx, w);
        uint8_t want[16], now[64];
        for (int k = 0; k < n; k++) {
            if (chord) { int8_t sh[16]; wfx_voice(played, n, o.rise, o.spread, sh); want[k] = (uint8_t)(played[k] + sh[k]); }
            else want[k] = (uint8_t)wfx_map(played, n, o.rise, o.spread, played[k]);
        }
        int k = sounding_on(1, now);
        CHECK(same_set(want, n, now, k));
        for (int j = n0; j < nmlog; j++) if (is_on(&MLOG[j])) CHECK(MLOG[j].b[2] == vel);
    }
    if (dups || orphans) { printf("  dups %d orphans %d played", dups, orphans); for (int k = 0; k < n; k++) printf(" %d", played[k]); printf("\n"); }
    CHECK(dups == 0 && orphans == 0);
}
static void t_wheel_revoice(void)
{
    h_boot(true);
    choose(WFX_RISE); h_run(2000);
    /* a chord pad */
    int n0 = nmlog; h_pad(0, true); h_run(20);
    uint8_t chord[8], now[64]; int n = pad_chord(0, chord, NULL);
    CHECK(same_set(chord, n, now, sounding_on(1, now)));
    uint8_t vel = MLOG[n0].b[2];
    sweep_check(WFX_RISE, chord, n, true, vel);
    choose(WFX_SPREAD); h_run(100);
    sweep_check(WFX_SPREAD, chord, n, true, vel);
    h_pad(0, false); h_run(1000);
    CHECK(stuck_notes() == 0);
    /* keys held together are voiced as one chord (three of different pitch classes: octaves of one note would land
     * on each other) */
    int keys[3]; uint8_t kn[3];
    for (int key = 0, k = 0; k < 3; key++) {
        uint8_t t; voice_notes(key, &t);
        bool fresh = true; for (int j = 0; j < k; j++) fresh &= (t - kn[j]) % 12 != 0;
        if (fresh) { keys[k] = key; kn[k++] = t; }
    }
    for (int i = 0; i < 3; i++) {
        n0 = nmlog; h_key(keys[i], true);
        while (n0 < nmlog && MLOG[n0].out != OUT_USB_) n0++;   /* (DIN may still be sending what came before) */
        CHECK(n0 < nmlog && MLOG[n0].b[1] == kn[i]);
    }
    sweep_check(WFX_SPREAD, kn, 3, false, 100);
    choose(WFX_RISE); h_run(100);
    sweep_check(WFX_RISE, kn, 3, false, 100);
    /* a key released while the wheel moves: its note ends, the others take the voicing of what is still held */
    h_wheel(WHEEL_MOD, 40); h_run(10);
    h_key(keys[0], false); h_wheel(WHEEL_MOD, 70); h_run(10);
    sweep_check(WFX_RISE, kn + 1, 2, false, 100);
    h_key(keys[1], false); h_run(10);
    /* a single key: RISE lifts it an octave a step (while it fits), SPREAD leaves it */
    h_wheel(WHEEL_MOD, 127); h_run(10);
    CHECK(sounding_on(1, now) == 1 && now[0] > kn[2] && (now[0] - kn[2]) % 12 == 0 &&
          now[0] == wfx_map(kn + 2, 1, request(WFX_RISE, 127).rise, 0, kn[2]));
    choose(WFX_SPREAD); h_run(100);                     /* another effect: back where it was played */
    CHECK(sounding_on(1, now) == 1 && now[0] == kn[2]);
    h_wheel(WHEEL_MOD, 0); h_run(10); h_wheel(WHEEL_MOD, 127); h_run(10);
    CHECK(sounding_on(1, now) == 1 && now[0] == kn[2]);
    h_key(keys[2], false); h_wheel(WHEEL_MOD, 0); h_run(1000);
    CHECK(stuck_notes() == 0 && dups == 0 && orphans == 0);
    /* the arp: its notes take the voicing of its held chord */
    choose(WFX_RISE); h_press(BTN_ARP); CHECK(S.play.arp_on);
    h_pad(0, true); h_run(beat_ms() * 2);
    int lo0 = 127, lo1 = 127;
    n0 = nmlog; h_run(beat_ms() * 2);
    for (int i = n0; i < nmlog; i++) if (MLOG[i].out == OUT_USB_ && is_on(&MLOG[i]) && MLOG[i].b[1] < lo0) lo0 = MLOG[i].b[1];
    h_wheel(WHEEL_MOD, 127); h_run(20);
    int8_t sh[16]; uint8_t r = request(WFX_RISE, 127).rise; int vlo = 127;
    wfx_voice(ARP.held, ARP.nheld, r, 0, sh);
    for (int i = 0; i < ARP.nheld; i++) if (ARP.held[i] + sh[i] < vlo) vlo = ARP.held[i] + sh[i];
    n0 = nmlog; h_run(beat_ms() * 2);
    for (int i = n0; i < nmlog; i++) if (MLOG[i].out == OUT_USB_ && is_on(&MLOG[i]) && MLOG[i].b[1] < lo1) lo1 = MLOG[i].b[1];
    CHECK(lo1 < 127 && lo1 > lo0 && lo1 >= vlo);
    h_pad(0, false); h_wheel(WHEEL_MOD, 0); h_press(BTN_ARP); h_run(1000);
    CHECK(stuck_notes() == 0);
}

/* #15: every effect of the catalogue changes what comes out: on a chord held as the wheel moves, or (SWELL, STRUM:
 * they shape attacks) on the chord struck next */
static uint32_t heard(int ch, uint32_t ms)                   /* a hash of what goes out on ch (USB) for ms from now, */
{                                                            /* timed from the first of it */
    uint32_t t0 = 0, hsh = 2166136261u; int n0 = nmlog; bool first = true;
    h_run(ms);
    for (int i = n0; i < nmlog; i++) {
        const mmsg_t *m = &MLOG[i];
        if (m->out != OUT_USB_ || m->b[0] >= 0xF0 || (m->b[0] & 15) != ch - 1) continue;
        if (first) { t0 = m->ms; first = false; }
        uint32_t v = (m->ms - t0) << 24 ^ (uint32_t)m->b[0] << 16 ^ (uint32_t)m->b[1] << 8 ^ m->b[2];
        hsh = (hsh ^ v) * 16777619u;
    }
    return hsh;
}
static void t_wheel_live(void)
{
    h_boot(true);
    for (int fx = 0; fx < WFX_COUNT; fx++) {
        choose((uint8_t)fx);
        CHECK(WHEEL_FX == fx);
        h_run(2000);
        h_pad(0, true); h_run(beat_ms());
        int n0 = nmlog; h_run(beat_ms());
        CHECK(msgs_since(n0, 1) == 0);                  /* a held chord alone: quiet */
        n0 = nmlog; h_wheel(WHEEL_MOD, 100); h_run(beat_ms());
        bool held = msgs_since(n0, 1) > 0;
        h_pad(0, false); h_wheel(WHEEL_MOD, 0); h_run(beat_ms() * 4);
        h_pad(2, true); uint32_t plain = heard(1, beat_ms()); h_pad(2, false); h_run(beat_ms() * 4);
        h_wheel(WHEEL_MOD, 100); h_run(50);
        h_pad(2, true); uint32_t shaped = heard(1, beat_ms()); h_pad(2, false);
        h_wheel(WHEEL_MOD, 0); h_run(beat_ms() * 8);
        if (!held && plain == shaped) printf("  %s does nothing\n", WFX[fx].name);
        CHECK(held || plain != shaped);
        CHECK(stuck_notes() == 0);
    }
}

/* QA 40.02 #33: SHIMMER, DENSITY and STUTTER are heard within a beat of the wheel moving, on the active track, in what
 * a player does: a chord held, the arp running, the loop playing. The beat after the wheel goes up is compared with
 * the same beat 12 beats earlier (the arp's and the loop's own pattern repeat there: what differs is the effect). New
 * attacks are counted (a note-on with no counterpart at the same pitch and time then); SHIMMER's must be on pitches
 * not sounding and at least half the played velocity. */
enum { SIT_CHORD, SIT_ARP, SIT_LOOP, SITS };
typedef struct { uint32_t t; uint8_t n, v; } att_t;
static int attacks(uint32_t t0, uint32_t len, att_t *out, int max)  /* USB note-ons on channel 1 in [t0, t0 + len) */
{
    int k = 0;
    for (int i = 0; i < nmlog && k < max; i++) {
        const mmsg_t *m = &MLOG[i];
        if (m->out == OUT_USB_ && is_on(m) && (m->b[0] & 15) == 0 && m->ms >= t0 && m->ms < t0 + len)
            out[k++] = (att_t){ m->ms - t0, m->b[1], m->b[2] };
    }
    return k;
}
static void to_beat(void) { uint32_t k = tempo_tick_count(); while (tempo_tick_count() / 24 == k / 24) h_run(1); }
static void wheel_heard(uint8_t fx, int sit)
{
    static const char *const SIT[] = { "held chord", "arp", "loop" };
    h_boot(true);
    if (sit == SIT_LOOP) {                              /* a chord on every beat of a one-bar loop */
        h_press(BTN_PLAY); h_press(BTN_REC);
        for (int i = 0; i < 4; i++) { h_pad(i % 2, true); h_run(beat_ms() / 2); h_pad(i % 2, false); h_run(beat_ms() / 2 - 1); }
        h_press(BTN_REC);
    } else h_press(BTN_PLAY);                           /* (the clock runs: beats to compare) */
    choose(fx); h_run(500);
    if (sit == SIT_ARP) h_press(BTN_ARP);
    if (sit != SIT_LOOP) { h_pad(0, true); h_run(beat_ms() * 2); }
    uint8_t played[8]; int np = pad_chord(0, played, NULL);
    to_beat(); uint32_t b0 = h_ms();
    h_run(beat_ms() * 12 - 30);
    h_wheel(WHEEL_MOD, 100);                            /* just before the beat: engaged by then */
    to_beat(); uint32_t b1 = h_ms();
    h_run(beat_ms() + 20);
    att_t a0[64], a1[64];
    int n0 = attacks(b0, beat_ms(), a0, 64), n1 = attacks(b1, beat_ms(), a1, 64), fresh = 0, soft = 0, on_held = 0;
    for (int i = 0; i < n1; i++) {
        bool was = false;
        for (int j = 0; j < n0 && !was; j++) was = a0[j].n == a1[i].n && (a0[j].t > a1[i].t ? a0[j].t - a1[i].t : a1[i].t - a0[j].t) <= 3;
        if (was) continue;
        fresh++;
        if (fx == WFX_SHIMMER) {
            bool chord = false; for (int j = 0; j < np; j++) chord |= (a1[i].n - played[j]) % 12 == 0 && a1[i].n == played[j];
            on_held += chord && sit == SIT_CHORD;
            soft += a1[i].v * 2 < 100;                  /* the pads play velocity 100 */
        }
    }
    bool missing = false;                               /* (STUTTER: the pattern cut short also counts) */
    for (int j = 0; j < n0 && !missing; j++) {
        bool now = false; for (int i = 0; i < n1 && !now; i++) now = a1[i].n == a0[j].n && (a0[j].t > a1[i].t ? a0[j].t - a1[i].t : a1[i].t - a0[j].t) <= 3;
        missing = !now;
    }
    int need = fx == WFX_DENSITY ? 2 : 1;
    bool heard = fresh >= need || (fx == WFX_STUTTER && missing);
    printf("  %s, %s: %d attacks in the beat before, %d with the wheel up, %d new%s\n", WFX[fx].name, SIT[sit], n0, n1, fresh,
           missing ? ", some gone" : "");
    CHECK(heard && soft == 0 && on_held == 0);
    if (sit != SIT_LOOP) h_pad(0, false);
}
static uint8_t heard_fx; static int heard_sit;
static void t_wheel_heard(void) { wheel_heard(heard_fx, heard_sit); }

/* the debug stream tells which effect plays where (QA 40.02 #29: the 40.06 log could not say): a WHEELFX event (track,
 * effect) at every change of the effect the wheel plays, and the state STATUS reports each second */
static int wheelfx_events(int from, uint8_t *trk, uint8_t *fx, int max)
{
    int k = 0;
    for (int i = from; i < nsxlog && k < max; i++)
        if (SXLOG[i].n == 7 && SXLOG[i].b[1] == 0x7D && SXLOG[i].b[2] == 0x4F && SXLOG[i].b[3] == DBG_WHEELFX) {
            trk[k] = SXLOG[i].b[4]; fx[k++] = SXLOG[i].b[5];
        }
    return k;
}
static void t_debug_stream(void)
{
    h_boot(true);
    uint8_t trk[16], fx[16];
    int n = wheelfx_events(0, trk, fx, 16);
    CHECK(n >= 1 && trk[n - 1] == 0 && fx[n - 1] == WHEEL_FX);   /* what plays from the start */
    int s0 = nsxlog;
    choose(WFX_SHIMMER);
    n = wheelfx_events(s0, trk, fx, 16);
    CHECK(n == 1 && trk[0] == 0 && fx[0] == WFX_SHIMMER);
    s0 = nsxlog; h_press(BTN_PLUS);
    n = wheelfx_events(s0, trk, fx, 16);
    CHECK(n == 1 && trk[0] == 1 && fx[0] == L.trk[1].sound.wheel);
    s0 = nsxlog; h_wheel(WHEEL_MOD, 90); h_run(300);
    CHECK(wheelfx_events(s0, trk, fx, 16) == 0);       /* the wheel moving is not a change of effect */
    app_status_t a = app_status();
    CHECK(a.track == 1 && a.wheel_fx == L.trk[1].sound.wheel && a.wheel_amount == 90);
}

/* QA 40.02 #26: the pitch wheel bends its whole range both ways, whatever the mod wheel does. The 40.05 cause: every
 * writer of pitch bend sent on its own (the tape effect, on every track that played; the loop's recorded bend
 * automation, straight from playback) and the output keeps only the latest value per channel, so the last writer won:
 * a recorded bend replayed by the loop reset a held pitch wheel to the recorded value, and the tape's own (always
 * downward) bend used up the wheel's downward travel. Now each channel's bend has one owner, the sum of the pitch wheel
 * and the effect (active track) and the automation, clamped. */
static void t_pitch_wheel(void)
{
    h_boot(true);
    for (uint8_t fx = 0; fx < WFX_COUNT; fx++) {
        choose(fx);
        h_wheel(WHEEL_MOD, 100); h_run(2500);           /* (GLIDE: eased to its depth) */
        for (int dir = -1; dir <= 1; dir += 2) {
            int full = dir < 0 ? -8192 : 8191;
            for (int i = 1; i <= 16; i++) { h_wheel(WHEEL_PITCH, full * i / 16); h_run(3); }
            int worst = 0;
            for (int ms = 0; ms < 1500; ms += 50) {      /* held at the end of its travel, the effect playing on */
                h_run(50);
                int want = full + (fx == WFX_GLIDE ? request(WFX_GLIDE, 100).glide : 0);
                want = want < -8192 ? -8192 : want > 8191 ? 8191 : want;
                int d = bend_on(1) - want; d = d < 0 ? -d : d; if (d > worst) worst = d;
            }
            int slack = fx == WFX_GLIDE ? request(WFX_GLIDE, 100).wow + 16 : 0;   /* the wow rides on the glide */
            if (worst > slack) printf("  %s: pitch wheel %+d off by %d\n", WFX[fx].name, full, worst);
            CHECK(worst <= slack);
            if (dir < 0) CHECK(bend_on(1) == -8192);    /* down: the whole way, every effect */
            h_wheel(WHEEL_PITCH, 0); h_run(20);
        }
        h_wheel(WHEEL_MOD, 0); h_run(3500);
        CHECK(bend_on(1) == 0);
    }
    /* a recorded bend gesture (automation) replayed by the loop while the player holds the wheel down: the sum */
    h_press(BTN_PLAY); h_press(BTN_REC);
    for (int i = 0; i < 4; i++) { tap_key(12, 100); h_run(loop_ms() / 4 - 101); }
    h_press(BTN_REC);
    h_btn(BTN_SHIFT, true); h_press(BTN_OVERDUB); h_btn(BTN_SHIFT, false);
    h_wheel(WHEEL_PITCH, 3000); h_run(100); h_wheel(WHEEL_PITCH, 0); h_run(loop_ms());
    h_btn(BTN_SHIFT, true); h_press(BTN_OVERDUB); h_btn(BTN_SHIFT, false);
    CHECK(!L.rec_auto);
    h_wheel(WHEEL_PITCH, -8192); h_run(5);
    int n0 = nmlog, bad = 0, seen = 0;
    h_run(loop_ms() * 2);
    for (int i = n0; i < nmlog; i++) if (MLOG[i].out == OUT_USB_ && MLOG[i].b[0] == 0xE0) {
        int v = (MLOG[i].b[1] | MLOG[i].b[2] << 7) - 8192; seen++;
        bad += v != -8192 && v != -8192 + 3000;         /* the wheel plus what the loop replays, never the replay alone */
    }
    CHECK(seen >= 2 && bad == 0);
    h_wheel(WHEEL_PITCH, 0); h_press(BTN_PLAY); h_run(100);
    CHECK(bend_on(1) == 0 && stuck_notes() == 0);       /* stopped: the automation lets go too */
}

/* GLIDE sounds smooth: the bend moves in small steps, not too often for DIN, and comes back exactly to the centre */
static void t_glide_smooth(void)
{
    h_boot(true);
    S.wheel.range = 2; S.wheel.glide = 2;               /* the deepest glide the range allows */
    h_pad(0, true); h_run(100);
    int n0 = nmlog;
    h_wheel(WHEEL_MOD, 127); h_run(1500);               /* thrown to the top ... */
    h_wheel(WHEEL_MOD, 0); h_run(4000);                 /* ... and back at once */
    int prev = 0, worst_step = 0, worst_rate = 0, msgs = 0; uint32_t pt = 0;
    for (int i = n0; i < nmlog; i++) {
        if (MLOG[i].out != OUT_USB_ || MLOG[i].b[0] != 0xE0) continue;
        int v = (MLOG[i].b[1] | MLOG[i].b[2] << 7) - 8192, d = v - prev; d = d < 0 ? -d : d;
        uint32_t dt = msgs ? MLOG[i].ms - pt : 1;
        if (d > worst_step) worst_step = d;
        if (d / (int)(dt ? dt : 1) > worst_rate) worst_rate = d / (int)(dt ? dt : 1);
        prev = v; pt = MLOG[i].ms; msgs++;
    }
    printf("  glide: %d bends in 5.5 s, largest step %d (%.1f cents), %d per ms at most\n", msgs, worst_step,
           worst_step * 200.0 / 8192, worst_rate);
    CHECK(prev == 0 && msgs > 50 && msgs <= 5500 / 5 + 4);   /* exactly back; at most one per 5 ms */
    CHECK(worst_step <= 8192 / 50 && worst_rate <= (int)(8192 * 6.2832 / WFX_GLIDE_SWOOP_MS) + 8);   /* the spring's pace */
    h_pad(0, false); h_run(500);
    CHECK(stuck_notes() == 0);
}

/* v2 hands-on check (2026-12-20): the mod wheel back at the bottom (the input layer gives 0 there: test/inputs/
 * test_wheels.c) stops the default effect, GLIDE: pitch bend comes back to exactly 0 and then nothing more is sent.
 * With no effect offset mixed in, the pitch wheel sends its full scale both ways and 0 at rest (the check read +5945
 * at the top of the pitch wheel: +8191 with the glide still on). */
static int bends_since(int n0)
{
    int n = 0;
    for (int i = n0; i < nmlog; i++) n += MLOG[i].out == OUT_USB_ && (MLOG[i].b[0] & 0xF0) == 0xE0;
    return n;
}
static void t_mod_zero(void)
{
    h_boot(true);
    CHECK(L.trk[L.active].sound.wheel == WFX_GLIDE);   /* the default effect */
    h_wheel(WHEEL_MOD, 127); h_run(3000);               /* left at the top: GLIDE at its depth, wobbling */
    CHECK(bend_on(1) < -3000);
    h_wheel(WHEEL_MOD, 0); h_run(WFX_GLIDE_SETTLE_MS);  /* pulled to the bottom */
    CHECK(bend_on(1) == 0 && app_status().wheel_amount == 0);
    int n0 = nmlog; h_run(10000);
    CHECK(bends_since(n0) == 0 && bend_on(1) == 0);     /* no wobble: silent at 0 */
    static const int PB[] = { 8191, 0, -8192, 0, 4096, -4096, 0 };
    for (int i = 0; i < (int)(sizeof PB / sizeof PB[0]); i++) {
        h_wheel(WHEEL_PITCH, PB[i]); h_run(20);
        n0 = nmlog; h_run(1000);
        CHECK(bend_on(1) == PB[i] && bends_since(n0) == 0);   /* exactly the wheel, and held there */
    }
}

/* QA 40.02 #25: the wheel's effect plays on the active track only, its live notes and its loop; another track's loop
 * plays exactly as without it. Switching track moves the effect and lets the old track go cleanly */
static uint32_t lap(int ch)                                   /* what ch plays over the next whole loop, from its start */
{
    uint16_t p = L.pos;
    for (int i = 0; i < 5000 && !(L.pos < p); i++) { p = L.pos; h_run(1); }
    return heard(ch, loop_ms() - 5);
}
static void t_wheel_track(void)
{
    h_boot(true);
    h_press(BTN_PLAY); h_press(BTN_REC);                /* T1: a chord and a line; T2 (+): a line */
    h_pad(0, true); h_run(loop_ms() / 2); h_pad(0, false);
    for (int i = 0; i < 2; i++) { tap_key(12 + 2 * i, 100); h_run(loop_ms() / 4 - 101); }
    h_press(BTN_PLUS);
    for (int i = 0; i < 4; i++) { tap_key(16 + i, 120); h_run(loop_ms() / 4 - 121); }
    h_press(BTN_REC); h_press(BTN_MINUS);
    CHECK(L.active == 0 && looper_count(&L, 0) && looper_count(&L, 1));
    for (uint8_t fx = 0; fx < WFX_COUNT; fx++) {
        choose(fx); h_run(3500);
        uint32_t b1 = lap(1), b2 = lap(2);
        h_wheel(WHEEL_MOD, 110); h_run(1500);
        uint32_t e1 = lap(1), e2 = lap(2);
        if (e2 != b2 || e1 == b1) printf("  %s: T1 %s, T2 %s\n", WFX[fx].name, e1 == b1 ? "untouched" : "shaped", e2 == b2 ? "untouched" : "touched");
        CHECK(e2 == b2);                                /* the other track exactly as without the effect */
        CHECK(e1 != b1);                                /* the active track's loop shaped */
        h_wheel(WHEEL_MOD, 0); h_run(3500);
    }
    /* QA 40.02 #30: every track plays its own effect. Switching track mid-effect: T1 lets go (back at rest), the wheel
     * moves T2's own effect; then back */
    static const uint8_t MOVE[] = { WFX_GLIDE, WFX_SWELL, WFX_BLOOM, WFX_STUTTER };
    const unsigned NM = sizeof MOVE;
    for (unsigned k = 0; k < NM; k++) {
        uint8_t mine = MOVE[k], other = MOVE[(k + 1) % NM];
        h_press(BTN_PLUS); choose(other); h_press(BTN_MINUS); choose(mine);
        CHECK(L.active == 0 && WHEEL_FX == mine && L.trk[1].sound.wheel == other);
        h_wheel(WHEEL_MOD, 127); h_run(loop_ms());
        if (mine == WFX_GLIDE) CHECK(bend_on(1) < -1000 && (L.own & 1));
        h_press(BTN_PLUS); h_run(loop_ms());
        CHECK(L.active == 1 && WHEEL_FX == other);       /* T2's own effect */
        CHECK(bend_on(1) == 0 && !(L.own & 1));         /* T1: centred, its loop on the clock again */
        if (mine == WFX_SWELL) CHECK(cc_on(1, 11) == 127);
        if (other == WFX_GLIDE) CHECK(bend_on(2) < -1000);
        if (other == WFX_SWELL) CHECK(cc_on(2, 11) >= 0);
        if (other == WFX_STUTTER) CHECK((L.own & 2) && !(L.own & 1));
        uint8_t now[64];
        int n = sounding_on(1, now), want = 0;            /* T1: only its own loop's notes (no layer left behind) */
        for (int i = 0; i < L.nsnd; i++) want += L.snd[i].trk == 0;
        CHECK(n <= want);
        h_wheel(WHEEL_MOD, 0); h_press(BTN_MINUS); h_run(3500);
        CHECK(WHEEL_FX == mine);                         /* back: T1's own again */
    }
    h_press(BTN_PLAY); h_run(2000);
    CHECK(stuck_notes() == 0 && L.own == 0 && bend_on(1) == 0 && bend_on(2) == 0);
}

/* QA 40.02 #30: every track its own effect settings and wheel effect; the knobs edit the active track's and show
 * them; another track's loop plays with its own settings; they are saved with the pattern */
static void t_track_sound(void)
{
    h_boot(true);
    h_press(BTN_PLAY); h_press(BTN_REC);                /* T1 and T2 each a note on every beat */
    for (int i = 0; i < 4; i++) { tap_key(12, 100); h_run(loop_ms() / 4 - 101); }
    h_press(BTN_PLUS);
    for (int i = 0; i < 4; i++) { tap_key(14, 100); h_run(loop_ms() / 4 - 101); }
    h_press(BTN_REC); h_press(BTN_MINUS);
    CHECK(L.active == 0);
    h_knob(3, 7, 40); h_run(300);                       /* T1: octaver +1 octave */
    CHECK(TFX.octaver == OCT_UP1 && A.knob.value == OCT_UP1);
    choose(WFX_BLOOM);
    h_wheel(WHEEL_MOD, 100); h_run(200);
    h_btn(BTN_PLUS, true);                              /* T2: the wheel hands over, T2's own effect eases in (#31) */
    uint8_t e0 = view()->wheel.value; h_run(150); h_btn(BTN_PLUS, false);
    CHECK(e0 < 50 && view()->wheel.value == 100 && L.trk[0].sound.wheel == WFX_BLOOM);
    h_wheel(WHEEL_MOD, 0); h_run(300);                  /* T2: its own, untouched */
    CHECK(L.active == 1 && TFX.octaver == OCT_OFF && WHEEL_FX != WFX_BLOOM);
    h_btn(BTN_SHIFT, true); h_knob(0, 6, 40); h_btn(BTN_SHIFT, false); h_run(300);   /* T2: drift */
    CHECK(TFX.drift > 0 && L.trk[0].sound.fx.drift == 0 && L.trk[0].sound.fx.octaver == OCT_UP1);
    h_knob(3, 7, 40); h_run(300);                       /* the knob shows and moves T2's octaver, from T2's value */
    CHECK(TFX.octaver == OCT_UP1 && A.knob.value == OCT_UP1);
    h_knob(3, 7, 40); h_run(300);
    CHECK(TFX.octaver == OCT_DOWN1 && L.trk[0].sound.fx.octaver == OCT_UP1);
    /* T1 plays on with its octaver while T2 is active: every T1 note doubled an octave up, T2's an octave down */
    uint32_t t0 = h_ms(); int n0 = nmlog; h_run(loop_ms() * 2);
    int t1 = 0, t1_up = 0, t2 = 0, t2_dn = 0;
    for (int i = n0; i < nmlog; i++) {
        const mmsg_t *m = &MLOG[i];
        if (m->out != OUT_USB_ || !is_on(m) || m->ms < t0) continue;
        int ch = m->b[0] & 15;
        if (ch == 0) { t1++; t1_up += m->b[1] >= 72; }
        if (ch == 1) { t2++; t2_dn += m->b[1] < 60; }
    }
    CHECK(t1 >= 8 && t1_up * 2 == t1 && t2 >= 8 && t2_dn * 2 >= t2 - 2);
    /* saved with the pattern: another pattern and back */
    h_press(BTN_PLAY);
    loop_sound_t s1 = L.trk[0].sound, s2 = L.trk[1].sound;
    shift_press(BTN_PLUS); h_run(500);
    CHECK(L.trk[0].sound.fx.octaver == OCT_OFF && L.trk[1].sound.fx.drift == 0);   /* a new pattern: no effects */
    shift_press(BTN_MINUS); h_run(500);
    CHECK(!memcmp(&L.trk[0].sound, &s1, sizeof s1) && !memcmp(&L.trk[1].sound, &s2, sizeof s2));
    CHECK(L.trk[0].sound.wheel == WFX_BLOOM);
}

/* LATCH without the arp: released keys and chord pads sound on; a fresh press (all fingers up first) replaces the
 * latched set, more presses while some are held add to it, LATCH off lets everything go. Latched notes follow the
 * settings and the wheel like held ones and are recorded as held: their note-off when they stop */
static void c_root(void);
static int sounding_ch1(uint8_t *now) { return sounding_on(1, now); }
static void t_latch(void)
{
    h_boot(true);
    CHECK(!S.play.arp_on);
    h_press(BTN_LATCH); CHECK(ARP.latch);
    uint8_t now[64], a, b, c, d, e;
    voice_notes(0, &a); voice_notes(4, &b); voice_notes(7, &c); voice_notes(9, &d); voice_notes(11, &e);
    tap_key(0, 50); h_run(200);
    CHECK(sounding_ch1(now) == 1 && now[0] == a);       /* released, sounding on */
    tap_key(4, 50); h_run(200);
    CHECK(sounding_ch1(now) == 1 && now[0] == b);       /* a fresh press replaced it */
    h_key(7, true); h_run(50); h_key(9, true); h_run(50);   /* two held together: both, the latched one gone */
    h_key(7, false); h_key(9, false); h_run(200);
    uint8_t cd[2] = { c, d };
    CHECK(same_set(cd, 2, now, sounding_ch1(now)));
    h_key(11, true); h_run(50); h_pad(0, true); h_run(50); h_key(11, false); h_pad(0, false); h_run(200);
    uint8_t pc[8], set[16]; int np = pad_chord(0, pc, NULL), ns = 0;
    set[ns++] = e; for (int i = 0; i < np; i++) set[ns++] = pc[i];
    CHECK(same_set(set, ns, now, sounding_ch1(now)));   /* a key and a chord pad latched together */
    /* latched notes follow the settings and the wheel as held ones do */
    c_root(); h_run(100);
    np = pad_chord(0, pc, NULL); voice_notes(11, &e); ns = 0;
    set[ns++] = e; for (int i = 0; i < np; i++) set[ns++] = pc[i];
    CHECK(same_set(set, ns, now, sounding_ch1(now)));
    choose(WFX_RISE); h_wheel(WHEEL_MOD, 127); h_run(100);
    CHECK(sounding_ch1(now) == ns && now[0] > set[0]);
    h_wheel(WHEEL_MOD, 0); h_run(100);
    h_press(BTN_LATCH); h_run(200);                     /* LATCH off: everything latched lets go */
    CHECK(!ARP.latch && sounding_ch1(now) == 0 && stuck_notes() == 0 && dups == 0 && orphans == 0);
    /* recorded as held: a latched note lasts in the loop until the press that replaced it */
    h_press(BTN_LATCH); voice_notes(0, &a);          /* (the key changed above) */
    h_press(BTN_PLAY); h_press(BTN_REC);
    tap_key(0, 50); h_run(loop_ms() / 2 - 50);
    tap_key(4, 50); h_run(loop_ms() / 2 - 100);
    h_press(BTN_REC); h_press(BTN_LATCH); h_run(10);
    int n0 = nmlog; h_run(loop_ms() * 2);
    int64_t on = -1, off = -1;
    for (int i = n0; i < nmlog && off < 0; i++) {
        if (MLOG[i].out != OUT_USB_ || (MLOG[i].b[0] & 15) != 0 || MLOG[i].b[1] != a) continue;
        if (is_on(&MLOG[i])) { if (on < 0) on = MLOG[i].ms; } else if (on >= 0) off = MLOG[i].ms;
    }
    CHECK(on >= 0 && off - on >= (int64_t)loop_ms() / 2 - 60);   /* not the 50 ms the key was down */
    h_press(BTN_PLAY); h_run(500);
    CHECK(stuck_notes() == 0);
}

/* ------------------------------------------------------------------ what sounds follows every setting at once
 * Held notes are a function of what is held and the state now: change any setting while a key and a chord are held
 * and what sounds must be what a fresh press under the new setting sounds, reached without striking again what
 * stays (no note-on for a note that sounded before the change and still does), and nothing may stick after the
 * release. */
static int g_root(void) { return TH.root; }
static int g_sound(void) { return sound_index(); }
static int g_voicing(void) { return S.play.voicing; }
static int g_octaver(void) { return TFX.octaver; }
static int g_shadow(void) { return TFX.harmony; }
static int g_drift(void) { return TFX.drift; }
static int g_shift(void) { return TFX.shift; }
static int g_octave(void) { return S.play.octave; }
static int g_keymap(void) { return TH.keymap; }
static int g_flavour(void) { return S.play.flavour; }
static int g_padoct(void) { return S.play.pad_octave; }
static int g_style(void) { return S.play.style; }
static int g_wheel(void) { return A.mod; }
static void turn_knob(int k, bool shift, int (*get)(void))  /* knob k (SHIFT: its effect layer) to its next value */
{
    int v0 = get();
    if (shift) h_btn(BTN_SHIFT, true);
    for (int i = 0; i < 64 && get() == v0; i++) h_knob(k, 1, 40);
    if (shift) h_btn(BTN_SHIFT, false);
}
static void global_change(int row)                      /* GLOBAL tab, the row, push, one step, push, close */
{
    shift_press(BTN_LOOP);
    h_enc(-64); h_enc(row);
    h_press(BTN_ENC_PUSH); h_enc(1); h_press(BTN_ENC_PUSH);
    shift_press(BTN_LOOP);
}
static void c_root(void) { turn_knob(0, false, g_root); }
static void c_sound(void) { turn_knob(1, false, g_sound); }
static void c_voicing(void) { turn_knob(2, false, g_voicing); }
static void c_octaver(void) { turn_knob(3, false, g_octaver); }
static void c_shadow(void) { turn_knob(5, false, g_shadow); }
static void c_drift(void) { turn_knob(0, true, g_drift); }
static void c_shift(void) { turn_knob(1, true, g_shift); }
static void c_octave(void) { h_press(BTN_OCT_UP); }
static void c_keymap(void) { global_change(1); }
static void c_flavour(void) { global_change(2); }
static void c_padoct(void) { global_change(3); }
static void c_style(void) { h_btn(BTN_SHIFT, true); h_pad(4, true); h_pad(4, false); h_btn(BTN_SHIFT, false); h_enc(1); h_press(BTN_ENC_PUSH); }
static void c_wheel(void) { h_wheel(WHEEL_MOD, 100); }
static const struct { const char *name; void (*change)(void); int (*get)(void); bool random, loop_only; } PARAM[] = {
    { "KEY", c_root, g_root, .random = false }, { "SCALE", c_sound, g_sound, .random = false },
    { "PAD VOICE", c_voicing, g_voicing, .random = false }, { "OCTAVER", c_octaver, g_octaver, .random = false },
    { "SHADOW", c_shadow, g_shadow, .random = false }, { "DRIFT", c_drift, g_drift, .random = true },
    { "SCL SHIFT", c_shift, g_shift, .loop_only = true }, { "OCTAVE", c_octave, g_octave, .random = false },
    { "KEY MAP", c_keymap, g_keymap, .random = false }, { "SCALE CHORDS", c_flavour, g_flavour, .random = false },
    { "PAD OCTAVE", c_padoct, g_padoct, .random = false }, { "STYLE", c_style, g_style, .random = false },
    { "WHEEL RISE", c_wheel, g_wheel, .random = false },
};
#define KEY_HELD 13
#define PAD_HELD 0                                      /* and PAD_HELD + 2: two chords, so every setting shows */
static int hold_and_read(uint8_t *now)
{
    h_key(KEY_HELD, true); h_pad(PAD_HELD, true); h_pad(PAD_HELD + 2, true); h_run(50);
    return sounding_on(1, now);
}
static void release_all(void) { h_key(KEY_HELD, false); h_pad(PAD_HELD, false); h_pad(PAD_HELD + 2, false); h_run(500); }
static unsigned live_param;                             /* the setting t_live_setting changes */
static void t_live_setting(void)
{
    h_boot(true);
    const unsigned p = live_param;
    if (PARAM[p].change == c_wheel) { choose(WFX_RISE); }
    h_run(500);
    uint8_t s0[64], s1[64], s2[64];
    int n0 = hold_and_read(s0);
    int v0 = PARAM[p].get(), m0 = nmlog;
    PARAM[p].change(); h_run(50);
    CHECK(PARAM[p].get() != v0);                       /* the control changed the setting */
    int n1 = sounding_on(1, s1), dch = 0;
    for (int i = m0; i < nmlog; i++)                    /* struck again though it sounded before and still does */
        if (MLOG[i].out == OUT_USB_ && is_on(&MLOG[i]) && (MLOG[i].b[0] & 15) == 0)
            for (int a = 0; a < n0; a++) for (int b = 0; b < n1; b++) dch += s0[a] == MLOG[i].b[1] && s1[b] == MLOG[i].b[1];
    release_all();
    CHECK(stuck_notes() == 0);
    int n2 = hold_and_read(s2);
    bool same = n1 == n2 && same_set(s1, n1, s2, n2);
    if (PARAM[p].random) CHECK(n1 > 0 && n2 > 0);      /* a random walk: a fresh press draws another */
    else CHECK(same);
    if (!PARAM[p].loop_only) CHECK(!(n0 == n2 && same_set(s0, n0, s2, n2)));   /* the setting matters to what is held */
    if (!PARAM[p].random) CHECK(dch == 0);
    if ((!same && !PARAM[p].random) || (dch && !PARAM[p].random) || (!PARAM[p].loop_only && n0 == n2 && same_set(s0, n0, s2, n2))) {
        printf("  %s: held %d notes, after the change %d, fresh %d; struck again %d:", PARAM[p].name, n0, n1, n2, dch);
        for (int i = 0; i < n1; i++) printf(" %d", s1[i]);
        printf(" /");
        for (int i = 0; i < n2; i++) printf(" %d", s2[i]);
        printf("\n");
    }
    release_all();
    CHECK(stuck_notes() == 0 && orphans == 0);
}

/* the arp's held notes follow the settings too: held, and latched after the release */
static void t_live_arp(void)
{
    h_boot(true);
    h_press(BTN_ARP); CHECK(S.play.arp_on);
    uint8_t h1[ARP_MAX_HELD]; int n1;
    for (int latch = 0; latch < 2; latch++) {
        if (latch) { h_press(BTN_LATCH); CHECK(ARP.latch); }
        h_pad(PAD_HELD, true); h_run(100);
        if (latch) { h_pad(PAD_HELD, false); h_run(100); CHECK(ARP.nheld > 0); }
        c_root(); h_run(100);
        n1 = ARP.nheld; memcpy(h1, ARP.held, (size_t)n1);
        if (!latch) h_pad(PAD_HELD, false);
        h_run(100);
        h_pad(PAD_HELD, true); h_run(100);              /* a fresh press under the new key */
        uint8_t fresh[8]; int nf = pad_chord(PAD_HELD, fresh, NULL);
        uint8_t sorted[ARP_MAX_HELD];
        int k = 0; for (int x = 0; x < 128; x++) for (int i = 0; i < n1; i++) if (h1[i] == x) sorted[k++] = (uint8_t)x;
        CHECK(same_set(fresh, nf, sorted, k));
        h_pad(PAD_HELD, false); h_run(100);
    }
    h_press(BTN_LATCH); h_press(BTN_ARP); h_run(1000);
    CHECK(stuck_notes() == 0);
}

/* #15, #29: the stress pattern on the whole unit: random keys and pads overlapping, the wheel moving all the time
 * through every effect, effects picked, every setting changing at random (the music knobs, every effect knob of the
 * SHIFT layer, octave, key map, style), the arp, LATCH and transport toggling, the loop recording, overdubbing and
 * undoing on several tracks, track and pattern switches, stutter and loop speed; every track with effects of its own.
 * What leaves the unit must stay whole notes throughout and nothing may sound once everything is let go (the check
 * every test ends with: notes_whole) */
static void t_live_stress(void)
{
    h_boot(true);
    for (uint8_t t = 0; t < LOOP_TRACKS; t++) {          /* every track its own effects */
        loop_sound_t s = L.trk[t].sound;
        s.fx = (fx_params_t){ .echo = (uint8_t)(t % 4), .strum_ms = (uint8_t)(t * 6), .octaver = t % OCT_COUNT,
                              .harmony = (uint8_t)((t + 1) % HARM_COUNT), .ratchet = t % 3, .gate = (uint8_t)(t % 3 ? 0 : 8),
                              .drift = t % 3, .shift = (int8_t)(t % 3 - 1), .thin = (uint8_t)(t * 5), .accent = t & 1 };
        s.wheel = (uint8_t)(t % WFX_COUNT);
        looper_track_sound(&L, t, &s);
    }
    uint32_t r = 1;
    for (int i = 0; i < 8000; i++) {
        r = r * 1103515245u + 12345u;
        int k = (int)(r >> 16) % 64;
        if (k < 12) { int key = k * 2; h_key(key, !A.kv[key].held); }
        else if (k < 18) { int p = k - 12; h_pad(p, !A.pv[p].held); }
        else if (k < 30 || k >= 58) h_wheel(WHEEL_MOD, (int)(r >> 8) % 128);
        else if (k < 34) {                             /* a pick: SHIFT, the wheel, let go */
            h_btn(BTN_SHIFT, true); h_wheel(WHEEL_MOD, (int)(r >> 9) % 128); h_run(3);
            h_wheel(WHEEL_MOD, (int)(r >> 3) % 128); h_btn(BTN_SHIFT, false);
        }
        else if (k == 34) h_press(BTN_ARP);
        else if (k == 35) h_press(BTN_PLAY);
        else if (k == 36) h_press(BTN_LATCH);
        else if (k < 41) {                              /* a music knob or the SHIFT layer (every effect, stutter, speed) */
            static const int KN[] = { 0, 1, 2, 3, 5 };
            bool sh = (r >> 3) & 1;
            if (sh) h_btn(BTN_SHIFT, true);
            h_knob(sh ? (int)(r >> 5) % 8 : KN[(r >> 5) % 5], (int)((r >> 7) % 13) - 6, 30);
            if (sh) h_btn(BTN_SHIFT, false);
        }
        else if (k < 43) h_press((r >> 6) & 1 ? BTN_OCT_UP : BTN_OCT_DN);
        else if (k == 43) global_change(1 + (int)(r >> 6) % 3);
        else if (k == 44) c_style();
        else if (k < 49) h_press((r >> 6) & 1 ? BTN_PLUS : BTN_MINUS);   /* track switch */
        else if (k < 52) h_press(BTN_REC);
        else if (k == 52) h_press(BTN_OVERDUB);
        else if (k == 53) h_press(BTN_UNDO);
        else if (k == 54 && (r >> 9) % 4 == 0) shift_press((r >> 6) & 1 ? BTN_PLUS : BTN_MINUS);   /* pattern switch */
        else if (k == 55) { h_btn(BTN_SHIFT, true); h_key(KEY_FREEZE_, true); h_key(KEY_FREEZE_, false); h_btn(BTN_SHIFT, false); }
        else if (k < 58) h_wheel(WHEEL_PITCH, (int)(r >> 5) % 16384 - 8192);
        h_run(1 + (r >> 4) % 25);
    }
    int n_on = 0; for (int ch = 1; ch <= 16; ch++) n_on += ons(OUT_USB_, ch, 0, h_ms());
    printf("  stress: %d messages, %d note-ons (USB), %u fixed by the output rule\n", nmlog, n_on, midi_note_fixes());
    CHECK(midi_note_fixes() == 0 && h_dups == 0 && h_orphans == 0);
}

/* QA 40.02 #29, after every test: what left the unit was whole notes at every receiver (no note-on for a sounding
 * note without its note-off first, no note-off for a silent one), no source needed midi.c's rule to get there
 * (midi_note_fixes), and once everything is let go (keys, pads, buttons, LATCH, the arp, transport, wheels) nothing
 * sounds anywhere */
static void notes_whole(const char *name)
{
    h_release_all();
    if (L.playing) h_press(BTN_PLAY);
    if (ARP.latch) h_press(BTN_LATCH);
    if (S.play.arp_on) h_press(BTN_ARP);
    h_wheel(WHEEL_MOD, 0); h_wheel(WHEEL_PITCH, 0);
    h_run(10000);
    int stuck = stuck_notes();
    if (h_dups || h_orphans || midi_note_fixes() || stuck)
        printf("  %s: %d duplicate note-ons, %d orphan note-offs, %u fixed by the output rule, %d sounding after the release\n",
               name, h_dups, h_orphans, midi_note_fixes(), stuck);
    for (int o = 0; o < 2; o++) for (int c = 0; c < 16; c++) for (int n = 0; n < 128; n++)
        if (h_sounding[o][c][n]) printf("  %s: sounding at the end: %s channel %d note %d\n", name, o ? "DIN" : "USB", c + 1, n);
    CHECK(h_dups == 0 && h_orphans == 0 && midi_note_fixes() == 0 && stuck == 0);
}

/* each test on a fresh unit: its own process, so all RAM starts as at power-up */
/* ------------------------------------------------------------------ the note map against the stock firmware
 * Reference: a capture from a stock MPK mini Plus II (firmware 1.14, preset USER1): the 37 keys send notes 48-84 on
 * channel 1, low to high, and the 8 pads of bank A send notes 36-43 on channel 10. This firmware must put the same
 * notes on the same keys and pads at octave 0 with KEY MAP set to CHROMATIC and the pads in NOTES mode (out of the
 * box the keys follow the scale, upstream's choice, so the default key map is printed, not checked); the Mini IV's
 * 25 keys are the lower 25 of them. The pad channel is the track's here, by design, so only the pad notes are compared. */
static void t_stock_note_map(void)
{
    h_boot(true);
    bool dflt_chromatic = TH.keymap == KEYMAP_CHROMATIC;
    TH.keymap = KEYMAP_CHROMATIC;
    S.play.pad_mode = PADS_NOTES;
    uint8_t n[4];
    for (int k = 0; k < N_KEYS; k++) {
        int n0 = nmlog;
        tap_key(k, 20); h_run(20);
        CHECK(notes_since(n0, n, 4) == 1 && n[0] == 48 + k);
        for (int i = n0; i < nmlog; i++) if (MLOG[i].out == OUT_USB_ && is_on(&MLOG[i])) CHECK((MLOG[i].b[0] & 0x0F) == 0);
    }
    CHECK(48 + N_KEYS - 1 == (N_KEYS == 37 ? 84 : 72));
    int pad_ch = -1;
    for (int p = 0; p < N_PADS; p++) {
        int n0 = nmlog;
        h_pad(p, true); h_run(20); h_pad(p, false); h_run(20);
        CHECK(notes_since(n0, n, 4) == 1 && n[0] == 36 + p);
        for (int i = n0; i < nmlog; i++) if (MLOG[i].out == OUT_USB_ && is_on(&MLOG[i])) pad_ch = (MLOG[i].b[0] & 0x0F) + 1;
    }
    printf("  note map (KEY MAP CHROMATIC; the default key map %s): %d keys send notes 48-%d on channel 1, %d pads send notes 36-%d on channel %d\n",
           dflt_chromatic ? "is chromatic" : "follows the scale", N_KEYS, 48 + N_KEYS - 1, N_PADS, 36 + N_PADS - 1, pad_ch);
}

static void run(const char *name, void (*t)(void))
{
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) { fails = 0; t(); notes_whole(name); fflush(stdout); _exit(fails > 255 ? 255 : fails); }
    int st = 0; waitpid(pid, &st, 0);
    int f = WIFEXITED(st) ? WEXITSTATUS(st) : 1;
    checks++;
    if (f) { printf("FAIL %s (%d checks)\n", name, f); fails += f; }
}
#define RUN(t) run(#t, t)

/* ------------------------------------------------------------------ boot animation */
static int pad_level(int p) { int m = 0; for (int i = 0; i < 3; i++) if (led_level[3 * p + i] > m) m = led_level[3 * p + i]; return m; }
static void t_boot(void)
{
    /* it only draws: the engine runs from the first pass (a wheel bends at once), the pads light in the playhead's wave
     * column by column (left to right, both rows together), and it ends on HOME by itself */
    h_power(true);
    uint32_t t0 = h_ms();
    h_wheel(WHEEL_PITCH, 4096); h_run(2);                 /* (a controller waits for the USB frame in progress) */
    int bends = 0;
    for (int i = 0; i < nmlog; i++) bends += MLOG[i].out == OUT_USB_ && (MLOG[i].b[0] & 0xF0) == 0xE0;
    CHECK(bends == 1);
    int peak[N_PADS] = { 0 }; uint32_t at[N_PADS] = { 0 };
    while (h_ms() - t0 < UI_BOOT_MS + 50) {
        h_run(1);
        for (int p = 0; p < N_PADS; p++) if (pad_level(p) > peak[p]) { peak[p] = pad_level(p); at[p] = h_ms(); }
    }
    for (int p = 0; p < N_PADS; p++) {
        CHECK(peak[p] >= LED_MAX / 2);
        CHECK(at[p] == at[p % 4]);                      /* the two rows of a column together */
        if (p % 4) CHECK(at[p] > at[p - 1]);            /* left to right */
    }
    CHECK(screen_shown() == SCR_HOME);
    CHECK(pad_level(0) < LED_MAX / 2);                 /* the pads back to their chord colours */

    /* a key pressed during it skips it at once and does not sound (nor its release); the next one plays */
    h_power(true);
    h_run(300);
    uint32_t t1 = h_ms();
    h_key(12, true); h_run(40);
    CHECK(screen_shown() == SCR_HOME);
    h_key(12, false); h_run(40);
    CHECK(ons(OUT_USB_, 1, t1, h_ms()) == 0);
    int offs = 0;
    for (int i = 0; i < nmlog; i++) offs += MLOG[i].ms >= t1 && (MLOG[i].b[0] & 0xF0) == 0x80;
    CHECK(offs == 0);
    t1 = h_ms();
    tap_key(12, 50);
    CHECK(first_on(1, 60, t1) >= 0);
    /* a pad or button press skips it the same way: no chord, no transport */
    h_power(true);
    h_run(100);
    t1 = h_ms();
    h_pad(0, true); h_run(20); h_pad(0, false); h_run(20);
    CHECK(ons(OUT_USB_, 2, t1, h_ms()) + ons(OUT_USB_, 1, t1, h_ms()) == 0);
    h_power(true);
    h_run(100);
    h_press(BTN_PLAY);
    CHECK(!L.playing);
}

/* ------------------------------------------------------------------ #17 #18 #22 the clock */
/* DIN clock bytes in DLOG [d0, ndlog): their start ticks, and how far the worst one is from an exact grid of `per`
 * ticks (spread of start - i * per: 0 = every tick exactly on the grid) */
static int din_f8(int d0, uint32_t *t, int max)
{
    int n = 0;
    for (int i = d0; i < ndlog && n < max; i++) if (DLOG[i].b == 0xF8) t[n++] = DLOG[i].t;
    return n;
}
static double grid_spread(const uint32_t *t, int n, double per, double *lo_out)
{
    double lo = 1e18, hi = -1e18;
    for (int i = 0; i < n; i++) { double d = (double)(t[i] - t[0]) - i * per; if (d < lo) lo = d; if (d > hi) hi = d; }
    if (lo_out) *lo_out = lo;
    return hi - lo;
}
static uint32_t TK[200000];

/* QA 40.02 #17: three minutes of playing with clock out, click and a note on every beat while saves leave sectors to
 * erase (the unit erased one, 13-16 ms, in the very ticks that came late). DIN: every clock byte within 0.5 ms of an
 * exact grid, the tick's notes right behind its clock byte. USB: every clock byte written within 1 ms of its tick and
 * with the host by the next frame. Erases go only where the rule allows (app_quiet). */
static void t_clock_timing(void)
{
    h_boot(true);
    CHECK(S.tempo.follow == 0 && S.tempo.clock_out == DEST_ALL);   /* #18: internal, clock out USB + DIN */
    CHECK(tempo_source(S.tempo.follow) == TEMPO_INT);
    S.tempo.click = true;
    loop_step_t st = { .n = 1, .note = { 64 }, .vel = 100, .gate = 6, .prob = 100, .ratchet = 1 };
    for (int s = 0; s < 16; s += 4) looper_step_set(&L, 0, (uint16_t)s, L.step, &st);
    static const uint16_t BPMS[] = { 90, 120, 173 };
    for (unsigned b = 0; b < sizeof BPMS / sizeof *BPMS; b++) {
        uint16_t bpm = BPMS[b];
        double per = (125000u * 256u / bpm) / 256.0;    /* ticks of 20 us per clock tick, as the schedule's Q8 */
        S.tempo.bpm = bpm;
        int d0 = ndlog, m0 = nmlog;
        uint32_t e0 = flash_erases;
        h_press(BTN_PLAY);
        for (int s = 0; s < 180; s++) { if (s % 10 == 0) flash_dirty += 2; h_run(1000); }
        uint32_t e_play = flash_erases - e0;
        h_press(BTN_PLAY);                              /* stopped: the clock runs on, erases go between its ticks */
        for (int s = 0; s < 20; s++) { flash_dirty += 1; h_run(1000); }
        uint32_t e_stop = flash_erases - e0 - e_play;
        while (d0 < ndlog && DLOG[d0].b != 0xFA) d0++;  /* from the Start: the start tick sets the grid */
        int n = din_f8(d0, TK, 200000);
        double lo, spread = grid_spread(TK, n, per, &lo);
        printf("  %d BPM: %d clock ticks, %u erases playing, %u stopped; DIN spread %.0f us", bpm, n, e_play, e_stop, spread * 20);
        CHECK(n > 180 * bpm * 24 / 60);
        CHECK(spread * 20 <= 500);                      /* DIN: never off the grid by more than 0.5 ms */
        CHECK(fabs((double)(TK[n - 1] - TK[0]) / (n - 1) / (125000.0 / bpm) - 1) < 1e-5);   /* the tempo set ... */
        CHECK(tempo_bpm10(S.tempo.bpm) == bpm * 10);   /* ... and the tempo shown */
        /* USB: the same ticks, written within a ms of the grid, with the host by the next frame */
        double wr = 0, dl = 0; int nu = 0;
        for (; m0 < nmlog && !(MLOG[m0].out == OUT_USB_ && MLOG[m0].b[0] == 0xFA); m0++) { }
        for (int i = m0; i < nmlog; i++) if (MLOG[i].out == OUT_USB_ && MLOG[i].b[0] == 0xF8) {
            double ideal = TK[0] + lo + nu * per;
            if (MLOG[i].t - ideal > wr) wr = MLOG[i].t - ideal;
            if (!MLOG[i].dl || MLOG[i].dl - ideal > dl) dl = MLOG[i].dl ? MLOG[i].dl - ideal : 1e9;
            nu++;
        }
        printf(", USB written <= %.0f us, at the host <= %.0f us\n", wr * 20, dl * 20);
        CHECK(nu == n);
        CHECK(wr * 20 <= 1000 && dl * 20 <= 2000);
        /* each beat's notes (click, loop note) leave right behind its clock byte, released by the same tick */
        int beats = 0, behind = 0, k = 0;
        for (int i = d0; i < ndlog; i++) {
            if (DLOG[i].b != 0xF8) continue;
            bool beat = k++ % 24 == 0;
            if (!beat || TK[0] + lo + (k - 1) * per > TK[0] + lo + 180 * 50000.0) continue;   /* while playing */
            beats++;
            behind += i + 1 < ndlog && (DLOG[i + 1].b & 0xF0) == 0x90 && DLOG[i + 1].t - DLOG[i].t <= 17;
        }
        CHECK(beats > 0 && behind == beats);
        if (per * 20 > 20000) CHECK(e_play > 0 && e_stop > 0);   /* a tick longer than the erase window: erases go */
        if (per * 20 < 18000) CHECK(e_play == 0);       /* shorter: never while playing */
    }
    /* the store has no erased sector left and the clock is too fast for a gap: stopped, the erase still goes, and
     * DIN does not notice */
    flash_free = 0; S.tempo.bpm = 240;
    int d0 = ndlog; uint32_t e0 = flash_erases;
    flash_dirty += 1; h_run(3000);
    int n = din_f8(d0, TK, 200000);
    CHECK(flash_erases > e0 && grid_spread(TK, n, 125000.0 / 240, NULL) * 20 <= 500);
    flash_free = 8;
}

/* QA #5 #6 #22: following an incoming clock (USB, on a 1 ms frame grid): EXT, the tempo shown steady and right, the
 * clock on to DIN and not back to USB; no clock: WAIT, and the unit runs on its own tempo */
static void t_follow(void)
{
    h_boot(true);
    S.tempo.follow = 1;
    h_run(100);
    CHECK(tempo_source(S.tempo.follow) == TEMPO_WAIT);
    int m0 = nmlog, d0 = ndlog;
    uint16_t shown[2] = { 0 }; int changes = 0, n_in = 0;
    double next = h_ms();
    for (int phase = 0; phase < 2; phase++) {
        double per_ms = 60000.0 / ((phase ? 123.0 : 99.5) * 24);   /* Ableton's tempo, a fraction of a BPM too */
        uint32_t until = h_ms() + 20000;
        uint16_t last = 0;
        while (h_ms() < until) {
            if (h_ms() >= (uint32_t)next) { h_usb_in(0xF8); n_in++; next += per_ms; }
            h_run(1);
            uint16_t b10 = tempo_bpm10(S.tempo.bpm);
            if (h_ms() + 15000 < until) continue;       /* the last 15 s of each tempo */
            if (last && b10 != last) changes++;
            last = b10;
        }
        shown[phase] = last;
        CHECK(tempo_source(S.tempo.follow) == TEMPO_EXT);
    }
    printf("  following 99.5 then 123 BPM: shown %d.%d, %d.%d, %d changes while steady\n", shown[0] / 10, shown[0] % 10,
           shown[1] / 10, shown[1] % 10, changes);
    CHECK(changes == 0);
    CHECK(shown[0] == 990 || shown[0] == 1000);
    CHECK(shown[1] == 1230);
    int din = 0, usb = 0;
    for (int i = d0; i < ndlog; i++) din += DLOG[i].b == 0xF8;
    for (int i = m0; i < nmlog; i++) usb += MLOG[i].out == OUT_USB_ && MLOG[i].b[0] == 0xF8;
    CHECK(din >= n_in - 1 && din <= n_in && usb == 0);   /* thru to DIN, no echo */
    h_run(600);                                         /* the clock stops: WAIT, on its own clock, still DIN only */
    CHECK(tempo_source(S.tempo.follow) == TEMPO_WAIT && tempo_bpm10(S.tempo.bpm) == S.tempo.bpm * 10);
    m0 = nmlog; h_run(1000);
    usb = 0;
    for (int i = m0; i < nmlog; i++) usb += MLOG[i].out == OUT_USB_ && MLOG[i].b[0] == 0xF8;
    CHECK(usb == 0);
}

/* QA #22: the beat LED comes on in the very tick that emits the beat's clock byte and stays for BEAT_FLASH_TICKS clock
 * ticks; the beat dot is drawn for the moment the frame reaches the panel, so it shows within a frame of the beat */
static void t_beat_display(void)
{
    h_boot(true);
    S.tempo.bpm = 100;
    int f0 = nflash, d0 = ndlog;
    h_press(BTN_PLAY);
    CHECK(led_flash[LED_PLAY_] > led_level[LED_PLAY_]);   /* PLAY flashes with the beat while playing */
    /* the dot lit in each frame sent (the status strip's beat dots, placed as ui.c places them) */
    static int lit[LCD_LOG_MAX];
    int l0 = nlcd, seen = nlcd;
    uint16_t line = THEMES[S.dev.theme % N_THEMES]->line;
    line = (uint16_t)(line >> 8 | line << 8);             /* the framebuffer is big-endian */
    char b[8]; snprintf(b, sizeof b, "%d", S.tempo.bpm);
    int x = LCD_W - 2 - gfx_text_w("BPM", 1) - 2 - gfx_text_w(b, 1) - 18;
    while (nflash - f0 < 40) {
        h_run(1);
        for (; seen < nlcd; seen++) {
            const uint16_t *fb = lcd_framebuffer();
            lit[seen] = -1;
            for (int i = 0; i < 4; i++) if (fb[3 * LCD_W + x + i * 4 + 1] != line) lit[seen] = i;
        }
    }
    /* LED: every flash starts on a beat clock byte's tick, 24 clock bytes after the last */
    int n = din_f8(d0, TK, 200000), exact = 0;
    for (int f = f0; f < nflash; f++) {
        int k = -1;
        for (int i = 0; i < n && k < 0; i++) if (TK[i] == flash_on_log[f] || TK[i] == flash_on_log[f] + 16) k = i;   /* + a byte on the wire */
        exact += k >= 0 && (f == f0 || (k >= 24 && (TK[k - 24] == flash_on_log[f - 1] || TK[k - 24] == flash_on_log[f - 1] + 16)));
    }
    /* dot: a frame shows when its status strip has gone to the panel; the first frame lighting beat b's dot shows
     * within a frame of the beat */
    uint32_t show = LCD_FLUSH_US * UI_STATUS_H / LCD_H / 20, frame = (lcd_flushes[nlcd - 1] - lcd_flushes[l0]) / (uint32_t)(nlcd - 1 - l0);
    int worst = 0, beats = 0;
    for (int f = f0 + 1; f < nflash - 1; f++) {
        int dot = (f - f0) % 4, first = -1;
        for (int k = l0; k < nlcd && first < 0; k++)
            if (lit[k] == dot && (int32_t)(lcd_flushes[k] + show - flash_on_log[f]) > -(int32_t)frame &&
                (int32_t)(lcd_flushes[k] + show - flash_on_log[f]) < (int32_t)(flash_on_log[f + 1] - flash_on_log[f]) / 2) first = k;
        int d = first < 0 ? 1 << 30 : (int)(lcd_flushes[first] + show - flash_on_log[f]);
        if (abs(d) > abs(worst)) worst = d;
        beats++;
    }
    printf("  beat LED: %d flashes, %d on their beat's clock tick; beat dot: frames every %u us, worst %d us from the beat\n",
           nflash - f0, exact, frame * 20, worst * 20);
    CHECK(exact == nflash - f0);
    CHECK(beats > 30 && abs(worst) <= (int)frame);
}

/* the user's report (40.04): REC armed, then PLAY: the tempo seemed to start slow, jitter, then settle. From the first
 * tick the clock runs at the set tempo, the loop moves at it, and the tempo shown is right in every frame:
 *   INTERNAL; INTERNAL after a GLIDE; FOLLOW with a DAW clock (Start from the DAW); FOLLOW with a DAW that
 *   follows the unit and sends its clock back (40.04 sent its own USB clock while waiting in FOLLOW, then took the
 *   echo for an incoming clock and measured its tempo from it: the slow, jittery start) */
enum { AS_INT, AS_GLIDE, AS_FOLLOW, AS_ECHO };
static double as_next; static int as_mode, as_scan;
static void as_run(uint32_t ms)                        /* h_run with the DAW side: its clock, or the unit's echoed */
{
    double per_ms = 60000.0 / (120 * 24);
    for (uint32_t m = 0; m < ms; m++) {
        if (as_mode == AS_FOLLOW && h_ms() >= (uint32_t)as_next) { h_usb_in(0xF8); as_next += per_ms; }
        if (as_mode == AS_ECHO)
            for (; as_scan < nmlog; as_scan++)
                if (MLOG[as_scan].out == OUT_USB_ && MLOG[as_scan].b[0] >= 0xF8) h_usb_in(MLOG[as_scan].b[0]);
        h_run(1);
    }
}
static int shown_bpm(void) { return (int)(((uint64_t)tempo_bpm10(S.tempo.bpm) * loop_speed_q16() + 327680) / 655360); }
static void armed_start(int mode)
{
    static const char *const NAME[] = { "internal", "internal after a glide", "following", "following, echoing DAW" };
    h_boot(true);
    as_mode = mode; as_next = h_ms(); as_scan = nmlog;
    S.tempo.bpm = 120;
    if (mode >= AS_FOLLOW) S.tempo.follow = 1;
    if (mode == AS_GLIDE) { h_wheel(WHEEL_MOD, 127); as_run(1500); h_wheel(WHEEL_MOD, 0); as_run(3000); }
    as_run(2000);
    h_btn(BTN_REC, true); as_run(30); h_btn(BTN_REC, false); as_run(500);   /* armed */
    int d0 = ndlog;
    uint32_t t0 = g_ticks;
    if (mode == AS_FOLLOW) { h_usb_in(0xFA); as_next = h_ms(); as_run(1); }   /* Start, then the first clock: tick 0 */
    else h_btn(BTN_PLAY, true);
    int bad_shown = 0, worst_pos = 0;
    uint32_t prev = loop_beats_at(0), len = (uint32_t)((uint64_t)L.length * 65536 / LOOP_PPQN);
    double got = 0;
    for (int ms = 0; ms < 4000; ms++) {                /* two bars at 120 */
        as_run(1);
        if (ms == 30 && mode != AS_FOLLOW) h_btn(BTN_PLAY, false);
        bad_shown += shown_bpm() != 120;
        uint32_t cur = loop_beats_at(0);               /* the loop against the time since the start: 2 beats a second */
        got += ((cur + len - prev) % len) / 65536.0; prev = cur;
        int err = (int)lround(fabs(((g_ticks - t0) * 20e-6 * 2.0 - got) * LOOP_PPQN));
        if (err > worst_pos) worst_pos = err;
    }
    int n = din_f8(d0, TK, 200000);
    double spread = grid_spread(TK, n, (125000u * 256u / 120) / 256.0, NULL);
    printf("  armed start, %s: %d ms with another tempo shown, loop off by <= %d/96 beat, DIN clock spread %.0f us\n",
           NAME[mode], bad_shown, worst_pos, spread * 20);
    CHECK(L.playing && bad_shown == 0 && worst_pos <= 1);
    if (mode != AS_FOLLOW) CHECK(spread * 20 <= 500 && n >= 4000 * 24 / 500 - 1);   /* internal: the exact grid */
}
static void t_armed_start(void) { for (int m = AS_INT; m <= AS_ECHO; m++) armed_start(m); }

/* ------------------------------------------------------------------ the recorded pad hits (task t_6ca09524)
 * MB's v2 hands-on check (2026-12-19) heard no pads in bank A on HOME. The eight hits recorded on his unit
 * (test/inputs/pad_hits.h), at the velocities the input layer gives them (test/inputs/test_pads.c), held as long as he
 * held them: each must play its chord (pad_chord) on the active track's channel, every note at the hit's velocity, and
 * end it when let go; from a fresh boot with nothing pressed first, on another track, after a trip to bank B, and after
 * a power cycle with the settings kept. The silence was not state stored before the reflash. The most likely cause is
 * a UI mode that takes pad hits without sending MIDI: TRACKS (entered by an encoder push; pads mute tracks there),
 * BANK B or STEP EDIT. None of these is stored, so a power cycle clears it. With LATCH on, key note 100 stayed latched
 * from 41.35 s to 89 s. Any CHORDS pad hit on HOME would have ended it, so no pad hit reached the note path. At
 * 254.636 s pad 1 moved the bend from the channel-10 track to channel 1 and reset the old channel to 0. Only encoder
 * push held + pad 1 does that. The parent's own sweep found no stored setting that silences pads without sending CC
 * or program changes. If it comes back, read the screen header first. */
#include "../inputs/pad_hits.h"
static void replay_hits(const char *when)
{
    int ch = L.trk[L.active].ch + 1, bad_ch = 0, bad_vel = 0, short_n = 0, left = 0;
    for (int p = 0; p < N_PADS; p++) {
        const pad_sample_t *s = PAD_HITS[p].s;
        uint8_t chord[8], on[16]; int n = pad_chord(p, chord, NULL), k = 0;
        int n0 = nmlog;
        h_pad_v(p, true, PAD_HIT_VEL[p]); h_run(s[PAD_HITS[p].n - 1].ms - s[1].ms);
        for (int i = n0; i < nmlog; i++) {
            const mmsg_t *m = &MLOG[i];
            if (m->out != OUT_USB_ || (m->b[0] & 0xF0) != 0x90 || !m->b[2]) continue;
            if ((m->b[0] & 15) != ch - 1) bad_ch++;
            if (m->b[2] != PAD_HIT_VEL[p]) bad_vel++;
            if (k < 16) on[k++] = m->b[1];
        }
        short_n += n < 3 || !same_set(on, k, chord, n);
        h_pad_v(p, false, 0); h_run(300);
        left += stuck_notes();
    }
    printf("  pads 1-8 %s, channel %d: %d off the channel, %d off the velocity, %d not their chord, %d left on\n", when,
           ch, bad_ch, bad_vel, short_n, left);
    CHECK(bad_ch == 0 && bad_vel == 0 && short_n == 0 && left == 0);
}
static void t_pad_replay(void)
{
    h_boot(true);                                       /* HOME, bank A, no button pressed yet */
    CHECK(!A.bank_slots && L.active == 0);
    replay_hits("after a fresh boot");
    h_press(BTN_PLUS); h_press(BTN_PLUS); h_run(100);   /* T3: the pads follow the active track */
    CHECK(L.active == 2);
    replay_hits("on T3");
    h_press(BTN_BANK); h_run(100); CHECK(A.bank_slots);
    h_press(BTN_BANK); h_run(100); CHECK(!A.bank_slots);
    replay_hits("back from bank B");
    h_run(61000);                                       /* saved; then the power cycled with the flash kept */
    h_boot(false);
    CHECK(!A.bank_slots);
    replay_hits("after a power cycle");
}

#ifdef BOARD_PLUS2
/* ------------------------------------------------------------------ LATCH across a track change (task t_13527fff)
 * In MB's v2 check, key notes latched on T8 (channel 8) stayed latched after BANK + moved to another track, and OCT
 * re-played them on channel 8 (the stray notes 88/100, velocity 73). MB's rule (t_d6df10d5): a track change drops
 * what LATCH holds. The latched notes end on the channel they started on at the change, OCT sounds nothing
 * afterwards, LATCH stays on and a new chord latches on the new track. A key still down at the change keeps sounding
 * and ends on its own channel when let go. Both track changes: BANK +/- and encoder push held + pad. */
static int ch_msgs(int n0, int ch, bool on)          /* USB note-ons (on) or note-offs on channel ch (1..16) since n0 */
{
    int c = 0;
    for (int i = n0; i < nmlog; i++) {
        const mmsg_t *m = &MLOG[i];
        bool note = (m->b[0] & 0xE0) == 0x80;
        if (m->out == OUT_USB_ && note && (m->b[0] & 15) == ch - 1 && is_on(m) == on) c++;
    }
    return c;
}
static int any_ons(int n0)
{
    int c = 0;
    for (int i = n0; i < nmlog; i++) c += MLOG[i].out == OUT_USB_ && is_on(&MLOG[i]);
    return c;
}
static void t_latch_track_change(void)
{
    uint8_t now[64];
    for (int path = 0; path < 2; path++) {               /* 0: BANK +, 1: encoder push held + pad 1 */
        h_boot(true);
        h_press(BTN_MINUS); h_run(100); CHECK(L.active == 7 && L.trk[7].ch == 7);   /* T8, channel 8 */
        h_press(BTN_LATCH); CHECK(ARP.latch && !S.play.arp_on);
        h_key(4, true); h_run(50); h_key(7, true); h_run(300); h_key(4, false); h_key(7, false); h_run(200);
        CHECK(sounding_on(8, now) == 2);                 /* latched on channel 8 */
        int n0 = nmlog;
        if (path == 0) h_press(BTN_PLUS);
        else { h_btn(BTN_ENC_PUSH, true); h_run(30); h_pad(0, true); h_run(30); h_pad(0, false); h_btn(BTN_ENC_PUSH, false); }
        h_run(100);
        int offs = ch_msgs(n0, 8, false);
        printf("  %s: %d note-offs on channel 8 at the track change, %d still sounding\n",
               path ? "encoder push + pad 1" : "BANK +", offs, sounding_on(8, now));
        CHECK(L.active == 0 && ARP.latch && offs >= 2 && sounding_on(8, now) == 0 && stuck_notes() == 0);
        n0 = nmlog;
        h_press(BTN_OCT_UP); h_run(300); h_press(BTN_OCT_DN); h_run(300);
        printf("  then OCT + and OCT -: %d note-ons (channel 8: %d)\n", any_ons(n0), ch_msgs(n0, 8, true));
        CHECK(any_ons(n0) == 0 && stuck_notes() == 0 && dups == 0 && orphans == 0);
        /* LATCH still on: a new chord latches on the new track */
        tap_key(0, 50); h_run(200);
        CHECK(sounding_on(1, now) == 1 && sounding_on(8, now) == 0);
        h_press(BTN_LATCH); h_run(200); CHECK(stuck_notes() == 0);
    }
    /* a key still down at the change sounds on and ends on the channel it started on when let go */
    h_boot(true);
    h_press(BTN_MINUS); h_run(100); h_press(BTN_LATCH);
    h_key(4, true); h_run(100);
    h_press(BTN_PLUS); h_run(100);
    CHECK(L.active == 0 && sounding_on(8, now) == 1);
    int n0 = nmlog;
    h_key(4, false); h_run(200);                         /* released on T1 with LATCH on: it latches, on channel 8 */
    h_press(BTN_MINUS); h_run(100);                      /* the next change drops it */
    CHECK(ch_msgs(n0, 8, false) >= 1 && sounding_on(8, now) == 0 && stuck_notes() == 0 && dups == 0 && orphans == 0);
}
#endif

int main(void)
{
    RUN(t_boot);
    RUN(t_loop_start);
    RUN(t_playheads);
    RUN(t_record_layers);
    RUN(t_multitrack);
    RUN(t_default_channels);
    RUN(t_knobs);
    RUN(t_arp_screen);
    RUN(t_step_edit);
    RUN(t_harmony);
    RUN(t_coalesce);
    RUN(t_saving);
    RUN(t_clock_timing);
    RUN(t_follow);
    RUN(t_beat_display);
    RUN(t_armed_start);
    RUN(t_wheel_pick);
    RUN(t_wheel_revoice);
    RUN(t_wheel_live);
    static const uint8_t HEARD[] = { WFX_SHIMMER, WFX_DENSITY, WFX_STUTTER };
    for (unsigned f = 0; f < sizeof HEARD; f++) for (heard_sit = 0; heard_sit < SITS; heard_sit++) {
        heard_fx = HEARD[f];
        char name[40]; snprintf(name, sizeof name, "t_wheel_heard %s %d", WFX[heard_fx].name, heard_sit);
        run(name, t_wheel_heard);
    }
    RUN(t_pitch_wheel);
    RUN(t_glide_smooth);
    RUN(t_mod_zero);
    RUN(t_wheel_track);
    RUN(t_track_sound);
    RUN(t_debug_stream);
    RUN(t_stock_note_map);
    RUN(t_pad_replay);
#ifdef BOARD_PLUS2
    RUN(t_latch_track_change);
#endif
    RUN(t_latch);
    for (live_param = 0; live_param < sizeof PARAM / sizeof PARAM[0]; live_param++) run(PARAM[live_param].name, t_live_setting);
    RUN(t_live_arp);
    RUN(t_live_stress);
    if (fails) { printf("%d app checks FAILED\n", fails); return 1; }
    printf("all app tests passed (%d tests)\n", checks);
    return 0;
}
