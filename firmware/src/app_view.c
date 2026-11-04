/* OPEN MPK4: what the unit shows. The screen's view model (ui/ui_model.h) filled from the engine every frame, the
 * button LEDs, and the RGB pads as a display: chord function colours, pattern slot states, steps, tracks. Colours come
 * from the screen theme, so pads, buttons and screen read as one object. */
#include "app_int.h"
#include "board.h"
#include "tempo.h"
#include "gfx.h"
#include "diag.h"
#include "ui/ui.h"
#include <stdio.h>
#include <string.h>

#define CHORD_SHOW_MS 1200          /* CHORD screen after the last chord pad */
#define ARP_SHOW_MS   1200          /* ARP screen after the arp's last note */
_Static_assert(UI_PAD_STEPS == N_PADS, "the pads edit one page of steps");
#define DIM           2             /* unlit button glow (stock idles its LEDs at 4 of 64) */

static ui_model_t M;
static uint32_t frame_us;                 /* the last frame's render time (model + drawing) */

/* ------------------------------------------------------------------ boot animation (ui_boot.c): from view_init until
 * UI_BOOT_MS later or the first press. It only draws: the engine, MIDI and USB run from the first main-loop pass. */
static struct { uint8_t type, a; bool on; } swallowed;   /* the release of the press that skipped it */

static void boot_poll(void)
{
    if (M.boot.on && g_ms - M.boot.t0 >= UI_BOOT_MS) M.boot.on = false;
}

/* A key, pad or button press during the animation skips it and is consumed, so the first note played is one meant
 * (a press made to wake the screen does not sound); its release is consumed too. Turns, wheels and the pedal are not
 * presses: they pass. */
bool view_boot_take(const input_ev_t *e)
{
    static const uint8_t RELEASE[] = { [EV_KEY_ON] = EV_KEY_OFF, [EV_PAD_ON] = EV_PAD_OFF, [EV_BTN_DOWN] = EV_BTN_UP };
    if (swallowed.on && e->type == swallowed.type && e->a == swallowed.a) { swallowed.on = false; return true; }
    boot_poll();
    if (!M.boot.on || (unsigned)e->type >= sizeof RELEASE || !RELEASE[e->type]) return false;
    M.boot.on = false;
    swallowed.type = RELEASE[e->type]; swallowed.a = e->a; swallowed.on = true;
    return true;
}

/* ------------------------------------------------------------------ text helpers */
/* a short tag for the footer: the first three letters of the first word, plus a trailing number ("Neo Soul 1": NEO1) */
static void short_name(char *d, size_t n, const char *s)
{
    size_t k = 0, len = strlen(s);
    for (size_t i = 0; s[i] && s[i] != ' ' && k < 3 && k + 1 < n; i++)
        if (s[i] != '+' && s[i] != '/') d[k++] = (char)(s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]);
    if (len && s[len - 1] >= '0' && s[len - 1] <= '9' && k + 1 < n) d[k++] = s[len - 1];
    d[k] = 0;
}

/* ------------------------------------------------------------------ screen choice */
static uint8_t screen(void)
{
    if (A.menu) return SCR_MENU;
    if (A.step_edit) return SCR_STEP;
    if (A.arp_held) return SCR_ARP;
    if (wheel_view_up()) return SCR_WHEEL;
    if (S.play.arp_on && A.arp_ms && g_ms - A.arp_ms < ARP_SHOW_MS) return SCR_ARP;   /* the arp is playing */
    bool chord_held = false;
    for (int p = 0; p < N_PADS; p++) chord_held |= A.pv[p].held && S.play.pad_mode == PADS_CHORDS;
    if (A.chord_pad >= 0 && !A.bank_slots && (chord_held || g_ms - A.chord_ms < CHORD_SHOW_MS)) return SCR_CHORD;
    return A.tracks_view ? SCR_TRACKS : SCR_HOME;
}

/* ------------------------------------------------------------------ TRACKS lanes: notes starting on, and tied through,
 * each step of the 32-step page holding each track's playhead. Recomputed when the pattern or a page changes. */
#define LANE_ONS 128
static struct { uint16_t pos, best; uint8_t trk, note, born, next; } on[LANE_ONS];
static void lanes(void)
{
    static uint16_t c_edits = 0xFFFF, c_len[LOOP_TRACKS]; static uint8_t c_page[LOOP_TRACKS];
    uint8_t page[LOOP_TRACKS]; bool same = c_edits == L.edits;
    for (int t = 0; t < LOOP_TRACKS; t++) {
        uint32_t steps = L.trk[t].steps ? L.trk[t].steps : 1;
        page[t] = (uint8_t)((looper_heard(&L, (uint8_t)t) / L.step) % steps / UI_LANE);
        same &= page[t] == c_page[t] && c_len[t] == steps;
        c_page[t] = page[t]; c_len[t] = (uint16_t)steps;
        M.tracks[t].len = (uint16_t)steps;
    }
    if (same) return;
    c_edits = L.edits;
    uint8_t head[128]; memset(head, 0xFF, sizeof head);
    int n = 0;
    for (int t = 0; t < LOOP_TRACKS; t++) M.tracks[t].on = M.tracks[t].tie = 0;
    for (int i = 0; i < L.n; i++) {
        const loop_ev_t *e = &L.ev[i];
        if (ev_kind(e) != LOOP_EV_NOTE || !e->d2 || !looper_visible(&L, e)) continue;
        uint8_t t = ev_track(e); uint32_t s = e->pos / L.step;
        if (s / UI_LANE != page[t]) continue;
        M.tracks[t].on |= 1u << (s % UI_LANE);
        if (n < LANE_ONS) { on[n] = (typeof(on[0])){ e->pos, 0xFFFF, t, e->d1, e->born, head[e->d1] }; head[e->d1] = (uint8_t)n; n++; }
    }
    for (int i = 0; i < L.n; i++) {                 /* each note's end: the nearest off of its take after it */
        const loop_ev_t *e = &L.ev[i];
        if (ev_kind(e) != LOOP_EV_NOTE || e->d2 || !looper_visible(&L, e)) continue;
        for (uint8_t k = head[e->d1]; k != 0xFF; k = on[k].next) {
            if (on[k].trk != ev_track(e) || on[k].born != e->born) continue;
            uint32_t len = looper_track_len(&L, on[k].trk), d = (e->pos + len - on[k].pos) % len;
            if (!d) d = len;
            if (d < on[k].best) on[k].best = (uint16_t)d;
        }
    }
    for (int k = 0; k < n; k++) {
        if (on[k].best == 0xFFFF) continue;
        uint32_t s0 = on[k].pos / L.step, end = on[k].pos + on[k].best;
        for (uint32_t s = s0 + 1; s * L.step < end && s / UI_LANE == page[on[k].trk]; s++)
            M.tracks[on[k].trk].tie |= 1u << (s % UI_LANE);
    }
}

/* STEP: the UI_STEPS steps of the active track holding the pads' page (the selection's) */
static void steps(void)
{
    static uint16_t c_edits = 0xFFFF; static uint8_t c_trk = 0xFF; static uint16_t c_view = 0xFFFF;
    uint16_t view = A.step_sel / UI_STEPS * UI_STEPS;
    M.step_view = view; M.step_sel = (uint8_t)(A.step_sel - view);
    M.pad_cell = (uint8_t)(M.step_sel / UI_PAD_STEPS * UI_PAD_STEPS);
    if (c_edits == L.edits && c_trk == L.active && c_view == view) return;
    c_edits = L.edits; c_trk = L.active; c_view = view;
    for (int i = 0; i < UI_STEPS; i++) {
        loop_step_t s; ui_step_t *u = &M.steps[i];
        uint16_t st = (uint16_t)(view + i);
        memset(u, 0, sizeof *u);
        if (st >= L.trk[L.active].steps || !looper_step_get(&L, L.active, st, L.step, &s)) continue;
        u->on = true; u->accent = s.accent; u->note = s.note[0]; u->vel = s.vel;
        u->gate = (uint8_t)(s.gate * 100u / L.step > 255 ? 255 : s.gate * 100u / L.step);
        u->prob = s.prob; u->ratchet = s.ratchet;
    }
}

/* ------------------------------------------------------------------ the model */
/* what is played now: the chord of the last chord pad held, with its notes, else the notes held on keys and note pads */
static void now_playing(void)
{
    char *b = M.now; size_t n = sizeof M.now; int k = 0;
    uint8_t notes[N_KEYS + N_PADS * 8]; int nn = 0;
    b[0] = 0;
    for (int p = 0; p < N_PADS; p++) if (A.pv[p].held && S.play.pad_mode == PADS_CHORDS && A.chord_pad == p) {
        char name[16]; uint8_t t[8];
        pad_chord(p, t, name); text_upper(b, n, name); k = (int)strlen(b); b[k++] = ' '; b[k] = 0;
        memcpy(notes, A.pv[p].notes, A.pv[p].n); nn = A.pv[p].n;
    }
    if (!nn) for (int i = 0; i < N_KEYS + N_PADS; i++) {
        const voice_t *v = i < N_KEYS ? &A.kv[i] : &A.pv[i - N_KEYS];
        if (v->held && (i < N_KEYS || S.play.pad_mode == PADS_NOTES)) for (int j = 0; j < v->n; j++) notes[nn++] = v->notes[j];
    }
    for (int i = 1; i < nn; i++) for (int j = i; j > 0 && notes[j - 1] > notes[j]; j--) { uint8_t x = notes[j]; notes[j] = notes[j - 1]; notes[j - 1] = x; }
    for (int i = 0; i < nn; i++) {
        char w[8]; int l = snprintf(w, sizeof w, "%s%s%d", k ? " " : "", NOTE_NAMES[notes[i] % 12], notes[i] / 12 - 2);
        if (k + l >= (int)n) break;
        memcpy(b + k, w, (size_t)l + 1); k += l;
    }
}

static void chord(void)
{
    char name[16];
    int pad = A.chord_pad;
    M.chord.pad = (int8_t)pad;
    M.chord.serial = A.chord_serial;
    if (pad < 0) { M.chord.n_tones = 0; M.chord.name[0] = M.chord.roman[0] = M.chord.quality[0] = M.chord.next[0] = 0; return; }
    uint8_t tones[8];
    int n = pad_chord(pad, tones, name);
    M.chord.n_tones = (uint8_t)(n < UI_TONES ? n : UI_TONES);
    memcpy(M.chord.tones, tones, M.chord.n_tones);
    snprintf(M.chord.name, sizeof M.chord.name, "%.*s", (int)sizeof M.chord.name - 1, name);
    int r = 1 + (name[1] == '#' || name[1] == 'b');      /* the root letter and its accidental */
    snprintf(M.chord.quality, sizeof M.chord.quality, "%s", (int)strlen(name) > r ? name + r : "MAJ");
    int semis = pad_root_semis(pad);
    snprintf(M.chord.roman, sizeof M.chord.roman, "%s", ROMAN[semis]);
    /* next: the chord a fifth below (the strongest resolution) among the pads, else the tonic */
    int nx = -1;
    for (int p = 0; p < N_PADS && nx < 0; p++) if (pad_root_semis(p) == (semis + 5) % 12) nx = p;
    for (int p = 0; p < N_PADS && nx < 0; p++) if (pad_root_semis(p) == 0) nx = p;
    if (nx >= 0) { uint8_t t2[8]; pad_chord(nx, t2, name); snprintf(M.chord.next, sizeof M.chord.next, "%.*s", (int)sizeof M.chord.next - 1, name); }
    else M.chord.next[0] = 0;
}

static void fill(void)
{
    static const uint8_t OUT_OF[4] = { OUT_USB, OUT_USB, OUT_DIN, OUT_BOTH };   /* by DEST_* bits */
    M.screen = screen();
    M.theme = (uint8_t)(S.dev.theme % N_THEMES);
    M.track = L.active;
    M.playing = L.playing;
    M.armed = A.armed || A.punch;
    M.recording = L.recording;
    M.overdub = L.rec_auto;
    M.bpm10 = tempo_bpm10(S.tempo.bpm);
    static const uint8_t CLK_OF[] = { [TEMPO_INT] = CLK_INT, [TEMPO_EXT] = CLK_EXT, [TEMPO_WAIT] = CLK_WAIT };
    M.clock = CLK_OF[tempo_source(S.tempo.follow)];
    M.clock_out = clock_outs() != 0;
    /* clock-locked motion is drawn where the music will be when the frame shows: the status strip reaches the panel
     * one render plus its share of the LCD transfer from now; the engine already runs tempo_lead_us() ahead of what
     * is heard */
    M.pos = loop_beats_at((int32_t)(frame_us + LCD_FLUSH_US * UI_STATUS_H / LCD_H) - (int32_t)tempo_lead_us());
    M.speed = loop_speed_q16();
    M.loop_len = (uint16_t)(L.length / L.step);
    snprintf(M.key, sizeof M.key, "%s", NOTE_NAMES[TH.root]);
    text_upper(M.scale, sizeof M.scale, SCALES[TH.scale].name);
    short_name(M.scale_short, sizeof M.scale_short, SCALES[TH.scale].name);
    const char *style = S.play.style == STYLE_NONE ? FLAVOUR_NAMES[S.play.flavour] : PACKS[S.play.style].name;
    text_upper(M.style, sizeof M.style, style);
    short_name(M.style_short, sizeof M.style_short, style);
    text_upper(M.voicing, sizeof M.voicing, VOICE_NAMES[S.play.voicing]);
    M.inversion = TH.inversion;
    M.octave = S.play.octave;
    for (int p = 0; p < UI_PADS; p++) snprintf(M.pads[p], sizeof M.pads[p], "%s", ROMAN[pad_root_semis(p)]);
    now_playing();
    chord();
    for (int t = 0; t < UI_TRACKS; t++) {
        ui_track_t *u = &M.tracks[t];
        snprintf(u->name, sizeof u->name, "TRACK %d", t + 1);
        u->ch = (uint8_t)(L.trk[t].ch + 1); u->out = OUT_OF[L.trk[t].outs & DEST_ALL];
        u->mute = L.trk[t].mute; u->solo = L.trk[t].solo;
        u->head = (uint32_t)looper_heard(&L, (uint8_t)t) * 256u / L.step;   /* where this track plays (the wheel may move
                                                                                 the active one on its own) */
    }
    lanes();
    if (M.screen == SCR_STEP) steps();
    /* arp */
    int n = ARP.nseq < UI_ARP_MAX ? ARP.nseq : UI_ARP_MAX;
    memcpy(M.arp.seq, ARP.seq, (size_t)n); M.arp.len = (uint8_t)n;
    M.arp.cur = -1;
    if (ARP.sounding && n && ARP.nplaying) {
        int k = ARP.mode == ARP_RANDOM ? -1 : ARP.step % n;
        if (k < 0 || M.arp.seq[k] != ARP.playing[0]) for (k = 0; k < n && M.arp.seq[k] != ARP.playing[0]; k++) { }
        M.arp.cur = (int8_t)(k < n ? k : -1);
    }
    M.arp.octaves = ARP.octaves; M.arp.swing = ARP.swing;
    snprintf(M.arp.div, sizeof M.arp.div, "%s", ARP_RATE_NAMES[ARP.rate]);
    text_upper(M.arp.mode, sizeof M.arp.mode, ARP_MODE_NAMES[ARP.mode]);
    wheel_model(&M);
    /* popups */
    M.popup.kind = A.pop; M.popup.touch = A.pop_ms;
    M.knob.num = A.knob.num; M.knob.value = A.knob.value; M.knob.min = A.knob.min; M.knob.max = A.knob.max;
    memcpy(M.knob.name, A.knob.name, sizeof M.knob.name);
    memcpy(M.knob.text, A.knob.text, sizeof M.knob.text);
    memcpy(M.knob.unit, A.knob.unit, sizeof M.knob.unit);
    memcpy(M.msg, A.msg, sizeof M.msg);
    if (M.screen == SCR_MENU) menu_model(&M);
}

/* ------------------------------------------------------------------ LEDs and pads */
typedef struct { uint8_t r, g, b; } rgb_t;          /* 0..31 each */
static rgb_t rgb(uint16_t c) { return (rgb_t){ (uint8_t)(c >> 11 & 31), (uint8_t)(c >> 6 & 31), (uint8_t)(c & 31) }; }
static int sat(rgb_t c) { int mx = c.r > c.g ? c.r : c.g, mn = c.r < c.g ? c.r : c.g; mx = mx > c.b ? mx : c.b; mn = mn < c.b ? mn : c.b; return mx - mn; }
static rgb_t rot(rgb_t c, int k) { return k == 1 ? (rgb_t){ c.b, c.r, c.g } : k == 2 ? (rgb_t){ c.g, c.b, c.r } : c; }
static void pad(int p, rgb_t c, int level)          /* level 0..LED_MAX */
{
    const uint8_t v[3] = { c.r, c.g, c.b };
    for (int i = 0; i < 3; i++) led_set(PAD_LEDS[p][i], (uint8_t)(v[i] * level / 31));
}
/* the beat flash: `flash` while it is on, which the timer switches with the beat's clock byte (board.h) */
static void pad_beat(int p, rgb_t c, int level, int flash)
{
    const uint8_t v[3] = { c.r, c.g, c.b };
    for (int i = 0; i < 3; i++) led_beat(PAD_LEDS[p][i], (uint8_t)(v[i] * level / 31), (uint8_t)(v[i] * flash / 31));
}
static void btn(int b, int level) { if (BTN_LEDS[b][0] != NO_LED) led_set(BTN_LEDS[b][0], (uint8_t)level); }
static void btn_beat(int b, int level, int flash) { if (BTN_LEDS[b][0] != NO_LED) led_beat(BTN_LEDS[b][0], (uint8_t)level, (uint8_t)flash); }
static void btn2(int b, int a, int c)               /* bicolour: first and second colour */
{
    led_set(BTN_LEDS[b][0], (uint8_t)a);
    if (BTN_LEDS[b][1] != NO_LED) led_set(BTN_LEDS[b][1], (uint8_t)c);
}

#define PAD_COLS 4                  /* the pads are 2 rows of 4: pad p is in column p % 4 (1-4 below 5-8) */
static void leds(void)
{
    const theme_t *th = THEMES[S.dev.theme % N_THEMES];
    /* the theme's colour: its accent, or its warn colour when the accent is a grey */
    rgb_t base = sat(rgb(th->accent)) >= sat(rgb(th->warn)) ? rgb(th->accent) : rgb(th->warn);
    rgb_t ink = rgb(th->ink), warn = rgb(th->warn);
    bool blink = g_ms / 125 % 2, slow = g_ms / 400 % 2;

    btn_beat(BTN_PLAY, L.playing ? 10 : DIM, L.playing ? LED_MAX : DIM);                                         /* STOP/PLAY */
    btn(BTN_REC, L.recording ? LED_MAX : A.armed ? (blink ? LED_MAX : 0) : DIM);                         /* REC */
    btn(BTN_OVERDUB, A.punch ? (blink ? LED_MAX : 0) : L.rec_auto ? (slow ? 24 : 6) : DIM);                /* OVERDUB */
    btn(BTN_SHIFT, A.shift ? LED_MAX : DIM);
    btn(BTN_LOOP, A.loop_held || A.menu ? LED_MAX : SONG.on ? 12 : DIM);                             /* LOOP */
    btn(BTN_ARP, S.play.arp_on ? LED_MAX : A.arp_held ? 16 : DIM);                                     /* ARP */
    btn(BTN_LATCH, ARP.latch ? LED_MAX : S.play.full_level ? 10 : DIM);                                  /* LATCH (FULL LEVEL dim) */
    btn(BTN_REPEAT, S.play.repeat_on ? LED_MAX : DIM);                                                    /* NOTE REPEAT */
    btn_beat(BTN_TAP, DIM, S.tempo.click ? LED_MAX : 16);                                         /* TAP */
    btn(BTN_OCT_DN, S.play.octave < 0 ? 8 - 8 * S.play.octave : DIM);                                     /* OCT- */
    btn(BTN_OCT_UP, S.play.octave > 0 ? 8 + 8 * S.play.octave : DIM);                                     /* OCT+ */
    btn2(BTN_BANK, A.bank_slots ? 0 : 20, A.bank_slots ? 20 : 0);                                       /* BANK A / B */
    btn2(BTN_DAW, A.cc_knobs ? 20 : 0, SONG.on ? 20 : 0);                                             /* PLUGIN/DAW */
    btn(BTN_UNDO, looper_can_undo(&L) ? 10 : DIM);                                                     /* UNDO */
    int queued = SONG.queued >= 0 ? (blink ? 24 : 0) : DIM;
    btn(BTN_MINUS, queued); btn(BTN_PLUS, queued);                                                             /* - / + */

    for (int p = 0; p < N_PADS; p++) {
        if (M.boot.on) {                                       /* the boot sweep: each column as the playhead crosses it */
            int c = p % PAD_COLS;
            pad(p, base, ui_boot_light(g_ms - M.boot.t0, 2 * c + 1, 2 * PAD_COLS) * LED_MAX / 256);
        } else if (A.enc_held) {                                      /* jump to track */
            pad(p, p == L.active ? base : ink, p == L.active ? LED_MAX : L.trk[p].mute ? 0 : 4);
        } else if (A.bank_slots || A.save_armed) {             /* pattern slots */
            bool cur = p == S.play.pattern, q = p == SONG.queued, used = store_slot_used(p) || (cur && !looper_empty(&L));
            if (A.save_armed) pad(p, warn, cur ? 6 : blink ? 20 : 4);
            else if (q) pad(p, warn, blink ? LED_MAX : 0);
            else if (cur) pad_beat(p, base, L.playing ? 16 : 24, L.playing ? LED_MAX : 24);
            else pad(p, ink, used ? 5 : 0);
        } else if (A.step_edit) {                              /* the page of steps the pads edit */
            uint16_t st = (uint16_t)(A.step_sel / N_PADS * N_PADS + p);
            uint16_t ph = (uint16_t)(looper_heard(&L, L.active) / L.step);
            loop_step_t s;
            bool on = st < L.trk[L.active].steps && looper_step_get(&L, L.active, st, L.step, &s);
            if (st >= L.trk[L.active].steps) pad(p, ink, 0);
            else if (L.playing && st == ph) pad(p, base, LED_MAX);
            else if (st == A.step_sel) pad(p, warn, blink ? 24 : 8);
            else pad(p, ink, on ? 10 : 1);
        } else if (A.tracks_view) {                            /* mixer */
            const loop_track_t *t = &L.trk[p];
            pad(p, t->solo ? warn : p == L.active ? base : ink, t->mute ? 0 : p == L.active ? 24 : 6);
        } else if (S.play.pad_mode == PADS_CHORDS) {            /* chord function: tonic, subdominant, dominant */
            static const uint8_t FUNC[12] = { 0, 1, 1, 0, 0, 1, 2, 2, 0, 0, 2, 2 };   /* by chord root above the key */
            pad(p, rot(base, FUNC[pad_root_semis(p)]), A.pv[p].held ? LED_MAX : 6);
        } else {
            pad(p, S.play.pad_mode == PADS_NOTES ? base : warn, A.pv[p].held ? LED_MAX : 5);
        }
    }
}

/* ------------------------------------------------------------------ frame */
void view_init(void)
{
    ui_init();
    M.boot.on = true; M.boot.t0 = g_ms;
}

void view_poll(void)
{
    boot_poll();
    if (!A.hwtest) leds();
    if (lcd_busy()) return;                            /* the DMA owns the one framebuffer until it is sent */
    uint16_t *fb = lcd_framebuffer();
    uint32_t c0 = cycles();
    bool drawn = true;
    if (A.hwtest) diag_draw(fb);
    else {
        fill();                                        /* the model from the engine, then the engine keeps running */
        board_service(app_service);                    /* while the frame renders from the model alone */
        drawn = ui_frame(&M, g_ms, fb);
        board_service(NULL);
    }
    if (!drawn) return;
    frame_us = cycles_us(cycles() - c0);
    diag_frame(frame_us);
    lcd_flush();
}
