/* One hit of each engine alone, every send at 0: is anything left on the sides or after the hit? */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdint.h>
#include "stampf.h"

const hb_host_t *H;
glob_t G;
pattern_t g_pat[NPAT];
pattern_t *seq_pat_for_dsp(void) { return &g_pat[0]; }

int main(void)
{
    uint32_t t, i, w;
    G.dly_fb = 60; G.dly_mix = 70; G.volume = 127; G.drive = 15; G.dly_div = 4; G.verb_time = 80; G.verb_mix = 70;
    dsp_dly_len = 8000;
    for (t = 0; t < NTYPE; t++) {
        float l[32], r[32];
        double side = 0, mid = 0, tail = 0, early = 0;
        part_default(&g_pat[0].part[0], t);
        g_pat[0].part[0].send = 0; g_pat[0].part[0].verb = 0;
        dsp_init();
        dsp_trigger(0, default_note(t), 110, 0);
        for (w = 0; w < 1378 * 2; w++) {          /* 2 s */
            for (i = 0; i < 32; i++) l[i] = r[i] = 0;
            if (w == 200 && t == T_ACID) dsp_gate_off(0);
            dsp_render(l, r, 32);
            for (i = 0; i < 32; i++) {
                double m = (l[i] + r[i]) * 0.5, s = (l[i] - r[i]) * 0.5;
                mid += m * m; side += s * s;
                if (w < 138) early += m * m; else if (w > 690) tail += m * m;
            }
        }
        printf("type %2u: side/mid %.1e   energy after 0.5 s vs first 0.1 s: %.1f dB\n", t, side / (mid + 1e-30),
               10 * log10((tail + 1e-30) / (early + 1e-30)));
    }
    return 0;
}
