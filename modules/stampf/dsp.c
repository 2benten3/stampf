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
    a = __builtin_fabsf(t);                     /* (fabs: the same bits as t < 0 ? -t : t, without a branch) */
    y = 8.0f * t * (1.0f - 2.0f * a);
    y = y * (0.775f + 0.225f * __builtin_fabsf(y));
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
/* tiny numbers to zero: as a sound dies away its states shrink towards 1e-38 and below ("denormals"), where
 * many chips do each sum many times slower; anything under 1e-20 (-400 dB) is silence anyway */
static inline float dnz(float x) { return __builtin_fabsf(x) < 1e-20f ? 0.0f : x; }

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

/* the LFOs' offsets (seq.c sets them once a chunk): page A's knobs in 0..1 units, semitones, a level factor,
 * the part filter's cutoff in octaves, the pan */
static float modk[NPART][4], modp[NPART], modl[NPART], modc[NPART], modpan[NPART];
void dsp_mod(uint32_t part, uint32_t dest, float v)
{
    uint32_t k;
    if (part >= NPART) return;
    for (k = 0; k < 4; k++) modk[part][k] = 0.0f;
    modp[part] = 0.0f;
    modl[part] = 1.0f;
    modc[part] = 0.0f;
    modpan[part] = 0.0f;
    if (dest < 4u) modk[part][dest] = v;
    else if (dest == 4u) modp[part] = v;
    else if (dest == 5u) modl[part] = v;
    else if (dest == 6u) modc[part] = v;
    else if (dest == 7u) modpan[part] = v;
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
static inline void svf_dnz(svf_t *f) { f->ic1 = dnz(f->ic1); f->ic2 = dnz(f->ic2); }   /* (see dnz) */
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
    uint8_t active, type, gate, nv, fade;      /* fade: the CPU guard takes it out over the next block */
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
    float pm, modp0;                            /* the LFO's pitch since the hit, as a factor, once a block */
    float z1, z2, sh;                           /* spare states: one-poles, a held sample */
    uint32_t shc;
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
        V[i].pm = 1.0f;
        dsp_mod(i, 9u, 0.0f);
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
    v->fade = 0;
    v->modp0 = modp[part];
    v->pm = 1.0f;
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
    case T_SNARE:                               /* (v2) a body with a little pitch drop, two head modes, and
                                                   a band of noise kept soft at the top: no rasp */
        v->freq = 175.0f * fexp2(a * 1.2f + semi * (1.0f / 12.0f));
        v->inc[0] = v->freq * INV_SR;
        v->inc[1] = v->freq * 1.47f * INV_SR;
        v->ph[0] = 0.0f; v->ph[1] = 0.0f;
        v->env2 = 1.0f;                         /* the body */
        v->e2mul = dmul(0.045f + b * 0.16f);
        v->env3 = 1.0f;                         /* the crack: the body's pitch and the first noise */
        v->e3mul = dmul(0.012f);
        v->amp = 1.0f;                          /* the noise */
        v->amul = dmul(0.05f + b * b * 0.45f);
        v->pdepth = c;                          /* SNAP */
        v->z1 = 0.0f;
        svf_set(&v->f1, 1100.0f, 1.4f);
        break;
    case T_CLAP:
        v->spread = (uint32_t)((0.004f + c * 0.012f) * (float)SR);
        v->env2 = 1.0f;
        v->e2mul = dmul(0.0028f);
        v->amp = 0.0f;
        v->amul = dmul(0.06f + b * b * 0.7f);
        v->freq = 700.0f * fexp2(semi * (1.0f / 12.0f));   /* (the TUNE knob is read once a block) */
        svf_set(&v->f1, v->freq * fexp2(a * 2.2f), 1.3f - d * 0.95f);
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
    case T_ACIDSQ:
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
    /* ---------------- the engines of v2 */
    case T_K909:                                /* a club kick: short drop, a tick, a little saturation */
        v->freq = 46.0f * fexp2(a * 1.2f + semi * (1.0f / 12.0f));
        v->amp = 1.0f; v->amul = dmul(0.08f + b * b * 0.9f); v->hold = (uint32_t)(SR / 200);
        v->env2 = 1.0f; v->e2mul = dmul(0.009f + d * 0.02f); v->pdepth = 1.2f + d * 4.5f;
        v->env3 = c; v->e3mul = dmul(0.0015f); v->ph[0] = 0.0f; v->z1 = 0.0f;
        break;
    case T_KGAB:                                /* hardcore: a long drop into a wall of clipping */
        v->freq = 42.0f * fexp2(a * 1.4f + semi * (1.0f / 12.0f));
        v->amp = 1.0f; v->amul = dmul(0.1f + b * b * 1.2f); v->hold = (uint32_t)(SR / 40);
        v->env2 = 1.0f; v->e2mul = dmul(0.03f + c * 0.09f); v->pdepth = 2.0f + c * 6.0f;
        v->aux = d; v->ph[0] = 0.0f; v->z1 = 0.0f;
        break;
    case T_K808:                                /* the long boom: a slow sweep, as long as you want */
        v->freq = 30.0f * fexp2(a * 1.6f + semi * (1.0f / 12.0f));
        v->amp = 1.0f; v->amul = dmul(0.2f + b * b * 2.6f); v->hold = 0;
        v->env2 = 1.0f; v->e2mul = dmul(0.03f + c * 0.12f); v->pdepth = c * 1.5f;
        v->aux = d; v->ph[0] = 0.0f;
        break;
    case T_RIM:                                 /* a stick on the rim: two rings, struck */
        v->freq = 1650.0f * fexp2((a - 0.5f) * 1.5f + semi * (1.0f / 12.0f));
        svf_set(&v->f1, v->freq, 0.06f); svf_set(&v->f2, v->freq * 0.48f, 0.1f);
        v->f1.ic1 = v->f1.ic2 = v->f2.ic1 = v->f2.ic2 = 0.0f;
        v->env2 = 1.0f; v->e2mul = dmul(0.0008f);
        v->amp = 1.0f; v->amul = dmul(0.012f + b * 0.08f);
        v->pdepth = c; v->aux = d;
        break;
    case T_COWBELL:                             /* two squares, 540 and 800 Hz, through a band */
        b = 0.5f + a;                           /* (b reused: the tuning) */
        b *= fexp2(semi * (1.0f / 12.0f));
        v->inc[0] = 540.0f * b * INV_SR; v->inc[1] = 800.0f * b * INV_SR;
        v->ph[0] = v->ph[1] = 0.0f;
        svf_set(&v->f1, 2640.0f * fexp2((c - 0.5f) * 1.5f), 0.8f);
        v->env2 = 1.0f; v->e2mul = dmul(0.03f);
        v->amp = 1.0f; v->amul = dmul(0.08f + pk(part, pt, 1) * 0.6f);
        v->aux = d;
        break;
    case T_TOM:                                 /* an analog tom: a sine that falls, a breath of noise */
        v->freq = 70.0f * fexp2(a * 2.4f + semi * (1.0f / 12.0f));
        v->amp = 1.0f; v->amul = dmul(0.08f + b * b * 0.9f);
        v->env2 = 1.0f; v->e2mul = dmul(0.04f); v->pdepth = c * 1.2f;
        v->env3 = d; v->e3mul = dmul(0.02f); v->ph[0] = 0.0f;
        svf_set(&v->f1, v->freq * 4.0f, 1.0f);
        break;
    case T_SHAKER:                              /* beads: noise that swells and falls, grains when asked */
        v->amp = 0.0f; v->aux = 1.0f; v->att = INV_SR / (0.002f + c * 0.06f);
        v->amul = dmul(0.02f + b * b * 0.25f);
        svf_set(&v->f1, 4000.0f * fexp2((a - 0.5f) * 2.0f), 0.9f);
        v->pdepth = d;
        break;
    case T_CYMBAL: {                            /* ride and crash: six metals, air, a bell */
        static const float CF[6] = {263.0f, 400.0f, 421.0f, 474.0f, 587.0f, 845.0f};
        b = (0.6f + a * 1.2f) * fexp2(semi * (1.0f / 12.0f));
        for (i = 0; i < 6; i++) v->inc[i] = CF[i] * b * INV_SR;
        v->inc[6] = 620.0f * b * INV_SR; v->inc[7] = 620.0f * 2.76f * b * INV_SR;
        v->amp = 1.0f; v->amul = dmul(0.25f + pk(part, pt, 1) * pk(part, pt, 1) * 3.5f);
        svf_set(&v->f1, 3000.0f * fexp2(c * 1.8f), 1.0f);
        svf_set(&v->f2, 8000.0f, 1.2f);
        v->env3 = d; v->e3mul = dmul(0.4f);
        break; }
    case T_SUB: case T_REESE: case T_FMBASS: case T_HOOVER:   /* the gated synths: legato glides */
        v->ptarget = (float)note;
        if (!legato) {
            v->pitch = ty == T_HOOVER ? (float)note - c * 7.0f : v->ptarget;   /* the hoover bends up into the note */
            v->env2 = 1.0f; v->env3 = 1.0f;
            if (!v->active) { v->amp = 0.0f; v->f1.ic1 = v->f1.ic2 = 0.0f; v->ph[0] = 0.0f; v->ph[1] = 0.37f; v->ph[2] = 0.71f; }
        }
        v->gate = 1;
        if (ty == T_SUB) v->amul = dmul(0.01f + b * b * 1.5f);
        else if (ty == T_REESE) v->amul = dmul(0.02f + d * d * 1.5f);
        else if (ty == T_FMBASS) { v->amul = dmul(0.02f + 0.3f); v->e3mul = dmul(0.03f + c * 0.5f); }
        else { v->amul = dmul(0.05f + d * d * 2.0f); v->e2mul = dmul(0.3f); }
        break;
    case T_MALLET: {                            /* marimba, kalimba, glass: FM that rings out */
        static const float MR[6] = {2.0f, 2.76f, 3.0f, 3.5f, 4.0f, 5.4f};
        v->freq = mtof((float)note + modp[part]);
        v->inc[0] = v->freq * INV_SR; v->inc[1] = v->freq * MR[(uint32_t)(c * 5.99f)] * INV_SR;
        v->ph[0] = v->ph[1] = 0.0f;
        v->amp = 1.0f; v->amul = dmul(0.08f + b * b * 2.5f);
        v->env3 = 0.5f + a * 4.0f; v->e3mul = dmul(0.008f + b * 0.05f);
        v->env2 = d; v->e2mul = dmul(0.002f);
        break; }
    case T_ZAP:                                 /* a laser: from high down to the note */
        v->freq = mtof((float)note + modp[part] - 24.0f);
        v->aux = 200.0f * fexp2(a * 5.5f);      /* where it starts, Hz */
        v->env2 = 1.0f; v->e2mul = dmul(0.005f + c * 0.08f);
        v->amp = 1.0f; v->amul = dmul(0.03f + b * b * 0.8f);
        v->pdepth = d; v->ph[0] = 0.0f;
        break;
    case T_BLEEP:                               /* bleep techno: a pure blip */
        v->freq = mtof((float)note + modp[part]);
        v->env2 = 1.0f; v->e2mul = dmul(0.006f); v->pdepth = c * 2.0f;
        v->amp = 1.0f; v->amul = dmul(0.02f + b * b * 0.6f);
        v->ph[0] = 0.0f; v->z1 = 0.0f;
        break;
    case T_TABLA:                               /* a tuned hand drum whose pitch bends */
        v->freq = 110.0f * fexp2(a * 2.5f + semi * (1.0f / 12.0f));
        v->pdepth = (c - 0.5f) * 2.0f;          /* BEND: below the middle it falls into the note, above it rises */
        v->env2 = 1.0f; v->e2mul = dmul(0.08f);
        v->amp = 1.0f; v->amul = dmul(0.08f + b * b * 1.2f);
        v->env3 = 1.0f; v->e3mul = dmul(0.05f + b * 0.3f);
        v->lp1 = 1.0f; v->aux = d;
        v->ph[0] = v->ph[1] = v->ph[2] = 0.0f;
        break;
    case T_IMPACT:                              /* an industrial hit: a thump, a falling band of noise, crunch */
        v->freq = 45.0f * fexp2(a * 1.5f + semi * (1.0f / 12.0f));
        v->amp = 1.0f; v->amul = dmul(0.1f + b * b * 1.8f);
        v->env2 = 1.0f; v->e2mul = dmul(0.04f + c * 0.3f);
        v->env3 = 1.0f; v->e3mul = dmul(0.03f + b * 0.2f);
        v->pdepth = d; v->aux = c; v->ph[0] = 0.0f;
        break;
    case T_WIND:                                /* air that comes and goes, two bands that wander */
        if (!v->active) { v->amp = 0.0f; v->f1.ic1 = v->f1.ic2 = v->f2.ic1 = v->f2.ic2 = 0.0f; }
        v->aux = 1.0f; v->att = INV_SR / (0.1f + b * 1.5f);
        v->amul = dmul(0.3f + b * b * 5.0f);
        break;
    case T_BITS:                                /* digital dirt: random steps held at the note's rate */
        v->freq = mtof((float)note + modp[part]) * fexp2((a - 0.5f) * 4.0f);
        v->amp = 1.0f; v->amul = dmul(0.02f + b * b * 1.0f);
        v->pdepth = c; v->aux = d; v->shc = 0; v->sh = 0.0f;
        break;
    }
    v->active = 1;
}

/* ---- the engines, n <= 32 frames into tmp */
static void r_kick(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float f0 = v->freq * INV_SR * v->pm, s, c;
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

static void r_snare(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i, part = (uint32_t)(v - V);
    float lp, bp, hp, snap = v->pdepth, body = 1.0f - snap * 0.45f, ns = 0.35f + snap * 1.0f;
    float lpc = 1.0f - fexp2(-9.0647f * 3500.0f * fexp2(pk(part, pt, 3) * 2.0f) * INV_SR);   /* TONE: the noise's top */
    for (i = 0; i < n; i++) {
        float x, nz;
        v->ph[0] += v->inc[0] * (1.0f + v->env3 * 0.45f) * v->pm; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += v->inc[1] * (1.0f + v->env3 * 0.3f) * v->pm;  if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        x = (fsin(v->ph[0]) + 0.35f * fsin(v->ph[1]) * v->env3) * v->env2 * body * 0.9f;
        SVF_RUN(&v->f1, noise(), lp, bp, hp);
        (void)lp; (void)bp;
        v->z1 += (hp - v->z1) * lpc;
        nz = v->z1 * (v->amp * ns + v->env3 * 0.4f * snap);
        tmp[i] = sclip((x + nz * 1.6f) * 1.3f) * 0.85f * v->vel;
        v->env2 *= v->e2mul;
        v->env3 *= v->e3mul;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f && v->env2 < 0.00005f) v->active = 0;
}

static void r_clap(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i, sp = v->spread ? v->spread : 1u, part = (uint32_t)(v - V);
    float lp, bp, hp;
    svf_set(&v->f1, v->freq * fexp2(pk(part, pt, 0) * 2.2f) * v->pm, 1.3f - pk(part, pt, 3) * 0.95f);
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

static void r_hat(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i, k, part = (uint32_t)(v - V);
    float lp, bp, hp, m = v->pdepth, x, pm = v->pm;
    float ph[6], ic[6];
    if (pt->lfo_depth) svf_set(&v->f1, 2500.0f * fexp2(pk(part, pt, 3) * 2.3f), 1.1f);   /* TONE, moved by the LFO */
    for (k = 0; k < 6; k++) { ph[k] = v->ph[k]; ic[k] = v->inc[k] * pm; }
    for (i = 0; i < n; i++) {
        float metal = 0.0f;
        for (k = 0; k < 6; k++) {
            ph[k] += ic[k];
            if (ph[k] >= 1.0f) ph[k] -= 1.0f;
            metal += ph[k] < 0.5f ? 1.0f : -1.0f;
        }
        x = metal * (1.0f / 6.0f) * m + noise() * (1.0f - m * 0.7f);
        SVF_RUN(&v->f2, x, lp, bp, hp);
        x = bp + hp * 0.5f;
        SVF_RUN(&v->f1, x, lp, bp, hp);
        (void)lp; (void)bp;
        tmp[i] = hp * v->amp * v->amp * 1.4f * v->vel;
        v->amp *= v->amul;
    }
    for (k = 0; k < 6; k++) v->ph[k] = ph[k];
    if (v->amp < 0.004f) v->active = 0;
}

static void r_perc(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float f0 = v->freq * INV_SR * v->pm;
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

static void r_acid(voice_t *restrict v, const part_t *restrict pt, uint32_t n, uint32_t sq)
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
        if (sq) {                               /* ACIDSQ: the square, a saw less its half-turned copy */
            float t2 = t + 0.5f;
            if (t2 >= 1.0f) t2 -= 1.0f;
            s = (s - saw(t2, inc)) * 0.6f;
        }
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

static void r_stab(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i, k;
    uint32_t part = (uint32_t)(v - V);
    float fm = pk(part, pt, 2) * 2.2f, lp, bp, hp, norm = v->nv ? 1.1f / (float)v->nv : 1.0f;
    float ph[8], ic[8];                         /* the phases and their steps (LFO pitch in), once a block */
    uint32_t nv = v->nv;
    svf_set(&v->f1, 180.0f * fexp2(pk(part, pt, 3) * 6.2f + v->env3 * pk(part, pt, 2) * 1.5f), 1.1f);
    for (k = 0; k < 2u * nv; k++) { ph[k] = v->ph[k]; ic[k] = v->inc[k] * v->pm; }
    for (i = 0; i < n; i++) {
        float s = 0.0f, idx = v->env3 * fm;
        for (k = 0; k < nv; k++) {
            float *pc = &ph[2 * k], *pm = &ph[2 * k + 1];
            *pc += ic[2 * k];     if (*pc >= 1.0f) *pc -= 1.0f;
            *pm += ic[2 * k + 1]; if (*pm >= 1.0f) *pm -= 1.0f;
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
    for (k = 0; k < 2u * nv; k++) v->ph[k] = ph[k];
    if (v->aux < 0.5f && v->amp < 0.00005f) v->active = 0;
}

static void r_noise(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i;
    uint32_t part = (uint32_t)(v - V);
    float lp, bp, hp, res = pk(part, pt, 1);
    svf_set(&v->f1, v->freq * v->pm * fexp2(v->env2 * v->pdepth + (pk(part, pt, 0) - k01(pt->p[0])) * 8.6f), 2.0f - res * 1.9f);
    for (i = 0; i < n; i++) {
        SVF_RUN(&v->f1, noise() * 0.8f, lp, bp, hp);
        (void)bp; (void)hp;
        tmp[i] = sclip(lp) * v->amp * v->vel;
        v->amp *= v->amul;
    }
    v->env2 *= fexp2(-(1.0f - v->e2mul) * (float)n * 1.4427f);
    if (v->amp < 0.00005f) v->active = 0;
}

static inline void swell(voice_t *restrict v)          /* the attack, then the decay */
{
    if (v->aux > 0.5f) {
        v->amp += v->att;
        if (v->amp >= 1.0f) { v->amp = 1.0f; v->aux = 0.0f; }
    } else v->amp *= v->amul;
}

static void r_drone(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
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
            float t = v->ph[k], ik = v->inc[k] * v->pm;
            v->ph[k] += ik;
            if (v->ph[k] >= 1.0f) v->ph[k] -= 1.0f;
            x += saw(t, ik);
        }
        v->ph[3] += v->inc[3] * v->pm;
        if (v->ph[3] >= 1.0f) v->ph[3] -= 1.0f;
        x = x * 0.3f + fsin(v->ph[3]) * 0.45f;
        SVF_RUN(&v->f1, x, lp, bp, hp);
        (void)bp; (void)hp;
        swell(v);
        tmp[i] = lp * v->amp * 1.4f * (0.6f + 0.4f * v->vel);
    }
    if (v->aux < 0.5f && v->amp < 0.00005f) v->active = 0;
}

static void r_rumble(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float lp, bp, hp, y, grit = v->pdepth, wob;
    v->ph[1] += (float)n * 3.2f * INV_SR;
    if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
    wob = 1.0f + fsin(v->ph[1]) * v->aux2 * 0.08f;
    for (i = 0; i < n; i++) {
        float x;
        v->ph[0] += v->inc[0] * wob * v->pm;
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

static void r_metal(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float i0 = v->inc[0] * v->pm, i1 = v->inc[1] * v->pm, i2 = v->inc[2] * v->pm;
    for (i = 0; i < n; i++) {
        float s;
        v->ph[0] += i0; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += i1; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        v->ph[2] += i2; if (v->ph[2] >= 1.0f) v->ph[2] -= 1.0f;
        s = fsin(v->ph[0] + v->env3 * 0.2f * fsin(v->ph[1])) + 0.4f * fsin(v->ph[2]) * v->env2;
        v->env3 *= v->e3mul;
        v->env2 *= v->e2mul;
        tmp[i] = s * v->amp * 0.6f * v->vel;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_vox(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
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
    vib = fexp2(fsin(v->ph[5]) * 0.012f) * v->pm;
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

/* ---------------- the engines of v2 */
static inline void gate_amp(voice_t *restrict v, float att)   /* the gated synths: up while held, the decay after */
{
    if (v->gate) v->amp = 1.0f - (1.0f - v->amp) * att;
    else v->amp *= v->amul;
}

static void r_k909(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float f0 = v->freq * INV_SR * v->pm, mk = 1.0f / sclip(1.6f);
    for (i = 0; i < n; i++) {
        float inc = f0 * (1.0f + v->env2 * v->pdepth), s, c = 0.0f;
        v->env2 *= v->e2mul;
        v->ph[0] += inc; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        s = fsin(v->ph[0]) * v->amp;
        if (v->n > v->hold) v->amp *= v->amul;
        v->n++;
        if (v->env3 > 0.0005f) {                /* the tick: bright noise, very short */
            float nz = noise();
            v->z1 += (nz - v->z1) * 0.3f;
            c = (nz - v->z1) * v->env3 * 1.4f;
            v->env3 *= v->e3mul;
        }
        tmp[i] = sclip((s * 1.15f + c) * 1.6f) * mk * v->vel;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_kgab(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float f0 = v->freq * INV_SR * v->pm, g = 3.0f + v->aux * 30.0f;
    for (i = 0; i < n; i++) {
        float inc = f0 * (1.0f + v->env2 * v->pdepth), s, y;
        v->env2 *= v->e2mul;
        v->ph[0] += inc; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        s = fsin(v->ph[0]) * v->amp;
        if (v->n > v->hold) v->amp *= v->amul;
        v->n++;
        y = sclip(s * g);
        y = y * 0.75f + (y > 0.0f ? 0.25f : -0.25f) * v->amp;   /* toward a square: the gabber's buzz */
        v->z1 += (y - v->z1) * 0.004f;          /* no DC */
        tmp[i] = (y - v->z1) * 0.8f * v->vel;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_k808(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float f0 = v->freq * INV_SR * v->pm, g = 1.0f + v->aux * 4.0f, mk = 1.0f / sclip(g);
    for (i = 0; i < n; i++) {
        float inc = f0 * (1.0f + v->env2 * v->pdepth);
        v->env2 *= v->e2mul;
        v->ph[0] += inc; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        tmp[i] = sclip(fsin(v->ph[0]) * v->amp * g) * mk * v->vel;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_rim(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float lp, bp, hp, b2, body = v->pdepth, snap = v->aux;
    for (i = 0; i < n; i++) {
        float x = noise() * v->env2 * (0.4f + snap * 1.2f);
        if (v->n == 0u) x += 2.5f;              /* the strike */
        v->n++;
        v->env2 *= v->e2mul;
        SVF_RUN(&v->f1, x, lp, bp, hp);
        (void)lp; (void)hp;
        b2 = bp;
        SVF_RUN(&v->f2, x, lp, bp, hp);
        (void)lp; (void)hp;
        tmp[i] = (b2 * 2.7f + bp * 3.0f * body + x * 0.1f * snap) * v->amp * v->vel;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_cowbell(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float lp, bp, hp, sh = v->aux;
    for (i = 0; i < n; i++) {
        float x;
        v->ph[0] += v->inc[0] * v->pm; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += v->inc[1] * v->pm; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        x = (v->ph[0] < 0.5f ? 1.0f : -1.0f) + (v->ph[1] < 0.5f ? 1.0f : -1.0f);
        SVF_RUN(&v->f1, x, lp, bp, hp);
        (void)lp; (void)hp;
        tmp[i] = bp * (v->env2 * (1.0f - sh * 0.6f) + v->amp * (0.3f + sh * 0.7f)) * 0.45f * v->vel;
        v->env2 *= v->e2mul;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_tom(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float f0 = v->freq * INV_SR * v->pm, lp, bp, hp;
    for (i = 0; i < n; i++) {
        float inc = f0 * (1.0f + v->env2 * v->pdepth), s;
        v->env2 *= v->e2mul;
        v->ph[0] += inc; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        s = fsin(v->ph[0]) * v->amp;
        SVF_RUN(&v->f1, noise(), lp, bp, hp);
        (void)bp; (void)hp;
        tmp[i] = (s + lp * v->env3 * 0.6f) * v->vel;
        v->env3 *= v->e3mul;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_shaker(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float lp, bp, hp, grain = v->pdepth;
    for (i = 0; i < n; i++) {
        float x = noise(), g = 1.0f;
        if (grain > 0.02f) g = noise() > 1.0f - grain * 1.8f ? 1.6f : 0.15f;   /* sparse beads */
        SVF_RUN(&v->f1, x * g, lp, bp, hp);
        (void)lp;
        swell(v);
        tmp[i] = (bp + hp * 0.5f) * v->amp * 0.7f * v->vel;
    }
    if (v->aux < 0.5f && v->amp < 0.00005f) v->active = 0;
}

static void r_cymbal(voice_t *restrict v, uint32_t n)
{
    uint32_t i, k;
    float lp, bp, hp, bell = v->env3, pm = v->pm, ph[8], ic[8];
    for (k = 0; k < 8; k++) { ph[k] = v->ph[k]; ic[k] = v->inc[k] * pm; }
    for (i = 0; i < n; i++) {
        float metal = 0.0f, x, b;
        for (k = 0; k < 6; k++) {
            ph[k] += ic[k];
            if (ph[k] >= 1.0f) ph[k] -= 1.0f;
            metal += ph[k] < 0.5f ? 1.0f : -1.0f;
        }
        x = metal * (1.0f / 6.0f) + noise() * 0.4f;
        SVF_RUN(&v->f2, x, lp, bp, hp);
        x = bp + hp * 0.6f;
        SVF_RUN(&v->f1, x, lp, bp, hp);
        (void)lp; (void)bp;
        ph[6] += ic[6]; if (ph[6] >= 1.0f) ph[6] -= 1.0f;
        ph[7] += ic[7]; if (ph[7] >= 1.0f) ph[7] -= 1.0f;
        b = (fsin(ph[6]) + 0.6f * fsin(ph[7])) * bell * 0.35f;
        tmp[i] = (hp * v->amp * 1.1f + b) * v->vel;
        v->amp *= v->amul;
        bell *= v->e3mul;
    }
    for (k = 0; k < 8; k++) v->ph[k] = ph[k];
    v->env3 = bell;
    if (v->amp < 0.0003f) v->active = 0;
}

static void r_sub(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i, part = (uint32_t)(v - V);
    float sh = pk(part, pt, 0), gl = pk(part, pt, 2), sub = pk(part, pt, 3), inc, att = dmul(0.003f);
    v->pitch += (v->ptarget - v->pitch) * (0.6f - gl * 0.57f);
    inc = mtof(v->pitch + modp[part]) * INV_SR;
    for (i = 0; i < n; i++) {
        float s, y;
        v->ph[0] += inc; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += inc * 0.5f; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        s = fsin(v->ph[0]);
        y = s * (1.0f - sh) + sclip(s * (1.0f + sh * 6.0f)) * sh + fsin(v->ph[1]) * sub * 0.7f;
        gate_amp(v, att);
        tmp[i] = y * v->amp * 0.8f * (0.6f + 0.4f * v->vel);
    }
    if (!v->gate && v->amp < 0.0001f) v->active = 0;
}

static void r_reese(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i, part = (uint32_t)(v - V);
    float cut = pk(part, pt, 0), det = pk(part, pt, 1), res = pk(part, pt, 2), f, i0, i1, i2, lp, bp, hp, att = dmul(0.004f);
    v->pitch += (v->ptarget - v->pitch) * 0.12f;
    f = mtof(v->pitch + modp[part]);
    i0 = f * fexp2(-det * 0.035f) * INV_SR;
    i1 = f * fexp2(det * 0.035f) * INV_SR;
    i2 = f * 0.5f * INV_SR;
    svf_set(&v->f1, 60.0f * fexp2(cut * 7.5f), 2.0f - res * 1.85f);
    for (i = 0; i < n; i++) {
        float ta = v->ph[0], tb = v->ph[1], x;
        v->ph[0] += i0; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += i1; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        v->ph[2] += i2; if (v->ph[2] >= 1.0f) v->ph[2] -= 1.0f;
        x = (saw(ta, i0) + saw(tb, i1)) * 0.45f + fsin(v->ph[2]) * 0.4f;
        SVF_RUN(&v->f1, x, lp, bp, hp);
        (void)bp; (void)hp;
        gate_amp(v, att);
        tmp[i] = sclip(lp * 1.2f) * v->amp * 0.85f * (0.6f + 0.4f * v->vel);
    }
    if (!v->gate && v->amp < 0.0001f) v->active = 0;
}

static void r_fmbass(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    static const float FR[6] = {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};
    uint32_t i, part = (uint32_t)(v - V);
    float ratio = FR[(uint32_t)(pk(part, pt, 0) * 5.99f)], fm = pk(part, pt, 1), bite = pk(part, pt, 3), ic, imd, att = dmul(0.002f);
    v->pitch += (v->ptarget - v->pitch) * 0.12f;
    ic = mtof(v->pitch + modp[part]) * INV_SR;
    imd = ic * ratio;
    for (i = 0; i < n; i++) {
        float idx = fm * 4.0f * (0.25f + 0.75f * v->env3) + bite * 2.0f * v->env3;
        v->ph[0] += ic; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += imd; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        v->env3 *= v->e3mul;
        gate_amp(v, att);
        tmp[i] = sclip(fsin(v->ph[0] + idx * 0.16f * fsin(v->ph[1])) * 1.1f) * v->amp * 0.85f * (0.6f + 0.4f * v->vel);
    }
    if (!v->gate && v->amp < 0.0001f) v->active = 0;
}

static void r_hoover(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i, k, part = (uint32_t)(v - V);
    float tone = pk(part, pt, 0), det = pk(part, pt, 1), f, inc[4], lp, bp, hp, att = dmul(0.004f);
    v->pitch += (v->ptarget - v->pitch) * 0.09f;
    f = mtof(v->pitch + modp[part]) * INV_SR;
    inc[0] = f * fexp2(-det * 0.03f); inc[1] = f; inc[2] = f * fexp2(det * 0.032f); inc[3] = f * 0.5f;
    svf_set(&v->f1, 300.0f * fexp2(tone * 5.5f + v->env2 * 1.5f), 1.3f);
    v->env2 *= fexp2(-(1.0f - v->e2mul) * (float)n * 1.4427f);
    for (i = 0; i < n; i++) {
        float x = 0.0f;
        for (k = 0; k < 4; k++) {
            float t = v->ph[k];
            v->ph[k] += inc[k];
            if (v->ph[k] >= 1.0f) v->ph[k] -= 1.0f;
            x += saw(t, inc[k]) * (k == 3u ? 0.8f : 0.5f);
        }
        SVF_RUN(&v->f1, x, lp, bp, hp);
        (void)bp; (void)hp;
        gate_amp(v, att);
        tmp[i] = lp * v->amp * 0.55f * (0.6f + 0.4f * v->vel);
    }
    if (!v->gate && v->amp < 0.0001f) v->active = 0;
}

static void r_mallet(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        float s;
        v->ph[0] += v->inc[0] * v->pm; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += v->inc[1] * v->pm; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        s = fsin(v->ph[0] + v->env3 * 0.16f * fsin(v->ph[1]));
        tmp[i] = (s * v->amp + noise() * v->env2 * 0.5f) * 0.7f * v->vel;
        v->env3 *= v->e3mul;
        v->env2 *= v->e2mul;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_zap(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float w = v->pdepth, g = 1.0f + w * 8.0f;
    for (i = 0; i < n; i++) {
        float f = v->freq + (v->aux - v->freq) * v->env2, s;
        v->env2 *= v->e2mul;
        v->ph[0] += f * INV_SR * v->pm; if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        s = fsin(v->ph[0]);
        tmp[i] = (s * (1.0f - w) + sclip(s * g) * w) * v->amp * 0.7f * v->vel;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_bleep(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i, part = (uint32_t)(v - V);
    float w = pk(part, pt, 0), g = 1.0f + w * 10.0f, mk = 1.0f / sclip(g);
    float lpc = 1.0f - fexp2(-9.0647f * 500.0f * fexp2(pk(part, pt, 3) * 5.0f) * INV_SR);
    for (i = 0; i < n; i++) {
        float s;
        v->ph[0] += v->freq * (1.0f + v->env2 * v->pdepth) * INV_SR * v->pm;
        if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->env2 *= v->e2mul;
        s = sclip(fsin(v->ph[0]) * g) * mk;
        v->z1 += (s - v->z1) * lpc;
        tmp[i] = v->z1 * v->amp * 0.7f * v->vel;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_tabla(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float inc = v->freq * fexp2(-v->pdepth * 0.6f * v->env2) * INV_SR * v->pm, slap = v->aux;
    v->env2 *= fexp2(-(1.0f - v->e2mul) * (float)n * 1.4427f);
    for (i = 0; i < n; i++) {
        float s;
        v->ph[0] += inc;        if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        v->ph[1] += inc * 2.0f; if (v->ph[1] >= 1.0f) v->ph[1] -= 1.0f;
        v->ph[2] += inc * 3.0f; if (v->ph[2] >= 1.0f) v->ph[2] -= 1.0f;
        s = fsin(v->ph[0]) + (0.5f * fsin(v->ph[1]) + 0.25f * fsin(v->ph[2])) * v->env3;
        tmp[i] = (s * v->amp * 0.6f + noise() * v->lp1 * slap * 0.5f) * v->vel;
        v->lp1 *= 0.995f;                       /* the slap: a few ms */
        v->env3 *= v->e3mul;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
}

static void r_impact(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float lp, bp, hp, g = 1.0f + v->pdepth * 12.0f, mk = 1.0f / sclip(g), inc = v->freq * INV_SR * v->pm;
    svf_set(&v->f1, 300.0f * fexp2(v->env2 * v->aux * 5.0f), 0.5f);
    for (i = 0; i < n; i++) {
        float x;
        v->ph[0] += inc * (1.0f + v->env2 * 1.5f); if (v->ph[0] >= 1.0f) v->ph[0] -= 1.0f;
        SVF_RUN(&v->f1, noise(), lp, bp, hp);
        (void)lp; (void)hp;
        x = fsin(v->ph[0]) * v->amp * 0.8f + bp * v->env3 * 1.2f;
        tmp[i] = sclip(x * g) * mk * 0.7f * v->vel;
        v->env2 *= v->e2mul;
        v->env3 *= v->e3mul;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f && v->env3 < 0.00005f) v->active = 0;
}

static void r_wind(voice_t *restrict v, const part_t *restrict pt, uint32_t n)
{
    uint32_t i, part = (uint32_t)(v - V);
    float tone = pk(part, pt, 0), mo = pk(part, pt, 2), res = pk(part, pt, 3), fa, fb, k = 1.0f - res * 0.9f, lp, bp, hp, b1;
    v->ph[4] += (float)n * (0.05f + mo * 0.6f) * INV_SR; if (v->ph[4] >= 1.0f) v->ph[4] -= 1.0f;
    v->ph[5] += (float)n * (0.031f + mo * 0.47f) * INV_SR; if (v->ph[5] >= 1.0f) v->ph[5] -= 1.0f;
    fa = 400.0f * fexp2(tone * 4.0f + fsin(v->ph[4]) * mo * 1.5f) * v->pm;
    fb = fa * 2.3f * fexp2(fsin(v->ph[5]) * mo);
    svf_set(&v->f1, fa, k);
    svf_set(&v->f2, fb, k);
    for (i = 0; i < n; i++) {
        float x = noise();
        SVF_RUN(&v->f1, x, lp, bp, hp);
        b1 = bp;
        SVF_RUN(&v->f2, x, lp, bp, hp);
        (void)lp; (void)hp;
        swell(v);
        tmp[i] = (b1 + bp * 0.7f) * k * 1.2f * v->amp * v->vel;
    }
    if (v->aux < 0.5f && v->amp < 0.00005f) v->active = 0;
}

static void r_bits(voice_t *restrict v, uint32_t n)
{
    uint32_t i;
    float per = (float)SR / (v->freq * v->pm), lv = fexp2(1.0f + (1.0f - v->pdepth) * 6.0f), chaos = v->aux;
    for (i = 0; i < n; i++) {
        if (v->shc == 0u) {
            float q = noise() * lv;
            v->sh = (float)(int32_t)q / lv;     /* fewer bits, rougher steps */
            v->shc = (uint32_t)(per * (1.0f + chaos * noise() * 0.9f)) + 1u;
        }
        v->shc--;
        tmp[i] = v->sh * v->amp * 0.9f * v->vel;
        v->amp *= v->amul;
    }
    if (v->amp < 0.00005f) v->active = 0;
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
volatile uint8_t dsp_perf, dsp_shed;
static uint8_t perf_last;
static svf_t pflt[NPART], perfl, perfr;         /* each part's filter; the PERFORM filter */
static float eq_a[NPART], eq_b[NPART];          /* each part's EQ: two one-poles split low, mid, high */
static float perf_oct, crush_l, crush_r, lim_env;
/* SPEAKER mode, for the FM-1's little speaker (after Hortator's SPEAKER EQ BASS+, tuned on the FM-1; GPL-3.0): below
 * ~220 Hz it only rattles (cone and amplifier), so the mix goes through a 12 dB/octave high-pass there, and the bass it
 * takes away comes back as its overtones: the bass under ~150 Hz clipped at its own level (a trapezoid, the same tone
 * soft or loud), band-passed 220 Hz .. 900 Hz. Then a limiter that lets go slowly and a soft knee, near full scale */
static float sb_lp1, sb_lp2, sb_lp3, sb_lp4, sb_env, sb_h1, sb_h2, sb_hl, sp_l1, sp_l2, sp_r1, sp_r2, sp_env;
/* straight up to 0.85, then bent softly to 1: below the knee nothing is coloured */
static inline float sknee(float x)
{
    float a = __builtin_fabsf(x), y;
    if (a <= 0.85f) return x;
    y = 0.85f + 0.15f * sclip((a - 0.85f) * (1.0f / 0.15f));
    return x < 0.0f ? -y : y;
}
static uint32_t crush_c, dnz_tick;

static inline float eq_gain(uint32_t v)         /* 64: 1; 0: -18 dB; 127: +12 dB */
{
    float db = v < 64u ? ((float)v - 64.0f) * (18.0f / 64.0f) : ((float)v - 64.0f) * (12.0f / 63.0f);
    return fexp2(db * 0.16609f);
}

static inline int16_t to16(float x)
{
    x *= 32767.0f;
    if (x > 32767.0f) x = 32767.0f;
    if (x < -32767.0f) x = -32767.0f;
    return (int16_t)x;
}

void dsp_render(float *restrict l, float *restrict r, uint32_t n)
{
    const pattern_t *pat = seq_pat_for_dsp();
    uint32_t p, i;
    float fb = k01(G.dly_fb) * 0.92f, mix = k01(G.dly_mix), md = k01(G.drive), pa = k01(G.perf_amt);
    float target, dj, lp, bp, hp, xsend = 0.0f, xverb = 0.0f;
    uint32_t pf = dsp_perf;
    if (pf == PF_DUB + 1u) { xsend = 0.25f + pa * 0.6f; fb = 0.8f + pa * 0.15f; }   /* the echo throw */
    if (pf == PF_WASH + 1u) xverb = 0.3f + pa * 0.7f;
    for (i = 0; i < n; i++) send_buf[i] = verb_buf[i] = 0.0f;
    dnz_tick++;
    if (dsp_shed) {                             /* the CPU guard: the quietest voices go, the rest plays on */
        uint32_t k = dsp_shed;
        dsp_shed = 0;
        while (k--) {
            voice_t *best = 0;
            float bl = 1e30f;
            for (p = 0; p < NPART; p++) {
                voice_t *v = &V[p];
                float lv;
                if (!v->active || v->fade) continue;
                lv = k01(pat->part[p].level);
                lv = v->amp * v->vel * lv * lv;
                if (lv < bl) { bl = lv; best = v; }
            }
            if (best) best->fade = 1;
        }
    }
    for (p = 0; p < NPART; p++) {
        voice_t *v = &V[p];
        const part_t *pt = &pat->part[p];
        float lv, dr, sd, mk, vs, gl = 1.0f, gr = 1.0f, pn, el = 0.0f, em = 0.0f, eh = 0.0f, alo = 0.0f, ahi = 0.0f;
        uint32_t ft = pt->flt_type, eq;
        if (!v->active) continue;
        v->pm = modp[p] != v->modp0 ? fexp2((modp[p] - v->modp0) * (1.0f / 12.0f)) : 1.0f;   /* the LFO's pitch, live */
        switch (v->type) {
        case T_KICK:  r_kick(v, n); break;
        case T_SNARE: r_snare(v, pt, n); break;
        case T_CLAP:  r_clap(v, pt, n); break;
        case T_HAT:   r_hat(v, pt, n); break;
        case T_PERC:  r_perc(v, n); break;
        case T_ACID:  r_acid(v, pt, n, 0); break;
        case T_ACIDSQ: r_acid(v, pt, n, 1); break;
        case T_K909:  r_k909(v, n); break;
        case T_KGAB:  r_kgab(v, n); break;
        case T_K808:  r_k808(v, n); break;
        case T_RIM:   r_rim(v, n); break;
        case T_COWBELL: r_cowbell(v, n); break;
        case T_TOM:   r_tom(v, n); break;
        case T_SHAKER: r_shaker(v, n); break;
        case T_CYMBAL: r_cymbal(v, n); break;
        case T_SUB:   r_sub(v, pt, n); break;
        case T_REESE: r_reese(v, pt, n); break;
        case T_FMBASS: r_fmbass(v, pt, n); break;
        case T_HOOVER: r_hoover(v, pt, n); break;
        case T_MALLET: r_mallet(v, n); break;
        case T_ZAP:   r_zap(v, n); break;
        case T_BLEEP: r_bleep(v, pt, n); break;
        case T_TABLA: r_tabla(v, n); break;
        case T_IMPACT: r_impact(v, n); break;
        case T_WIND:  r_wind(v, pt, n); break;
        case T_BITS:  r_bits(v, n); break;
        case T_STAB:  r_stab(v, pt, n); break;
        case T_DRONE: r_drone(v, pt, n); break;
        case T_RUMBLE: r_rumble(v, n); break;
        case T_METAL: r_metal(v, n); break;
        case T_VOX:   r_vox(v, pt, n); break;
        default:      r_noise(v, pt, n); break;
        }
        if ((dnz_tick & 3u) == 0u) {            /* (see dnz: every 4th block is often enough) */
            v->env2 = dnz(v->env2); v->env3 = dnz(v->env3);
            v->z1 = dnz(v->z1); v->z2 = dnz(v->z2); v->lp1 = dnz(v->lp1);
            svf_dnz(&v->f1); svf_dnz(&v->f2); svf_dnz(&v->f3);
        }
        if (v->fade) {                          /* shed: down to nothing over this block, then off */
            float g = 1.0f, st = 1.0f / (float)n;
            for (i = 0; i < n; i++) { g -= st; tmp[i] *= g; }
            v->active = 0;
            v->fade = 0;
        }
        lv = k01(pt->level); lv *= lv * modl[p];
        dr = k01(pt->drive);
        sd = k01(pt->send); sd *= sd;
        vs = k01(pt->verb); vs *= vs;
        sd += xsend;
        vs += xverb;
        mk = 1.0f / sclip(1.0f + dr * 9.0f);     /* a full-scale hit stays full scale: drive adds weight, not level */
        if (!ft && pt->lfo_depth && pt->lfo_dest == 6u) ft = 1u;   /* an LFO on the cutoff: a low-pass, even if none is set */
        if (ft) svf_set(&pflt[p], 20.0f * fexp2(k01(pt->flt_cut) * 9.8f + modc[p]), 2.0f - k01(pt->flt_res) * 1.9f);
        eq = pt->eq_low != 64u || pt->eq_mid != 64u || pt->eq_high != 64u;
        if (eq) {
            float fm = 120.0f * fexp2(k01(pt->eq_freq) * 6.5f);
            el = eq_gain(pt->eq_low) - 1.0f; em = eq_gain(pt->eq_mid) - 1.0f; eh = eq_gain(pt->eq_high) - 1.0f;
            alo = 1.0f - fexp2(-9.0647f * fm * 0.5f * INV_SR);
            ahi = 1.0f - fexp2(-9.0647f * (fm * 2.0f > 16000.0f ? 16000.0f : fm * 2.0f) * INV_SR);
        }
        pn = ((float)pt->pan - 64.0f) * (1.0f / 63.0f) + modpan[p];
        if (pn > 1.0f) pn = 1.0f;
        if (pn < -1.0f) pn = -1.0f;
        if (pn > 0.0f) gl = 1.0f - pn; else gr = 1.0f + pn;
        /* the part's chain, a stage at a time over the block: each loop short and without a choice inside
         * (the same sums in the same order as one loop with them all) */
        if (dr > 0.01f) {
            float g = 1.0f + dr * 9.0f;
            for (i = 0; i < n; i++) tmp[i] = sclip(tmp[i] * g) * mk;
        }
        if (ft) {
            svf_t f = pflt[p];
            if (ft == 1u) {
                for (i = 0; i < n; i++) { SVF_RUN(&f, tmp[i], lp, bp, hp); tmp[i] = lp; }
            } else if (ft == 2u) {
                for (i = 0; i < n; i++) { SVF_RUN(&f, tmp[i], lp, bp, hp); tmp[i] = hp; }
            } else {
                for (i = 0; i < n; i++) { SVF_RUN(&f, tmp[i], lp, bp, hp); tmp[i] = bp * f.k * 1.4f; }
            }
            svf_dnz(&f);
            pflt[p] = f;
        }
        if (eq) {
            float ea = eq_a[p], eb = eq_b[p];
            for (i = 0; i < n; i++) {
                float x = tmp[i], lo, hi;
                ea += (x - ea) * alo;
                eb += (x - eb) * ahi;
                lo = ea;
                hi = x - eb;
                tmp[i] = x + (el * lo + em * (x - lo - hi) + eh * hi);
            }
            eq_a[p] = dnz(ea); eq_b[p] = dnz(eb);
        }
        /* into the mix, and the sends only where the part sends (adding x * 0 changes nothing) */
        if (sd != 0.0f && vs != 0.0f) {
            for (i = 0; i < n; i++) {
                float x = tmp[i] * lv;
                l[i] += x * gl; r[i] += x * gr;
                send_buf[i] += x * sd; verb_buf[i] += x * vs;
            }
        } else if (sd != 0.0f) {
            for (i = 0; i < n; i++) { float x = tmp[i] * lv; l[i] += x * gl; r[i] += x * gr; send_buf[i] += x * sd; }
        } else if (vs != 0.0f) {
            for (i = 0; i < n; i++) { float x = tmp[i] * lv; l[i] += x * gl; r[i] += x * gr; verb_buf[i] += x * vs; }
        } else {
            for (i = 0; i < n; i++) { float x = tmp[i] * lv; l[i] += x * gl; r[i] += x * gr; }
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
        float rfb = xverb > 0.0f ? 0.955f : 0.72f + k01(G.verb_time) * 0.24f, rmix = k01(G.verb_mix) * 1.4f;
        if (xverb > 0.0f && rmix < 0.7f) rmix = 0.7f;
        for (i = 0; i < n; i++) {
            rv_in += verb_buf[i];
            if (rv_odd ^= 1u) { reverb_frame(rv_in * 0.09f + 1e-18f, rfb); rv_in = 0.0f; }   /* (+ see dnz) */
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
    svf_dnz(&djl); svf_dnz(&djr);
    dl_dl = dnz(dl_dl); dl_dr = dnz(dl_dr);
    /* PERFORM: what the key does while it is held, on everything; let go, all is as before */
    if (pf != perf_last) {                      /* a new press: the sweeps start from the open end */
        perf_last = (uint8_t)pf;
        perf_oct = 0.0f;
        perfl.ic1 = perfl.ic2 = perfr.ic1 = perfr.ic2 = 0.0f;
    }
    if (pf == PF_DISTORT + 1u) {                /* folded: the wave bends back on itself */
        float k = (1.5f + pa * 9.0f) * 0.159f;
        for (i = 0; i < n; i++) { l[i] = fsin(l[i] * k) * 0.7f; r[i] = fsin(r[i] * k) * 0.7f; }
    } else if (pf == PF_CRUSH + 1u) {           /* fewer bits, a lower rate */
        float lv = fexp2(8.0f - pa * 5.0f);
        uint32_t hold = 1u + (uint32_t)(pa * 15.0f);
        for (i = 0; i < n; i++) {
            if (++crush_c >= hold) {
                crush_c = 0;
                crush_l = (float)(int32_t)(l[i] * lv) / lv;
                crush_r = (float)(int32_t)(r[i] * lv) / lv;
            }
            l[i] = crush_l; r[i] = crush_r;
        }
    } else if (pf == PF_HIPASS + 1u || pf == PF_LOPASS + 1u) {   /* a sweep that runs while held */
        float tgt = 0.5f + pa * 4.5f, f;
        perf_oct += (tgt - perf_oct) * 0.06f;
        f = pf == PF_HIPASS + 1u ? 60.0f * fexp2(perf_oct) : 16000.0f * fexp2(-perf_oct);
        svf_set(&perfl, f, 0.7f); svf_set(&perfr, f, 0.7f);
        for (i = 0; i < n; i++) {
            SVF_RUN(&perfl, l[i], lp, bp, hp); l[i] = pf == PF_HIPASS + 1u ? hp : lp;
            SVF_RUN(&perfr, r[i], lp, bp, hp); r[i] = pf == PF_HIPASS + 1u ? hp : lp;
        }
    }
    /* the master: a drive if asked, then a limiter that holds the peaks without breaking up the rest */
    {
        float g = 1.0f + md * 6.0f, mg = 1.0f / (1.0f + md * 2.5f), vol = k01(G.volume), thr = 0.95f;
#ifndef SPK_MAKEUP
#define SPK_MAKEUP 1.8f                         /* SPEAKER: the bass gone, the rest can be this much louder */
#define SPK_T 0.85f                             /* ... the limiter's line, where the soft knee begins (see sknee) */
#define SPK_OUT 1.05f                           /* ... and up to full scale (at VOLUME 127: 1.05 * 30000 < 32767) */
#endif
        vol *= vol;
        if (G.spk) {                            /* SPEAKER mode (see sb_lp1) */
            for (i = 0; i < n; i++) {
                float m = (l[i] + r[i]) * 0.5f, e, t, u, bs, a, b, pk2, gain;
                sb_lp1 += (m - sb_lp1) * 0.02112f;      /* the bass: 4 poles at ~150 Hz */
                sb_lp2 += (sb_lp1 - sb_lp2) * 0.02112f;
                sb_lp3 += (sb_lp2 - sb_lp3) * 0.02112f;
                sb_lp4 += (sb_lp3 - sb_lp4) * 0.02112f;
                e = __builtin_fabsf(sb_lp4);
                if (e > sb_env) sb_env += (e - sb_env) * 0.25f;
                else sb_env -= sb_env * (1.0f / 2048.0f);
                t = sb_lp4 * 8.0f;                      /* clipped at its own level: its odd overtones */
                if (t > sb_env) t = sb_env;
                if (t < -sb_env) t = -sb_env;
                sb_h1 += (t - sb_h1) * 0.03125f; u = t - sb_h1;      /* 220 Hz .. 900 Hz */
                sb_h2 += (u - sb_h2) * 0.03125f; u -= sb_h2;
                sb_hl += (u - sb_hl) * 0.125f;
                bs = sb_hl * 3.0f;
                a = l[i];                               /* the mix: 12 dB/octave at 220 Hz, the overtones in */
                sp_l1 += (a - sp_l1) * 0.03125f; a -= sp_l1;
                sp_l2 += (a - sp_l2) * 0.03125f; a -= sp_l2;
                b = r[i];
                sp_r1 += (b - sp_r1) * 0.03125f; b -= sp_r1;
                sp_r2 += (b - sp_r2) * 0.03125f; b -= sp_r2;
                a = (a + bs) * SPK_MAKEUP; b = (b + bs) * SPK_MAKEUP;
                if (md > 0.01f) { a = sclip(a * g) * mg; b = sclip(b * g) * mg; }
                pk2 = __builtin_fabsf(a);
                if (__builtin_fabsf(b) > pk2) pk2 = __builtin_fabsf(b);
                if (pk2 > sp_env) sp_env += (pk2 - sp_env) * 0.25f;          /* in fast */
                else if (sp_env > SPK_T) sp_env -= (sp_env - SPK_T) * (1.0f / 4096.0f);   /* out over ~90 ms */
                gain = sp_env > SPK_T ? SPK_T / sp_env : 1.0f;
                l[i] = sknee(a * gain) * SPK_OUT * vol;  /* the soft knee: what the limiter is late for */
                r[i] = sknee(b * gain) * SPK_OUT * vol;
            }
            sb_lp1 = dnz(sb_lp1); sb_lp2 = dnz(sb_lp2); sb_lp3 = dnz(sb_lp3); sb_lp4 = dnz(sb_lp4);
            sb_env = dnz(sb_env); sb_h1 = dnz(sb_h1); sb_h2 = dnz(sb_h2); sb_hl = dnz(sb_hl);
            sp_l1 = dnz(sp_l1); sp_l2 = dnz(sp_l2); sp_r1 = dnz(sp_r1); sp_r2 = dnz(sp_r2); sp_env = dnz(sp_env);
        } else
        for (i = 0; i < n; i++) {
            float a = l[i] * 0.8f, b = r[i] * 0.8f, pk2, gain;
            if (md > 0.01f) { a = sclip(a * g) * mg; b = sclip(b * g) * mg; }
            pk2 = a < 0.0f ? -a : a;
            if ((b < 0.0f ? -b : b) > pk2) pk2 = b < 0.0f ? -b : b;
            if (pk2 > lim_env) lim_env = pk2;
            else lim_env = pk2 + (lim_env - pk2) * 0.9996f;   /* ~60 ms to let go */
            gain = lim_env > thr ? thr / lim_env : 1.0f;
            l[i] = a * gain * vol;
            r[i] = b * gain * vol;
        }
        lim_env = dnz(lim_env);
        svf_dnz(&perfl); svf_dnz(&perfr);
    }
}
