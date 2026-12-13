/* SPDX-License-Identifier: GPL-3.0-only */
/* STAMPF's sound: eight engines (one voice a part) and the master effects, in single-precision floats
 * (the module's cflags give the FPU: -mcpu=r3 -mfprev1). Everything here runs in the audio interrupt.
 * No libm: the few functions needed are approximated below. */
#include "stampf.h"

#define INV_SR (1.0f / 44100.0f)
#define DLEN 24576                              /* delay line, frames a side: 0.56 s */

/* ------------------------------------------------------------------ math */
static inline float fexp2(float x)              /* 2^x, x in -60..60, ~1e-5 relative */
{
    union { float f; int32_t i; } u;
    int32_t i;
    float f, p;
    if (x < -60.0f) x = -60.0f;
    if (x > 60.0f) x = 60.0f;
    i = (int32_t)(x + 128.0f) - 128;            /* floor */
    f = x - (float)i;
    p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    u.f = p;
    u.i += (int32_t)((uint32_t)i << 23);
    return u.f;
}
static inline float fsin(float ph)              /* sin(2 pi ph), any ph */
{
    float t = ph - (float)(int32_t)ph, a, y;
    if (t < 0.0f) t += 1.0f;
    t -= 0.5f;
    a = t < 0.0f ? -t : t;
    y = 8.0f * t * (1.0f - 2.0f * a);
    y = y * (0.775f + 0.225f * (y < 0.0f ? -y : y));
    return -y;
}
static inline float sclip(float x)              /* a soft clip: ~x small, 1 at 3 */
{
    float x2;
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}
static inline float saw(float t, float inc)    /* a saw at phase t, its edge smoothed (polyBLEP) */
{
    float s = 2.0f * t - 1.0f, x;
    if (t < inc) { x = t / inc; s -= x + x - x * x - 1.0f; }
    else if (t > 1.0f - inc) { x = (t - 1.0f) / inc; s -= x * x + x + x + 1.0f; }
    return s;
}
static uint32_t rng = 0x1234567u;
static inline float noise(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return (float)(int32_t)rng * (1.0f / 2147483648.0f);
}
static inline float mtof(float n) { return 440.0f * fexp2((n - 69.0f) * (1.0f / 12.0f)); }
static inline float dmul(float sec)             /* the per-frame factor of a decay of time constant sec */
{
    float k = INV_SR / (sec < 0.0005f ? 0.0005f : sec);
    return 1.0f - k + 0.5f * k * k;
}
static inline float k01(uint32_t v) { return (float)v * (1.0f / 127.0f); }

/* the LFOs' offsets (seq.c sets them once a chunk): page A's knobs in 0..1 units, semitones, a level factor */
static float modk[NPART][4], modp[NPART], modl[NPART] = {1, 1, 1, 1, 1, 1, 1, 1};
void dsp_mod(uint32_t part, uint32_t dest, float v)
{
    uint32_t k;
    if (part >= NPART) return;
    for (k = 0; k < 4; k++) modk[part][k] = 0.0f;
    modp[part] = 0.0f;
    modl[part] = 1.0f;
    if (dest < 4u) modk[part][dest] = v;
    else if (dest == 4u) modp[part] = v;
    else if (dest == 5u) modl[part] = v;
}
static inline float pk(uint32_t part, const part_t *pt, uint32_t k)   /* knob k of page A, with its LFO */
{
    float x = k01(pt->p[k]) + modk[part][k];
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

/* ------------------------------------------------------------------ the state-variable filter (Simper's) */
typedef struct { float ic1, ic2, a1, a2, a3, k; } svf_t;
static void svf_set(svf_t *f, float fc, float k)
{
    float x, g;
    if (fc < 16.0f) fc = 16.0f;
    if (fc > 18000.0f) fc = 18000.0f;
    x = 3.14159265f * fc * INV_SR;
    g = x * (15.0f - x * x) / (15.0f - 6.0f * x * x);   /* tan(x) */
    f->k = k;
    f->a1 = 1.0f / (1.0f + g * (g + k));
    f->a2 = g * f->a1;
    f->a3 = g * f->a2;
}
/* one frame: lp, bp, hp */
#define SVF_RUN(f, v0, lp, bp, hp) do { \
        float v3_ = (v0) - (f)->ic2; \
        float v1_ = (f)->a1 * (f)->ic1 + (f)->a2 * v3_; \
        float v2_ = (f)->ic2 + (f)->a2 * (f)->ic1 + (f)->a3 * v3_; \
        (f)->ic1 = 2.0f * v1_ - (f)->ic1; \
        (f)->ic2 = 2.0f * v2_ - (f)->ic2; \
        (lp) = v2_; (bp) = v1_; (hp) = (v0) - (f)->k * v1_ - v2_; \
    } while (0)

/* ------------------------------------------------------------------ voices */
typedef struct {
    uint8_t active, type, gate, nv;
    float vel, acc;
    float amp, amul;                            /* the main level and its decay */
    float env2, e2mul;                          /* pitch / filter / tone envelope */
    float env3, e3mul;                          /* FM index / click */
    float ph[8], inc[8];
    float freq, pdepth, aux, aux2;
    float pitch, ptarget;                       /* ACID: semitones */
    uint32_t n, hold, spread;                   /* frames since the hit */
    svf_t f1, f2, f3;
    float lp1, att;                             /* att: the attack's rise a frame (DRONE, RUMBLE, VOX) */
} voice_t;

static voice_t V[NPART];
static float tmp[32];
volatile uint8_t dsp_filter = 64;
volatile uint32_t dsp_dly_len = 8000;

static const float HAT_F[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};
static const float METAL_RATIO[8] = {1.414f, 1.732f, 2.236f, 2.76f, 3.14f, 3.5f, 4.24f, 5.4f};
/* the VOX's vowels, dark to bright (U O A E I): three formants each, Hz */
static const float FORMANT[5][3] = {{300, 870, 2240}, {400, 800, 2600}, {730, 1090, 2440}, {530, 1840, 2480}, {270, 2290, 3010}};
static const int8_t CHORDS[8][4] = {            /* the STAB's chords, semitones over the note; 99: none */
    {0, 12, 99, 99}, {0, 7, 12, 99}, {0, 3, 7, 99}, {0, 3, 7, 10},
    {0, 4, 7, 99}, {0, 5, 7, 99}, {0, 3, 7, 14}, {0, 3, 6, 9}};

void dsp_init(void)
{
    uint32_t i;
    for (i = 0; i < NPART; i++) {
        V[i].active = 0;
        V[i].amp = 0.0f;
    }
}

void dsp_all_off(void)
{
    uint32_t i;
    for (i = 0; i < NPART; i++)
        V[i].gate = 0, V[i].amul = dmul(0.004f);
}

void dsp_gate_off(uint32_t part)
{
    if (part < NPART) V[part].gate = 0;
}

void dsp_choke(uint32_t part)
{
    if (part < NPART && V[part].active) V[part].amul = dmul(0.003f);
}

extern pattern_t *seq_pat_for_dsp(void);

void dsp_trigger(uint32_t part, uint32_t note, uint32_t vel, uint32_t legato)
{
    voice_t *v;
    const part_t *pt;
    float a, b, c, d, semi;
    uint32_t i, ty;
    if (part >= NPART || !vel) return;
    v = &V[part];
    pt = &seq_pat_for_dsp()->part[part];
    ty = pt->type;
    a = pk(part, pt, 0); b = pk(part, pt, 1); c = pk(part, pt, 2); d = pk(part, pt, 3);
    semi = (float)((int32_t)note - 60) + modp[part];
    v->vel = (float)vel * (1.0f / 127.0f);
    v->acc = vel >= 100u ? 1.0f : 0.0f;
    if (ty != v->type || !v->active) legato = 0;
    v->type = (uint8_t)ty;
    v->n = 0;
    switch (ty) {
    case T_KICK:
        v->freq = 36.0f * fexp2(a * 1.4f + semi * (1.0f / 12.0f));
        v->amp = 1.0f;
        v->amul = dmul(0.05f + b * b * 1.1f);
        v->hold = (uint32_t)(SR / 150);         /* ~7 ms at full level */
        v->env2 = 1.0f;
        v->e2mul = dmul(0.006f + c * 0.035f);
        v->pdepth = 1.5f + c * 7.0f;
        v->env3 = d;
        v->e3mul = dmul(0.0025f);
        v->ph[0] = 0.0f; v->ph[1] = 0.0f;
        v->inc[1] = 2800.0f * INV_SR;
        break;
    case T_SNARE:
        v->freq = 150.0f * fexp2(a * 1.3f + semi * (1.0f / 12.0f));
        v->inc[0] = v->freq * INV_SR;
        v->inc[1] = v->freq * 1.62f * INV_SR;
        v->ph[0] = 0.0f; v->ph[1] = 0.25f;
        v->env2 = 1.0f;                         /* the body */
        v->e2mul = dmul(0.025f + b * 0.12f);
        v->amp = 1.0f;                          /* the noise */
        v->amul = dmul(0.04f + b * b * 0.5f);
        v->pdepth = c;                          /* SNAP */
        svf_set(&v->f1, 900.0f * fexp2(d * 3.2f), 1.2f);
        break;
    case T_CLAP:
        v->spread = (uint32_t)((0.004f + c * 0.012f) * (float)SR);
        v->env2 = 1.0f;
        v->e2mul = dmul(0.0028f);
        v->amp = 0.0f;
        v->amul = dmul(0.06f + b * b * 0.7f);
        svf_set(&v->f1, 700.0f * fexp2(a * 2.2f + semi * (1.0f / 12.0f)), 1.3f - d * 0.95f);
        break;
    case T_HAT:
        for (i = 0; i < NPART; i++)             /* the hats choke one another */
            if (i != part && V[i].active && V[i].type == T_HAT) V[i].amul = dmul(0.004f);
        b = 0.5f + a * 1.3f;                    /* (b reused: the tuning) */
        b *= fexp2(semi * (1.0f / 12.0f));
        for (i = 0; i < 6; i++) v->inc[i] = HAT_F[i] * b * INV_SR;
        v->amp = 1.0f;
        v->amul = dmul((0.008f + pk(part, pt, 1) * pk(part, pt, 1) * 0.9f) * 2.0f);
        v->pdepth = c;                          /* METAL */
        svf_set(&v->f1, 2500.0f * fexp2(d * 2.3f), 1.1f);
        svf_set(&v->f2, 9000.0f, 1.4f);
        break;
    case T_PERC:
        v->freq = 65.0f * fexp2(a * 3.6f + semi * (1.0f / 12.0f));
        v->ph[0] = 0.0f; v->ph[1] = 0.0f;
        v->amp = 1.0f;
        v->amul = dmul(0.03f + b * b * 1.0f);
        v->env3 = c * c * 5.0f;
        v->e3mul = dmul(0.02f + b * 0.15f);
        v->env2 = 1.0f;
        v->e2mul = dmul(0.012f + d * 0.03f);
        v->pdepth = d * 2.5f;
        break;
    case T_ACID:
        v->ptarget = (float)note;             /* (the LFO's pitch is added once a block) */
        if (!legato) {
            v->pitch = v->ptarget;
            v->env2 = 1.0f;
            v->amp = v->active ? v->amp : 0.0f;
        }
        v->e2mul = dmul(v->acc > 0.0f ? 0.18f : 0.04f + d * d * 1.4f);
        v->gate = 1;
        if (!v->active) { v->ph[0] = 0.0f; v->lp1 = 0.0f; v->f1.ic1 = v->f1.ic2 = 0.0f; }
        break;
    case T_STAB:
        i = (uint32_t)(a * 7.99f);
        for (v->nv = 0; v->nv < 4 && CHORDS[i][v->nv] != 99; v->nv++) {
            float f = mtof((float)note + modp[part] + (float)CHORDS[i][v->nv] + ((v->nv & 1u) ? 0.05f : -0.04f));
            v->inc[2 * v->nv] = f * INV_SR;
            v->inc[2 * v->nv + 1] = f * 1.0f * INV_SR;
            v->ph[2 * v->nv] = 0.0f;
            v->ph[2 * v->nv + 1] = 0.0f;
        }
        v->amp = 0.0f;                          /* rises in 2 ms */
        v->aux = 1.0f;
        v->amul = dmul(0.05f + b * b * 1.5f);
        v->env3 = 1.0f;
        v->e3mul = dmul(0.04f + b * 0.4f);
        v->gate = 1;
        break;
    case T_NOISE:
        v->amp = 1.0f;
        v->amul = dmul(0.03f + d * d * 1.8f);
        v->env2 = 1.0f;
        v->e2mul = dmul(0.02f + d * d * 1.2f);
        v->pdepth = (c - 0.5f) * 14.0f;         /* SWEEP: octaves, down .. up */
        v->freq = 40.0f * fexp2(a * 8.6f + semi * (1.0f / 12.0f));
        v->f1.ic1 = v->f1.ic2 = 0.0f;
        break;
    case T_DRONE: {                             /* three saws and a sub, swelling, a slow filter */
        float det = b * 0.35f, n0 = (float)note + modp[part];
        v->inc[0] = mtof(n0 - det) * INV_SR;
        v->inc[1] = mtof(n0) * INV_SR;
        v->inc[2] = mtof(n0 + det * 1.07f) * INV_SR;
        v->inc[3] = mtof(n0 - 12.0f) * INV_SR;
        if (!v->active) { v->amp = 0.0f; v->ph[0] = 0.13f; v->ph[1] = 0.61f; v->ph[2] = 0.37f; v->f1.ic1 = v->f1.ic2 = 0.0f; }
        v->aux = 1.0f;
        v->att = INV_SR / (0.04f + d * 1.6f);
        v->amul = dmul(0.25f + d * d * 5.0f);
        break; }
    case T_RUMBLE:                              /* a low growl after the kick: a sine and noise in two tight low-passes */
        v->freq = 34.0f * fexp2(a * 1.4f + semi * (1.0f / 12.0f));
        v->inc[0] = v->freq * INV_SR;
        if (!v->active) { v->amp = 0.0f; v->f1.ic1 = v->f1.ic2 = v->f2.ic1 = v->f2.ic2 = 0.0f; }
        v->aux = 1.0f;
        v->att = INV_SR / 0.015f;
        v->amul = dmul(0.12f + b * b * 1.6f);
        v->env2 = 1.0f;
        v->e2mul = dmul(0.05f);
        v->pdepth = c;                          /* GRIT */
        v->aux2 = d;                            /* WOBBLE */
        svf_set(&v->f1, v->freq * 1.7f, 0.32f);
        svf_set(&v->f2, v->freq * 3.2f, 0.9f);
        break;
    case T_METAL:                               /* an inharmonic FM ring: anvil, gong, ritual bell */
        v->freq = 90.0f * fexp2(a * 4.2f + semi * (1.0f / 12.0f));
        v->inc[0] = v->freq * INV_SR;
        v->inc[1] = v->freq * METAL_RATIO[(uint32_t)(c * 7.99f)] * INV_SR;
        v->inc[2] = v->freq * 2.76f * INV_SR;
        v->ph[0] = v->ph[1] = v->ph[2] = 0.0f;
        v->amp = 1.0f;
        v->amul = dmul(0.08f + b * b * 3.2f);
        v->env2 = 1.0f;
        v->e2mul = dmul(0.03f + b * 0.4f);
        v->env3 = 0.3f + d * 5.0f;
        v->e3mul = dmul(0.04f + b * 0.6f);
        break;
    case T_VOX:                                 /* a dark choir: two saws through three vowel formants */
        v->freq = mtof((float)note + modp[part]);
        v->pdepth = c;                          /* DETUNE */
        if (!v->active) { v->amp = 0.0f; v->f1.ic1 = v->f1.ic2 = v->f2.ic1 = v->f2.ic2 = v->f3.ic1 = v->f3.ic2 = 0.0f; }
        v->aux = 1.0f;
        v->att = INV_SR / 0.14f;
        v->amul = dmul(0.2f + b * b * 3.5f);
        break;
    }
    v->active = 1;
}

/* ---- the engines, n <= 32 frames into tmp */
static void r_kick(voice_t *v, uint32_t n)
{
    uint32_t i;
    float f0 = v->freq * INV_SR, s, c;
    for (i = 0; i < n; i++) {
        float inc = f0 * (1.0f + v->env2 * v->pdepth);
        v->env2 *= v->e2mul;
        v->ph[0] += inc;
        if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        s = fsin(v->ph[0]) * v->amp;
        if (v->n > v->hold) v->amp *= v->amul;
        v->n++;
        c = 0.0f;
        if (v->env3 > 0.0005f) {
            v->ph[1] += v->inc[1];
            c = (noise() * 0.5f + fsin(v->ph[1]) * 0.5f) * v->env3;
            v->env3 *= v->e3mul;
        }
        tmp[i] = (s + c) * v->vel;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_snare(voice_t *v, uint32_t n)
{
    uint32_t i;
    float lp, bp, hp, body = 1.0f - v->pdepth * 0.55f, snap = 0.25f + v->pdepth * 1.1f;
    for (i = 0; i < n; i++) {
        float t;
        v->ph[0] += v->inc[0]; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += v->inc[1]; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        t = (fsin(v->ph[0]) + 0.6f * fsin(v->ph[1])) * v->env2 * body;
        v->env2 *= v->e2mul;
        SVF_RUN(&v->f1, noise(), lp, bp, hp);
        (void)lp; (void)bp;
        t += hp * v->amp * snap;
        v->amp *= v->amul;
        tmp[i] = t * v->vel;
    }
    if (v->amp < 0.00005f && v->env2 < 0.00005f) v->active = 0;
}

static void r_clap(voice_t *v, uint32_t n)
{
    uint32_t i, sp = v->spread ? v->spread : 1u;
    float lp, bp, hp;
    for (i = 0; i < n; i++) {
        if (v->n < 3u * sp && v->n % sp == 0u) v->env2 = 1.0f;
        if (v->n == 3u * sp) v->amp = 0.9f;
        v->n++;
        SVF_RUN(&v->f1, noise(), lp, bp, hp);
        (void)lp; (void)hp;
        tmp[i] = bp * (v->env2 + v->amp) * 2.2f * v->vel;
        v->env2 *= v->e2mul;
        v->amp *= v->amul;
    }
    if (v->n > 3u * sp && v->amp < 0.00005f) v->active = 0;
}

static void r_hat(voice_t *v, uint32_t n)
{
    uint32_t i, k;
    float lp, bp, hp, m = v->pdepth, x;
    for (i = 0; i < n; i++) {
        float metal = 0.0f;
        for (k = 0; k < 6; k++) {
            v->ph[k] += v->inc[k];
            if (v->ph[k] >= 1.0f) v->ph[k] -= 1.0f;
            metal += v->ph[k] < 0.5f ? 1.0f : -1.0f;
        }
        x = metal * (1.0f / 6.0f) * m + noise() * (1.0f - m * 0.7f);
        SVF_RUN(&v->f2, x, lp, bp, hp);
        x = bp + hp * 0.5f;
        SVF_RUN(&v->f1, x, lp, bp, hp);
        (void)lp; (void)bp;
        tmp[i] = hp * v->amp * v->amp * 1.4f * v->vel;
        v->amp *= v->amul;
    }
    if (v->amp < 0.004f) v->active = 0;
}

static void r_perc(voice_t *v, uint32_t n)
{
    uint32_t i;
    float f0 = v->freq * INV_SR;
    for (i = 0; i < n; i++) {
        float inc = f0 * (1.0f + v->env2 * v->pdepth);
        v->env2 *= v->e2mul;
        v->ph[0] += inc;        if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += inc * 1.47f; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        tmp[i] = fsin(v->ph[0] + v->env3 * fsin(v->ph[1]) * 0.25f) * v->amp * v->vel;
        v->env3 *= v->e3mul;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_acid(voice_t *v, const part_t *pt, uint32_t n)
{
    uint32_t i;
    uint32_t part = (uint32_t)(v - V);
    float cut = pk(part, pt, 0), res = pk(part, pt, 1), mod = pk(part, pt, 2), inc, fc, lp, bp, hp, g;
    float att = dmul(0.0015f), rel = dmul(0.006f);
    /* the glide, once a block */
    v->pitch += (v->ptarget - v->pitch) * 0.12f;
    inc = mtof(v->pitch + modp[part]) * INV_SR;
    fc = 30.0f * fexp2(cut * 7.4f + v->env2 * mod * (4.8f + v->acc * 1.6f) + v->acc * 0.3f);
    if (fc > 13000.0f) fc = 13000.0f;
    svf_set(&v->f1, fc, 2.0f - res * 1.93f);
    g = 1.0f + v->acc * 0.45f;
    for (i = 0; i < n; i++) {
        float t = v->ph[0], s, x;
        v->ph[0] += inc;
        if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        s = 2.0f * t - 1.0f;                    /* a saw, its edge smoothed (polyBLEP) */
        if (t < inc) { x = t / inc; s -= x + x - x * x - 1.0f; }
        else if (t > 1.0f - inc) { x = (t - 1.0f) / inc; s -= x * x + x + x + 1.0f; }
        v->lp1 += (s - v->lp1) * 0.6f;          /* a gentle pole before the filter: 18 dB in all */
        SVF_RUN(&v->f1, v->lp1 * 0.7f, lp, bp, hp);
        (void)bp; (void)hp;
        if (v->gate) v->amp = 1.0f - (1.0f - v->amp) * att;
        else v->amp *= rel;
        tmp[i] = sclip(lp * 1.1f) * v->amp * g * (0.55f + 0.45f * v->vel);
    }
    v->env2 *= fexp2(-(1.0f - v->e2mul) * (float)n * 1.4427f);   /* the filter's decay, per block */
    if (!v->gate && v->amp < 0.0001f) v->active = 0;
}

static void r_stab(voice_t *v, const part_t *pt, uint32_t n)
{
    uint32_t i, k;
    uint32_t part = (uint32_t)(v - V);
    float fm = pk(part, pt, 2) * 2.2f, lp, bp, hp, norm = v->nv ? 1.1f / (float)v->nv : 1.0f;
    svf_set(&v->f1, 180.0f * fexp2(pk(part, pt, 3) * 6.2f + v->env3 * pk(part, pt, 2) * 1.5f), 1.1f);
    for (i = 0; i < n; i++) {
        float s = 0.0f, idx = v->env3 * fm;
        for (k = 0; k < v->nv; k++) {
            float *pc = &v->ph[2 * k], *pm = &v->ph[2 * k + 1];
            *pc += v->inc[2 * k];     if (*pc >= 1.0f) *pc -= 1.0f;
            *pm += v->inc[2 * k + 1]; if (*pm >= 1.0f) *pm -= 1.0f;
            s += fsin(*pc + idx * fsin(*pm));
        }
        SVF_RUN(&v->f1, s * norm, lp, bp, hp);
        (void)bp; (void)hp;
        if (v->aux > 0.5f) {                    /* the attack: 2 ms */
            v->amp += 0.012f;
            if (v->amp >= 1.0f) { v->amp = 1.0f; v->aux = 0.0f; }
        } else {
            v->amp *= v->amul;
        }
        v->env3 *= v->e3mul;
        tmp[i] = lp * v->amp * v->vel;
    }
    if (v->aux < 0.5f && v->amp < 0.00005f) v->active = 0;
}

static void r_noise(voice_t *v, const part_t *pt, uint32_t n)
{
    uint32_t i;
    uint32_t part = (uint32_t)(v - V);
    float lp, bp, hp, res = pk(part, pt, 1);
    svf_set(&v->f1, v->freq * fexp2(v->env2 * v->pdepth + (pk(part, pt, 0) - k01(pt->p[0])) * 8.6f), 2.0f - res * 1.9f);
    for (i = 0; i < n; i++) {
        SVF_RUN(&v->f1, noise() * 0.8f, lp, bp, hp);
        (void)bp; (void)hp;
        tmp[i] = sclip(lp) * v->amp * v->vel;
        v->amp *= v->amul;
    }
    v->env2 *= fexp2(-(1.0f - v->e2mul) * (float)n * 1.4427f);
    if (v->amp < 0.00005f) v->active = 0;
}

static inline void swell(voice_t *v)          /* the attack, then the decay */
{
    if (v->aux > 0.5f) {
        v->amp += v->att;
        if (v->amp >= 1.0f) { v->amp = 1.0f; v->aux = 0.0f; }
    } else v->amp *= v->amul;
}

static void r_drone(voice_t *v, const part_t *pt, uint32_t n)
{
    uint32_t i, k, part = (uint32_t)(v - V);
    float tone = pk(part, pt, 0), motion = pk(part, pt, 2), lp, bp, hp, m;
    v->ph[5] += (float)n * (0.05f + motion * 0.35f) * INV_SR;   /* the filter's own slow drift */
    if (v->ph[5] >= 1.0f) v->ph[5] -= 1.0f;
    m = fsin(v->ph[5]);
    svf_set(&v->f1, 70.0f * fexp2(tone * 6.5f + m * motion * 1.6f), 1.25f - motion * 0.45f);
    for (i = 0; i < n; i++) {
        float x = 0.0f;
        for (k = 0; k < 3; k++) {
            float t = v->ph[k];
            v->ph[k] += v->inc[k];
            if (v->ph[k] >= 1.0f) v->ph[k] -= 1.0f;
            x += saw(t, v->inc[k]);
        }
        v->ph[3] += v->inc[3];
        if (v->ph[3] >= 1.0f) v->ph[3] -= 1.0f;
        x = x * 0.3f + fsin(v->ph[3]) * 0.45f;
        SVF_RUN(&v->f1, x, lp, bp, hp);
        (void)bp; (void)hp;
        swell(v);
        tmp[i] = lp * v->amp * 1.4f * (0.6f + 0.4f * v->vel);
    }
    if (v->aux < 0.5f && v->amp < 0.00005f) v->active = 0;
}

static void r_rumble(voice_t *v, uint32_t n)
{
    uint32_t i;
    float lp, bp, hp, y, grit = v->pdepth, wob;
    v->ph[1] += (float)n * 3.2f * INV_SR;
    if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
    wob = 1.0f + fsin(v->ph[1]) * v->aux2 * 0.08f;
    for (i = 0; i < n; i++) {
        float x;
        v->ph[0] += v->inc[0] * wob;
        if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        x = fsin(v->ph[0]) * 0.5f + noise() * (0.2f + grit * 0.8f) * (0.4f + v->env2);
        v->env2 *= v->e2mul;
        SVF_RUN(&v->f1, x, lp, bp, hp);
        y = lp;
        SVF_RUN(&v->f2, y, lp, bp, hp);
        (void)bp; (void)hp;
        swell(v);
        tmp[i] = sclip(lp * (1.2f + grit * 2.5f)) * v->amp * 0.85f * v->vel;
    }
    if (v->aux < 0.5f && v->amp < 0.00005f) v->active = 0;
}

static void r_metal(voice_t *v, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        float s;
        v->ph[0] += v->inc[0]; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += v->inc[1]; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        v->ph[2] += v->inc[2]; if (v->ph[2] >= 1.0f) v->ph[2] -= 1.0f;
        s = fsin(v->ph[0] + v->env3 * 0.2f * fsin(v->ph[1])) + 0.4f * fsin(v->ph[2]) * v->env2;
        v->env3 *= v->e3mul;
        v->env2 *= v->e2mul;
        tmp[i] = s * v->amp * 0.6f * v->vel;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_vox(voice_t *v, const part_t *pt, uint32_t n)
{
    uint32_t i, part = (uint32_t)(v - V), j;
    float vow = pk(part, pt, 0) * 3.999f, t, sh = fexp2((pk(part, pt, 3) - 0.5f) * 0.8f), f[3], vib, i0, i1;
    float lp, bp, hp, b1, b2, b3;
    j = (uint32_t)vow;
    t = vow - (float)j;
    for (i = 0; i < 3; i++) f[i] = (FORMANT[j][i] + (FORMANT[j + 1u][i] - FORMANT[j][i]) * t) * sh;
    svf_set(&v->f1, f[0], 0.14f);
    svf_set(&v->f2, f[1], 0.12f);
    svf_set(&v->f3, f[2], 0.11f);
    v->ph[5] += (float)n * 4.8f * INV_SR;       /* a slow vibrato */
    if (v->ph[5] >= 1.0f) v->ph[5] -= 1.0f;
    vib = fexp2(fsin(v->ph[5]) * 0.012f);
    i0 = v->freq * vib * fexp2(-v->pdepth * 0.025f) * INV_SR;
    i1 = v->freq * vib * fexp2(v->pdepth * 0.025f) * INV_SR;
    for (i = 0; i < n; i++) {
        float x, ta = v->ph[0], tb = v->ph[1];
        v->ph[0] += i0; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += i1; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        x = (saw(ta, i0) + saw(tb, i1)) * 0.5f + noise() * 0.04f;
        SVF_RUN(&v->f1, x, lp, b1, hp);
        SVF_RUN(&v->f2, x, lp, b2, hp);
        SVF_RUN(&v->f3, x, lp, b3, hp);
        (void)lp; (void)hp; (void)bp;
        swell(v);
        tmp[i] = (b1 * 0.14f + b2 * 0.09f + b3 * 0.045f) * 4.0f * v->amp * (0.6f + 0.4f * v->vel);
    }
    if (v->aux < 0.5f && v->amp < 0.00005f) v->active = 0;
}

/* ------------------------------------------------------------------ the reverb: SPACE, dark and wide, at half rate
 * (Freeverb's combs and all-passes, four and two a side, run at 22 kHz: twice their length, half the cost) */
static float rv_c0[1116], rv_c1[1188], rv_c2[1277], rv_c3[1356];
static float rv_a0[556], rv_a1[441], rv_a2[579], rv_a3[464];
static float *const RV_C[4] = {rv_c0, rv_c1, rv_c2, rv_c3};
static float *const RV_A[4] = {rv_a0, rv_a1, rv_a2, rv_a3};
static const uint16_t RV_CL[4] = {1116, 1188, 1277, 1356}, RV_AL[4] = {556, 441, 579, 464};
static uint16_t rv_ci[4], rv_ai[4];
static float rv_st[4], rv_in, rv_l, rv_r, rv_ol, rv_or;
static uint32_t rv_odd;

static void reverb_frame(float in, float fb)
{
    uint32_t k;
    float sum = 0.0f, l, r;
    for (k = 0; k < 4; k++) {
        float *b = RV_C[k], y = b[rv_ci[k]];
        rv_st[k] = y * 0.42f + rv_st[k] * 0.58f; /* dark: the highs die first */
        b[rv_ci[k]] = in + rv_st[k] * fb;
        if (++rv_ci[k] >= RV_CL[k]) rv_ci[k] = 0;
        sum += y;
    }
    l = r = sum * 0.25f;
    for (k = 0; k < 4; k++) {                   /* two all-passes a side: the sides differ */
        float *b = RV_A[k], y = b[rv_ai[k]], x = k < 2u ? l : r, o = y - x;
        b[rv_ai[k]] = x + y * 0.5f;
        if (++rv_ai[k] >= RV_AL[k]) rv_ai[k] = 0;
        if (k < 2u) l = o; else r = o;
    }
    rv_l = l; rv_r = r;
}

/* ------------------------------------------------------------------ master: delay, DJ filter, drive */
static int16_t dl_l[DLEN], dl_r[DLEN];
static uint32_t dl_w;
static float dl_dl, dl_dr, dl_len_s = 8000.0f;
static svf_t djl, djr;
static uint8_t dj_last = 255;
static float send_buf[32], verb_buf[32];

static inline int16_t to16(float x)
{
    x *= 32767.0f;
    if (x > 32767.0f) x = 32767.0f;
    if (x < -32767.0f) x = -32767.0f;
    return (int16_t)x;
}

void dsp_render(float *l, float *r, uint32_t n)
{
    const pattern_t *pat = seq_pat_for_dsp();
    uint32_t p, i;
    float fb = k01(G.dly_fb) * 0.92f, mix = k01(G.dly_mix), md = k01(G.drive);
    float target, dj, lp, bp, hp;
    for (i = 0; i < n; i++) send_buf[i] = verb_buf[i] = 0.0f;
    for (p = 0; p < NPART; p++) {
        voice_t *v = &V[p];
        const part_t *pt = &pat->part[p];
        float lv, dr, sd, mk, vs;
        if (!v->active) continue;
        switch (v->type) {
        case T_KICK:  r_kick(v, n); break;
        case T_SNARE: r_snare(v, n); break;
        case T_CLAP:  r_clap(v, n); break;
        case T_HAT:   r_hat(v, n); break;
        case T_PERC:  r_perc(v, n); break;
        case T_ACID:  r_acid(v, pt, n); break;
        case T_STAB:  r_stab(v, pt, n); break;
        case T_DRONE: r_drone(v, pt, n); break;
        case T_RUMBLE: r_rumble(v, n); break;
        case T_METAL: r_metal(v, n); break;
        case T_VOX:   r_vox(v, pt, n); break;
        default:      r_noise(v, pt, n); break;
        }
        lv = k01(pt->level); lv *= lv * modl[p];
        dr = k01(pt->drive);
        sd = k01(pt->send); sd *= sd;
        vs = k01(pt->verb); vs *= vs;
        mk = 1.0f / sclip(1.0f + dr * 9.0f);     /* a full-scale hit stays full scale: drive adds weight, not level */
        for (i = 0; i < n; i++) {
            float x = tmp[i];
            if (dr > 0.01f) x = sclip(x * (1.0f + dr * 9.0f)) * mk;
            x *= lv;
            l[i] += x;
            r[i] += x;
            send_buf[i] += x * sd;
            verb_buf[i] += x * vs;
        }
    }
    /* the ping-pong delay: the send goes left, each repeat to the other side, darker each time */
    target = (float)dsp_dly_len;
    if (target > (float)(DLEN - 2)) target = (float)(DLEN - 2);
    if (target < 64.0f) target = 64.0f;
    for (i = 0; i < n; i++) {
        float rd, fr, ol, orr;
        uint32_t ri, ri2;
        dl_len_s += (target - dl_len_s) * 0.0005f;   /* a time change glides, as a tape's */
        rd = (float)dl_w - dl_len_s;
        if (rd < 0.0f) rd += (float)DLEN;
        ri = (uint32_t)rd;
        fr = rd - (float)ri;
        ri2 = ri + 1u >= DLEN ? 0u : ri + 1u;
        ol = ((float)dl_l[ri] * (1.0f - fr) + (float)dl_l[ri2] * fr) * (1.0f / 32767.0f);
        orr = ((float)dl_r[ri] * (1.0f - fr) + (float)dl_r[ri2] * fr) * (1.0f / 32767.0f);
        dl_dl += (ol - dl_dl) * 0.45f;
        dl_dr += (orr - dl_dr) * 0.45f;
        dl_l[dl_w] = to16(sclip(send_buf[i] + dl_dr * fb));
        dl_r[dl_w] = to16(dl_dl * fb);
        if (++dl_w >= DLEN) dl_w = 0;
        l[i] += ol * mix;
        r[i] += orr * mix;
    }
    /* the reverb, every other frame; in between its output glides */
    {
        float rfb = 0.72f + k01(G.verb_time) * 0.24f, rmix = k01(G.verb_mix) * 1.4f;
        for (i = 0; i < n; i++) {
            rv_in += verb_buf[i];
            if (rv_odd ^= 1u) { reverb_frame(rv_in * 0.09f, rfb); rv_in = 0.0f; }
            rv_ol += (rv_l - rv_ol) * 0.5f;
            rv_or += (rv_r - rv_or) * 0.5f;
            l[i] += rv_ol * rmix;
            r[i] += rv_or * rmix;
        }
    }
    /* the DJ filter: below 64 a low-pass closing, above a high-pass opening */
    dj = (float)dsp_filter;
    if (dsp_filter != dj_last) {
        dj_last = dsp_filter;
        if (dj < 62.0f) {
            float f = 19000.0f * fexp2(-(62.0f - dj) * (8.5f / 62.0f));
            svf_set(&djl, f, 0.9f); svf_set(&djr, f, 0.9f);
        } else if (dj > 66.0f) {
            float f = 25.0f * fexp2((dj - 66.0f) * (9.0f / 61.0f));
            svf_set(&djl, f, 0.9f); svf_set(&djr, f, 0.9f);
        }
    }
    if (dj < 62.0f) {
        for (i = 0; i < n; i++) {
            SVF_RUN(&djl, l[i], lp, bp, hp); l[i] = lp;
            SVF_RUN(&djr, r[i], lp, bp, hp); r[i] = lp;
        }
    } else if (dj > 66.0f) {
        for (i = 0; i < n; i++) {
            SVF_RUN(&djl, l[i], lp, bp, hp); l[i] = hp;
            SVF_RUN(&djr, r[i], lp, bp, hp); r[i] = hp;
        }
    }
    (void)bp;
    /* the master: drive, then a soft ceiling */
    {
        float g = 0.55f * (1.0f + md * 4.0f), mg = 1.0f / (1.0f + md * 1.2f);
        float vol = k01(G.volume);
        vol *= vol;
        for (i = 0; i < n; i++) {
            l[i] = sclip(l[i] * g) * mg * vol;
            r[i] = sclip(r[i] * g) * mg * vol;
        }
    }
}
