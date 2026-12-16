/* Each engine alone, one hit at its default sound: its level over time (RMS in 100 ms windows, dBFS). */
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include "stampf.h"

const hb_host_t *H;
glob_t G;
pattern_t g_pat[NPAT];
pattern_t *seq_pat_for_dsp(void) { return &g_pat[0]; }

int main(void)
{
    uint32_t t, w, i;
    G.dly_fb = 0; G.dly_mix = 0; G.volume = 127; G.drive = 0;
    for (t = 0; t < NTYPE; t++) {
        float l[32], r[32];
        double peak = 0;
        for (i = 0; i < NPART; i++) part_default(&g_pat[0].part[i], t);
        dsp_init();
        dsp_trigger(0, default_note(t), 110, 0);
        static const char *const NM[NTYPE] = {"KICK", "SNARE", "CLAP", "HAT", "PERC", "ACID", "STAB", "NOISE", "DRONE", "RUMBLE", "METAL", "VOX", "K909", "KGAB", "K808", "RIM", "COWBELL", "TOM", "SHAKER", "CYMBAL", "SUB", "REESE", "FMBASS", "ACIDSQ", "HOOVER", "MALLET", "ZAP", "BLEEP", "TABLA", "IMPACT", "WIND", "BITS"};
        printf("%-7s", NM[t]);
        for (w = 0; w < 20; w++) {              /* 2 s */
            double s = 0;
            uint32_t b;
            if (is_gated(t) && w == 2) dsp_gate_off(0);
            for (b = 0; b < 138; b++) {
                for (i = 0; i < 32; i++) l[i] = r[i] = 0;
                dsp_render(l, r, 32);
                for (i = 0; i < 32; i++) { s += l[i] * l[i]; if (fabs(l[i]) > peak) peak = fabs(l[i]); }
            }
            s = sqrt(s / (138 * 32));
            printf(" %4.0f", s > 1e-9 ? 20 * log10(s) : -180.0);
        }
        printf("   peak %.2f\n", peak);
    }
    return 0;
}
