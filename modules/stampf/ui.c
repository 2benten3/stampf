/* SPDX-License-Identifier: GPL-3.0-only */
/* STAMPF's panel: what the keys, buttons and knobs do, and the screen.
 *
 *   16 white keys     the 16 steps of the bar shown (STEP), or mute 1-10 (MUTE) / solo 1-10 (SOLO)
 *   black keys 1-10   pick the part;   black key 11: PERFORM while held (RETRIG, DISTORT, CRUSH, ...;
 *                     its knobs on FX's third page, or the knobs themselves while it is held)
 *   hold a step       KNOB1-4: its NOTE, VELO, PROB, RATCH (drums) or SLIDE (the gated synths)
 *   OCT- / OCT+       the bar shown (STEP), the octave (KEYS)
 *   SELECT  part      PRESETS  pattern (at the loop's end while playing)      ALGORITHM  the part's engine
 *   SEQ  steps        ARP  keys play the part (in KEYS: the arpeggiator on / off)      SCL  mute, solo, steps
 *   EDIT  pages A (engine), B (level, drive, delay, reverb), EQ, FILTER + PAN (in KEYS also the arpeggiator)
 *   LFO  the part's LFO      FX  filter + delay, master + space, PERFORM
 *   GLO  tempo, swing, bars, sync, MIDI      ENV  tools (copy, clear, random, double, tap tempo ...)
 *   PLAY  start / stop     REC  record what the keys play      SAVE twice: the set into flash
 *   HOME  back to the steps (held 1.5 s: fm1-dock's picker) */
#include "stampf.h"

enum { M_STEP, M_KEYS, M_MUTE, M_UTIL, M_SOLO };
enum { P_SOUND, P_FX, P_GLO, P_LFO };

volatile uint8_t ui_part;
static uint8_t mode = M_STEP, page = P_SOUND, pageb, view_bar, follow = 1;
static int8_t kb_oct;
static uint16_t held_steps, edited_steps, pending_off;
static uint8_t key_note[27];                    /* the note each key plays in KEYS (255 none) */
static int32_t enc_acc[7];
static uint32_t now_ms, last_draw, save_armed, glob_dirty, set_dirty;
static char popup[24];
static uint32_t popup_until;
static uint8_t led_state[48];
static uint8_t flash_seen[NPART];
static uint32_t flash_ms[NPART];
static uint32_t tap_ms[4];
static uint8_t tap_n;
static uint8_t perf_held;                       /* the PERFORM key is down */
static uint16_t rec_cursor;
static step_t clip_bar[NSTEP];
static uint8_t clip_bar_ok;
static pattern_t clip_pat;
static uint8_t clip_pat_ok;
static uint8_t booting = 1;                     /* the start: STAMPF stamped onto the screen */
static uint8_t boot_started;
static uint32_t boot_ms;
#define BOOT_LEN 2000u

static const uint8_t WHITE[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const uint8_t BLACK[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static int8_t key_white[27], key_black[27];

/* ------------------------------------------------------------------ names and numbers */
static const char *const TYPE_NAME[NTYPE] = {"KICK", "SNARE", "CLAP", "HAT", "PERC", "ACID", "STAB", "NOISE",
                                             "DRONE", "RUMBLE", "METAL", "VOX",
                                             "KICK909", "909 DIST", "KICK808", "RIM", "COWBELL", "TOM", "SHAKER", "CYMBAL",
                                             "SUB", "REESE", "FM BASS", "ACID SQ", "HOOVER", "MALLET", "ZAP", "BLEEP",
                                             "TABLA", "IMPACT", "WIND", "BITS"};
static const char *const PNAME[NTYPE][4] = {
    {"TUNE", "DECAY", "PUNCH", "CLICK"}, {"TUNE", "DECAY", "SNAP", "TONE"},
    {"TUNE", "DECAY", "SPREAD", "TONE"}, {"TUNE", "DECAY", "METAL", "TONE"},
    {"TUNE", "DECAY", "FM", "PITCH"}, {"CUTOFF", "RESO", "ENVMOD", "DECAY"},
    {"CHORD", "DECAY", "FM", "TONE"}, {"CUTOFF", "RESO", "SWEEP", "DECAY"},
    {"TONE", "DETUNE", "MOTION", "LENGTH"}, {"TUNE", "DECAY", "GRIT", "WOBBLE"},
    {"TUNE", "DECAY", "RATIO", "BRIGHT"}, {"VOWEL", "LENGTH", "DETUNE", "TONE"},
    {"TUNE", "DECAY", "ATTACK", "PITCH"}, {"TUNE", "DECAY", "PITCH", "DIST"},
    {"TUNE", "DECAY", "SWEEP", "TONE"}, {"TUNE", "DECAY", "BODY", "SNAP"},
    {"TUNE", "DECAY", "TONE", "SHAPE"}, {"TUNE", "DECAY", "PITCH", "NOISE"},
    {"TONE", "DECAY", "ATTACK", "GRAIN"}, {"TUNE", "DECAY", "TONE", "BELL"},
    {"SHAPE", "DECAY", "GLIDE", "SUB"}, {"CUTOFF", "DETUNE", "RESO", "DECAY"},
    {"RATIO", "FM", "DECAY", "BITE"}, {"CUTOFF", "RESO", "ENVMOD", "DECAY"},
    {"TONE", "DETUNE", "BEND", "DECAY"}, {"TONE", "DECAY", "RATIO", "HARD"},
    {"PITCH", "DECAY", "SPEED", "WAVE"}, {"WAVE", "DECAY", "PITCH", "TONE"},
    {"TUNE", "DECAY", "BEND", "SLAP"}, {"TUNE", "DECAY", "SWEEP", "CRUNCH"},
    {"TONE", "LENGTH", "MOTION", "RESO"}, {"RATE", "DECAY", "BITS", "CHAOS"}};
static const char *const PNAME_B[4] = {"LEVEL", "DRIVE", "DELAY", "REVERB"};
static const char *const PNAME_EQ[4] = {"LOW", "MID", "MID FRQ", "HIGH"};
static const char *const FLT_TYPE[4] = {"OFF", "LP", "HP", "BP"};
static const char *const PF_NAME[PF_MODES] = {"RETRIG", "DISTORT", "CRUSH", "HIPASS", "LOPASS", "DUB", "WASH"};
static const char *const PF_RATE[PF_RATES] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/64"};
static const char *const CHORD[8] = {"OCT", "5TH", "MIN", "MIN7", "MAJ", "SUS4", "MIN9", "DIM"};
static const char *const DLY_DIV[7] = {"1/32", "1/16", "1/8T", "1/8", "3/16", "1/4", "3/8"};
static const char *const NOTE_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const UTIL_NAME[9] = {"CLR PART", "CLR BAR", "COPY BAR", "PASTE BAR", "RANDOM",
                                         "DOUBLE", "COPY PAT", "PASTE PAT", "INIT PAT"};
static const char *const LFO_RATE[LFO_RATES] = {"1/32", "1/16", "1/8", "1/4", "1/2", "1 BAR", "2 BAR", "4 BAR", "8 BAR"};
static const char *const LFO_SHAPE[LFO_SHAPES] = {"TRI", "RAMP+", "RAMP-", "SQR", "RND"};
static const char *const ARP_MODE[5] = {"UP", "DOWN", "UP-DN", "RANDOM", "ORDER"};
static const char *const ARP_RATE[5] = {"1/32", "1/16", "1/8T", "1/8", "1/4"};

void str_cat(char *d, const char *s)
{
    while (*d) d++;
    while (*s) *d++ = *s++;
    *d = 0;
}

void str_num(char *b, int32_t v)
{
    char t[12];
    int32_t n = 0, i = 0;
    uint32_t u = v < 0 ? (uint32_t)-v : (uint32_t)v;
    if (v < 0) b[i++] = '-';
    do { t[n++] = (char)('0' + u % 10u); u /= 10u; } while (u);
    while (n) b[i++] = t[--n];
    b[i] = 0;
}

const char *type_name(uint32_t t) { return t < NTYPE ? TYPE_NAME[t] : "?"; }

/* the order ALGORITHM steps through: kicks, snares, hats, percussion, basses, synths, then noise and atmosphere
 * (the engines' numbers, as saved in the patterns, stay as they are) */
static const uint8_t ENGINE_ORDER[NTYPE] = {
    T_KICK, T_K808, T_K909, T_KGAB,
    T_SNARE, T_CLAP, T_RIM,
    T_HAT, T_SHAKER, T_CYMBAL,
    T_TOM, T_TABLA, T_PERC, T_COWBELL,
    T_SUB, T_ACID, T_ACIDSQ, T_REESE, T_FMBASS,
    T_STAB, T_HOOVER, T_MALLET, T_BLEEP, T_ZAP,
    T_NOISE, T_WIND, T_DRONE, T_RUMBLE, T_VOX, T_METAL, T_IMPACT, T_BITS};

static int32_t engine_pos(uint32_t t)
{
    int32_t i;
    for (i = 0; i < NTYPE; i++) if (ENGINE_ORDER[i] == t) return i;
    return 0;
}

const char *param_name(uint32_t type, uint32_t k)
{
    if (k >= 4u) return PNAME_B[k & 3u];
    return type < NTYPE ? PNAME[type][k] : "";
}

void param_text(char *b, uint32_t type, uint32_t k, uint32_t v)
{
    b[0] = 0;
    if (k == 0u && type == T_VOX) {
        static const char *const VW[5] = {"U", "O", "A", "E", "I"};
        uint32_t i = v * 4u / 127u, f = v * 4u % 127u;   /* between two vowels: both */
        str_cat(b, VW[i]);
        if (f > 20u && i < 4u) { str_cat(b, ">"); str_cat(b, VW[i + 1u]); }
        return;
    }
    if (k == 0u && type == T_STAB) { str_cat(b, CHORD[(v * 8u) >> 7]); return; }
    if (k == 2u && type == T_NOISE) {
        if (v == 64u) { str_cat(b, "0"); return; }
        if (v > 64u) b[0] = '+', b[1] = 0;
        str_num(b + (v > 64u), (int32_t)v - 64);
        return;
    }
    str_num(b, (int32_t)v);
}

static void note_text(char *b, uint32_t n)
{
    char o[8];
    b[0] = 0;
    str_cat(b, NOTE_NAME[n % 12u]);
    str_num(o, (int32_t)(n / 12u) - 1);
    str_cat(b, o);
}

void ui_popup(const char *s, uint32_t ms)
{
    uint32_t i = 0;
    while (s[i] && i < sizeof popup - 1u) { popup[i] = s[i]; i++; }
    popup[i] = 0;
    popup_until = now_ms + ms;
}

static pattern_t *pat(void) { return &g_pat[seq_cur_pat]; }
static uint32_t bars(void) { uint32_t b = pat()->bars; return b < 1u ? 1u : b > NBAR ? NBAR : b; }
static int melodic(uint32_t p) { return is_gated(pat()->part[p].type); }   /* its steps slide */
static void perf_apply(void);

/* ------------------------------------------------------------------ setup */
void ui_init(void)
{
    uint32_t i;
    for (i = 0; i < 27; i++) { key_white[i] = -1; key_black[i] = -1; key_note[i] = 255; }
    for (i = 0; i < 16; i++) key_white[WHITE[i]] = (int8_t)i;
    for (i = 0; i < 11; i++) key_black[BLACK[i]] = (int8_t)i;
    for (i = 0; i < sizeof led_state; i++) led_state[i] = 9;   /* unknown: sent at the first draw */
    ui_part = 0;
    booting = 1;
    boot_started = 0;
}

/* ------------------------------------------------------------------ editing */
static int32_t knob_delta(int32_t arg)
{
    int32_t a = arg < 0 ? -arg : arg;
    return arg * (a >= 3 ? 4 : 2);
}

static int32_t notch(uint32_t k, int32_t arg, int32_t clicks)   /* discrete values: one per `clicks` clicks */
{
    int32_t d = 0;
    enc_acc[k] += arg;
    while (enc_acc[k] >= clicks) { enc_acc[k] -= clicks; d++; }
    while (enc_acc[k] <= -clicks) { enc_acc[k] += clicks; d--; }
    return d;
}

static void set_type(uint32_t p, uint32_t t)
{
    pattern_t *pt = pat();
    uint32_t old = pt->part[p].type, s, oldn = default_note(old), newn = default_note(t);
    if (t == old) return;
    part_default(&pt->part[p], t);
    if (oldn != newn)
        for (s = 0; s < NSLOT; s++)
            if (pt->step[p][s].note == oldn) pt->step[p][s].note = (uint8_t)newn;
}

static void set_bars(uint32_t nb)
{
    pattern_t *pt = pat();
    uint32_t ob = bars(), b, p, s;
    if (nb < 1u) nb = 1u;
    if (nb > NBAR) nb = NBAR;
    uint32_t per = 1;
    while (per * 2u <= ob) per *= 2u;           /* 3 bars -> a 4th repeats bar 2: the pattern's 2-bar phrase */
    for (b = ob; b < nb; b++) {                 /* a new bar that is empty repeats the ones before it */
        uint32_t any = 0;
        for (p = 0; p < NPART; p++)
            for (s = 0; s < NSTEP; s++) any |= pt->step[p][b * NSTEP + s].fl & ST_ON;
        if (any) continue;
        for (p = 0; p < NPART; p++)
            for (s = 0; s < NSTEP; s++) pt->step[p][b * NSTEP + s] = pt->step[p][(b % per) * NSTEP + s];
    }
    pt->bars = (uint8_t)nb;
    if (view_bar >= nb) view_bar = (uint8_t)(nb - 1u);
}

static void edit_held_steps(uint32_t k, int32_t arg)
{
    pattern_t *pt = pat();
    uint32_t i, p = ui_part;
    for (i = 0; i < 16; i++) {
        step_t *st;
        if (!((held_steps >> i) & 1u)) continue;
        st = &pt->step[p][view_bar * NSTEP + i];
        if (k == 0) st->note = (uint8_t)clampi((int32_t)st->note + arg, 12, 108);
        else if (k == 1) st->vel = (uint8_t)clampi((int32_t)st->vel + arg * 4, 1, 127);
        else if (k == 2) {
            int32_t pr = clampi((int32_t)ST_PROB(st->fl) + notch(2, arg, 2), 0, 7);
            st->fl = (uint8_t)((st->fl & ~7u) | (uint32_t)pr);
        } else if (melodic(p)) {
            int32_t d = notch(3, arg, 2);
            if (d > 0) st->fl |= ST_SLIDE;
            if (d < 0) st->fl &= (uint8_t)~ST_SLIDE;
        } else {
            int32_t r = clampi((int32_t)ST_RAT(st->fl) + notch(3, arg, 2), 0, 3);
            st->fl = (uint8_t)((st->fl & ~0x18u) | (uint32_t)r << 3);
        }
        st->fl |= ST_ON;
        edited_steps |= (uint16_t)(1u << i);
        if (k == 0 && !seq_playing) seq_live_note(p, st->note, st->vel);   /* hear the note */
    }
    set_dirty = 1;
}

static void perf_knob(uint32_t k, int32_t arg)  /* the PERFORM key's own four */
{
    int32_t n;
    if (k == 0) { n = notch(0, arg, 2); if (n) { G.perf_mode = (uint8_t)clampi((int32_t)G.perf_mode + n, 0, PF_MODES - 1); if (perf_held) perf_apply(); } }
    else if (k == 1) G.perf_rate = (uint8_t)clampi((int32_t)G.perf_rate + notch(1, arg, 2), 0, PF_RATES - 1);
    else if (k == 2) G.perf_amt = (uint8_t)clampi((int32_t)G.perf_amt + knob_delta(arg), 0, 127);
    else { n = notch(3, arg, 2); if (n) G.perf_all = n > 0 ? 1u : 0u; }
    glob_dirty = now_ms ? now_ms : 1u;
}

static void knob(uint32_t k, int32_t arg)
{
    pattern_t *pt = pat();
    part_t *pa = &pt->part[ui_part];
    int32_t d = knob_delta(arg);
    if (perf_held) { perf_knob(k, arg); return; }   /* while PERFORM is held, the knobs are its */
    if (mode == M_STEP && held_steps) { edit_held_steps(k, arg); return; }
    if (page == P_LFO) {
        if (k == 0) pa->lfo_rate = (uint8_t)clampi((int32_t)pa->lfo_rate + notch(0, arg, 2), 0, LFO_RATES - 1);
        else if (k == 1) pa->lfo_depth = (uint8_t)clampi((int32_t)pa->lfo_depth + d, 0, 127);
        else if (k == 2) pa->lfo_dest = (uint8_t)clampi((int32_t)pa->lfo_dest + notch(2, arg, 2), 0, LFO_DESTS - 1);
        else pa->lfo_shape = (uint8_t)clampi((int32_t)pa->lfo_shape + notch(3, arg, 2), 0, LFO_SHAPES - 1);
        set_dirty = 1;
        return;
    }
    if (page == P_SOUND && pageb == 4u) {       /* the arpeggiator (KEYS) */
        int32_t n = notch(k, arg, 2);
        if (k == 0) G.arp_mode = (uint8_t)clampi((int32_t)G.arp_mode + n, 0, 4);
        else if (k == 1) G.arp_rate = (uint8_t)clampi((int32_t)G.arp_rate + n, 0, 4);
        else if (k == 2) G.arp_oct = (uint8_t)clampi((int32_t)G.arp_oct + n, 0, 3);
        else if (n) { G.arp_hold = n > 0 ? 1u : 0u; if (!G.arp_hold) seq_arp_clear(); }
        glob_dirty = now_ms ? now_ms : 1u;
        return;
    }
    if (page == P_SOUND) {
        uint8_t *v8 = 0;
        if (!pageb) v8 = &pa->p[k];
        else if (pageb == 1u) v8 = k == 0 ? &pa->level : k == 1 ? &pa->drive : k == 2 ? &pa->send : &pa->verb;
        else if (pageb == 2u) v8 = k == 0 ? &pa->eq_low : k == 1 ? &pa->eq_mid : k == 2 ? &pa->eq_freq : &pa->eq_high;
        else if (k == 0) pa->flt_type = (uint8_t)clampi((int32_t)pa->flt_type + notch(0, arg, 2), 0, 3);
        else v8 = k == 1 ? &pa->flt_cut : k == 2 ? &pa->flt_res : &pa->pan;
        if (v8) *v8 = (uint8_t)clampi((int32_t)*v8 + d, 0, 127);
        set_dirty = 1;
    } else if (page == P_FX) {
        if (pageb == 2u) { perf_knob(k, arg); return; }
        if (!pageb) {
            if (k == 0) dsp_filter = (uint8_t)clampi((int32_t)dsp_filter + d, 0, 127);
            else if (k == 1) G.dly_div = (uint8_t)clampi((int32_t)G.dly_div + notch(1, arg, 2), 0, 6);
            else if (k == 2) G.dly_fb = (uint8_t)clampi((int32_t)G.dly_fb + d, 0, 127);
            else G.dly_mix = (uint8_t)clampi((int32_t)G.dly_mix + d, 0, 127);
        } else {
            if (k == 0) G.drive = (uint8_t)clampi((int32_t)G.drive + d, 0, 127);
            else if (k == 1) G.volume = (uint8_t)clampi((int32_t)G.volume + d, 0, 127);
            else if (k == 2) G.verb_time = (uint8_t)clampi((int32_t)G.verb_time + d, 0, 127);
            else G.verb_mix = (uint8_t)clampi((int32_t)G.verb_mix + d, 0, 127);
        }
        glob_dirty = now_ms ? now_ms : 1u;
    } else {
        if (!pageb) {
            if (k == 0) G.bpm = (uint8_t)clampi((int32_t)G.bpm + arg, 60, 250);
            else if (k == 1) G.swing = (uint8_t)clampi((int32_t)G.swing + arg, 50, 75);
            else if (k == 2) { int32_t n = notch(2, arg, 2); if (n) { set_bars((uint32_t)clampi((int32_t)bars() + n, 1, NBAR)); set_dirty = 1; } }
            else { int32_t n = notch(3, arg, 2); if (n) G.sync = n > 0 ? 1u : 0u; }
        } else {
            if (k == 0) G.midi_out = (uint8_t)clampi((int32_t)G.midi_out + notch(0, arg, 2), 0, 3);
            else if (k == 1) { int32_t n = notch(1, arg, 2); if (n) G.note_in = n > 0 ? 1u : 0u; }
            else if (k == 2) { int32_t n = notch(2, arg, 2); if (n) G.spk = n > 0 ? 1u : 0u; }
        }
        glob_dirty = now_ms ? now_ms : 1u;
    }
}

static void tap(void);

/* ------------------------------------------------------------------ the tools (ENV) */
static void util(uint32_t a)
{
    pattern_t *pt = pat();
    uint32_t p = ui_part, s, b0 = view_bar * NSTEP, i;
    step_t *row = pt->step[p];
    uint8_t dn = default_note(pt->part[p].type);
    switch (a) {
    case 0: for (s = 0; s < NSLOT; s++) row[s].fl = 0, row[s].vel = 96, row[s].note = dn; break;
    case 1: for (s = 0; s < NSTEP; s++) row[b0 + s].fl = 0, row[b0 + s].vel = 96, row[b0 + s].note = dn; break;
    case 2: for (s = 0; s < NSTEP; s++) clip_bar[s] = row[b0 + s]; clip_bar_ok = 1; break;
    case 3: if (clip_bar_ok) for (s = 0; s < NSTEP; s++) row[b0 + s] = clip_bar[s]; break;
    case 4: {                                   /* a new idea for this bar of this part */
        static const int8_t SCALE[8] = {0, 0, 3, 5, 7, 10, 12, 15};
        uint32_t t = pt->part[p].type;
        for (s = 0; s < NSTEP; s++) {
            uint32_t r = H->rand(), on;
            step_t *st = &row[b0 + s];
            if (t == T_KICK || t == T_K909 || t == T_KGAB || t == T_K808) on = (s & 3u) == 0u || (r & 15u) == 0u;
            else if (t == T_HAT || t == T_SHAKER || t == T_CYMBAL) on = (s & 1u) ? (r & 3u) != 0u : (r & 3u) == 0u;
            else if (is_gated(t)) on = (r & 7u) < 6u;
            else on = (r & 7u) < 2u;
            st->fl = on ? ST_ON : 0u;
            st->vel = (r >> 8 & 3u) == 0u ? 124u : (r >> 8 & 3u) == 1u ? 70u : 96u;
            st->note = dn;
            if (is_melodic(t) || t == T_PERC || t == T_METAL || t == T_TABLA || t == T_TOM)
                st->note = (uint8_t)(dn + SCALE[(r >> 12) & 7u]);
            if (is_gated(t) && ((r >> 16) & 7u) == 0u) st->fl |= ST_SLIDE;
            if ((t == T_HAT || t == T_SHAKER) && on && ((r >> 20) & 15u) == 0u) st->fl |= 1u << 3;
        }
        break; }
    case 5: if (bars() <= NBAR / 2u) {
        uint32_t nb = bars() * 2u, k;
        for (k = 0; k < NPART; k++)
            for (s = 0; s < bars() * NSTEP; s++) pt->step[k][s + bars() * NSTEP] = pt->step[k][s];
        pt->bars = (uint8_t)nb;
        } else { ui_popup("MAX 8 BARS", 1200); return; }
        break;
    case 6: clip_pat = *pt; clip_pat_ok = 1; break;
    case 7: if (clip_pat_ok) *pt = clip_pat; break;
    case 8: pattern_default(pt); for (i = 0; i < NSTEP; i += 4) pt->step[0][i].fl = ST_ON; break;
    case 15: tap(); return;                     /* TAP stays in the tools: tap it again and again */
    default: return;
    }
    set_dirty = 1;
    ui_popup(UTIL_NAME[a], 900);
    mode = M_STEP;
}

/* ------------------------------------------------------------------ events */
static void step_key(uint32_t i, int down)
{
    pattern_t *pt = pat();
    step_t *st = &pt->step[ui_part][view_bar * NSTEP + i];
    if (down) {
        held_steps |= (uint16_t)(1u << i);
        edited_steps &= (uint16_t)~(1u << i);
        if (!(st->fl & ST_ON)) {                /* on at once, so it is heard; off at release if nothing was edited */
            st->fl |= ST_ON;
            pending_off &= (uint16_t)~(1u << i);
            if (!seq_playing) seq_live_note(ui_part, st->note, st->vel);
        } else pending_off |= (uint16_t)(1u << i);
        set_dirty = 1;
    } else {
        if ((pending_off >> i) & 1u && !((edited_steps >> i) & 1u)) st->fl &= (uint8_t)~ST_ON;
        held_steps &= (uint16_t)~(1u << i);
        pending_off &= (uint16_t)~(1u << i);
    }
}

static uint32_t key_base(void)
{
    uint32_t t = pat()->part[ui_part].type;      /* the engine's own note sits on the 4th white key */
    return (uint32_t)clampi((int32_t)default_note(t) - 7 + kb_oct * 12, 0, 100);
}

static void play_key(uint32_t k, uint32_t vel, int down)
{
    if (G.arp_on) {                             /* the arpeggiator takes the keys */
        if (down) {
            uint32_t n = (uint32_t)clampi((int32_t)(key_base() + k), 0, 127);
            key_note[k] = (uint8_t)n;
            seq_arp_key(ui_part, n, vel);
            if (seq_rec) set_dirty = 1;
        } else if (key_note[k] != 255u) {
            seq_arp_key(ui_part, key_note[k], 0);
            key_note[k] = 255u;
        }
        return;
    }
    if (down) {
        uint32_t n = (uint32_t)clampi((int32_t)(key_base() + k), 0, 127);
        key_note[k] = (uint8_t)n;
        seq_live_note(ui_part, n, vel);
        if (seq_rec && !seq_playing) {          /* step recording: the note goes to the cursor, the cursor on */
            step_t *st = &pat()->step[ui_part][rec_cursor];
            st->note = (uint8_t)n; st->vel = (uint8_t)vel; st->fl = (uint8_t)((st->fl & 7u) | ST_ON);
            rec_cursor = (uint16_t)((rec_cursor + 1u) % (bars() * NSTEP));
            view_bar = (uint8_t)(rec_cursor / NSTEP);
        }
        if (seq_rec) set_dirty = 1;
    } else if (key_note[k] != 255u) {
        seq_live_note(ui_part, key_note[k], 0);
        key_note[k] = 255u;
    }
}

static void tap(void)
{
    uint32_t i, sum = 0;
    if (tap_n && now_ms - tap_ms[(tap_n - 1u) & 3u] > 2000u) tap_n = 0;
    tap_ms[tap_n & 3u] = now_ms;
    tap_n++;
    if (tap_n >= 2u) {
        uint32_t n = tap_n > 4u ? 3u : tap_n - 1u;
        for (i = 0; i < n; i++) sum += tap_ms[(tap_n - 1u - i) & 3u] - tap_ms[(tap_n - 2u - i) & 3u];
        if (sum) G.bpm = (uint8_t)clampi((int32_t)(60000u * n / sum), 60, 250);
        glob_dirty = now_ms ? now_ms : 1u;
        { char b[16] = "TAP "; char v[8]; str_num(v, G.bpm); str_cat(b, v); ui_popup(b, 1000); }
    }
}

static void release_keys(void)                  /* the notes KEYS still holds let go */
{
    uint32_t k;
    for (k = 0; k < 27; k++)
        if (key_note[k] != 255u) { seq_live_note(ui_part, key_note[k], 0); key_note[k] = 255u; }
}

static void set_mode(uint32_t m)
{
    if (mode == M_KEYS && m != M_KEYS) {        /* leaving KEYS: the keys and the arpeggio let go */
        release_keys();
        seq_arp_clear();
        if (pageb == 4u && page == P_SOUND) pageb = 0;
    }
    mode = (uint8_t)m;
    held_steps = 0;
}

/* PERFORM: what the key does while it is down; let go, everything is as it was */
static void perf_apply(void)
{
    if (!perf_held) { seq_roll = 0; dsp_perf = 0; return; }
    if (G.perf_mode == PF_RETRIG) { seq_roll_part = ui_part; seq_roll = 1; dsp_perf = 0; }
    else { seq_roll = 0; dsp_perf = (uint8_t)(G.perf_mode + 1u); }
}

static void perf_key(int down)
{
    perf_held = (uint8_t)(down != 0);
    perf_apply();
    if (down) ui_popup(PF_NAME[G.perf_mode < PF_MODES ? G.perf_mode : 0u], 600);
}

void ui_event(uint32_t ev, int32_t arg)
{
    uint32_t kind = HB_EV_KIND(ev), id = HB_EV_ID(ev);
    now_ms = H->ms();
    if (booting) booting = 0;                   /* any touch: straight to work */
    if (kind == HB_EV_KEY_DOWN || kind == HB_EV_KEY_UP) {
        int down = kind == HB_EV_KEY_DOWN;
        uint32_t vel = arg > 0 ? (uint32_t)arg : 100u;
        if (id > 26u) return;
        if (key_black[id] == NPART) { perf_key(down); return; }   /* the 11th black key: PERFORM, in every mode */
        if (mode == M_KEYS) { play_key(id, vel, down); return; }
        if (key_black[id] >= 0) {
            int32_t b = key_black[id];
            if (b < NPART && down) { ui_part = (uint8_t)b; held_steps = 0; if (perf_held) perf_apply(); }
            return;
        }
        if (key_white[id] < 0) return;
        if (mode == M_MUTE || mode == M_SOLO) {
            uint32_t w = (uint32_t)key_white[id];
            if (down && w < NPART) {
                if (mode == M_MUTE) seq_mute ^= (uint16_t)(1u << w);
                else seq_solo ^= (uint16_t)(1u << w);
            }
            return;
        }
        if (mode == M_UTIL) { if (down) util((uint32_t)key_white[id]); return; }
        step_key((uint32_t)key_white[id], down);
        return;
    }
    if (kind == HB_EV_ENC) {
        if (id == HB_ENC_SELECT) {
            int32_t n = notch(6, arg, 1);
            ui_part = (uint8_t)clampi((int32_t)ui_part + n, 0, NPART - 1);
            held_steps = 0;
        } else if (id == HB_ENC_PRESETS) {
            int32_t n = notch(4, arg, 1), p = clampi((int32_t)seq_next_pat + n, 0, NPAT - 1);
            char b[16] = "P";
            if (p < 9) str_cat(b, "0");
            str_num(b + (p < 9 ? 2 : 1), p + 1);
            seq_set_pattern((uint32_t)p);
            if (seq_playing && seq_next_pat != seq_cur_pat) { char c[24] = "NEXT "; str_cat(c, b); ui_popup(c, 1500); }
            else ui_popup(b, 700);
            if (view_bar >= bars()) view_bar = 0;
            glob_dirty = now_ms ? now_ms : 1u;
        } else if (id == HB_ENC_ALGORITHM) {     /* the engine of the part selected */
            int32_t n = notch(5, arg, 2);
            if (n) {
                part_t *pa = &pat()->part[ui_part];
                set_type(ui_part, ENGINE_ORDER[clampi(engine_pos(pa->type) + n, 0, NTYPE - 1)]);
                ui_popup(type_name(pa->type), 900);
                set_dirty = 1;
            }
        } else if (id >= HB_ENC_KNOB1 && id <= HB_ENC_KNOB4) {
            knob(id - HB_ENC_KNOB1, arg);
        }
        return;
    }
    if (kind == HB_EV_BTN_UP) return;
    if (kind != HB_EV_BTN_DOWN) return;
    if (id != HB_BTN_SAVE) save_armed = 0;
    switch (id) {
    case HB_BTN_PLAY:
        if (G.sync == 1u) { ui_popup("EXT SYNC", 1200); break; }
        seq_play(!seq_playing);
        if (!seq_playing) follow = 1;
        break;
    case HB_BTN_REC:
        seq_rec = !seq_rec;
        rec_cursor = (uint16_t)(view_bar * NSTEP);
        if (seq_rec && mode != M_KEYS) { set_mode(M_KEYS); ui_popup("REC: PLAY KEYS", 1200); }
        break;
    case HB_BTN_SEQ: set_mode(M_STEP); break;
    case HB_BTN_ARP:
        if (mode != M_KEYS) set_mode(M_KEYS);
        else {
            G.arp_on = !G.arp_on;
            if (!G.arp_on) seq_arp_clear(); else release_keys();
            ui_popup(G.arp_on ? "ARP ON" : "ARP OFF", 900);
        }
        break;
    case HB_BTN_SEL: set_mode(mode == M_MUTE ? M_SOLO : mode == M_SOLO ? M_STEP : M_MUTE); break;   /* MUTE, SOLO, back */
    case HB_BTN_ENV: set_mode(mode == M_UTIL ? M_STEP : M_UTIL); break;
    case HB_BTN_LFO: page = page == P_LFO ? P_SOUND : P_LFO; pageb = 0; break;
    case HB_BTN_FX: page = page == P_FX ? P_SOUND : P_FX; pageb = 0; break;
    case HB_BTN_GLO: page = page == P_GLO ? P_SOUND : P_GLO; pageb = 0; break;
    case HB_BTN_EDIT:
        if (page == P_SOUND) pageb = (uint8_t)((pageb + 1u) % (mode == M_KEYS ? 5u : 4u));   /* A, B, EQ, FILTER (+ ARP) */
        else if (page == P_FX) pageb = (uint8_t)((pageb + 1u) % 3u);   /* FILTER + DELAY, MASTER + SPACE, PERFORM */
        else if (page == P_GLO) pageb = !pageb;
        break;
    case HB_BTN_HOME: set_mode(M_STEP); page = P_SOUND; pageb = 0; break;
    case HB_BTN_OCT_DOWN:
    case HB_BTN_OCT_UP: {
        int32_t d = id == HB_BTN_OCT_UP ? 1 : -1;
        if (mode == M_KEYS) kb_oct = (int8_t)clampi(kb_oct + d, -3, 3);
        else { view_bar = (uint8_t)clampi((int32_t)view_bar + d, 0, (int32_t)bars() - 1); follow = 0; held_steps = 0; }
        break; }
    case HB_BTN_SAVE:
        if (save_armed && now_ms - save_armed < 3000u) {
            int r;
            save_armed = 0;
            ui_popup("SAVING", 2000);
            r = store_save();
            if (!r) { set_dirty = 0; ui_popup("SAVED", 1200); }
            else ui_popup(r == -2 ? "TOO BIG" : "NOT SAVED", 2000);
        } else {
            save_armed = now_ms ? now_ms : 1u;
            ui_popup("SAVE? AGAIN", 3000);
        }
        break;
    default: break;
    }
}

/* ------------------------------------------------------------------ LEDs */
static void led(uint32_t id, uint32_t on)
{
    if (id >= sizeof led_state) return;
    if (led_state[id] == on) return;
    led_state[id] = (uint8_t)on;
    H->led(id, on);
}

static void leds(void)
{
    pattern_t *pt = pat();
    uint32_t i, playbar = seq_pos / NSTEP, blink = (now_ms / 90u) & 1u;
    led(HB_BTN_PLAY, seq_playing ? 1u : 2u);
    led(HB_BTN_REC, seq_rec ? 1u : 0u);
    led(HB_BTN_SEQ, mode == M_STEP);
    led(HB_BTN_ARP, mode == M_KEYS ? (G.arp_on ? 1u : 2u) : 0u);
    led(HB_BTN_SEL, mode == M_MUTE ? 1u : mode == M_SOLO ? blink : 0u);
    led(HB_BTN_ENV, mode == M_UTIL);
    led(HB_BTN_LFO, page == P_LFO);
    led(HB_BTN_FX, page == P_FX);
    led(HB_BTN_GLO, page == P_GLO);
    led(HB_BTN_EDIT, pageb);
    led(HB_BTN_SAVE, save_armed ? blink : set_dirty ? 2u : 0u);
    led(HB_BTN_HOME, 0); led(HB_BTN_OCT_DOWN, 0); led(HB_BTN_OCT_UP, 0);
    for (i = 0; i < 27; i++) {
        uint32_t on = 0;
        if (key_black[i] == NPART) on = perf_held ? 1u : 2u;
        else if (mode == M_KEYS) on = key_note[i] != 255u ? 1u : ((key_base() + i) % 12u == 0u ? 2u : 0u);
        else if (key_black[i] >= 0) {
            int32_t b = key_black[i];
            if (b < NPART) on = (uint32_t)b == ui_part ? 1u : now_ms - flash_ms[b] < 70u ? 1u : 2u;
            else on = perf_held ? 1u : 2u;
        } else {
            uint32_t w = (uint32_t)key_white[i];
            if (mode == M_MUTE) on = w < NPART && !((seq_mute >> w) & 1u) ? 1u : 0u;
            else if (mode == M_SOLO) on = w < NPART ? ((seq_solo >> w) & 1u ? 1u : 2u) : 0u;
            else if (mode == M_UTIL) on = w < 9u || w == 15u ? 2u : 0u;
            else {
                uint32_t s = view_bar * NSTEP + w;
                on = (pt->step[ui_part][s].fl & ST_ON) ? 1u : 0u;
                if (seq_playing && playbar == view_bar && seq_pos % NSTEP == w) on = on ? 0u : 1u;
                if (blink && (held_steps >> w) & 1u) on = 0u;
            }
        }
        led(HB_LED_KEY(i), on);
    }
}

/* ------------------------------------------------------------------ the screen */
static void knob_box(uint32_t c, const char *label, const char *val, int32_t bar)
{
    int32_t x = (int32_t)c * 60, w;
    if (c) gfx_rect(x, 182, 1, 56, C_OFF);
    w = gfx_text_w(label, 1);
    gfx_text(x + 30 - w / 2, 184, label, C_MID, 1);
    w = gfx_text_w(val, 2);
    if (w > 56) { w = gfx_text_w(val, 1); gfx_text(x + 30 - w / 2, 202, val, C_WHITE, 1); }
    else gfx_text(x + 30 - w / 2, 198, val, C_WHITE, 2);
    if (bar >= 0) {
        gfx_rect(x + 6, 222, 48, 4, C_OFF);
        gfx_rect(x + 6, 222, bar * 48 / 127, 4, C_ACC);
    }
}

static void draw_knobs(void)
{
    pattern_t *pt = pat();
    part_t *pa = &pt->part[ui_part];
    char v[12];
    uint32_t k;
    if (perf_held || (page == P_FX && pageb == 2u)) {   /* PERFORM's knobs */
        knob_box(0, "MODE", PF_NAME[G.perf_mode < PF_MODES ? G.perf_mode : 0u], -1);
        knob_box(1, "RATE", PF_RATE[G.perf_rate < PF_RATES ? G.perf_rate : 3u], -1);
        str_num(v, G.perf_amt); knob_box(2, "AMOUNT", v, G.perf_amt);
        knob_box(3, "RETRIG", G.perf_all ? "ALL" : "PART", -1);
        return;
    }
    if (mode == M_STEP && held_steps) {
        uint32_t i = 0;
        step_t *st;
        while (!((held_steps >> i) & 1u)) i++;
        st = &pt->step[ui_part][view_bar * NSTEP + i];
        note_text(v, st->note);
        knob_box(0, "NOTE", v, -1);
        str_num(v, st->vel); knob_box(1, st->vel >= 100u ? "VELO ACC" : "VELO", v, st->vel);
        str_num(v, (int32_t)(8u - ST_PROB(st->fl)) * 100 / 8); str_cat(v, "%"); knob_box(2, "PROB", v, -1);
        if (melodic(ui_part)) knob_box(3, "SLIDE", st->fl & ST_SLIDE ? "ON" : "OFF", -1);
        else { str_num(v, (int32_t)ST_RAT(st->fl) + 1); str_cat(v, "X"); knob_box(3, "RATCH", v, -1); }
        return;
    }
    if (page == P_LFO) {
        uint32_t dst = pa->lfo_dest < LFO_DESTS ? pa->lfo_dest : 0u;
        knob_box(0, "RATE", LFO_RATE[pa->lfo_rate < LFO_RATES ? pa->lfo_rate : 6u], -1);
        if (pa->lfo_depth) str_num(v, pa->lfo_depth); else { v[0] = 0; str_cat(v, "OFF"); }
        knob_box(1, "DEPTH", v, pa->lfo_depth);
        knob_box(2, "TARGET", dst < 4u ? param_name(pa->type, dst) : dst == 4u ? "PITCH" : dst == 5u ? "LEVEL" :
                 dst == 6u ? "CUTOFF" : "PAN", -1);
        knob_box(3, "SHAPE", LFO_SHAPE[pa->lfo_shape < LFO_SHAPES ? pa->lfo_shape : 0u], -1);
        return;
    }
    if (page == P_SOUND && pageb == 4u) {
        knob_box(0, "MODE", ARP_MODE[G.arp_mode % 5u], -1);
        knob_box(1, "RATE", ARP_RATE[G.arp_rate % 5u], -1);
        str_num(v, G.arp_oct + 1); str_cat(v, " OCT"); knob_box(2, "RANGE", v, -1);
        knob_box(3, "HOLD", G.arp_hold ? "ON" : "OFF", -1);
        return;
    }
    if (page == P_SOUND && pageb == 2u) {       /* the EQ: dB */
        const uint8_t *e[4] = {&pa->eq_low, &pa->eq_mid, &pa->eq_freq, &pa->eq_high};
        for (k = 0; k < 4; k++) {
            int32_t x = *e[k];
            if (k == 2u) {                      /* the mid's place, Hz */
                static const uint16_t HZ[9] = {120, 210, 360, 630, 1100, 1900, 3300, 5800, 10000};
                str_num(v, HZ[x * 8 / 127]);
            } else {
                int32_t db = x < 64 ? (x - 64) * 18 / 64 : (x - 64) * 12 / 63;
                v[0] = 0;
                if (db > 0) str_cat(v, "+");
                { char t[8]; str_num(t, db); str_cat(v, t); }
                str_cat(v, "DB");
            }
            knob_box(k, PNAME_EQ[k], v, x);
        }
        return;
    }
    if (page == P_SOUND && pageb == 3u) {       /* the filter and the pan */
        knob_box(0, "FILTER", FLT_TYPE[pa->flt_type & 3u], -1);
        str_num(v, pa->flt_cut); knob_box(1, "CUTOFF", v, pa->flt_cut);
        str_num(v, pa->flt_res); knob_box(2, "RESO", v, pa->flt_res);
        if (pa->pan == 64u) { v[0] = 0; str_cat(v, "MID"); }
        else { v[0] = pa->pan < 64u ? 'L' : 'R'; v[1] = 0; { char t[8]; str_num(t, pa->pan < 64u ? 64 - pa->pan : pa->pan - 64); str_cat(v, t); } }
        knob_box(3, "PAN", v, pa->pan);
        return;
    }
    if (page == P_SOUND) {
        for (k = 0; k < 4; k++) {
            uint32_t val = !pageb ? pa->p[k] : k == 0 ? pa->level : k == 1 ? pa->drive : k == 2 ? pa->send : pa->verb;
            param_text(v, pa->type, pageb ? 4u + k : k, val);
            knob_box(k, param_name(pa->type, pageb ? 4u + k : k), v, (int32_t)val);
        }
    } else if (page == P_FX) {
        if (!pageb) {
            int32_t f = (int32_t)dsp_filter - 64;
            if (f > -3 && f < 3) { v[0] = 0; str_cat(v, "OFF"); }
            else { v[0] = 0; str_cat(v, f < 0 ? "LP" : "HP"); str_num(v + 2, f < 0 ? -f : f); }
            knob_box(0, "FILTER", v, dsp_filter);
            knob_box(1, "TIME", DLY_DIV[G.dly_div < 7u ? G.dly_div : 3u], -1);
            str_num(v, G.dly_fb); knob_box(2, "FDBK", v, G.dly_fb);
            str_num(v, G.dly_mix); knob_box(3, "MIX", v, G.dly_mix);
        } else {
            str_num(v, G.drive); knob_box(0, "DRIVE", v, G.drive);
            str_num(v, G.volume); knob_box(1, "VOLUME", v, G.volume);
            str_num(v, G.verb_time); knob_box(2, "SIZE", v, G.verb_time);
            str_num(v, G.verb_mix); knob_box(3, "REVERB", v, G.verb_mix);
        }
    } else {
        if (!pageb) {
            if (G.sync == 1u && seq_ext_bpm) { str_num(v, seq_ext_bpm / 10u); knob_box(0, "EXT BPM", v, -1); }
            else { str_num(v, G.bpm); knob_box(0, "BPM", v, -1); }
            str_num(v, G.swing); str_cat(v, "%"); knob_box(1, "SWING", v, -1);
            str_num(v, (int32_t)bars()); knob_box(2, "BARS", v, -1);
            knob_box(3, "SYNC", G.sync ? "MIDI" : "INT", -1);
        } else {
            static const char *const MO[4] = {"OFF", "NOTES", "CLOCK", "BOTH"};
            knob_box(0, "MIDI OUT", MO[G.midi_out & 3u], -1);
            knob_box(1, "NOTE IN", G.note_in ? "ON" : "OFF", -1);
            knob_box(2, "SPEAKER", G.spk ? "ON" : "OFF", -1);
            str_num(v, (int32_t)(seq_load_peak / 10u)); str_cat(v, "%"); knob_box(3, "CPU", v, -1);
        }
    }
}

static void draw_grid(void)
{
    pattern_t *pt = pat();
    uint32_t r, s, playbar = seq_pos / NSTEP, playstep = seq_pos % NSTEP;
    int show_play = seq_playing && playbar == view_bar;
    for (r = 0; r < NPART; r++) {
        int32_t y = 23 + (int32_t)r * 12;   /* 10 rows of 12 */
        const part_t *pa = &pt->part[r];
        int audible = seq_solo ? (seq_solo >> r) & 1u : !((seq_mute >> r) & 1u);
        int sel = r == ui_part;
        if (sel) gfx_rect(0, y, 3, 11, C_ACC);
        gfx_icon(6, y, pa->type, sel ? C_ACC : audible ? C_LIGHT : C_DIM);
        if (!audible) gfx_rect(4, y + 5, 16, 1, C_RED);
        if (pa->lfo_depth) {                    /* the part's LFO, moving */
            int32_t ly = y + 6 - (int32_t)seq_lfo[r] * 4 / 64;
            gfx_rect(19, y + 1, 1, 10, C_PANEL);
            gfx_rect(18, ly - 1, 3, 2, sel ? C_ACC2 : C_MID);
        }
        for (s = 0; s < NSTEP; s++) {
            int32_t x = 23 + (int32_t)s * 12 + (int32_t)(s / 4u) * 3;
            const step_t *st = &pt->step[r][view_bar * NSTEP + s];
            uint32_t bg = (s & 3u) == 0u ? C_OFF : C_GRID;
            if (show_play && s == playstep) bg = C_PLAYCOL;
            gfx_rect(x, y + 1, 11, 10, bg);
            if (st->fl & ST_ON) {
                int32_t h = 2 + (int32_t)st->vel * 8 / 127;
                uint32_t c = !audible ? C_DIM : sel ? C_ACC : C_LIGHT;
                if (ST_PROB(st->fl)) c = !audible ? C_DIM : sel ? C_ACCDIM : C_MID;
                if (show_play && s == playstep) c = C_WHITE;
                gfx_rect(x, y + 11 - h, 11, h, c);
                if ((st->fl & ST_SLIDE) && s < 15u) gfx_rect(x + 11, y + 5, 4, 2, c);
                if (ST_RAT(st->fl)) {
                    uint32_t k;
                    for (k = 0; k <= ST_RAT(st->fl); k++) gfx_rect(x + 1 + (int32_t)k * 3, y + 1, 2, 2, C_BG);
                }
            }
            if (sel && (held_steps >> s) & 1u) gfx_frame(x - 1, y, 13, 12, C_WHITE);
            if (sel && seq_rec && !seq_playing && mode == M_KEYS && rec_cursor == view_bar * NSTEP + s)
                gfx_frame(x - 1, y, 13, 12, C_RED);
        }
        if (seq_flash[r] != flash_seen[r]) { flash_seen[r] = seq_flash[r]; flash_ms[r] = now_ms; }
        if (now_ms - flash_ms[r] < 80u && audible) gfx_rect(231, y + 2, 7, 7, sel ? C_ACC : C_LIGHT);
        else gfx_rect(233, y + 4, 3, 3, C_OFF);
    }
}

static void draw_bars(void)
{
    uint32_t i, nb = bars(), playbar = seq_pos / NSTEP;
    char v[8];
    gfx_text(2, 148, "BAR", C_MID, 1);
    for (i = 0; i < NBAR; i++) {
        int32_t x = 24 + (int32_t)i * 24;
        if (i >= nb) { gfx_frame(x, 147, 20, 9, C_OFF); continue; }
        gfx_rect(x, 147, 20, 9, seq_playing && i == playbar ? C_ACC : C_DIM);
        if (i == view_bar) gfx_frame(x - 1, 146, 22, 11, C_WHITE);
    }
    str_num(v, view_bar + 1); str_cat(v, "/"); str_num(v + (view_bar + 1 >= 10 ? 3 : 2), (int32_t)nb);
    gfx_text(240 - gfx_text_w(v, 1), 148, v, C_LIGHT, 1);
}

static void draw_header(void)
{
    char v[16];
    int32_t x;
    uint32_t p = seq_cur_pat + 1u;
    gfx_logo(3, 2, C_ACC);
    v[0] = 'P'; v[1] = (char)('0' + p / 10u); v[2] = (char)('0' + p % 10u); v[3] = 0;
    x = gfx_text(25, 4, v, C_WHITE, 2);
    if (set_dirty) gfx_text(x + 3, 4, "*", C_MID, 1);
    if (seq_next_pat != seq_cur_pat && seq_playing) {
        v[0] = '>'; v[1] = (char)('0' + (seq_next_pat + 1u) / 10u); v[2] = (char)('0' + (seq_next_pat + 1u) % 10u); v[3] = 0;
        gfx_text(x + 10, 9, v, (now_ms / 250u) & 1u ? C_ACC : C_DIM, 1);
    }
    {
        static const char *const MODE[5] = {"STEP", "KEYS", "MUTE", "TOOLS", "SOLO"};
        const char *m = mode == M_KEYS && G.arp_on ? "ARP" : MODE[mode];
        int32_t w = gfx_text_w(m, 1);
        gfx_rect(110 - w / 2 - 4, 4, w + 8, 13, mode == M_STEP ? C_PANEL : C_ACCDIM);
        gfx_text(110 - w / 2, 7, m, mode == M_STEP ? C_MID : C_ACC, 1);
    }
    if (G.sync == 1u && seq_ext_bpm) str_num(v, seq_ext_bpm / 10u); else str_num(v, G.bpm);
    x = 200 - gfx_text_w(v, 2);
    gfx_text(x, 4, v, C_ACC, 2);
    gfx_text(x - 20, 10, G.sync == 1u ? "EXT" : "BPM", C_DIM, 1);
    if (seq_playing) { gfx_text(210, 4, "^", C_ACC, 1); gfx_text(213, 4, "^", C_ACC, 1); }
    else gfx_rect(210, 5, 7, 7, C_MID);
    if (seq_rec) gfx_text(224, 4, "@", (now_ms / 300u) & 1u ? C_RED : C_REDDIM, 1);
    gfx_rect(0, 20, 240, 1, C_OFF);
}

static void draw_footer(void)
{
    pattern_t *pt = pat();
    const part_t *pa = &pt->part[ui_part];
    char t[32];
    int32_t x;
    gfx_rect(0, 161, 240, 1, C_OFF);
    gfx_icon(3, 166, pa->type, C_ACC);
    str_num(t, ui_part + 1);
    str_cat(t, " ");
    str_cat(t, type_name(pa->type));
    x = gfx_text(19, 168, t, C_ACC, 1);
    t[0] = 0;
    if (perf_held) str_cat(t, "PERFORM");
    else if (mode == M_STEP && held_steps) str_cat(t, "STEP EDIT");
    else if (page == P_LFO) str_cat(t, "LFO");
    else if (page == P_SOUND) {
        static const char *const SP[5] = {"SOUND A", "SOUND B", "EQ", "FILTER+PAN", "ARP"};
        str_cat(t, SP[pageb < 5u ? pageb : 0u]);
    } else if (page == P_FX) str_cat(t, pageb == 2u ? "PERFORM" : pageb ? "MASTER" : "FILTER+DELAY");
    else str_cat(t, pageb ? "MIDI" : "GLOBAL");
    gfx_text(x + 8, 168, t, C_MID, 1);
    t[0] = 0;
    if (mode == M_KEYS) {
        str_cat(t, "OCT ");
        if (kb_oct > 0) str_cat(t, "+");
        str_num(t + 4 + (kb_oct > 0), kb_oct);
        if (G.arp_on) str_cat(t, " ARP");
    } else if (!(mode == M_STEP && held_steps) && page != P_LFO && !perf_held) {   /* which page of how many */
        uint32_t of = page == P_SOUND ? 4u : page == P_FX ? 3u : 2u;
        char u[4];
        str_cat(t, "EDIT ");
        str_num(u, pageb + 1); str_cat(t, u); str_cat(t, "/"); str_num(u, (int32_t)of); str_cat(t, u);
    }
    gfx_text(240 - gfx_text_w(t, 1), 168, t, C_DIM, 1);
    gfx_rect(0, 179, 240, 1, C_PANEL);
}

static void draw_mute_help(void)
{
    gfx_rect(0, 182, 240, 58, C_BG);
    gfx_text(6, 192, mode == M_SOLO ? "WHITE KEYS 1-10: SOLO" : "WHITE KEYS 1-10: MUTE", C_LIGHT, 1);
    gfx_text(6, 214, mode == M_SOLO ? "SCL: BACK TO STEPS" : "SCL: SOLO", C_DIM, 1);
}

static void draw_util(void)
{
    uint32_t i;
    gfx_rect(0, 22, 240, 138, C_BG);
    gfx_text(6, 28, "TOOLS: PRESS A WHITE KEY", C_ACC, 1);
    for (i = 0; i < 9; i++) {
        char t[20];
        int32_t x = i < 5u ? 6 : 124, y = 46 + (int32_t)(i % 5u) * 20;
        t[0] = (char)('1' + i); t[1] = 0;
        gfx_rect(x, y - 3, 13, 13, C_PANEL);
        gfx_text(x + 4, y, t, C_ACC, 1);
        gfx_text(x + 18, y, UTIL_NAME[i], C_LIGHT, 1);
    }
    gfx_rect(124, 143, 13, 13, C_PANEL);
    gfx_text(125, 146, "16", C_ACC, 1);
    gfx_text(142, 146, "TAP TEMPO", C_LIGHT, 1);
    gfx_text(6, 146, "PART + BAR SHOWN", C_DIM, 1);
}

static void draw_popup(void)
{
    int32_t w;
    if (!popup[0] || (int32_t)(popup_until - now_ms) <= 0) { popup[0] = 0; return; }
    w = gfx_text_w(popup, 2);
    if (w > 216) w = 216;
    gfx_rect(120 - w / 2 - 10, 84, w + 20, 34, C_BG);
    gfx_frame(120 - w / 2 - 10, 84, w + 20, 34, C_ACC);
    gfx_text(120 - w / 2, 94, popup, C_WHITE, 2);
}

/* the start: six letters stamped down one after the other, each landing shakes the line, the speaker stack
 * pumps on the beat, the white keys light up left to right; any key or button skips it */
static void draw_boot(uint32_t t)
{
    static const char N[6] = {'S', 'T', 'A', 'M', 'P', 'F'};
    const int32_t x0 = 15, land = 108, step = 115, fall = 90;
    int32_t i, shake = 0, beat = (int32_t)(t % 364u) < 70;   /* 165 BPM */
    char c[2] = {0, 0};
    gfx_clear(C_BG);
    for (i = 0; i < 6; i++) {                   /* a landing in the last 60 ms: the line shakes */
        int32_t ti = (int32_t)t - i * step - fall;
        if (ti >= 0 && ti < 60) shake = (ti / 15) & 1 ? 2 : -2;
    }
    gfx_logo_s(96, 30, beat ? C_ACC : C_DIM, 3);
    for (i = 0; i < 6; i++) {
        int32_t ti = (int32_t)t - i * step, y;
        uint32_t col;
        if (ti < 0) continue;
        if (ti < fall) y = land - (fall - ti) * (fall - ti) / 60;   /* falling, faster and faster */
        else y = land + shake;
        col = ti >= fall && ti < fall + 90 ? C_WHITE : C_ACC;
        c[0] = N[i];
        gfx_text(x0 + i * 36, y, c, col, 6);
        if (ti >= fall && ti < fall + 40) gfx_rect(x0 + i * 36 - 2, land + 46, 34, 2, C_ACCDIM);   /* dust */
    }
    if (t > 6u * step + fall) {                 /* the line under it grows */
        int32_t w = ((int32_t)t - 6 * step - fall) * 210 / 260;
        gfx_rect(x0, land + 50, w > 210 ? 210 : w, 4, C_ACC);
    }
    if (t > 1150u) {
        int32_t w = gfx_text_w("V2.3", 1);
        gfx_text(120 - w / 2, land + 66, "V2.3", C_DIM, 1);
    }
}

static void boot_leds(uint32_t t)
{
    uint32_t i, lit = t < 1400u ? t * 17u / 1400u : 0u;
    for (i = 0; i < 16; i++) led(HB_LED_KEY(WHITE[i]), i < lit ? 1u : 0u);
    for (i = 0; i < 11; i++) led(HB_LED_KEY(BLACK[i]), 0);
    for (i = 0; i < 14; i++) led(i, 0);
}

void ui_draw(uint32_t full)
{
    now_ms = H->ms();
    seq_poll();
    if (glob_dirty && now_ms - glob_dirty > 3000u) { glob_dirty = 0; H->save(&G, sizeof G); }
    if (save_armed && now_ms - save_armed > 3000u) save_armed = 0;
    if (!full && now_ms - last_draw < 33u) return;
    last_draw = now_ms;
    if (booting) {
        if (!boot_started) { boot_started = 1; boot_ms = now_ms; }
        if (now_ms - boot_ms < BOOT_LEN) {
            draw_boot(now_ms - boot_ms);
            gfx_flush(full);
            boot_leds(now_ms - boot_ms);
            return;
        }
        booting = 0;
        full = 1;
    }
    if (follow && seq_playing) view_bar = (uint8_t)(seq_pos / NSTEP);
    if (view_bar >= bars()) view_bar = (uint8_t)(bars() - 1u);
    gfx_clear(C_BG);
    draw_header();
    draw_grid();
    draw_bars();
    draw_footer();
    if ((mode == M_MUTE || mode == M_SOLO) && !perf_held) draw_mute_help(); else draw_knobs();
    if (mode == M_UTIL) draw_util();
    draw_popup();
    gfx_flush(full);
    leds();
}
