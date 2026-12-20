/* SPDX-License-Identifier: GPL-3.0-only */
/* STAMPF: what fm1-dock calls. The module owns the whole screen and every key and button (HOME held
 * 1.5 s still opens fm1-dock's picker), and takes MIDI clock in the audio interrupt.
 *
 * MIDI in (OPTIONS > MIDI CH ALL, fm1-dock's default):
 *   channels 1-10     notes play / record parts 1-10; CC 74 71 73 72 their knobs 1-4 (page A), CC 7 level,
 *                     CC 1 (mod wheel) the LFO's depth, CC 91 reverb send, CC 94 delay send
 *   channel 16        notes 36-45 hit parts 1-10 (a drum pad)
 *   program change    the pattern (0-15), on any channel
 *   clock, start, stop with GLOBAL > SYNC MIDI
 * MIDI out (GLOBAL page B > MIDI OUT): each part's notes on its channel 1-10, and / or clock and start / stop. */
#include "stampf.h"

const hb_host_t *H;
glob_t G;

static void glob_default(void)
{
    uint32_t i;
    G.magic = GLOB_MAGIC;
    G.bpm = 165; G.swing = 50; G.pat = 0; G.sync = 0; G.midi_out = 0; G.note_in = 1;
    G.volume = 112; G.dly_div = 4; G.dly_fb = 60; G.dly_mix = 70; G.drive = 15;
    for (i = 0; i < sizeof G.res; i++) G.res[i] = 0;
    G.spk = 0;
    G.ver = 0;
}

static void glob_upgrade(void)                  /* settings from before the arpeggiator */
{
    if (G.ver >= 2u) return;
    G.ver = 2;
    G.arp_on = 0; G.arp_mode = 0; G.arp_rate = 1; G.arp_oct = 0; G.arp_hold = 0;
}

static void glob_upgrade3(void)                 /* settings from before the reverb */
{
    if (G.ver >= 3u) return;
    G.ver = 3;
    G.verb_time = 80; G.verb_mix = 70;
}

static void glob_upgrade4(void)                 /* settings from before the PERFORM key */
{
    if (G.ver >= 4u) return;
    G.ver = 4;
    G.perf_mode = PF_RETRIG; G.perf_rate = 3; G.perf_amt = 80; G.perf_all = 0;
}

static int init(const hb_host_t *h)
{
    H = h;
    if (H->load(&G, sizeof G) != 0 || G.magic != GLOB_MAGIC || G.bpm < 60u || G.swing < 50u || G.swing > 75u)
        glob_default();
    if (G.dly_div > 6u) G.dly_div = 4;
    glob_upgrade();
    glob_upgrade3();
    glob_upgrade4();
    if (G.perf_mode >= PF_MODES) G.perf_mode = PF_RETRIG;
    if (G.perf_rate >= PF_RATES) G.perf_rate = 3;
    if (G.arp_mode > 4u) G.arp_mode = 0;
    if (G.arp_rate > 4u) G.arp_rate = 1;
    if (G.arp_oct > 3u) G.arp_oct = 0;
    if (G.spk > 1u) G.spk = 0;
    G.arp_on = 0;                               /* it starts off, every time */
    store_factory();
    if (store_load() != 0) store_factory();
    dsp_init();
    seq_init();
    ui_init();
    H->log("stampf: ready");
    return 0;
}

static void release(void)
{
    seq_playing = 0;
    dsp_all_off();
}

static void midi(uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t kind = st & 0xF0u, ch = st & 0x0Fu;
    if (st >= 0xF8u) { seq_midi_rt(st); return; }   /* from the audio interrupt */
    if (kind == 0xC0u) { seq_set_pattern(d1 & 15u); return; }
    if (kind == 0x90u || kind == 0x80u) {
        uint32_t vel = kind == 0x90u ? d2 : 0u;
        if (!G.note_in) return;
        if (ch < NPART) seq_live_note(ch, d1, vel);
        else if (ch == 15u && d1 >= 36u && d1 < 36u + NPART) seq_live_note(d1 - 36u, 60u, vel);
        return;
    }
    if (kind == 0xB0u) {
        part_t *pa;
        if (d1 == 120u || d1 == 123u) { dsp_all_off(); return; }
        if (ch >= NPART) return;
        pa = &g_pat[seq_cur_pat].part[ch];
        d2 &= 127u;
        if (d1 == 74u) pa->p[0] = (uint8_t)d2;
        else if (d1 == 71u) pa->p[1] = (uint8_t)d2;
        else if (d1 == 73u) pa->p[2] = (uint8_t)d2;
        else if (d1 == 72u) pa->p[3] = (uint8_t)d2;
        else if (d1 == 7u) pa->level = (uint8_t)d2;
        else if (d1 == 1u) pa->lfo_depth = (uint8_t)d2;   /* the mod wheel: the part's LFO depth */
        else if (d1 == 91u) pa->verb = (uint8_t)d2;
        else if (d1 == 94u) pa->send = (uint8_t)d2;
    }
}

static void note(uint32_t ch, uint32_t key, uint32_t vel) { midi((vel ? 0x90u : 0x80u) | (ch & 15u), key, vel); }
static void cc(uint32_t ch, uint32_t num, uint32_t val) { midi(0xB0u | (ch & 15u), num, val); }
static void render(int32_t *out, uint32_t n) { seq_render(out, n); }
static void ui(uint32_t ev, int32_t arg) { ui_event(ev, arg); }
static void draw(uint32_t full) { ui_draw(full); }

HB_DESC = {HB_ABI, "STAMPF", init, release, note, cc, render, ui, draw, 0, 0,
           HB_F_SCREEN | HB_F_PANEL | HB_F_MIDI_RT, midi, 0};
