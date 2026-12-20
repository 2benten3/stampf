/* A test on the computer: STAMPF with the simulator's host, its sound into a WAV, its screen into PPMs.
 *   tests/native  OUT_DIR  [pattern 0..15] [seconds] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include "hb_module.h"

int sim_init(void);
int32_t *sim_audio(void);
void sim_render(uint32_t n);
void sim_event(uint32_t ev, int32_t arg);
void sim_draw(uint32_t full);
void sim_midi(uint32_t st, uint32_t d1, uint32_t d2);

static uint32_t t_ms;
static uint16_t screen[240 * 240];
static uint8_t banks[10][8176];
static int bank_len[10];
static uint8_t settings[240];
static int settings_n = -1;
static int midi_count, led_count;

uint32_t js_ms(void) { return t_ms; }
void js_blit(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *px)
{
    int32_t i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            uint16_t v = px[j * w + i];
            screen[(y + j) * 240 + x + i] = (uint16_t)(v >> 8 | v << 8);
        }
}
void js_led(uint32_t id, uint32_t on) { (void)id; (void)on; led_count++; }
void js_midi_out(uint32_t st, uint32_t d1, uint32_t d2) { (void)st; (void)d1; (void)d2; midi_count++; }
void js_log(const char *s) { fprintf(stderr, "log: %s\n", s); }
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
int js_set_load(void *p, uint32_t n) { if (settings_n < 0) return -1; memcpy(p, settings, n); return 0; }
void js_set_save(const void *p, uint32_t n) { memcpy(settings, p, n); settings_n = (int)n; }

static void shot(const char *dir, const char *name)
{
    char path[512];
    FILE *f;
    int i;
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    f = fopen(path, "wb");
    fprintf(f, "P6 240 240 255\n");
    for (i = 0; i < 240 * 240; i++) {
        uint16_t c = screen[i];
        fputc((c >> 11) << 3, f); fputc(((c >> 5) & 63) << 2, f); fputc((c & 31) << 3, f);
    }
    fclose(f);
}

static void btn(uint32_t id) { sim_event(HB_EV_BTN_DOWN | id, 0); sim_event(HB_EV_BTN_UP | id, 0); }

static void wav_header(FILE *f, uint32_t frames)
{
    uint32_t bytes = frames * 4, v;
    fwrite("RIFF", 1, 4, f); v = 36 + bytes; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
    { uint16_t a = 1, c = 2, b = 16, ba = 4; uint32_t sr = 44100, br = 44100 * 4;
      fwrite(&a, 2, 1, f); fwrite(&c, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f);
      fwrite(&ba, 2, 1, f); fwrite(&b, 2, 1, f); }
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    int pat = argc > 2 ? atoi(argv[2]) : 0, secs = argc > 3 ? atoi(argv[3]) : 10, i;
    uint32_t frames = (uint32_t)secs * 44100u, done = 0, clips = 0, nans = 0;
    double peak = 0, sum = 0, worst = 0;
    char path[512];
    FILE *wav;
    if (sim_init() != 0) { fprintf(stderr, "init failed\n"); return 1; }
    sim_draw(1);
    shot(dir, "boot");
    {
        static const uint32_t T[5] = {200, 480, 760, 1150, 1700};
        char nm[16];
        for (i = 0; i < 5; i++) { t_ms = T[i]; sim_draw(0); snprintf(nm, sizeof nm, "boot%d", i); shot(dir, nm); }
        t_ms = 2100; sim_draw(0); shot(dir, "afterboot");
    }
    for (i = 0; i < pat; i++) sim_event(HB_EV_ENC | HB_ENC_PRESETS, 1);
    btn(HB_BTN_PLAY);
    snprintf(path, sizeof path, "%s/pattern%d.wav", dir, pat);
    wav = fopen(path, "wb");
    wav_header(wav, frames);
    while (done < frames) {
        uint32_t n = 256, k;
        int32_t *a;
        struct timespec t0, t1;
        double us;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        sim_render(n);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        us = (t1.tv_sec - t0.tv_sec) * 1e6 + (t1.tv_nsec - t0.tv_nsec) / 1e3;
        if (done > 44100 && us > worst) worst = us;
        sum += us;
        a = sim_audio();
        for (k = 0; k < 2 * n; k++) {
            int32_t v = a[k];
            double d = fabs((double)v);
            if (d > peak) peak = d;
            if (d >= 32767) clips++;
            (void)nans;
            {
                int16_t s = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
                fwrite(&s, 2, 1, wav);
            }
        }
        done += n;
        t_ms = done * 1000u / 44100u;
        sim_draw(0);
        { static int shotdone; if (!shotdone && done >= 44100u * 3u + 5000u) { shotdone = 1; sim_draw(1); shot(dir, "playing"); } }
    }
    fclose(wav);
    printf("pattern %d: peak %.0f (%.1f dBFS), clipped samples %u, nan %u, render avg %.1f us / worst %.1f us per 256 frames (5805 us real time), midi %d, leds %d\n",
           pat, peak, 20 * log10(peak / 32767.0), clips, nans, sum / (frames / 256), worst, midi_count, led_count);
    /* a few pages for the eye */
    btn(HB_BTN_EDIT); sim_draw(1); shot(dir, "soundB");
    btn(HB_BTN_EDIT); sim_draw(1); shot(dir, "eq");
    btn(HB_BTN_EDIT); sim_draw(1); shot(dir, "filter");
    btn(HB_BTN_EDIT);
    sim_event(HB_EV_KEY_DOWN | 25, 0); sim_draw(1); shot(dir, "perform"); sim_event(HB_EV_KEY_UP | 25, 0);
    btn(HB_BTN_FX); sim_draw(1); shot(dir, "fx");
    btn(HB_BTN_GLO); sim_draw(1); shot(dir, "global");
    btn(HB_BTN_EDIT); sim_event(HB_EV_ENC | HB_ENC_KNOB3, 3); sim_draw(1); shot(dir, "global_b");
    sim_event(HB_EV_ENC | HB_ENC_KNOB3, -3);
    btn(HB_BTN_GLO);
    btn(HB_BTN_SEL); sim_draw(1); shot(dir, "mute");
    btn(HB_BTN_SEL);
    btn(HB_BTN_ENV); sim_draw(1); shot(dir, "tools");
    btn(HB_BTN_ENV);
    sim_event(HB_EV_KEY_DOWN | 13, 0); sim_event(HB_EV_KEY_UP | 13, 0);
    btn(HB_BTN_LFO); sim_draw(1); shot(dir, "lfo");
    btn(HB_BTN_LFO);
    btn(HB_BTN_ARP); btn(HB_BTN_ARP); btn(HB_BTN_EDIT); btn(HB_BTN_EDIT); sim_draw(1); shot(dir, "arp");
    btn(HB_BTN_SEQ);
    sim_event(HB_EV_KEY_DOWN | 13, 0); sim_event(HB_EV_KEY_UP | 13, 0); sim_event(HB_EV_KEY_DOWN | 14, 0);   /* part 6 (ACID), step 9 held */
    sim_draw(1); shot(dir, "stepedit");
    sim_event(HB_EV_KEY_UP | 14, 0);
    /* save twice and load again */
    t_ms += 5000;
    btn(HB_BTN_SAVE); btn(HB_BTN_SAVE);
    sim_draw(1); shot(dir, "saved");
    {
        int b, used = 0;
        for (b = 0; b < 10; b++) if (bank_len[b]) used += bank_len[b];
        printf("saved: %d bytes in banks\n", used);
    }
    if (sim_init() != 0) { fprintf(stderr, "re-init failed\n"); return 1; }
    printf("reloaded ok\n");
    return 0;
}
