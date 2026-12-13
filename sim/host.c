/* SPDX-License-Identifier: GPL-3.0-only */
/* The simulator's fm1-dock: an hb_host_t whose calls go to the page (WebAssembly imports) or to a
 * test program (tests/native.c), and the calls the page makes into the module. The module's own
 * files are compiled unchanged next to this one. */
#include <stdint.h>
#include <stddef.h>
#include "hb_module.h"

#ifdef __wasm__
#define IMPORT(n) __attribute__((import_module("env"), import_name(#n)))
#define EXPORT(n) __attribute__((export_name(#n)))
#else
#define IMPORT(n)
#define EXPORT(n)
#endif

IMPORT(js_ms) uint32_t js_ms(void);
IMPORT(js_blit) void js_blit(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *px);
IMPORT(js_led) void js_led(uint32_t id, uint32_t on);
IMPORT(js_midi_out) void js_midi_out(uint32_t st, uint32_t d1, uint32_t d2);
IMPORT(js_log) void js_log(const char *s);
IMPORT(js_bank_load) int js_bank_load(uint32_t idx, void *p, uint32_t n);
IMPORT(js_bank_save) int js_bank_save(uint32_t idx, const void *p, uint32_t n);
IMPORT(js_set_load) int js_set_load(void *p, uint32_t n);
IMPORT(js_set_save) void js_set_save(const void *p, uint32_t n);

extern const hb_module_t hb_module;

/* what a module may need of libc (the page has none; a test program has its own) */
#ifdef __wasm__
void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *a = d;
    const uint8_t *b = s;
    while (n--) *a++ = *b++;
    return d;
}
void *memset(void *d, int c, size_t n)
{
    uint8_t *a = d;
    while (n--) *a++ = (uint8_t)c;
    return d;
}
void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *a = d;
    const uint8_t *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
#endif

static uint32_t h_ms(void) { return js_ms(); }
static uint32_t h_ticks(void) { return 0; }    /* the chip's load is measured on the FM-1 only */
static void h_log(const char *s) { js_log(s); }
static void h_log_u32(const char *s, uint32_t v) { (void)v; js_log(s); }
static void h_fill(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static void h_text(int32_t x, int32_t y, int32_t w, uint32_t big, const char *s, uint16_t fg, uint32_t center)
{ (void)x; (void)y; (void)w; (void)big; (void)s; (void)fg; (void)center; }
static void h_cv_begin(int32_t w, int32_t h, uint16_t bg) { (void)w; (void)h; (void)bg; }
static void h_cv_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static void h_cv_line(int32_t a, int32_t b, int32_t c, int32_t d, uint16_t e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
static void h_cv_pixel(int32_t x, int32_t y, uint16_t c) { (void)x; (void)y; (void)c; }
static void h_cv_text(int32_t x, int32_t y, uint32_t big, const char *s, uint16_t fg) { (void)x; (void)y; (void)big; (void)s; (void)fg; }
static void h_cv_blit(int32_t x, int32_t y) { (void)x; (void)y; }
static void h_led(uint32_t id, uint32_t on) { js_led(id, on); }
static uint32_t rs = 0x2545F491u;
static uint32_t h_rand(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int h_load(void *p, uint32_t n) { return js_set_load(p, n); }
static void h_save(const void *p, uint32_t n) { js_set_save(p, n); }
static void h_midi_send(uint32_t st, uint32_t d1, uint32_t d2) { js_midi_out(st, d1, d2); }
static uint32_t h_master(void) { return 4096; }
static void h_blit(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *px) { js_blit(x, y, w, h, px); }
static int32_t h_text_w(uint32_t big, const char *s) { int32_t n = 0; while (s[n]) n++; return n * (big ? 16 : 8); }
static int h_bank_load(void *p, uint32_t n) { return js_bank_load(0, p, n) >= 0 ? 0 : -1; }
static int h_bank_save(const void *p, uint32_t n) { return js_bank_save(0, p, n); }
static uint32_t h_sense_keys(void) { return 0; }
static int h_key_sense(uint32_t k, hb_key_sense_t *o) { (void)k; (void)o; return -1; }
static void h_sense_set(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { (void)a; (void)b; (void)c; (void)d; }
static int h_bank_load_n(uint32_t idx, void *p, uint32_t n) { return js_bank_load(idx, p, n); }
static int h_bank_save_n(uint32_t idx, const void *p, uint32_t n) { return js_bank_save(idx, p, n); }
static uint32_t h_bank_free(void) { return 9; }
static int h_c1_run(void (*fn)(uint32_t), uint32_t arg) { (void)fn; (void)arg; return 0; }
static int h_c1_wait(void) { return 0; }

static hb_host_t host = {
    HB_ABI, sizeof(hb_host_t), h_ms, h_ticks, h_log, h_log_u32, h_fill, h_text,
    h_cv_begin, h_cv_rect, h_cv_line, h_cv_pixel, h_cv_text, h_cv_blit, h_led, h_rand, h_load, h_save,
    h_midi_send, h_master, h_blit, h_text_w, h_bank_load, h_bank_save, h_sense_keys, h_key_sense, h_sense_set,
    h_bank_load_n, h_bank_save_n, h_bank_free, h_c1_run, h_c1_wait, HB_BOARD_FM1, 0, 0, 0, 0, 0, 0};

static int32_t audio[2 * 1024];

EXPORT(sim_init) int sim_init(void) { return hb_module.init(&host); }
EXPORT(sim_audio) int32_t *sim_audio(void) { return audio; }
EXPORT(sim_render) void sim_render(uint32_t n)  /* n <= 1024 frames into sim_audio(), Q15 */
{
    uint32_t i;
    if (n > 1024u) n = 1024u;
    for (i = 0; i < 2u * n; i++) audio[i] = 0;
    hb_module.render(audio, n);
}
EXPORT(sim_event) void sim_event(uint32_t ev, int32_t arg) { hb_module.ui(ev, arg); }
EXPORT(sim_draw) void sim_draw(uint32_t full) { hb_module.draw(full); }
EXPORT(sim_midi) void sim_midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    if (hb_module.midi) hb_module.midi(st, d1, d2);
}
EXPORT(sim_release) void sim_release(void) { hb_module.release(); }
