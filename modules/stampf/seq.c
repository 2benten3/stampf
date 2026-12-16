/* SPDX-License-Identifier: GPL-3.0-only */
/* STAMPF's sequencer: the clock (its own, or MIDI clock in), the steps of the pattern playing, ratchets,
 * rolls, gates, MIDI out. The steps fire inside render(), 32 frames at a time, so the timing is the
 * audio's own. The main loop talks to it through a queue (notes, play, stop) and reads what it shows. */
#include "stampf.h"

pattern_t g_pat[NPAT];
volatile uint8_t seq_playing, seq_cur_pat, seq_next_pat;
volatile uint16_t seq_pos;
volatile uint16_t seq_mute, seq_solo;
volatile uint8_t seq_roll, seq_roll_part, seq_rec;
volatile uint8_t seq_flash[NPART];
volatile uint32_t seq_load, seq_load_peak;
volatile uint8_t seq_phase;                     /* 0..255 through the step playing (for recording) */
volatile uint16_t seq_ext_bpm;                  /* the tempo MIDI clock brings, x10 (0: none) */
volatile int8_t seq_lfo[NPART];

pattern_t *seq_pat_for_dsp(void) { return &g_pat[seq_cur_pat]; }

/* ---- main loop -> render */
enum { EV_NOTE, EV_PLAY, EV_STOP, EV_ARP, EV_ARP_CLEAR };
typedef struct { uint8_t kind, part, note, vel; } ev_t;
static ev_t evq[64];
static volatile uint8_t ev_w, ev_r;
static void ev_push(uint32_t kind, uint32_t part, uint32_t note, uint32_t vel)
{
    uint8_t w = ev_w, nw = (uint8_t)((w + 1u) & 63u);
    if (nw == ev_r) return;                     /* full: dropped */
    evq[w].kind = (uint8_t)kind; evq[w].part = (uint8_t)part;
    evq[w].note = (uint8_t)note; evq[w].vel = (uint8_t)vel;
    ev_w = nw;
}

/* ---- render -> main loop: MIDI out */
static uint32_t moq[128];
static volatile uint8_t mo_w, mo_r;
static void mo_push(uint32_t st, uint32_t d1, uint32_t d2)
{
    uint8_t w = mo_w, nw = (uint8_t)((w + 1u) & 127u);
    if (nw == mo_r) return;
    moq[w] = st << 16 | d1 << 8 | d2;
    mo_w = nw;
}

/* ---- the clock (render's own) */
static float step_len = 4009.0f;                /* frames of a 16th */
static float step_pos;                            /* frames into the step playing */
static int32_t cur = -1;                        /* the step playing, -1: before the first */
static float clk_t;                             /* frames since the last F8 out */
static int32_t gate_left[NPART];                /* frames to the gate's end, -1 held, 0 none */
static uint8_t midi_held[NPART];                /* the note out held on each part's channel, 255 none */
static uint8_t rat_left[NPART];
static float rat_int[NPART], rat_t[NPART];
static uint8_t rat_note[NPART], rat_vel[NPART];
static float roll_t;
static int32_t roll_anchor = -1;                /* RETRIG repeats the step where the key went down */
static const float RETRIG_STEPS[PF_RATES] = {4.0f, 2.0f, 1.3333333f, 1.0f, 0.6666667f, 0.5f, 0.25f};
static int16_t rec_skip[NPART];                 /* a step just recorded: not played again this pass */
static uint32_t frames;                         /* frames rendered, ever */
/* MIDI clock in */
static volatile uint32_t ext_ticks, ext_pending, ext_last_frame;
static float ext_tick_len = 1000.0f;
static float ext_delay;                         /* frames before a swung step fires */
static uint8_t ext_wait;

static const float DLY_MULT[7] = {0.5f, 1.0f, 1.3333333f, 2.0f, 3.0f, 4.0f, 6.0f};
static const float LFO_STEPS[LFO_RATES] = {0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f, 64.0f, 128.0f};
static const float ARP_MULT[5] = {0.5f, 1.0f, 1.3333333f, 2.0f, 4.0f};
static float lfo_steps;                         /* 16ths since PLAY (or since the start), for the LFOs */
/* the arpeggiator: the notes held, in the order played */
static uint8_t arp_note[16], arp_n, arp_down, arp_part, arp_vel = 100;
static uint32_t arp_i;
static float arp_t;

static uint32_t urand(void)
{
    static uint32_t s = 0x9E3779B9u;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return s;
}

static int part_audible(uint32_t p)
{
    if (seq_solo) return (seq_solo >> p) & 1u;
    return !((seq_mute >> p) & 1u);
}

static void note_out_off(uint32_t p)
{
    if (midi_held[p] != 255u) {
        if (G.midi_out & 1u) mo_push(0x80u | p, midi_held[p], 0);
        midi_held[p] = 255u;
    }
}

static void hit(uint32_t p, uint32_t note, uint32_t vel, uint32_t legato, float gate)
{
    dsp_trigger(p, note, vel, legato);
    seq_flash[p]++;
    if (G.midi_out & 1u) {
        uint8_t old = midi_held[p];
        mo_push(0x90u | p, note & 127u, vel & 127u);
        if (old != 255u && old != (note & 127u)) mo_push(0x80u | p, old, 0);
        midi_held[p] = (uint8_t)(note & 127u);
    }
    gate_left[p] = gate < 0.0f ? -1 : (int32_t)gate + 1;
}

/* the step s of every part */
static void fire(uint32_t s)
{
    const pattern_t *pat = &g_pat[seq_cur_pat];
    uint32_t n = (uint32_t)pat->bars * NSTEP, p;
    if (!n) n = NSTEP;
    for (p = 0; p < NPART; p++) {
        const step_t *st = &pat->step[p][s];
        const step_t *prev = &pat->step[p][s ? s - 1u : n - 1u];
        const step_t *next = &pat->step[p][s + 1u < n ? s + 1u : 0u];
        uint32_t ty = pat->part[p].type, melodic = (uint32_t)is_gated(ty) || ty == T_STAB, legato;
        float gate;
        if (rec_skip[p] == (int16_t)s) { rec_skip[p] = -1; continue; }
        if (!(st->fl & ST_ON) || !part_audible(p)) continue;
        if (seq_roll && (G.perf_all || p == seq_roll_part)) continue;   /* RETRIG plays it */
        if (ST_PROB(st->fl) && (urand() & 7u) < ST_PROB(st->fl)) continue;
        legato = is_gated(ty) && (prev->fl & ST_ON) && (prev->fl & ST_SLIDE) && gate_left[p] != 0;
        gate = step_len * 0.55f;
        if (melodic && (st->fl & ST_SLIDE) && (next->fl & ST_ON)) gate = -1.0f;
        hit(p, st->note, st->vel, legato, gate);
        rat_left[p] = 0;
        if (!melodic && ST_RAT(st->fl)) {
            uint32_t r = ST_RAT(st->fl) + 1u;
            rat_left[p] = (uint8_t)(r - 1u);
            rat_int[p] = step_len / (float)r;
            rat_t[p] = 0.0f;
            rat_note[p] = st->note;
            rat_vel[p] = (uint8_t)(st->vel * 7u / 8u);
        }
    }
}

static void advance(void)
{
    const pattern_t *pat = &g_pat[seq_cur_pat];
    int32_t n = (int32_t)pat->bars * NSTEP;
    if (n <= 0) n = NSTEP;
    cur++;
    if (cur >= n) {
        cur = 0;
        if (seq_next_pat != seq_cur_pat) {      /* a pattern change waits for the loop's end */
            seq_cur_pat = seq_next_pat;
        }
    }
    seq_pos = (uint16_t)cur;
    fire((uint32_t)cur);
}

static float step_dur(int32_t s)                /* swing: the even 16th longer, the odd one shorter */
{
    float sw = (float)G.swing * 0.01f;
    return (s & 1) ? step_len * 2.0f * (1.0f - sw) : step_len * 2.0f * sw;
}

static void stop_all(void)
{
    uint32_t p;
    for (p = 0; p < NPART; p++) {
        dsp_gate_off(p);
        gate_left[p] = 0;
        rat_left[p] = 0;
        note_out_off(p);
    }
}

void seq_midi_rt(uint32_t st)                   /* the audio interrupt, before render() */
{
    if (G.sync != 1u) return;
    if (st == 0xF8u) {
        uint32_t d = frames - ext_last_frame;
        ext_last_frame = frames;
        if (d > 50u && d < 20000u) ext_tick_len += ((float)d - ext_tick_len) * 0.1f;
        if (seq_playing) {
            ext_ticks++;
            if (ext_ticks % 6u == 0u) ext_pending++;
        }
    } else if (st == 0xFAu) {                   /* start: from the top */
        ext_ticks = 0;
        ext_pending = 1;
        ext_wait = 0;
        cur = -1;
        seq_playing = 1;
    } else if (st == 0xFBu) {
        seq_playing = 1;
    } else if (st == 0xFCu) {
        seq_playing = 0;
        ext_pending = 0;
        stop_all();
    }
}

static void take_events(void)
{
    while (ev_r != ev_w) {
        ev_t e = evq[ev_r];
        ev_r = (uint8_t)((ev_r + 1u) & 63u);
        if (e.kind == EV_NOTE) {
            if (e.vel) {
                uint32_t ty = g_pat[seq_cur_pat].part[e.part].type;
                hit(e.part, e.note, e.vel, 0, is_gated(ty) || ty == T_STAB ? -1.0f : step_len * 0.5f);
            } else {
                dsp_gate_off(e.part);
                gate_left[e.part] = 0;
                note_out_off(e.part);
            }
        } else if (e.kind == EV_ARP) {
            uint32_t i, k;
            if (e.vel) {
                if (G.arp_hold && !arp_down) { arp_n = 0; arp_i = 0; }   /* hold: a new chord after all were let go */
                if (!arp_n) arp_i = 0;
                arp_down++;
                arp_part = e.part;
                arp_vel = e.vel;
                for (i = 0; i < arp_n && arp_note[i] != e.note; i++) ;
                if (i == arp_n && arp_n < 16u) arp_note[arp_n++] = e.note;
            } else {
                if (arp_down) arp_down--;
                if (!G.arp_hold) {
                    for (i = 0; i < arp_n && arp_note[i] != e.note; i++) ;
                    if (i < arp_n) { for (k = i; k + 1u < arp_n; k++) arp_note[k] = arp_note[k + 1u]; arp_n--; }
                }
            }
        } else if (e.kind == EV_ARP_CLEAR) {
            arp_n = 0; arp_down = 0; arp_i = 0;
        } else if (e.kind == EV_PLAY) {
            lfo_steps = 0.0f;
            arp_t = 1e9f;
            cur = -1;
            step_pos = 0.0f;
            clk_t = 0.0f;
            roll_t = 0.0f;
            seq_playing = 1;
            if (G.midi_out & 2u) mo_push(0xFAu, 0, 0);
        } else if (e.kind == EV_STOP) {
            seq_playing = 0;
            stop_all();
            if (G.midi_out & 2u) mo_push(0xFCu, 0, 0);
        }
    }
}

/* the LFOs: one value a part, once a chunk, locked to the tempo */
static void lfos(uint32_t n)
{
    const pattern_t *pat = &g_pat[seq_cur_pat];
    uint32_t p;
    lfo_steps += (float)n / (step_len > 1.0f ? step_len : 1.0f);
    if (lfo_steps >= 1024.0f) lfo_steps -= 1024.0f;   /* 1024 = 8 x the longest: every cycle ends there */
    for (p = 0; p < NPART; p++) {
        const part_t *pt = &pat->part[p];
        float x, ph, v, d;
        uint32_t cyc;
        if (!pt->lfo_depth) { dsp_mod(p, 9u, 0.0f); seq_lfo[p] = 0; continue; }
        x = lfo_steps / LFO_STEPS[pt->lfo_rate < LFO_RATES ? pt->lfo_rate : 5u];
        cyc = (uint32_t)x;
        ph = x - (float)cyc;
        switch (pt->lfo_shape) {
        case 1:  v = 2.0f * ph - 1.0f; break;
        case 2:  v = 1.0f - 2.0f * ph; break;
        case 3:  v = ph < 0.5f ? 1.0f : -1.0f; break;
        case 4: {                               /* a new random value each cycle (sample and hold) */
            uint32_t h = (cyc + 1u) * 2654435761u ^ (p + 1u) * 2246822519u;
            h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
            v = (float)(h & 0xFFFFu) * (2.0f / 65535.0f) - 1.0f;
            break; }
        default: v = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph; break;
        }
        d = (float)pt->lfo_depth * (1.0f / 127.0f);
        seq_lfo[p] = (int8_t)(v * 64.0f * d);
        /* (v2: twice as deep as before: a full turn of the knob each way at the top) */
        if (pt->lfo_dest < 4u) dsp_mod(p, pt->lfo_dest, v * d);
        else if (pt->lfo_dest == 4u) dsp_mod(p, 4u, v * d * 12.0f);
        else if (pt->lfo_dest == 5u) dsp_mod(p, 5u, 1.0f - d * (0.5f - 0.5f * v));
        else if (pt->lfo_dest == 6u) dsp_mod(p, 6u, v * d * 4.0f);
        else dsp_mod(p, 7u, v * d);
    }
}

/* the arpeggiator: the next note of what is held */
static void arp_step(void)
{
    uint8_t s[16];
    uint32_t n = arp_n, i, j, oct = (uint32_t)G.arp_oct + 1u, total, k, note;
    if (!n) return;
    for (i = 0; i < n; i++) s[i] = arp_note[i];
    if (G.arp_mode != 4u)                       /* sorted, but "as played" */
        for (i = 1; i < n; i++)
            for (j = i; j > 0 && s[j - 1] > s[j]; j--) { uint8_t t = s[j]; s[j] = s[j - 1]; s[j - 1] = t; }
    total = n * oct;
    k = arp_i;
    switch (G.arp_mode) {
    case 1: k = total - 1u - k % total; break;
    case 2: if (total > 1u) { uint32_t per = 2u * total - 2u; k %= per; if (k >= total) k = per - k; } else k = 0; break;
    case 3: k = urand() % total; break;
    default: k %= total; break;
    }
    arp_i++;
    note = (uint32_t)s[k % n] + 12u * (k / n);
    if (note > 127u) note = 127u;
    hit(arp_part, note, arp_vel, 0, step_len * ARP_MULT[G.arp_rate < 5u ? G.arp_rate : 1u] * 0.5f);
    if (seq_rec && seq_playing && cur >= 0) {   /* recording: the arpeggio goes into the steps */
        step_t *st = &g_pat[seq_cur_pat].step[arp_part][cur];
        st->note = (uint8_t)note; st->vel = arp_vel; st->fl = (uint8_t)((st->fl & 7u) | ST_ON);
    }
}

static void arp_tick(uint32_t n)
{
    float iv;
    if (!G.arp_on || !arp_n) { arp_t = 1e9f; return; }
    iv = step_len * ARP_MULT[G.arp_rate < 5u ? G.arp_rate : 1u];
    arp_t += (float)n;
    if (arp_t >= iv) {
        arp_t -= iv;
        if (arp_t > iv) arp_t = 0.0f;          /* the first note comes at once */
        arp_step();
    }
}

/* one chunk of up to 32 frames: what fires in it fires at its start */
static void chunk(uint32_t n)
{
    uint32_t p;
    lfos(n);
    arp_tick(n);
    if (seq_playing) {
        if (G.sync == 1u) {
            while (ext_pending) {
                if (ext_wait) {                 /* a swung step waits */
                    ext_delay -= (float)n;
                    if (ext_delay > 0.0f) break;
                    ext_wait = 0;
                    ext_pending--;
                    advance();
                    step_pos = 0.0f;
                    continue;
                }
                if (((cur + 1) & 1) && G.swing > 50u) {
                    ext_delay = ((float)G.swing * 0.01f - 0.5f) * 2.0f * ext_tick_len * 6.0f;
                    ext_wait = 1;
                    continue;
                }
                ext_pending--;
                advance();
                step_pos = 0.0f;
            }
            step_len = ext_tick_len * 6.0f;
        } else {
            if (cur < 0) { advance(); step_pos = 0.0f; }
            else {
                step_pos += (float)n;
                if (step_pos >= step_dur(cur)) { step_pos -= step_dur(cur); advance(); }
            }
            if (G.midi_out & 2u) {              /* MIDI clock out, 24 a beat */
                clk_t += (float)n;
                while (clk_t >= step_len * (1.0f / 6.0f)) { clk_t -= step_len * (1.0f / 6.0f); mo_push(0xF8u, 0, 0); }
            }
        }
        {
            float d = step_dur(cur < 0 ? 0 : cur);
            float ph = step_pos / (d > 1.0f ? d : 1.0f);
            seq_phase = (uint8_t)(ph >= 1.0f ? 255.0f : ph * 255.0f);
        }
        /* ratchets */
        for (p = 0; p < NPART; p++) {
            if (!rat_left[p]) continue;
            rat_t[p] += (float)n;
            if (rat_t[p] >= rat_int[p]) {
                rat_t[p] -= rat_int[p];
                rat_left[p]--;
                hit(p, rat_note[p], rat_vel[p], 0, rat_int[p] * 0.5f);
            }
        }
        /* RETRIG (the PERFORM key): the step where the key went down, over and over, at its rate;
         * the part selected, or every part (a beat repeat) */
        if (seq_roll) {
            float iv = step_len * RETRIG_STEPS[G.perf_rate < PF_RATES ? G.perf_rate : 3u];
            uint32_t rp = seq_roll_part < NPART ? seq_roll_part : 0u, q;
            if (roll_anchor < 0) roll_anchor = cur < 0 ? 0 : cur;
            roll_t += (float)n;
            if (roll_t >= iv) {
                roll_t -= iv;
                if (roll_t > iv) roll_t = 0.0f;
                for (q = 0; q < NPART; q++) {
                    const step_t *st = &g_pat[seq_cur_pat].step[q][roll_anchor];
                    if (!G.perf_all && q != rp) continue;
                    if (!part_audible(q)) continue;
                    if (G.perf_all && !(st->fl & ST_ON)) continue;
                    hit(q, st->note, st->vel > 20u ? st->vel : 100u, 0, iv * 0.5f);
                }
            }
        } else {
            roll_t = 1e9f;                      /* the first hit comes at once */
            roll_anchor = -1;
        }
    }
    /* gates */
    for (p = 0; p < NPART; p++) {
        if (gate_left[p] > 0) {
            gate_left[p] -= (int32_t)n;
            if (gate_left[p] <= 0) {
                gate_left[p] = 0;
                dsp_gate_off(p);
                note_out_off(p);
            }
        }
    }
}

void seq_render(int32_t *out, uint32_t n)
{
    float l[32], r[32];
    uint32_t done = 0, i, t0 = H->ticks();
    take_events();
    if (G.sync != 1u) step_len = 661500.0f / (float)(G.bpm ? G.bpm : 120u);
    else seq_ext_bpm = (uint16_t)(1102500.0f / ext_tick_len);   /* x10 */
    dsp_dly_len = (uint32_t)(step_len * DLY_MULT[G.dly_div < 7u ? G.dly_div : 3u]);
    while (done < n) {
        uint32_t m = n - done > 32u ? 32u : n - done;
        for (i = 0; i < m; i++) l[i] = r[i] = 0.0f;
        chunk(m);
        dsp_render(l, r, m);
        for (i = 0; i < m; i++) {
            out[2u * (done + i)] += (int32_t)(l[i] * 30000.0f);
            out[2u * (done + i) + 1u] += (int32_t)(r[i] * 30000.0f);
        }
        done += m;
    }
    frames += n;
    {
        uint32_t dt = H->ticks() - t0, budget = n * 544u;
        if (budget) {
            seq_load = dt * 1000u / budget;
            /* the CPU guard: fm1-dock stops a module that is too slow for 64 blocks in a row; past 85 % the
             * quietest voice fades out at the next block (two past 100 %), so it never comes to that */
            if (seq_load > 850u) dsp_shed = seq_load > 1000u ? 2u : 1u;
            if (seq_load > seq_load_peak) seq_load_peak = seq_load;
            else seq_load_peak -= (seq_load_peak - seq_load + 255u) >> 8;
        }
    }
}

/* ---- the main loop's side */
void seq_init(void)
{
    uint32_t p;
    for (p = 0; p < NPART; p++) { midi_held[p] = 255u; rec_skip[p] = -1; }
    seq_cur_pat = seq_next_pat = G.pat < NPAT ? G.pat : 0u;
    seq_playing = 0;
    seq_roll = 0;
}

void seq_play(uint32_t on)
{
    if (G.sync == 1u) return;                   /* MIDI clock in starts and stops it */
    ev_push(on ? EV_PLAY : EV_STOP, 0, 0, 0);
}

void seq_set_pattern(uint32_t p)
{
    if (p >= NPAT) return;
    seq_next_pat = (uint8_t)p;
    if (!seq_playing) seq_cur_pat = (uint8_t)p;
    G.pat = (uint8_t)p;
}

void seq_live_note(uint32_t part, uint32_t note, uint32_t vel)
{
    if (part >= NPART) return;
    ev_push(EV_NOTE, part, note, vel);
    if (vel && seq_rec && seq_playing) {        /* live recording: to the nearest step */
        pattern_t *pat = &g_pat[seq_cur_pat];
        uint32_t len = (uint32_t)pat->bars * NSTEP, s = seq_pos;
        step_t *st;
        if (!len) len = NSTEP;
        if (seq_phase > 128u) {
            s = s + 1u >= len ? 0u : s + 1u;
            rec_skip[part] = (int16_t)s;        /* heard now: not again when the step comes */
        }
        st = &pat->step[part][s];
        st->note = (uint8_t)note;
        st->vel = (uint8_t)vel;
        st->fl = (uint8_t)((st->fl & 7u) | ST_ON);
    }
}

void seq_arp_key(uint32_t part, uint32_t note, uint32_t vel)
{
    if (part < NPART) ev_push(EV_ARP, part, note & 127u, vel);
}

void seq_arp_clear(void)
{
    ev_push(EV_ARP_CLEAR, 0, 0, 0);
}

void seq_poll(void)
{
    while (mo_r != mo_w) {
        uint32_t m = moq[mo_r];
        mo_r = (uint8_t)((mo_r + 1u) & 127u);
        H->midi_send(m >> 16, (m >> 8) & 0xFFu, m & 0xFFu);
    }
}
