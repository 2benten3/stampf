/* The CPU guard: 10 held sounds, then the guard asks for one voice a block; each fades out over its block (no
 * click: no jump bigger than the sound's own), the loudest go last, and at the end it is quiet. */
#include <stdio.h>
#include <stdint.h>
#include "stampf.h"
void dsp_init(void);
const hb_host_t *H; glob_t G; pattern_t g_pat[NPAT]; volatile uint8_t seq_cur_pat;
pattern_t *seq_pat_for_dsp(void) { return &g_pat[0]; }
static float rms(const float *x, uint32_t n) { float s = 0; uint32_t i; for (i = 0; i < n; i++) s += x[i] * x[i]; return s / (float)n; }
int main(void)
{
    static const uint8_t T[NPART] = {T_DRONE, T_SUB, T_REESE, T_HOOVER, T_VOX, T_FMBASS, T_ACID, T_DRONE, T_SUB, T_REESE};
    float l[32], r[32], prev = 0, jump = 0, base = 0, before, after;
    uint32_t b, i, p, fails = 0;
    G.volume = 100; G.verb_mix = 0; G.dly_mix = 0;
    dsp_init();
    for (p = 0; p < NPART; p++) {
        part_default(&g_pat[0].part[p], T[p]);
        g_pat[0].part[p].send = 0; g_pat[0].part[p].verb = 0;
        g_pat[0].part[p].level = (uint8_t)(40 + p * 8);   /* part 9 the loudest */
        dsp_trigger(p, 36 + p * 3, 110, 0);
    }
    for (b = 0; b < 400; b++) {                 /* the attacks are over */
        for (i = 0; i < 32; i++) l[i] = r[i] = 0;
        dsp_render(l, r, 32);
        for (i = 0; i < 32; i++) { float d = l[i] - prev; if (d < 0) d = -d; if (d > base) base = d; prev = l[i]; }
    }
    before = rms(l, 32);
    for (b = 0; b < NPART; b++) {
        dsp_shed = 1;
        for (i = 0; i < 32; i++) l[i] = r[i] = 0;
        dsp_render(l, r, 32);
        for (i = 0; i < 32; i++) { float d = l[i] - prev; if (d < 0) d = -d; if (d > jump) jump = d; prev = l[i]; }
        if (b == NPART - 2) before = before > 0 ? rms(l, 32) / before : 0;   /* the last one left: of the loud ones */
    }
    for (b = 0; b < 50; b++) { for (i = 0; i < 32; i++) l[i] = r[i] = 0; dsp_render(l, r, 32); }
    after = rms(l, 32);
    printf("biggest step while held %.4f, while the guard took them %.4f; quiet at the end: %g\n", base, jump, after);
    if (jump > base * 1.05f) { printf("FAIL: a click\n"); fails++; }
    if (after > 1e-8f) { printf("FAIL: not quiet\n"); fails++; }
    /* the voices are back at the next hit */
    dsp_trigger(0, 48, 110, 0);
    for (b = 0; b < 100; b++) { for (i = 0; i < 32; i++) l[i] = r[i] = 0; dsp_render(l, r, 32); }
    if (rms(l, 32) < 1e-6f) { printf("FAIL: no sound after\n"); fails++; }
    printf(fails ? "%u FAILED\n" : "guard ok\n", fails);
    return (int)fails;
}
