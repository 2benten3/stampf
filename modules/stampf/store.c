/* SPDX-License-Identifier: GPL-3.0-only */
/* STAMPF's memory: the default sounds, the factory patterns, and the whole set of 16 patterns in the
 * module's flash banks (fm1-dock's bank_save_n: 8176 bytes a bank, the steps that are set only). */
#include "stampf.h"

static const uint8_t DEF_P[NTYPE][4] = {
    {40, 62, 55, 30},   /* KICK   tune decay punch click */
    {50, 50, 70, 60},   /* SNARE  tune decay snap tone */
    {55, 45, 60, 50},   /* CLAP   tune decay spread tone */
    {64, 22, 60, 80},   /* HAT    tune decay metal tone */
    {45, 50, 40, 50},   /* PERC   tune decay fm pitch */
    {42, 95, 85, 45},   /* ACID   cutoff reso envmod decay */
    {52, 45, 60, 75},   /* STAB   chord decay fm tone */
    {60, 70, 95, 55},   /* NOISE  cutoff reso sweep decay */
    {50, 50, 60, 70},   /* DRONE  tone detune motion length */
    {40, 55, 50, 40},   /* RUMBLE tune decay grit wobble */
    {55, 60, 40, 60},   /* METAL  tune decay ratio bright */
    {30, 65, 50, 50},   /* VOX    vowel length detune tone */
    {45, 50, 50, 45},   /* K909   tune decay attack pitch */
    {40, 60, 50, 70},   /* KGAB   tune decay pitch dist */
    {40, 75, 40, 30},   /* K808   tune decay sweep tone */
    {64, 40, 60, 50},   /* RIM    tune decay body snap */
    {64, 50, 64, 40},   /* COWBELL tune decay tone shape */
    {50, 55, 50, 30},   /* TOM    tune decay pitch noise */
    {64, 40, 30, 0},    /* SHAKER tone decay attack grain */
    {64, 75, 60, 30},   /* CYMBAL tune decay tone bell */
    {20, 40, 20, 30},   /* SUB    shape decay glide sub */
    {55, 60, 40, 40},   /* REESE  cutoff detune reso decay */
    {40, 60, 50, 40},   /* FMBASS ratio fm decay bite */
    {42, 95, 85, 45},   /* ACIDSQ cutoff reso envmod decay */
    {60, 60, 60, 60},   /* HOOVER tone detune bend decay */
    {40, 55, 30, 40},   /* MALLET tone decay ratio hard */
    {80, 40, 40, 20},   /* ZAP    pitch decay speed wave */
    {20, 30, 40, 80},   /* BLEEP  wave decay pitch tone */
    {50, 55, 80, 40},   /* TABLA  tune decay bend slap */
    {40, 60, 60, 40},   /* IMPACT tune decay sweep crunch */
    {50, 70, 50, 40},   /* WIND   tone length motion reso */
    {64, 40, 60, 30},   /* BITS   rate decay bits chaos */
};
static const uint8_t DEF_B[NTYPE][4] = {        /* level drive delay reverb */
    {112, 30, 0, 0}, {96, 10, 12, 10}, {96, 0, 22, 25}, {84, 0, 0, 0},
    {92, 0, 24, 15}, {94, 55, 30, 0}, {84, 0, 64, 40}, {70, 0, 55, 50},
    {80, 0, 20, 80}, {96, 40, 0, 0}, {80, 0, 40, 65}, {84, 0, 15, 80},
    {112, 20, 0, 0}, {100, 0, 0, 0}, {112, 0, 0, 0}, {90, 0, 10, 15},   /* K909 KGAB K808 RIM */
    {84, 0, 15, 10}, {92, 0, 10, 20}, {80, 0, 10, 10}, {76, 0, 0, 20},  /* COWBELL TOM SHAKER CYMBAL */
    {100, 0, 0, 0}, {92, 20, 0, 0}, {92, 0, 0, 0}, {94, 55, 30, 0},     /* SUB REESE FMBASS ACIDSQ */
    {80, 20, 30, 50}, {84, 0, 30, 40}, {90, 0, 40, 30}, {92, 0, 45, 20},/* HOOVER MALLET ZAP BLEEP */
    {92, 0, 10, 25}, {90, 30, 20, 50}, {72, 0, 20, 80}, {84, 0, 30, 10}};   /* TABLA IMPACT WIND BITS */

uint8_t default_note(uint32_t type)
{
    switch (type) {
    case T_ACID: case T_ACIDSQ: case T_DRONE: case T_VOX: return 45u;
    case T_SUB: case T_REESE: case T_FMBASS: return 33u;
    case T_STAB: case T_HOOVER: return 57u;
    case T_MALLET: case T_BLEEP: return 69u;
    default: return 60u;
    }
}

int is_melodic(uint32_t type)
{
    switch (type) {
    case T_ACID: case T_ACIDSQ: case T_STAB: case T_DRONE: case T_VOX: case T_SUB: case T_REESE:
    case T_FMBASS: case T_HOOVER: case T_MALLET: case T_BLEEP: case T_ZAP: case T_BITS: return 1;
    default: return 0;
    }
}

int is_gated(uint32_t type)
{
    return type == T_ACID || type == T_ACIDSQ || type == T_SUB || type == T_REESE || type == T_FMBASS || type == T_HOOVER;
}

void part_default(part_t *pt, uint32_t type)
{
    uint32_t k;
    if (type >= NTYPE) type = T_KICK;
    pt->type = (uint8_t)type;
    for (k = 0; k < 4; k++) pt->p[k] = DEF_P[type][k];
    pt->level = DEF_B[type][0];
    pt->drive = DEF_B[type][1];
    pt->send = DEF_B[type][2];
    pt->verb = DEF_B[type][3];
    pt->lfo_rate = 4;                           /* 1/2 bar: you hear it move */
    pt->lfo_depth = 0;
    pt->lfo_dest = 0;
    pt->lfo_shape = 0;
    pt->eq_low = pt->eq_mid = pt->eq_high = 64;
    pt->eq_freq = 64;
    pt->flt_type = 0;
    pt->flt_cut = 127;
    pt->flt_res = 20;
    pt->pan = 64;
}

static const uint8_t KIT[NPART] = {T_KICK, T_CLAP, T_HAT, T_HAT, T_PERC, T_ACID, T_STAB, T_NOISE, T_RUMBLE, T_RIM};

static void steps_clear(pattern_t *p, uint32_t part)
{
    uint32_t s;
    for (s = 0; s < NSLOT; s++) {
        p->step[part][s].note = default_note(p->part[part].type);
        p->step[part][s].vel = 96;
        p->step[part][s].fl = 0;
    }
}

void pattern_default(pattern_t *p)
{
    uint32_t i;
    for (i = 0; i < NPART; i++) {
        part_default(&p->part[i], KIT[i]);
        steps_clear(p, i);
    }
    p->part[3].p[1] = 70;                       /* the second hat: open */
    p->part[3].level = 78;
    p->bars = 1;
}

/* ---- the factory patterns, written as text: one character a step, repeated to fill the bars
 *   .  off   o soft   x on   X accent   s on + slide   S accent + slide   2 / 3 / 4 ratchet   ? on, 50 %   */
typedef struct {
    uint8_t part, type;
    const char *steps;
    const int8_t *notes;                        /* semitones over the default note, one a step (0: none given) */
    int8_t p0, p1, p2, p3;                      /* page A knobs, -1: the default */
} fx_line_t;

static const int8_t N_PERC1[16] = {0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 7, 0, 0, 5, 0, 0};
static const int8_t N_ACID1[32] = {
    0, 0, 12, 0, 3, 0, -2, 12, 0, 7, 0, 5, 0, 3, 0, -2,
    0, 0, 12, 0, 3, 0, -2, 12, 0, 7, 0, 5, 0, 10, 12, 15};
static const int8_t N_TOM[16] = {0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 3, 0, 0, 7, 0};
static const int8_t N_CONGA[16] = {0, 0, 0, 0, 0, 0, 5, 0, 0, 7, 0, 0, 5, 0, 0, 7};
static const int8_t N_ACID3[64] = {
    0, 0, 0, 12, 0, 0, 10, 0, 0, 0, 3, 0, 0, 12, 0, 0,
    0, 0, 0, 12, 0, 0, 10, 0, 0, 0, 3, 0, 5, 7, 0, 0,
    0, 12, 0, 0, 3, 0, 15, 0, 0, 12, 0, 0, 10, 0, 7, 0,
    0, 0, 0, 12, 0, 0, 10, 0, 0, 0, 3, 3, 15, 12, 10, 7};

static const fx_line_t TEKNO[] = {
    {0, T_KICK,  "x...x...x...x...x...x...x...x..x", 0, -1, -1, -1, -1},
    {1, T_CLAP,  "....x.......x...", 0, -1, -1, -1, -1},
    {2, T_HAT,   "oo.ooo.ooo.ooo.ooo.ooo.ooo.o3.oo", 0, -1, -1, -1, -1},
    {3, T_HAT,   "..X...X...X...X.", 0, -1, 70, -1, -1},
    {4, T_PERC,  "x..x..x...x..x..", N_PERC1, -1, -1, -1, -1},
    {5, T_ACID,  "XxsxxoxSxx.sxXxsXxsxxoxSxx.sxXxS", N_ACID1, -1, -1, -1, -1},
    {6, T_STAB,  "......x...............x.....x...", 0, -1, -1, -1, -1},
    {7, T_NOISE, "............................x...", 0, -1, -1, 100, 70},
};
static const fx_line_t TRIBE[] = {
    {0, T_KICK,  "x...x...x...x...x...x...x...x.x.", 0, 34, 75, -1, -1},
    {1, T_SNARE, "........x...............x....o.x", 0, -1, -1, -1, -1},
    {2, T_HAT,   "o.o.o.o.o.o.o.o.", 0, -1, -1, -1, -1},
    {3, T_HAT,   "..X...X...X...X.", 0, -1, 66, -1, -1},
    {4, T_PERC,  "x..x..x.x..x..x.", N_TOM, 30, 55, 25, 55},
    {5, T_PERC,  "..x...x?xx..x.?x", N_CONGA, 78, 35, 55, 40},
    {6, T_STAB,  "......x.................x.......", 0, 30, 30, -1, 60},
    {7, T_NOISE, "..............................x.", 0, 70, -1, 30, 40},
};
static const fx_line_t ACID[] = {
    {0, T_KICK,  "x...x...x...x...", 0, -1, -1, -1, -1},
    {1, T_CLAP,  "....x.......x...", 0, -1, -1, -1, -1},
    {2, T_HAT,   "o.x.o.x.o.x.o.x.", 0, -1, 15, -1, -1},
    {3, T_HAT,   "..X...X...X...X.", 0, -1, 60, -1, -1},
    {5, T_ACID,  "xxSxxsxXxxSxxxsxxxSxxsxXxxSXsxxxxSxxXxsXxSxxsxXxxxSxxsxXxxSXXSxx", N_ACID3, 35, 108, 95, 55},
    {7, T_NOISE, "............................................................x...", 0, -1, -1, 110, 80},
};

static const int8_t N_DJEMBE[16] = {0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 7, 0, 0, 3};
static const int8_t N_RIM[16] = {0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 7, 0, 12};
static const int8_t N_VOX[64] = {[32] = 3};
static const fx_line_t DARK[] = {
    {0, T_KICK,   "x...x...x...x...", 0, 28, 85, 45, 20},
    {1, T_RUMBLE, "..x...x...x...x.", 0, 34, 40, 60, 35},
    {2, T_PERC,   "x..x..x...x.x..x", N_DJEMBE, 22, 55, 30, 60},
    {3, T_HAT,    "o.o.o.o.o.o.o.o.", 0, 40, 18, 75, 55},
    {4, T_METAL,  "........................x.......................................", 0, 40, 85, 75, 55},
    {5, T_DRONE,  "x...............................................................", 0, 40, 55, 70, 125},
    {6, T_VOX,    "................................x...............................", N_VOX, 30, 110, 60, 40},
    {7, T_PERC,   "..x..x.x..x..?.x", N_RIM, 75, 25, 60, 35},
};

static void put_line(pattern_t *p, const fx_line_t *l, uint32_t bars)
{
    uint32_t s, len = 0, n = bars * NSTEP;
    part_t *pt = &p->part[l->part];
    part_default(pt, l->type);
    if (l->p0 >= 0) pt->p[0] = (uint8_t)l->p0;
    if (l->p1 >= 0) pt->p[1] = (uint8_t)l->p1;
    if (l->p2 >= 0) pt->p[2] = (uint8_t)l->p2;
    if (l->p3 >= 0) pt->p[3] = (uint8_t)l->p3;
    steps_clear(p, l->part);
    while (l->steps[len]) len++;
    for (s = 0; s < n && len; s++) {
        char c = l->steps[s % len];
        step_t *st = &p->step[l->part][s];
        if (l->notes) st->note = (uint8_t)((int32_t)default_note(l->type) + l->notes[s % len]);
        if (c == '.') continue;
        st->fl = ST_ON;
        st->vel = c == 'o' ? 64u : (c == 'X' || c == 'S') ? 124u : 96u;
        if (c == 's' || c == 'S') st->fl |= ST_SLIDE;
        if (c >= '2' && c <= '4') st->fl |= (uint8_t)((c - '1') << 3);
        if (c == '?') st->fl |= 4u;
    }
}

static void put_pattern(pattern_t *p, const fx_line_t *lines, uint32_t n, uint32_t bars)
{
    uint32_t i;
    pattern_default(p);
    p->bars = (uint8_t)bars;
    for (i = 0; i < n; i++) put_line(p, &lines[i], bars);
}

void store_factory(void)
{
    uint32_t i;
    for (i = 0; i < NPAT; i++) pattern_default(&g_pat[i]);
    put_pattern(&g_pat[0], TEKNO, sizeof TEKNO / sizeof TEKNO[0], 2);
    put_pattern(&g_pat[1], TRIBE, sizeof TRIBE / sizeof TRIBE[0], 2);
    put_pattern(&g_pat[2], ACID, sizeof ACID / sizeof ACID[0], 4);
    g_pat[2].part[6].level = 0;                 /* no stab in ACID */
    /* the LFOs that make them move */
    g_pat[0].part[5].lfo_depth = 44; g_pat[0].part[5].lfo_rate = 6;                          /* acid cutoff, 2 bars */
    g_pat[0].part[2].lfo_depth = 50; g_pat[0].part[2].lfo_rate = 3; g_pat[0].part[2].lfo_dest = 1;
    g_pat[0].part[2].lfo_shape = 1;                                                          /* hats open up each beat */
    g_pat[1].part[5].lfo_depth = 30; g_pat[1].part[5].lfo_rate = 1; g_pat[1].part[5].lfo_dest = 4;
    g_pat[1].part[5].lfo_shape = 4;                                                          /* congas wander in pitch */
    g_pat[1].part[4].lfo_depth = 40; g_pat[1].part[4].lfo_rate = 7; g_pat[1].part[4].lfo_dest = 2;
    g_pat[2].part[5].lfo_depth = 56; g_pat[2].part[5].lfo_rate = 7;                          /* acid cutoff, 4 bars */
    g_pat[2].part[7].lfo_depth = 60; g_pat[2].part[7].lfo_rate = 8; g_pat[2].part[7].lfo_shape = 1;
    /* P04: dark tribe, 4 bars */
    put_pattern(&g_pat[3], DARK, sizeof DARK / sizeof DARK[0], 4);
    g_pat[3].part[0].drive = 95;
    g_pat[3].part[2].verb = 30;
    g_pat[3].part[5].lfo_depth = 50; g_pat[3].part[5].lfo_rate = 8;                          /* the drone opens over 8 bars */
    g_pat[3].part[6].lfo_depth = 70; g_pat[3].part[6].lfo_rate = 7;                          /* the choir moves its vowel */
    g_pat[3].part[7].lfo_depth = 25; g_pat[3].part[7].lfo_rate = 1; g_pat[3].part[7].lfo_dest = 4;
    g_pat[3].part[7].lfo_shape = 4;
    for (i = 4; i < NPAT; i++) {                /* the empty ones: a kick on the beat to start from */
        uint32_t s;
        for (s = 0; s < NSTEP; s += 4) g_pat[i].step[0][s].fl = ST_ON;
    }
}

/* ---- the set in flash: a stream over banks 1.. of 8176 bytes
 *   "STK5", u16 length, u8 banks, u8 parts (10); then a pattern after the other: u8 bars, the parts (21 bytes
 *   each: type, p0..p3, level, drive, send, LFO rate, depth, destination, shape, reverb, EQ low, mid, freq,
 *   high, filter type, cutoff, resonance, pan), and a part after the other: u8 count, count x (u8 step, note,
 *   vel, fl) for the steps not as cleared.
 *   The sets of v1 still load: "STK4" 8 parts of 13 bytes (no EQ, filter, pan), "STK3" 12 (no reverb),
 *   "STK2" 8 (no LFO); their parts 9 and 10 start as the kit's. */
#define MAXBANK 8u
static uint8_t buf[HB_BANK_MAX];
static uint32_t bpos, bidx, total, dry, err;

static void put(uint32_t b)
{
    total++;
    if (dry) return;
    buf[bpos++] = (uint8_t)b;
    if (bpos == HB_BANK_MAX) {
        if (H->bank_save_n(bidx, buf, bpos) != 0) err = 1;
        bidx++;
        bpos = 0;
    }
}

static int step_set(const pattern_t *p, uint32_t part, uint32_t s)
{
    const step_t *st = &p->step[part][s];
    return st->fl != 0 || st->vel != 96 || st->note != default_note(p->part[part].type);
}

static void write_all(uint32_t banks)
{
    uint32_t i, k, s;
    put('S'); put('T'); put('K'); put('5');
    put(total & 0xFFu); put(total >> 8); put(banks); put(NPART);
    for (i = 0; i < NPAT; i++) {
        const pattern_t *p = &g_pat[i];
        put(p->bars);
        for (k = 0; k < NPART; k++) {
            const part_t *pt = &p->part[k];
            put(pt->type); put(pt->p[0]); put(pt->p[1]); put(pt->p[2]); put(pt->p[3]);
            put(pt->level); put(pt->drive); put(pt->send);
            put(pt->lfo_rate); put(pt->lfo_depth); put(pt->lfo_dest); put(pt->lfo_shape); put(pt->verb);
            put(pt->eq_low); put(pt->eq_mid); put(pt->eq_freq); put(pt->eq_high);
            put(pt->flt_type); put(pt->flt_cut); put(pt->flt_res); put(pt->pan);
        }
        for (k = 0; k < NPART; k++) {
            uint32_t c = 0;
            for (s = 0; s < NSLOT; s++) c += (uint32_t)step_set(p, k, s);
            put(c);
            for (s = 0; s < NSLOT; s++)
                if (step_set(p, k, s)) {
                    put(s); put(p->step[k][s].note); put(p->step[k][s].vel); put(p->step[k][s].fl);
                }
        }
    }
}

int store_save(void)
{
    uint32_t len, banks, i;
    if (!HB_HOST_HAS(H, bank_save_n)) return -1;
    dry = 1; total = 0;
    write_all(0);
    len = total;
    banks = (len + HB_BANK_MAX - 1u) / HB_BANK_MAX;
    if (banks > MAXBANK || len > 0xFFFFu) return -2;
    dry = 0; total = len; bpos = 0; bidx = 1; err = 0;
    write_all(banks);
    if (bpos) {
        if (H->bank_save_n(bidx, buf, bpos) != 0) err = 1;
        bidx++;
    }
    for (i = bidx; i <= MAXBANK; i++)           /* the banks no longer needed go back */
        if (H->bank_load_n(i, buf, 0) >= 0) H->bank_save_n(i, buf, 0);
    H->save(&G, sizeof G);
    return err ? -3 : 0;
}

/* reading */
static uint32_t rlen, rbank;
static int get(void)
{
    if (bpos >= rlen) {
        int n;
        if (rbank > MAXBANK) return -1;
        n = H->bank_load_n(rbank++, buf, HB_BANK_MAX);
        if (n <= 0) return -1;
        rlen = (uint32_t)n;
        bpos = 0;
    }
    return buf[bpos++];
}

int store_load(void)
{
    uint32_t i, k, j, nb, np = 8;
    int c, v;
    static pattern_t tmp;                       /* one pattern checked before it is taken */
    if (!HB_HOST_HAS(H, bank_load_n)) return -1;
    rlen = 0; bpos = 0; rbank = 1;
    if (get() != 'S' || get() != 'T' || get() != 'K') return -1;
    v = get();
    if (v < '2' || v > '5') return -1;
    nb = v == '5' ? PART_BYTES : v == '4' ? 13u : v == '3' ? 12u : 8u;
    for (i = 0; i < 3; i++) if (get() < 0) return -1;
    c = get();
    if (c < 0) return -1;
    if (v == '5') { np = (uint32_t)c; if (np < 1u || np > NPART) return -1; }
    for (i = 0; i < NPAT; i++) {
        c = get();
        if (c < 1 || c > NBAR) return -1;
        tmp.bars = (uint8_t)c;
        for (k = 0; k < NPART; k++) {
            uint8_t b[PART_BYTES] = {0, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0, 0, 64, 64, 64, 64, 0, 127, 20, 64};
            if (k >= np) {                      /* a part the saved set doesn't have */
                part_default(&tmp.part[k], KIT[k]);
                steps_clear(&tmp, k);
                continue;
            }
            for (j = 0; j < nb; j++) { c = get(); if (c < 0) return -1; b[j] = (uint8_t)c; }
            if (b[0] >= NTYPE) return -1;
            tmp.part[k].type = b[0];
            tmp.part[k].lfo_rate = b[8] < LFO_RATES ? b[8] : 6u;
            tmp.part[k].lfo_depth = b[9] & 127u;
            tmp.part[k].lfo_dest = b[10] < LFO_DESTS ? b[10] : 0u;
            tmp.part[k].lfo_shape = b[11] < LFO_SHAPES ? b[11] : 0u;
            tmp.part[k].verb = b[12] & 127u;
            tmp.part[k].eq_low = b[13] & 127u; tmp.part[k].eq_mid = b[14] & 127u;
            tmp.part[k].eq_freq = b[15] & 127u; tmp.part[k].eq_high = b[16] & 127u;
            tmp.part[k].flt_type = b[17] < 4u ? b[17] : 0u;
            tmp.part[k].flt_cut = b[18] & 127u; tmp.part[k].flt_res = b[19] & 127u; tmp.part[k].pan = b[20] & 127u;
            for (j = 0; j < 4; j++) tmp.part[k].p[j] = b[1 + j] & 127u;
            tmp.part[k].level = b[5] & 127u; tmp.part[k].drive = b[6] & 127u; tmp.part[k].send = b[7] & 127u;
            steps_clear(&tmp, k);
        }
        for (k = 0; k < np; k++) {
            int n = get();
            if (n < 0 || n > (int)NSLOT) return -1;
            while (n-- > 0) {
                int s = get(), no = get(), v = get(), f = get();
                if (s < 0 || no < 0 || v < 0 || f < 0 || s >= (int)NSLOT) return -1;
                tmp.step[k][s].note = (uint8_t)(no & 127);
                tmp.step[k][s].vel = (uint8_t)(v & 127);
                tmp.step[k][s].fl = (uint8_t)f;
            }
        }
        g_pat[i] = tmp;
    }
    return 0;
}
