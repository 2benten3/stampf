/* SPDX-License-Identifier: GPL-3.0-only */
/* STAMPF: a 10-part groovebox for fm1-dock, after the Korg electribe 2, for tekno, tribe and acid.
 * Shared types and the calls between its files:
 *   dsp.c    the 32 engines, each part's EQ, filter and pan, the master and PERFORM effects (audio interrupt)
 *   seq.c    the clock, the steps, the event queues (audio interrupt + main loop)
 *   ui.c     keys, knobs, pages, the screen (main loop)
 *   gfx.c    a 4-bit framebuffer, the font, the icons; sends only what changed
 *   store.c  patterns and settings in flash, the factory pattern
 *   stampf.c the module descriptor: what fm1-dock calls
 * Rules of the chip (fm1-dock docs/RULES.md): no double (every literal ends in f), no 64-bit division,
 * render() never waits and calls nothing of the host's. */
#ifndef STAMPF_H
#define STAMPF_H
#include <stdint.h>
#include "hb_module.h"

#define SR        44100
#define NPART     10
#define NSTEP     16                            /* steps a bar */
#define NBAR      8                             /* bars a pattern, at most */
#define NSLOT     (NSTEP * NBAR)                /* 128 steps a part */
#define NPAT      16                            /* patterns in the set */

/* the engines a part can be */
enum { T_KICK, T_SNARE, T_CLAP, T_HAT, T_PERC, T_ACID, T_STAB, T_NOISE,
       T_DRONE, T_RUMBLE, T_METAL, T_VOX,
       T_K909, T_KGAB, T_K808, T_RIM, T_COWBELL, T_TOM, T_SHAKER, T_CYMBAL,
       T_SUB, T_REESE, T_FMBASS, T_ACIDSQ, T_HOOVER, T_MALLET, T_ZAP, T_BLEEP,
       T_TABLA, T_IMPACT, T_WIND, T_BITS, NTYPE };   /* (new ones go at the end: saved sets keep their numbers) */

/* a step: fl's bits */
#define ST_ON     0x80u
#define ST_SLIDE  0x40u                         /* melodic: glide into the next step, the gate held */
#define ST_RAT(f) (((f) >> 3) & 3u)             /* drums: ratchet 0..3 = 1..4 hits */
#define ST_PROB(f) ((f) & 7u)                   /* 0 = 100 %, 7 = 12 %: chance (8 - p) / 8 */
typedef struct { uint8_t note, vel, fl; } step_t;

/* a part's sound: p[0..3] the type's own knobs (page A), then page B */
typedef struct {
    uint8_t type;
    uint8_t p[4];
    uint8_t level, drive, send;
    uint8_t lfo_rate;                           /* 0..8: 1/32 1/16 1/8 1/4 1/2 1 2 4 8 bars, with the tempo */
    uint8_t lfo_depth;                          /* 0..127, 0: off */
    uint8_t lfo_dest;                           /* 0..3 the knobs of page A, 4 pitch, 5 level, 6 cutoff, 7 pan */
    uint8_t lfo_shape;                          /* 0 triangle, 1 ramp up, 2 ramp down, 3 square, 4 random */
    uint8_t verb;                               /* the reverb send, 0..127 */
    uint8_t eq_low, eq_mid, eq_freq, eq_high;   /* the EQ: gains 64 = 0 dB (0 -18 dB, 127 +12 dB); the mid's place */
    uint8_t flt_type;                           /* 0 off, 1 low-pass, 2 high-pass, 3 band-pass */
    uint8_t flt_cut, flt_res;                   /* 0..127 */
    uint8_t pan;                                /* 64 the middle */
} part_t;
#define LFO_RATES 9
#define LFO_DESTS 8
#define LFO_SHAPES 5
#define PART_BYTES 21                           /* a part_t in the saved set */

typedef struct {
    part_t part[NPART];
    uint8_t bars;                               /* 1..8 */
    uint8_t pad[3];
    step_t step[NPART][NSLOT];
} pattern_t;

/* global settings: the flash's settings record (<= 240 bytes) */
typedef struct {
    uint32_t magic;
    uint8_t bpm;                                /* 60..250 */
    uint8_t swing;                              /* 50..75 (%) */
    uint8_t pat;                                /* the pattern played at start */
    uint8_t sync;                               /* 0 internal clock, 1 MIDI clock in */
    uint8_t midi_out;                           /* bit 0 notes, bit 1 clock and start / stop */
    uint8_t note_in;                            /* 1: MIDI notes play / record the parts */
    uint8_t volume;                             /* 0..127 */
    uint8_t dly_div;                            /* index into the delay's divisions */
    uint8_t dly_fb;                             /* 0..127 */
    uint8_t dly_mix;                            /* 0..127 */
    uint8_t drive;                              /* master drive 0..127 */
    uint8_t ver;                                /* 2: the fields below are set */
    uint8_t arp_on;                             /* the arpeggiator plays what KEYS holds */
    uint8_t arp_mode;                           /* 0 up, 1 down, 2 up-down, 3 random, 4 as played */
    uint8_t arp_rate;                           /* 0 1/32, 1 1/16, 2 1/8T, 3 1/8, 4 1/4 */
    uint8_t arp_oct;                            /* 0..3: 1..4 octaves */
    uint8_t arp_hold;                           /* 1: the notes stay after the keys are let go */
    uint8_t verb_time;                          /* 0..127 (ver 3) */
    uint8_t verb_mix;                           /* 0..127 */
    uint8_t perf_mode;                          /* the PERFORM key (ver 4): see PF_ below */
    uint8_t perf_rate;                          /* RETRIG: 0..6 = 1/4 1/8 1/8T 1/16 1/16T 1/32 1/64 */
    uint8_t perf_amt;                           /* 0..127: how hard */
    uint8_t perf_all;                           /* RETRIG: 0 the part selected, 1 every part */
    uint8_t spk;                                /* 1: SPEAKER mode, for the FM-1's own speaker (0 in older settings: off) */
    uint8_t res[4];
} glob_t;
#define GLOB_MAGIC 0x314B5453u                  /* "STK1" */
enum { PF_RETRIG, PF_DISTORT, PF_CRUSH, PF_HIPASS, PF_LOPASS, PF_DUB, PF_WASH, PF_MODES };
#define PF_RATES 7

extern pattern_t g_pat[NPAT];
extern glob_t G;
extern const hb_host_t *H;

/* ---- dsp.c (render side unless said) */
void dsp_init(void);
void dsp_trigger(uint32_t part, uint32_t note, uint32_t vel, uint32_t legato);   /* a hit / a note on */
void dsp_gate_off(uint32_t part);               /* melodic parts let go */
void dsp_choke(uint32_t part);                  /* fade out fast */
void dsp_render(float *l, float *r, uint32_t n);   /* n <= 32: adds the parts and the effects */
void dsp_all_off(void);
void dsp_mod(uint32_t part, uint32_t dest, float v);   /* the LFO: dest 0..3 knob (+-1), 4 semitones, 5 level factor,
                                                          6 cutoff octaves, 7 pan (+-1); 9 none */
extern volatile uint8_t dsp_shed;               /* the CPU guard: voices to fade out at the next block (seq.c sets it) */
extern volatile uint8_t dsp_perf;               /* the PERFORM effect sounding: PF_ + 1, 0 none (main loop sets it) */
extern volatile uint8_t dsp_filter;             /* the DJ filter, 0..127, 64 off (not kept: a performance knob) */
extern volatile uint32_t dsp_dly_len;           /* the delay in frames (seq.c sets it from the tempo) */

/* ---- seq.c */
void seq_init(void);
void seq_render(int32_t *out, uint32_t n);      /* the audio interrupt: clock, steps, dsp, out */
void seq_midi_rt(uint32_t st);                  /* F8 FA FB FC, in the audio interrupt */
void seq_play(uint32_t on);                     /* main loop */
void seq_live_note(uint32_t part, uint32_t note, uint32_t vel);   /* main loop: keys / MIDI play a part */
void seq_poll(void);                            /* main loop: MIDI out, recording */
void seq_set_pattern(uint32_t p);               /* main loop: now, or at the loop's end when playing */
extern volatile uint8_t seq_playing, seq_cur_pat, seq_next_pat;
extern volatile uint16_t seq_pos;               /* the step playing, 0 .. bars * 16 - 1 */
extern volatile uint16_t seq_mute, seq_solo;    /* bit per part */
extern volatile uint8_t seq_roll;               /* 1: the PERFORM key's RETRIG is held */
extern volatile uint8_t seq_roll_part;
extern volatile uint8_t seq_flash[NPART];       /* counts up at every hit, for the LEDs and the screen */
extern volatile uint8_t seq_rec;                /* live recording into the pattern */
extern volatile uint32_t seq_load;              /* render's last time, in 1/1000 of a block */
extern volatile uint32_t seq_load_peak;         /* its peak, slowly let go: what the CPU page shows */
extern volatile int8_t seq_lfo[NPART];          /* each part's LFO now, -64..64 (0: off), for the screen */
void seq_arp_key(uint32_t part, uint32_t note, uint32_t vel);   /* main loop: KEYS with the arpeggiator on; vel 0 up */
void seq_arp_clear(void);                       /* main loop: the arpeggiator lets go of everything */
extern volatile uint16_t seq_ext_bpm;           /* the tempo MIDI clock brings, x10 (0: none) */
extern volatile uint8_t seq_phase;

/* ---- store.c */
void store_factory(void);                       /* the factory set into g_pat */
int store_load(void);                           /* 0: the set from flash */
int store_save(void);                           /* 0: saved */
void pattern_default(pattern_t *p);
void part_default(part_t *pt, uint32_t type);
uint8_t default_note(uint32_t type);
int is_melodic(uint32_t type);                  /* plays tunes: the keys follow its note */
int is_gated(uint32_t type);                    /* held while the key or the gate is: slides, legato */

/* ---- gfx.c (main loop) */
void gfx_clear(uint32_t c);
void gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c);
void gfx_frame(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c);
void gfx_pixel(int32_t x, int32_t y, uint32_t c);
int32_t gfx_text(int32_t x, int32_t y, const char *s, uint32_t c, int32_t scale);   /* returns the end x */
int32_t gfx_text_w(const char *s, int32_t scale);
void gfx_icon(int32_t x, int32_t y, uint32_t type, uint32_t c);
void gfx_logo(int32_t x, int32_t y, uint32_t c);
void gfx_logo_s(int32_t x, int32_t y, uint32_t c, int32_t scale);
void gfx_flush(uint32_t full);                  /* only the bands that changed go to the panel */

/* colours (gfx.c's palette) */
enum { C_BG, C_PANEL, C_OFF, C_DIM, C_MID, C_LIGHT, C_WHITE, C_ACC, C_ACCDIM, C_RED, C_REDDIM, C_GRID, C_ACC2,
       C_PLAYCOL, C_14, C_15 };

/* ---- ui.c */
void ui_init(void);
void ui_event(uint32_t ev, int32_t arg);
void ui_draw(uint32_t full);
void ui_popup(const char *s, uint32_t ms);
extern volatile uint8_t ui_part;                /* the part selected */

/* small helpers */
static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
void str_num(char *b, int32_t v);               /* decimal, with '-' */
void str_cat(char *d, const char *s);
const char *type_name(uint32_t t);
const char *param_name(uint32_t type, uint32_t k);   /* k 0..3: page A, 4..7: page B */
void param_text(char *b, uint32_t type, uint32_t k, uint32_t v);
#endif
