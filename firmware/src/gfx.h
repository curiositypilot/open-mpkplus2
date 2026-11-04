/* OPEN MPK4: RGB565 framebuffer graphics, a port of the screen lab primitives (docs/ui/screen-lab/index.html,
 * "UI RENDERER" section): px, rect, frame, dither, line, disc, ring, text with the 3x5 dot-matrix font (4 px
 * advance, dotted at scale >= 3, ghost segments on LCD themes), a clip window, an ordered-dither mask, theme tokens.
 * Integer maths only, so the lab and the firmware give the same pixels. */
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define C565(rgb) ((uint16_t)(((((rgb) >> 19) & 31) << 11) | ((((rgb) >> 10) & 63) << 5) | (((rgb) >> 3) & 31)))

/* A theme is role tokens plus texture flags (design-research.md section 4); screens only ever use roles. */
typedef struct {
    uint16_t bg, surf, line, dim, ink, accent, warn;
    uint16_t k[4];          /* footer column colours = knob columns (OP NEON hues; ink on the others) */
    bool     ghost;         /* unlit dot-matrix segments drawn in `line` (LCD look) */
    bool     glow;          /* phosphor afterglow */
    uint8_t  fps;           /* frame-rate cap (e-paper look), 0 = every frame */
    const char *name;       /* as the menu lists it */
} theme_t;
extern const theme_t EMBER, OP_NEON, LCD_OLIVE, AMBER_PHOSPHOR, PAPER, DMG, PHOSPHOR_GREEN;
#define N_THEMES 7
extern const theme_t *const THEMES[N_THEMES];      /* in the order of PLAN.md section 6; EMBER is the default */

void gfx_begin(uint16_t *fb);                     /* target framebuffer (LCD_W x LCD_H, big-endian RGB565), no clip */
void gfx_clip(int x0, int y0, int x1, int y1);    /* draw only inside [x0, x1) x [y0, y1) */
void gfx_ghost(bool on, uint16_t c);              /* unlit glyph cells of text at scale > 1 in colour c */
/* ordered-dither mask: while level > 0, a pixel is drawn only where the 4 x 4 Bayer threshold of its cell is >= level
 * (0 = everything drawn, 16 = nothing). Cells are `cell` px square with their corners on x = ox, y = oy (mod cell),
 * so whole dot-matrix dots (gfx_text at that scale and origin) come and go together. */
void gfx_mask(int level, int cell, int ox, int oy);
void gfx_px(int x, int y, uint16_t c);
void gfx_rect(int x, int y, int w, int h, uint16_t c);
void gfx_frame(int x, int y, int w, int h, uint16_t c);
void gfx_dither(int x, int y, int w, int h, uint16_t c);          /* checkerboard: pixels with odd x + y */
void gfx_line(int x0, int y0, int x1, int y1, uint16_t c, bool dotted);
void gfx_disc(int cx, int cy, int r0, int r1, uint16_t c, bool dither);   /* ring r0 <= d <= r1 */
int  gfx_text(const char *s, int x, int y, uint16_t c, int sc);   /* returns the x after the text */
int  gfx_text_w(const char *s, int sc);
uint16_t gfx_glyph(char c);                       /* 3x5 cells of c, bit (row * 3 + col) = lit; 0 = no glyph */
static inline int gfx_dot(int sc) { return sc >= 3 ? sc - 1 : sc; }   /* a font cell's size: separated dots from 3x */

/* sine of a phase (65536 = one turn), Q15 (32768 = 1) */
int32_t gfx_sin(uint32_t phase);
static inline int32_t gfx_cos(uint32_t phase) { return gfx_sin(phase + 16384); }
/* dot k of n on a circle of radius r from phase a0 over `span` (65536 = closed ring) */
void gfx_ring_pt(int cx, int cy, int r, int n, int32_t a0, int32_t span, int k, int *x, int *y);
