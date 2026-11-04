/* OPEN MPK4: RGB565 graphics. Same primitives, font and colour maths as the screen lab, so a screen drawn there
 * and here gives the same pixels (tools/selftest.py checks the font tables, firmware/test/ui/compare.mjs the frames). */
#include "gfx.h"
#include "board.h"

/* Themes: design-research.md section 4, RGB565-exact. */
#define INK4(c) { C565(c), C565(c), C565(c), C565(c) }
const theme_t EMBER          = { C565(0x101010), C565(0x181818), C565(0x292829), C565(0x6B696B), C565(0xE7E3DE),
                                 C565(0xFF3C10), C565(0xFFB24A), INK4(0xE7E3DE), false, false, 0, "EMBER" };
const theme_t OP_NEON        = { C565(0x000000), C565(0x0C1018), C565(0x182031), C565(0x4A5163), C565(0xEFEFF7),
                                 C565(0xDE516B), C565(0x8C65CE),
                                 { C565(0x638EFF), C565(0x39DBA5), C565(0xEFEFF7), C565(0xDE516B) }, false, false, 0, "OP NEON" };
const theme_t LCD_OLIVE      = { C565(0xC6CB8C), C565(0xB9BE80), C565(0xADB273), C565(0x7B865A), C565(0x292C21),
                                 C565(0x424929), C565(0x7B2C18), INK4(0x292C21), true, false, 0, "LCD OLIVE" };
const theme_t AMBER_PHOSPHOR = { C565(0x100800), C565(0x1C1004), C565(0x311C08), C565(0x7B4900), C565(0xFFAE00),
                                 C565(0xFFD77B), C565(0xFF5921), INK4(0xFFAE00), false, true, 0, "AMBER" };
const theme_t PAPER          = { C565(0xE7E7DE), C565(0xDCDBD1), C565(0xCECBBD), C565(0x8C8A84), C565(0x181818),
                                 C565(0x181818), C565(0xB52831), INK4(0x181818), false, false, 12, "PAPER" };
const theme_t DMG            = { C565(0x9CBA10), C565(0x94B210), C565(0x8CAA10), C565(0x316131), C565(0x103810),
                                 C565(0x103810), C565(0x103810), INK4(0x103810), true, false, 0, "DMG" };
const theme_t PHOSPHOR_GREEN = { C565(0x001408), C565(0x00200C), C565(0x083018), C565(0x107931), C565(0x31FF63),
                                 C565(0xC6FFD6), C565(0xFFD342), INK4(0x31FF63), false, true, 0, "PHOSPHOR" };
const theme_t *const THEMES[N_THEMES] = { &EMBER, &OP_NEON, &LCD_OLIVE, &AMBER_PHOSPHOR, &PAPER, &DMG, &PHOSPHOR_GREEN };

/* 3x5 glyphs for ASCII 0x20..0x7E, bit (row * 3 + col) = lit; lowercase uses the capital except 'm'
 * (generated from the screen lab's F table) */
static const uint16_t FONT3x5[95] = {
    0x0000, 0x0000, 0x0000, 0x5F7D, 0x0000, 0x52A5, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x05D0,
    0x0000, 0x01C0, 0x2000, 0x12A4, 0x7B6F, 0x749A, 0x72A3, 0x38A3, 0x49ED, 0x38CF, 0x7BCE, 0x12A7,
    0x7BEF, 0x39EF, 0x0410, 0x0000, 0x4454, 0x0000, 0x1511, 0x0000, 0x0000, 0x5BEA, 0x3AEB, 0x624E,
    0x3B6B, 0x72CF, 0x12CF, 0x6B4E, 0x5BED, 0x7497, 0x2B24, 0x5AED, 0x7249, 0x5BFD, 0x5B6B, 0x2B6A,
    0x12EB, 0x6F6A, 0x5AEB, 0x388E, 0x2497, 0x6B6D, 0x256D, 0x5FED, 0x5AAD, 0x24AD, 0x72A7, 0x0000,
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x5BEA, 0x3AEB, 0x624E, 0x3B6B, 0x72CF, 0x12CF, 0x6B4E,
    0x5BED, 0x7497, 0x2B24, 0x5AED, 0x7249, 0x5BD8, 0x5B6B, 0x2B6A, 0x12EB, 0x6F6A, 0x5AEB, 0x388E,
    0x2497, 0x6B6D, 0x256D, 0x5FED, 0x5AAD, 0x24AD, 0x72A7, 0x0000, 0x0000, 0x0000, 0x0000,
};

/* sin(i / 256 turn) x 32768, i = 0..256 (the lab builds the same table with Math.round) */
static const int32_t SINT[257] = {
    0, 804, 1608, 2411, 3212, 4011, 4808, 5602, 6393, 7180, 7962, 8740, 9512, 10279, 11039, 11793, 12540, 13279,
    14010, 14733, 15447, 16151, 16846, 17531, 18205, 18868, 19520, 20160, 20788, 21403, 22006, 22595, 23170, 23732,
    24279, 24812, 25330, 25833, 26320, 26791, 27246, 27684, 28106, 28511, 28899, 29269, 29622, 29957, 30274, 30572,
    30853, 31114, 31357, 31581, 31786, 31972, 32138, 32286, 32413, 32522, 32610, 32679, 32729, 32758, 32768, 32758,
    32729, 32679, 32610, 32522, 32413, 32286, 32138, 31972, 31786, 31581, 31357, 31114, 30853, 30572, 30274, 29957,
    29622, 29269, 28899, 28511, 28106, 27684, 27246, 26791, 26320, 25833, 25330, 24812, 24279, 23732, 23170, 22595,
    22006, 21403, 20788, 20160, 19520, 18868, 18205, 17531, 16846, 16151, 15447, 14733, 14010, 13279, 12540, 11793,
    11039, 10279, 9512, 8740, 7962, 7180, 6393, 5602, 4808, 4011, 3212, 2411, 1608, 804, 0, -804, -1608, -2411,
    -3212, -4011, -4808, -5602, -6393, -7180, -7962, -8740, -9512, -10279, -11039, -11793, -12540, -13279, -14010,
    -14733, -15447, -16151, -16846, -17531, -18205, -18868, -19520, -20160, -20788, -21403, -22006, -22595, -23170,
    -23732, -24279, -24812, -25330, -25833, -26320, -26791, -27246, -27684, -28106, -28511, -28899, -29269, -29622,
    -29957, -30274, -30572, -30853, -31114, -31357, -31581, -31786, -31972, -32138, -32286, -32413, -32522, -32610,
    -32679, -32729, -32758, -32768, -32758, -32729, -32679, -32610, -32522, -32413, -32286, -32138, -31972, -31786,
    -31581, -31357, -31114, -30853, -30572, -30274, -29957, -29622, -29269, -28899, -28511, -28106, -27684, -27246,
    -26791, -26320, -25833, -25330, -24812, -24279, -23732, -23170, -22595, -22006, -21403, -20788, -20160, -19520,
    -18868, -18205, -17531, -16846, -16151, -15447, -14733, -14010, -13279, -12540, -11793, -11039, -10279, -9512,
    -8740, -7962, -7180, -6393, -5602, -4808, -4011, -3212, -2411, -1608, -804, 0,
};

static uint16_t *fb;
static int cx0, cy0, cx1 = LCD_W, cy1 = LCD_H;
static bool ghost_on;
static uint16_t ghost_c;
static int mask_lv, mask_cell = 1, mask_ox, mask_oy;
static const uint8_t BAYER4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

#define SWAP(c) ((uint16_t)(((c) >> 8) | ((c) << 8)))   /* big-endian: the DMA sends bytes in memory order */

void gfx_begin(uint16_t *f) { fb = f; gfx_clip(0, 0, LCD_W, LCD_H); mask_lv = 0; }
void gfx_clip(int x0, int y0, int x1, int y1) { cx0 = x0; cy0 = y0; cx1 = x1; cy1 = y1; }
void gfx_ghost(bool on, uint16_t c) { ghost_on = on; ghost_c = c; }
void gfx_mask(int level, int cell, int ox, int oy) { mask_lv = level; mask_cell = cell; mask_ox = ox % cell; mask_oy = oy % cell; }

void gfx_px(int x, int y, uint16_t c)
{
    if (x < cx0 || y < cy0 || x >= cx1 || y >= cy1) return;
    if (mask_lv && BAYER4[((y + mask_cell - mask_oy) / mask_cell & 3) * 4 + ((x + mask_cell - mask_ox) / mask_cell & 3)] < mask_lv)
        return;
    fb[y * LCD_W + x] = SWAP(c);
}

void gfx_rect(int x, int y, int w, int h, uint16_t c)
{
    if (mask_lv) { for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) gfx_px(i, j, c); return; }
    int x0 = x > cx0 ? x : cx0, y0 = y > cy0 ? y : cy0;
    int x1 = x + w < cx1 ? x + w : cx1, y1 = y + h < cy1 ? y + h : cy1;
    uint16_t s = SWAP(c);
    for (int j = y0; j < y1; j++) for (uint16_t *p = fb + j * LCD_W + x0, *e = p + (x1 - x0); p < e; p++) *p = s;
}

void gfx_frame(int x, int y, int w, int h, uint16_t c)
{
    gfx_rect(x, y, w, 1, c); gfx_rect(x, y + h - 1, w, 1, c); gfx_rect(x, y, 1, h, c); gfx_rect(x + w - 1, y, 1, h, c);
}

void gfx_dither(int x, int y, int w, int h, uint16_t c)
{
    for (int j = y; j < y + h; j++) for (int i = x + ((x + j + 1) & 1); i < x + w; i += 2) gfx_px(i, j, c);
}

void gfx_line(int x0, int y0, int x1, int y1, uint16_t c, bool dotted)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = -(y1 > y0 ? y1 - y0 : y0 - y1), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int e = dx + dy, n = 0;
    for (;;) {
        if (!dotted || !(n++ & 1)) gfx_px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}

void gfx_disc(int cx, int cy, int r0, int r1, uint16_t c, bool dither)
{
    for (int y = -r1; y <= r1; y++) for (int x = -r1; x <= r1; x++) {
        int d = x * x + y * y;
        if (d >= r0 * r0 && d <= r1 * r1 && (!dither || ((cx + x + cy + y) & 1))) gfx_px(cx + x, cy + y, c);
    }
}

int gfx_text_w(const char *s, int sc) { int n = 0; while (s[n]) n++; return n * 4 * sc - sc; }
uint16_t gfx_glyph(char c) { return c < 0x20 || c > 0x7E ? 0 : FONT3x5[c - 0x20]; }

int gfx_text(const char *s, int x, int y, uint16_t c, int sc)
{
    int d = gfx_dot(sc);                                    /* large text is drawn as separated dots */
    for (; *s; s++, x += 4 * sc) {
        uint16_t g = gfx_glyph(*s);
        if (!g && *s != ' ') continue;                      /* no glyph: nothing drawn, not even ghost cells */
        for (int r = 0; r < 5; r++) for (int q = 0; q < 3; q++) {
            if (g >> (r * 3 + q) & 1) gfx_rect(x + q * sc, y + r * sc, d, d, c);
            else if (ghost_on && sc > 1) gfx_rect(x + q * sc, y + r * sc, d, d, ghost_c);
        }
    }
    return x;
}

int32_t gfx_sin(uint32_t p)
{
    p &= 0xFFFF;
    int i = p >> 8, f = p & 255;
    return SINT[i] + (((SINT[i + 1] - SINT[i]) * f) >> 8);
}

void gfx_ring_pt(int cx, int cy, int r, int n, int32_t a0, int32_t span, int k, int *x, int *y)
{
    int div = span >= 65536 ? n : n - 1;
    uint32_t a = (uint32_t)(a0 + (div ? span * k / div : 0));
    *x = cx + ((r * gfx_cos(a) + 16384) >> 15);
    *y = cy + ((r * gfx_sin(a) + 16384) >> 15);
}
