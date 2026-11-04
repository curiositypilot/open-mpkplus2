/* OPEN MPK4 — engine settings (see engine.h). */
#include "engine.h"
#include <string.h>

_Static_assert(sizeof(engine_settings_t) + sizeof(song_t) <= CORE_RAM_SONG, "settings + song exceed their RAM share");

void engine_defaults(engine_settings_t *s)
{
    memset(s, 0, sizeof *s);                      /* C, first scale, first keymap and chord type; effects off */
    arp_t a; arp_init(&a, NULL, NULL);            /* the arp's own defaults, from one place */
    engine_capture(s, &s->theory, &a, NULL);
    s->play.style = STYLE_NONE;                   /* plain scale, triads, smooth voicing, octaves 0, first pattern */
    s->play.repeat_rate = a.rate;
    s->tempo.bpm = 120; s->tempo.click_ch = 9;    /* click on channel 10 (drums) */
    s->tempo.follow = 0; s->tempo.clock_out = DEST_ALL;   /* the unit is the clock: internal, out to USB and DIN */
    wheel_defaults(&s->wheel);                    /* (older: no effects, the catalogue's first wheel effect) */
}

void engine_apply(const engine_settings_t *s, theory_cfg_t *t, arp_t *a, looper_t *l)
{
    *t = s->theory;
    a->mode = (arp_mode_t)s->arp.mode; a->rate = s->arp.rate; a->gate = s->arp.gate; a->swing = s->arp.swing;
    a->octaves = s->arp.octaves; a->ratchet = s->arp.ratchet; a->euclid_k = s->arp.euclid_k; a->euclid_n = s->arp.euclid_n;
    a->latch = s->arp.latch; a->accent = s->arp.accent; a->dirty = true;
    l->quant = s->quant;
}

void engine_capture(engine_settings_t *s, const theory_cfg_t *t, const arp_t *a, const looper_t *l)
{
    s->theory = *t;
    s->arp.mode = (uint8_t)a->mode; s->arp.rate = a->rate; s->arp.gate = a->gate; s->arp.swing = a->swing;
    s->arp.octaves = a->octaves; s->arp.ratchet = a->ratchet; s->arp.euclid_k = a->euclid_k; s->arp.euclid_n = a->euclid_n;
    s->arp.latch = a->latch; s->arp.accent = a->accent;
    if (l) s->quant = l->quant;
}
