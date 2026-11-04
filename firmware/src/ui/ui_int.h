/* OPEN MPK4 UI internals shared by ui.c (chrome, popups, timing), ui_screens.c (the screens) and ui_wheel.c (the
 * mod-wheel effects' views and icons). */
#pragma once
#include <stdio.h>
#include "ui.h"
#include "gfx.h"
#include "board.h"

#define W LCD_W
#define H LCD_H

extern const theme_t *T;                 /* theme of the frame being drawn */
extern uint32_t ui_chord_flash;          /* time of the last chord trigger */

static inline uint16_t tk(int i) { return T->k[i & 3]; }
/* easing of a progress x, Q15 (32768 = 1): cubic */
static inline int32_t ui_ease_out(int32_t x) { int32_t u = 32768 - x; return 32768 - ((((u * u) >> 15) * u) >> 15); }
static inline int32_t ui_ease_in(int32_t x) { return (((x * x) >> 15) * x) >> 15; }
void ui_footer(const char *l0, const char *v0, const char *l1, const char *v1,
               const char *l2, const char *v2, const char *l3, const char *v3);
void ui_note_name(char *b, int midi);    /* MIDI 60 = "C3" */

void ui_home(const ui_model_t *m);
void ui_tracks(const ui_model_t *m);
void ui_chord(const ui_model_t *m, uint32_t now);
void ui_wheel(const ui_model_t *m);                 /* the view of m->wheel's effect */
void ui_wheel_icon(uint8_t fx, int x, int y);       /* its 15 x 15 icon */
void ui_picker(const ui_model_t *m, const uint16_t *fb);   /* the effect picker over the screen (fb: to scale down) */
void ui_step(const ui_model_t *m);
void ui_arp(const ui_model_t *m);
void ui_menu(const ui_model_t *m);
int  ui_boot_reveal(uint32_t t);                    /* boot: share of the live screen showing, 0..16 */
void ui_boot(uint32_t t);                           /* boot: its layer, t ms in, over what fb holds */
