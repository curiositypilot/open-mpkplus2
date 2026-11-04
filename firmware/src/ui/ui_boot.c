/* OPEN MPK4: the boot animation, "dot-matrix assemble" (UI_BOOT_MS). Line for line the screen lab's uiBoot.
 *   0 .. ASSEMBLE_MS   each dot of the logo (the 3x5 font, dotted) waits at a scattered spot flickering like static,
 *                      then flies to its place on its own curved path, ease-out cubic; all have landed at ASSEMBLE_MS
 *   .. + SWEEP_MS      a playhead sweeps the logo left to right; the dots it passes light in the accent colour and fade
 *                      behind it (the pads light from the same wave: ui_boot_light)
 *   .. UI_BOOT_MS      the whole layer dissolves dot by dot (ordered dither, one logo dot per cell) into the live screen
 * Nothing is stored per dot: its spot, wait and curve come from a hash of its index, so a frame is a pure function of t.
 * Theme textures come for free: ghost themes show the logo's unlit cells under it, afterglow themes trail the dots. */
#include "ui_int.h"

static const char LOGO[] = "OPEN MPK4";
enum {
    WAIT_MS = 240,                       /* a dot starts flying within this long */
    FLY_MS = 320,                        /* its flight */
    ASSEMBLE_MS = WAIT_MS + FLY_MS,
    SWEEP_MS = 360,
    DISSOLVE_T0 = ASSEMBLE_MS + SWEEP_MS,
    FLICKER_MS = 40,                     /* a waiting dot's static: shown or not, per period */
    BOW = 20,                            /* a path's control point lies up to this far off the straight line (px) */
    TRAIL = 48,                          /* the sweep's light fades over this many px behind the playhead */
};
#define SEED 0x4F4D504Bu

static uint32_t hash(uint32_t a)
{
    a ^= a >> 16; a *= 0x7FEB352Du; a ^= a >> 15; a *= 0x846CA68Bu; a ^= a >> 16;
    return a;
}

/* the logo: the largest dotted size that fits the width with a 4 px margin each side, centred */
typedef struct { int x, y, w, sc; } logo_t;
static logo_t logo(void)
{
    logo_t g;
    g.sc = H / 5;
    while (g.sc > 1 && gfx_text_w(LOGO, g.sc) > W - 8) g.sc--;
    g.w = gfx_text_w(LOGO, g.sc);
    g.x = (W - g.w) / 2; g.y = (H - 5 * g.sc) / 2;
    return g;
}

/* the playhead's x: from the logo's left edge until its light has left the right edge */
static int playhead(uint32_t t, const logo_t *g) { return g->x + (int)((t - ASSEMBLE_MS) * (uint32_t)(g->w + TRAIL) / SWEEP_MS); }

static int light(uint32_t t, const logo_t *g, int x)
{
    if (t < ASSEMBLE_MS || t >= DISSOLVE_T0) return 0;
    int d = playhead(t, g) - x;
    return d < 0 || d >= TRAIL ? 0 : 256 - d * 256 / TRAIL;
}

int ui_boot_light(uint32_t t, int num, int den)
{
    logo_t g = logo();
    return light(t, &g, g.x + g.w * num / den);
}

int ui_boot_reveal(uint32_t t) { return t < DISSOLVE_T0 ? 0 : 1 + (int)((t - DISSOLVE_T0) * 16 / (UI_BOOT_MS - DISSOLVE_T0)); }

void ui_boot(uint32_t t)
{
    logo_t g = logo();
    int d = gfx_dot(g.sc), i = 0;
    gfx_mask(ui_boot_reveal(t), g.sc, g.x, g.y);
    gfx_rect(0, 0, W, H, T->bg);
    if (T->ghost) gfx_text(LOGO, g.x, g.y, T->line, g.sc);   /* every cell unlit: the LCD's ghost of the logo */
    for (int k = 0; LOGO[k]; k++) {
        uint16_t gl = gfx_glyph(LOGO[k]);
        for (int b = 0; b < 15; b++, gl >>= 1) {
            if (!(gl & 1)) continue;
            int tx = g.x + k * 4 * g.sc + b % 3 * g.sc, ty = g.y + b / 3 * g.sc;
            uint32_t h0 = hash(SEED + (uint32_t)i * 3), h1 = hash(SEED + (uint32_t)i * 3 + 1), h2 = hash(SEED + (uint32_t)i * 3 + 2);
            i++;
            int sx = (int)(h0 % (uint32_t)(W - d + 1)), sy = (int)((h0 >> 16) % (uint32_t)(H - d + 1));
            uint32_t wait = h1 % WAIT_MS;
            if (t < wait) {                                  /* static */
                if (hash(h1 + t / FLICKER_MS) & 3) gfx_rect(sx, sy, d, d, T->dim);
                continue;
            }
            if (t - wait < FLY_MS) {                         /* a quadratic curve through a control point off the line */
                int cx = (sx + tx) / 2 + (int)(h2 % (2 * BOW + 1)) - BOW;
                int cy = (sy + ty) / 2 + (int)((h2 >> 16) % (2 * BOW + 1)) - BOW;
                int32_t e = ui_ease_out((int32_t)((t - wait) * 32768 / FLY_MS)), u = 32768 - e;
                int32_t a = (u * u) >> 15, m = (u * e) >> 14, c = (e * e) >> 15;
                gfx_rect((a * sx + m * cx + c * tx + 16384) >> 15, (a * sy + m * cy + c * ty + 16384) >> 15, d, d, T->ink);
                continue;
            }
            gfx_rect(tx, ty, d, d, light(t, &g, tx) > 128 ? T->accent : T->ink);
        }
    }
    if (t >= ASSEMBLE_MS && t < DISSOLVE_T0 && playhead(t, &g) < g.x + g.w)
        gfx_rect(playhead(t, &g), g.y - 4, 1, 5 * g.sc + 7, T->accent);
    gfx_mask(0, 1, 0, 0);
}
