/* The long run: an hour of STAMPF played by a random hand, every key, button, knob and MIDI message, saving and
 * loading, the CPU guard stepping in now and then; with the sanitizers, any wrong memory access stops it.
 * Checks that the sound never holds a NaN or infinity and never leaves -1..1.
 *   tests/soak [minutes] [seed] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "stampf.h"

int sim_init(void);
int32_t *sim_audio(void);
void sim_render(uint32_t n);
void sim_event(uint32_t ev, int32_t arg);
void sim_draw(uint32_t full);
void sim_midi(uint32_t st, uint32_t d1, uint32_t d2);
void dsp_render_real(float *l, float *r, uint32_t n);

static uint32_t t_ms;
static uint8_t banks[10][8176];
static int bank_len[10];
static uint8_t settings[256];
static int settings_n = -1;
static long bad, frames, sheds;
static float peak;

uint32_t js_ms(void) { return t_ms; }
void js_blit(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *px)
{
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > 240 || y + h > 240) { printf("blit out of the screen\n"); bad++; }
    (void)px;
}
void js_led(uint32_t id, uint32_t on) { (void)id; (void)on; }
void js_midi_out(uint32_t st, uint32_t d1, uint32_t d2) { (void)st; (void)d1; (void)d2; }
void js_log(const char *s) { (void)s; }
int js_bank_load(uint32_t idx, void *p, uint32_t n)
{
    if (idx >= 10 || !bank_len[idx]) return -1;
    if (n) memcpy(p, banks[idx], n < (uint32_t)bank_len[idx] ? n : (uint32_t)bank_len[idx]);
    return bank_len[idx];
}
int js_bank_save(uint32_t idx, const void *p, uint32_t n)
{
    if (idx >= 10 || n > 8176) return -1;
    memcpy(banks[idx], p, n);
    bank_len[idx] = (int)n;
    return 0;
}
int js_set_load(void *p, uint32_t n) { if (settings_n < 0 || n > sizeof settings) return -1; memcpy(p, settings, n); return 0; }
void js_set_save(const void *p, uint32_t n) { if (n <= sizeof settings) { memcpy(settings, p, n); settings_n = (int)n; } }

void dsp_render(float *l, float *r, uint32_t n)
{
    uint32_t i;
    dsp_render_real(l, r, n);
    for (i = 0; i < n; i++) {
        float a = l[i] < 0 ? -l[i] : l[i], b = r[i] < 0 ? -r[i] : r[i];
        if (!(a <= 32767.0f / 30000.0f) || !(b <= 32767.0f / 30000.0f)) {   /* Q15 full scale, as seq.c writes it */ if (bad < 10) printf("sample %g %g at %.1f s\n", l[i], r[i], frames / 44100.0); bad++; }
        if (a > peak) peak = a;
    }
    frames += n;
}

static uint32_t rs;
static uint32_t rnd(uint32_t n) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs % n; }

int main(int argc, char **argv)
{
    uint32_t minutes = argc > 1 ? (uint32_t)atoi(argv[1]) : 60u, ms, held = 0;
    int k;
    rs = argc > 2 ? (uint32_t)atoi(argv[2]) : 2463534242u;
    sim_init();
    for (t_ms = 0; t_ms < 2500; t_ms += 20) sim_draw(0);
    sim_event(HB_EV_BTN_DOWN | HB_BTN_PLAY, 0);
    for (ms = 0; ms < minutes * 60000u; ms += 5) {
        uint32_t a = rnd(1000);
        sim_render(220u + rnd(3));
        t_ms += 5;
        if (ms % 40u == 0u) sim_draw(rnd(50) == 0);
        if (a < 60) {                           /* a key: mostly the steps and parts, held a while */
            uint32_t key = rnd(27);
            sim_event(HB_EV_KEY_DOWN | key, 0);
            if (rnd(3)) sim_event(HB_EV_KEY_UP | key, 0);
            else held |= 1u << key;
        } else if (a < 75 && held) {            /* let go of a held one */
            for (k = 0; k < 27; k++) if (held >> k & 1u) { sim_event(HB_EV_KEY_UP | (uint32_t)k, 0); held &= ~(1u << k); break; }
        } else if (a < 130) {                   /* a knob */
            sim_event(HB_EV_ENC | rnd(8), (int32_t)rnd(9) - 4);
        } else if (a < 150) {                   /* a button: not SAVE twice too often, not PLAY off for long */
            uint32_t b = rnd(14);
            if (b == HB_BTN_SAVE && rnd(20)) b = HB_BTN_EDIT;
            sim_event(HB_EV_BTN_DOWN | b, 0);
            sim_event(HB_EV_BTN_UP | b, 0);
            if (b == HB_BTN_PLAY && rnd(4)) { sim_event(HB_EV_BTN_DOWN | HB_BTN_PLAY, 0); sim_event(HB_EV_BTN_UP | HB_BTN_PLAY, 0); }
        } else if (a < 160) {                   /* MIDI in: notes, CCs, clock now and then */
            uint32_t ch = rnd(16), m = rnd(5);
            if (m == 0) sim_midi(0x90 | ch, rnd(128), rnd(128));
            else if (m == 1) sim_midi(0x80 | ch, rnd(128), 0);
            else if (m == 2) sim_midi(0xB0 | ch, rnd(128), rnd(128));
            else if (m == 3) sim_midi(0xF8, 0, 0);
            else sim_midi(0xC0 | ch, rnd(128), 0);
        } else if (a < 163) {                   /* the CPU guard: as if the chip were behind */
            dsp_shed = (uint8_t)(1u + rnd(2));
            sheds++;
        } else if (a == 164) {                  /* SPEAKER on or off */
            G.spk = (uint8_t)rnd(2);
        } else if (a == 163 && rnd(20) == 0) {  /* switched off and on: the set comes back from the banks */
            sim_init();
            sim_event(HB_EV_BTN_DOWN | HB_BTN_PLAY, 0);
        }
        if (ms % 600000u == 0u && ms) { printf("%u min, peak %.3f, %ld bad\n", ms / 60000u, peak, bad); fflush(stdout); }
    }
    printf("%u minutes: %ld frames, peak %.3f, guard %ld times, %ld bad\n", minutes, frames, peak, sheds, bad);
    return bad ? 1 : 0;
}
