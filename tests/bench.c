/* The cost of each engine alone and of all eight at once, on this computer: ns a frame.
 * (The FM-1's chip is some 30-50 times slower than a desktop core: see the README.) */
#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include "stampf.h"

void dsp_init(void);
pattern_t *seq_pat_for_dsp(void);
const hb_host_t *H;
glob_t G;
pattern_t g_pat[NPAT];
volatile uint8_t seq_cur_pat;
pattern_t *seq_pat_for_dsp(void) { return &g_pat[0]; }


static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e9 + t.tv_nsec; }

static double run(uint32_t mask)
{
    float l[32], r[32];
    uint32_t b, i, p;
    double t0, best = 1e30;
    int rep;
    for (rep = 0; rep < 5; rep++) {
        dsp_init();
        for (p = 0; p < NPART; p++) if (mask >> p & 1u) dsp_trigger(p, p == 5 ? 45 : 60, 120, 0);
        t0 = now();
        for (b = 0; b < 1378; b++) {                /* 1 s */
            for (i = 0; i < 32; i++) l[i] = r[i] = 0;
            if ((b & 63u) == 0) for (p = 0; p < NPART; p++) if (mask >> p & 1u) dsp_trigger(p, 50, 120, 0);
            dsp_render(l, r, 32);
        }
        t0 = (now() - t0) / 44100.0;
        if (t0 < best) best = t0;
    }
    return best;
}

int main(void)
{
    static const uint8_t T[NPART] = {T_KICK, T_SNARE, T_CLAP, T_HAT, T_PERC, T_ACID, T_STAB, T_NOISE, T_RUMBLE, T_RIM};
    uint32_t p;
    G.dly_fb = 60; G.dly_mix = 70; G.volume = 112; G.drive = 20;
    for (p = 0; p < NPART; p++) {
        g_pat[0].part[p].type = T[p];
        g_pat[0].part[p].p[0] = g_pat[0].part[p].p[1] = g_pat[0].part[p].p[2] = g_pat[0].part[p].p[3] = 100;
        part_default(&g_pat[0].part[p], T[p]);
        g_pat[0].part[p].p[0] = g_pat[0].part[p].p[1] = g_pat[0].part[p].p[2] = g_pat[0].part[p].p[3] = 100;
        g_pat[0].part[p].level = 100; g_pat[0].part[p].drive = 40; g_pat[0].part[p].send = 50;
    }
    printf("master only: %.1f ns/frame\n", run(0));
    G.spk = 1;
    printf("master with SPEAKER on: %.1f ns/frame\n", run(0));
    G.spk = 0;
    {
        double cost[NTYPE], m = run(0);
        uint32_t t, k, order[NTYPE];
        for (t = 0; t < NTYPE; t++) {
            g_pat[0].part[0].type = (uint8_t)t;
            cost[t] = run(1u) - m;
            order[t] = t;
            printf("type %2u: %.1f ns/frame\n", t, cost[t]);
        }
        for (t = 0; t < NTYPE; t++) for (k = t + 1; k < NTYPE; k++) if (cost[order[k]] > cost[order[t]]) { uint32_t x = order[t]; order[t] = order[k]; order[k] = x; }
        for (p = 0; p < NPART; p++) g_pat[0].part[p].type = (uint8_t)order[p];
        printf("the 10 heaviest at once: %.1f ns/frame (real time: 22676 ns/frame)\n", run(0x3FF));
        for (p = 0; p < NPART; p++) {
            g_pat[0].part[p].flt_type = 1; g_pat[0].part[p].flt_cut = 90;
            g_pat[0].part[p].eq_low = 80; g_pat[0].part[p].eq_high = 50;
        }
        printf("... each with its filter and EQ on: %.1f ns/frame\n", run(0x3FF));
    }
    (void)T;
    return 0;
}
