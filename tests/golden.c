/* The sound, sample for sample: a long fixed run through every engine and every part of the mix, written as
 * floats, so a faster version of the code can be checked to sound the same.
 *   cc ... -Ddsp_render=dsp_render_real (dsp.c only), then: tests/golden OUT.f32
 * Two runs: the factory pattern P01 playing (40 s), then a stress run (128 s): all 10 parts with steps on
 * most 16ths, every engine in turn, filters, EQ, pan, drive, sends, every LFO target, the DJ filter, the master
 * drive and every PERFORM effect, all chosen by a fixed random sequence. */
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
void dsp_render_real(float *l, float *r, uint32_t n);

static uint32_t t_ms;
static FILE *out;
static double peak, sum2;
static long frames;

uint32_t js_ms(void) { return t_ms; }
void js_blit(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *px) { (void)x; (void)y; (void)w; (void)h; (void)px; }
void js_led(uint32_t id, uint32_t on) { (void)id; (void)on; }
void js_midi_out(uint32_t st, uint32_t d1, uint32_t d2) { (void)st; (void)d1; (void)d2; }
void js_log(const char *s) { (void)s; }
int js_bank_load(uint32_t idx, void *p, uint32_t n) { (void)idx; (void)p; (void)n; return -1; }
int js_bank_save(uint32_t idx, const void *p, uint32_t n) { (void)idx; (void)p; (void)n; return 0; }
int js_set_load(void *p, uint32_t n) { (void)p; (void)n; return -1; }
void js_set_save(const void *p, uint32_t n) { (void)p; (void)n; }

void dsp_render(float *l, float *r, uint32_t n)
{
    uint32_t i;
    dsp_render_real(l, r, n);
    for (i = 0; i < n; i++) {
        float a = l[i] < 0 ? -l[i] : l[i];
        if (a > peak) peak = a;
        sum2 += (double)l[i] * l[i];
        fwrite(&l[i], 4, 1, out);
        fwrite(&r[i], 4, 1, out);
    }
    frames += n;
}

static uint32_t rs = 12345u;
static uint32_t rnd(uint32_t n) { rs = rs * 1664525u + 1013904223u; return (rs >> 8) % n; }

static void play_ms(uint32_t ms)
{
    uint32_t k;
    for (k = 0; k < ms; k += 5) {               /* 5 ms blocks, as an odd size: 220 or 221 frames */
        sim_render(k % 20u == 0u ? 221u : 220u);
        t_ms += 5;
        if (k % 40u == 0u) sim_draw(0);
    }
}

int main(int argc, char **argv)
{
    uint32_t sec, p, s;
    if (argc < 2 || !(out = fopen(argv[1], "wb"))) return 1;
    sim_init();
    for (t_ms = 0; t_ms < 2500; t_ms += 20) sim_draw(0);   /* the boot animation */
    seq_set_pattern(0);
    seq_play(1);
    play_ms(40000);                             /* P01 as it comes */
    /* the stress run, on P02 */
    seq_play(0);
    play_ms(500);
    seq_set_pattern(1);
    g_pat[1].bars = 4;
    for (p = 0; p < NPART; p++)
        for (s = 0; s < 64; s++) {
            step_t *st = &g_pat[1].step[p][s];
            st->fl = rnd(4) ? ST_ON : 0u;
            if (rnd(8) == 0) st->fl |= ST_SLIDE;
            if (rnd(10) == 0) st->fl |= (uint8_t)((1u + rnd(3)) << 3);
            st->vel = (uint8_t)(40 + rnd(88));
            st->note = (uint8_t)(36 + rnd(36));
        }
    seq_play(1);
    for (sec = 0; sec < 128; sec++) {
        /* every 4 s each part takes the next engine: all 32 on every part over the run */
        if (sec % 4u == 0u)
            for (p = 0; p < NPART; p++) {
                part_t *pt = &g_pat[1].part[p];
                part_default(pt, (p * 3u + sec / 4u) % NTYPE);
            }
        for (p = 0; p < NPART; p++) {
            part_t *pt = &g_pat[1].part[p];
            if (rnd(3) == 0) pt->p[rnd(4)] = (uint8_t)rnd(128);
            if (rnd(4) == 0) { pt->flt_type = (uint8_t)rnd(4); pt->flt_cut = (uint8_t)rnd(128); pt->flt_res = (uint8_t)rnd(128); }
            if (rnd(4) == 0) { pt->eq_low = (uint8_t)rnd(128); pt->eq_mid = (uint8_t)rnd(128); pt->eq_freq = (uint8_t)rnd(128); pt->eq_high = (uint8_t)rnd(128); }
            if (rnd(5) == 0) pt->pan = (uint8_t)rnd(128);
            if (rnd(5) == 0) pt->drive = (uint8_t)rnd(128);
            if (rnd(5) == 0) { pt->send = (uint8_t)rnd(128); pt->verb = (uint8_t)rnd(128); }
            if (rnd(4) == 0) {
                pt->lfo_depth = (uint8_t)(rnd(3) ? rnd(128) : 0u);
                pt->lfo_dest = (uint8_t)rnd(LFO_DESTS); pt->lfo_rate = (uint8_t)rnd(LFO_RATES); pt->lfo_shape = (uint8_t)rnd(LFO_SHAPES);
            }
            pt->level = (uint8_t)(60 + rnd(50));
        }
        G.dly_fb = (uint8_t)rnd(128); G.dly_mix = (uint8_t)rnd(100); G.dly_div = (uint8_t)rnd(7);
        G.verb_time = (uint8_t)rnd(128); G.verb_mix = (uint8_t)rnd(100);
        G.drive = (uint8_t)(rnd(3) ? 0u : rnd(128));
        G.bpm = (uint8_t)(100 + rnd(120)); G.swing = (uint8_t)(50 + rnd(20));
        dsp_filter = (uint8_t)(rnd(3) ? 64u : rnd(128));
        /* PERFORM: half the seconds something is held */
        G.perf_mode = (uint8_t)rnd(PF_MODES); G.perf_rate = (uint8_t)rnd(PF_RATES);
        G.perf_amt = (uint8_t)rnd(128); G.perf_all = (uint8_t)rnd(2);
        ui_part = (uint8_t)rnd(NPART);
        if (rnd(2)) {
            sim_event(HB_EV_KEY_DOWN | 25, 0);
            play_ms(600);
            sim_event(HB_EV_KEY_UP | 25, 0);
            play_ms(400);
        } else {
            play_ms(1000);
        }
    }
    seq_play(0);
    play_ms(3000);                              /* the tails */
    fclose(out);
    printf("%ld frames, peak %.4f, rms %.5f\n", frames, peak, frames ? __builtin_sqrt(sum2 / (double)frames) : 0.0);
    return 0;
}
