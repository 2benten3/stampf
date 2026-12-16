/* SPDX-License-Identifier: GPL-3.0-only */
/* STAMPF's screen: a 240 x 240 framebuffer of 16 colours (4 bits a pixel, 28.8 KiB), drawn whole each
 * frame and sent in bands of 8 rows: only the bands whose bytes changed go to the panel. */
#include "stampf.h"
#include "gfx_data.h"

#define W 240
#define HT 240
#define BAND 8
#define NBANDS (HT / BAND)

static uint8_t fb[W * HT / 2];
static uint32_t band_hash[NBANDS];
static uint16_t line[W * BAND * 2];             /* up to 2 bands at once, as the panel takes them */

/* the palette: night, greys, one fluo accent (a hi-vis yellow), red for recording */
#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))
static const uint16_t PAL[16] = {
    RGB(10, 10, 11),    /* C_BG */
    RGB(24, 24, 27),    /* C_PANEL */
    RGB(40, 40, 44),    /* C_OFF */
    RGB(78, 78, 84),    /* C_DIM */
    RGB(140, 140, 146), /* C_MID */
    RGB(200, 200, 204), /* C_LIGHT */
    RGB(244, 244, 240), /* C_WHITE */
    RGB(255, 214, 10),  /* C_ACC */
    RGB(92, 78, 12),    /* C_ACCDIM */
    RGB(255, 59, 48),   /* C_RED */
    RGB(90, 24, 20),    /* C_REDDIM */
    RGB(32, 32, 36),    /* C_GRID */
    RGB(255, 170, 0),   /* C_ACC2 */
    RGB(58, 52, 30),    /* C_PLAYCOL */
    RGB(0, 0, 0),
    RGB(255, 255, 255)};

void gfx_clear(uint32_t c)
{
    uint32_t i;
    uint8_t b = (uint8_t)((c & 15u) | (c & 15u) << 4);
    for (i = 0; i < sizeof fb; i++) fb[i] = b;
}

void gfx_pixel(int32_t x, int32_t y, uint32_t c)
{
    uint32_t i;
    if ((uint32_t)x >= W || (uint32_t)y >= HT) return;
    i = (uint32_t)(y * W + x);
    if (i & 1u) fb[i >> 1] = (uint8_t)((fb[i >> 1] & 0x0Fu) | (c & 15u) << 4);
    else fb[i >> 1] = (uint8_t)((fb[i >> 1] & 0xF0u) | (c & 15u));
}

void gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c)
{
    int32_t i, j;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > HT) h = HT - y;
    if (w <= 0 || h <= 0) return;
    {
        uint8_t lo = (uint8_t)(c & 15u), hi = (uint8_t)(lo << 4), both = (uint8_t)(lo | hi);
        for (j = y; j < y + h; j++) {           /* a row: its odd first pixel, whole bytes, its last pixel */
            uint32_t p = (uint32_t)(j * W + x), e = p + (uint32_t)w;
            if (p & 1u) { fb[p >> 1] = (uint8_t)((fb[p >> 1] & 0x0Fu) | hi); p++; }
            for (; p + 1u < e; p += 2u) fb[p >> 1] = both;
            if (p < e) fb[p >> 1] = (uint8_t)((fb[p >> 1] & 0xF0u) | lo);
        }
    }
    (void)i;
}

void gfx_frame(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c)
{
    gfx_rect(x, y, w, 1, c);
    gfx_rect(x, y + h - 1, w, 1, c);
    gfx_rect(x, y, 1, h, c);
    gfx_rect(x + w - 1, y, 1, h, c);
}

int32_t gfx_text_w(const char *s, int32_t scale)
{
    int32_t n = 0;
    while (s[n]) n++;
    return n ? n * 6 * scale - scale : 0;
}

int32_t gfx_text(int32_t x, int32_t y, const char *s, uint32_t c, int32_t scale)
{
    for (; *s; s++) {
        uint32_t ch = (uint8_t)*s, r, k;
        const uint8_t *g;
        if (ch >= 'a' && ch <= 'z') ch -= 32u;
        if (ch < 32u || ch > 126u) ch = '?';
        g = FONT5x7[ch - 32u];
        for (r = 0; r < 7; r++)
            for (k = 0; k < 5; k++)
                if (g[r] & (0x10u >> k)) {
                    if (scale == 1) gfx_pixel(x + (int32_t)k, y + (int32_t)r, c);
                    else gfx_rect(x + (int32_t)k * scale, y + (int32_t)r * scale, scale, scale, c);
                }
        x += 6 * scale;
    }
    return x - scale;
}

void gfx_icon(int32_t x, int32_t y, uint32_t type, uint32_t c)
{
    uint32_t r, k;
    const uint16_t *ic;
    if (type >= NTYPE) return;
    ic = ICON12[ENGINE_ICON[type]];
    for (r = 0; r < 12; r++)
        for (k = 0; k < 12; k++)
            if (ic[r] & (0x800u >> k)) gfx_pixel(x + (int32_t)k, y + (int32_t)r, c);
}

void gfx_logo_s(int32_t x, int32_t y, uint32_t c, int32_t scale)
{
    uint32_t r, k;
    for (r = 0; r < 16; r++)
        for (k = 0; k < 16; k++)
            if (LOGO16[r] & (0x8000u >> k)) {
                if (scale == 1) gfx_pixel(x + (int32_t)k, y + (int32_t)r, c);
                else gfx_rect(x + (int32_t)k * scale, y + (int32_t)r * scale, scale, scale, c);
            }
}

void gfx_logo(int32_t x, int32_t y, uint32_t c) { gfx_logo_s(x, y, c, 1); }

static uint32_t hash_band(uint32_t b)
{
    const uint8_t *p = &fb[b * BAND * W / 2];
    uint32_t h = 2166136261u, i;
    for (i = 0; i < BAND * W / 2; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static void send(uint32_t b0, uint32_t nb)
{
    uint32_t y, x, o = 0;
    for (y = b0 * BAND; y < (b0 + nb) * BAND; y++)
        for (x = 0; x < W; x += 2) {
            uint8_t v = fb[(y * W + x) >> 1];
            uint16_t c0 = PAL[v & 15u], c1 = PAL[v >> 4];
            line[o++] = (uint16_t)(c0 >> 8 | c0 << 8);   /* the panel wants the high byte first */
            line[o++] = (uint16_t)(c1 >> 8 | c1 << 8);
        }
    H->blit(0, (int32_t)(b0 * BAND), W, (int32_t)(nb * BAND), line);
}

void gfx_flush(uint32_t full)
{
    uint32_t b, run = 0, start = 0;
    for (b = 0; b <= NBANDS; b++) {
        int changed = 0;
        if (b < NBANDS) {
            uint32_t h = hash_band(b);
            changed = full || h != band_hash[b];
            band_hash[b] = h;
        }
        if (changed) {
            if (!run) start = b;
            run++;
            if (run == 2u) { send(start, run); run = 0; }
        } else if (run) {
            send(start, run);
            run = 0;
        }
    }
}
