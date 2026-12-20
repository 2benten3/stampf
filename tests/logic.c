/* Checks of the sequencer and the panel, on the computer. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "stampf.h"
const char *type_name(uint32_t t);

int sim_init(void);
int32_t *sim_audio(void);
void sim_render(uint32_t n);
void sim_event(uint32_t ev, int32_t arg);
void sim_draw(uint32_t full);
void sim_midi(uint32_t st, uint32_t d1, uint32_t d2);

static uint32_t t_ms;
static uint8_t banks[10][8176];
static int bank_len[10];
static uint8_t settings[240];
static int settings_n = -1;
static uint32_t midi_log[4096];
static int midi_n;

uint32_t js_ms(void) { return t_ms; }
void js_blit(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *px) { (void)x; (void)y; (void)w; (void)h; (void)px; }
void js_led(uint32_t id, uint32_t on) { (void)id; (void)on; }
void js_midi_out(uint32_t st, uint32_t d1, uint32_t d2) { if (midi_n < 4096) midi_log[midi_n++] = st << 16 | d1 << 8 | d2; }
void js_log(const char *s) { (void)s; }
int js_bank_load(uint32_t idx, void *p, uint32_t n)
{
    if (idx >= 10 || !bank_len[idx]) return -1;
    if (n) memcpy(p, banks[idx], n < (uint32_t)bank_len[idx] ? n : (uint32_t)bank_len[idx]);
    return bank_len[idx];
}
int js_bank_save(uint32_t idx, const void *p, uint32_t n)
{
    if (idx >= 10) return -1;
    if (!n) { bank_len[idx] = 0; return 0; }
    memcpy(banks[idx], p, n); bank_len[idx] = (int)n; return 0;
}
int js_set_load(void *p, uint32_t n) { if (settings_n < 0) return -1; memcpy(p, settings, n); return 0; }
void js_set_save(const void *p, uint32_t n) { memcpy(settings, p, n); settings_n = (int)n; }

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void btn(uint32_t id) { sim_event(HB_EV_BTN_DOWN | id, 0); sim_event(HB_EV_BTN_UP | id, 0); }
static void run(uint32_t frames) { while (frames) { uint32_t n = frames > 256 ? 256 : frames; sim_render(n); frames -= n; t_ms += n * 1000 / 44100; sim_draw(0); } }

int main(void)
{
    static pattern_t saved[NPAT];
    uint32_t i;
    sim_init();
    sim_draw(1);

    /* a step: on at press, stays on at release; pressed again and released: off */
    sim_event(HB_EV_KEY_DOWN | 2, 0); sim_event(HB_EV_KEY_UP | 2, 0);         /* white key 2 = step 2 of part 1 */
    CHECK(g_pat[0].step[0][1].fl & ST_ON, "step 2 on");
    sim_event(HB_EV_KEY_DOWN | 2, 0); sim_event(HB_EV_KEY_UP | 2, 0);
    CHECK(!(g_pat[0].step[0][1].fl & ST_ON), "step 2 off again");
    /* held and turned: stays on, the velocity changed */
    sim_event(HB_EV_KEY_DOWN | 2, 0); sim_event(HB_EV_ENC | HB_ENC_KNOB2, -5);
    sim_event(HB_EV_KEY_UP | 2, 0);
    CHECK((g_pat[0].step[0][1].fl & ST_ON) && g_pat[0].step[0][1].vel == 76, "held step edited: vel %u", g_pat[0].step[0][1].vel);

    /* the clock: at 120 BPM a 16th is 5512.5 frames; after 1 s we are on step 8 or 9 */
    G.bpm = 120;
    btn(HB_BTN_PLAY);
    run(44100);
    CHECK(seq_playing && (seq_pos == 8 || seq_pos == 7), "1 s at 120: step %u", seq_pos);
    /* a pattern change waits for the loop's end */
    sim_event(HB_EV_ENC | HB_ENC_PRESETS, 1);
    CHECK(seq_cur_pat == 0 && seq_next_pat == 1, "queued");
    run(44100 * 4);
    CHECK(seq_cur_pat == 1, "switched at the loop's end (%u)", seq_cur_pat);
    btn(HB_BTN_PLAY);
    run(512);
    CHECK(!seq_playing, "stopped");

    /* bars: 2 -> 4 repeats bars 1-2 into 3-4 */
    sim_event(HB_EV_ENC | HB_ENC_PRESETS, -1);
    btn(HB_BTN_GLO);
    sim_event(HB_EV_ENC | HB_ENC_KNOB3, 2); sim_event(HB_EV_ENC | HB_ENC_KNOB3, 2);
    CHECK(g_pat[0].bars == 4, "bars %u", g_pat[0].bars);
    CHECK(memcmp(g_pat[0].step[5], g_pat[0].step[5] + 32, 32 * sizeof(step_t)) == 0, "bars 3-4 copied from 1-2");
    btn(HB_BTN_GLO);

    /* MIDI out notes */
    G.midi_out = 1;
    midi_n = 0;
    btn(HB_BTN_PLAY); run(44100); btn(HB_BTN_PLAY); run(2048);
    {
        int ons = 0, offs = 0;
        for (i = 0; i < (uint32_t)midi_n; i++) {
            uint32_t st = midi_log[i] >> 16;
            if ((st & 0xF0) == 0x90) ons++;
            if ((st & 0xF0) == 0x80) offs++;
        }
        CHECK(ons > 10 && offs >= ons - 2, "midi notes on %d off %d", ons, offs);
    }
    G.midi_out = 0;

    /* MIDI clock in: 24 a beat at 140 BPM, start, 2 beats: 8 steps */
    G.sync = 1;
    sim_midi(0xFA, 0, 0);
    for (i = 0; i < 48; i++) {
        uint32_t f = 44100 * 60 / (140 * 24);
        sim_midi(0xF8, 0, 0);
        run(f);
    }
    CHECK(seq_playing && seq_pos >= 7 && seq_pos <= 8, "ext clock: step %u", seq_pos);
    CHECK(seq_ext_bpm > 1350 && seq_ext_bpm < 1450, "ext bpm %u", seq_ext_bpm);
    sim_midi(0xFC, 0, 0);
    CHECK(!seq_playing, "ext stop");
    G.sync = 0;

    /* mute: SCL, white key 1 mutes part 1 */
    btn(HB_BTN_SEL);
    sim_event(HB_EV_KEY_DOWN | 0, 0); sim_event(HB_EV_KEY_UP | 0, 0);
    CHECK(seq_mute == 1, "mute %u", seq_mute);
    sim_event(HB_EV_KEY_DOWN | 0, 0);
    btn(HB_BTN_SEL);

    /* type change keeps the notes sensible */
    sim_event(HB_EV_KEY_DOWN | 1, 0);            /* part 1 */
    sim_event(HB_EV_ENC | HB_ENC_ALGORITHM, 2);  /* KICK -> KICK808: the kicks are together */
    CHECK(g_pat[0].part[0].type == T_K808, "next to KICK: %s", type_name(g_pat[0].part[0].type));
    sim_event(HB_EV_ENC | HB_ENC_ALGORITHM, 4);  /* -> KICK909 -> 909 DIST */
    CHECK(g_pat[0].part[0].type == T_KGAB && strcmp(type_name(T_KGAB), "909 DIST") == 0, "then %s", type_name(g_pat[0].part[0].type));
    sim_event(HB_EV_ENC | HB_ENC_ALGORITHM, 24); /* 12 on: ACID, after SUB */
    CHECK(g_pat[0].part[0].type == T_ACID, "type %s", type_name(g_pat[0].part[0].type));
    sim_event(HB_EV_ENC | HB_ENC_ALGORITHM, 100); /* the end: BITS, and no further */
    CHECK(g_pat[0].part[0].type == T_BITS, "last %s", type_name(g_pat[0].part[0].type));
    sim_event(HB_EV_ENC | HB_ENC_ALGORITHM, -32); /* back to ACID */
    CHECK(g_pat[0].part[0].type == T_ACID, "back %s", type_name(g_pat[0].part[0].type));
    CHECK(g_pat[0].step[0][3].note == 45, "note follows the type %u", g_pat[0].step[0][3].note);

    /* save, change, load */
    t_ms += 10000; sim_draw(0);
    btn(HB_BTN_SAVE); btn(HB_BTN_SAVE);
    memcpy(saved, g_pat, sizeof saved);
    g_pat[3].step[2][7].fl = ST_ON; g_pat[3].bars = 3;
    sim_init();
    CHECK(memcmp(saved, g_pat, sizeof saved) == 0, "the set comes back as saved");

    /* the tools: DOUBLE and CLEAR PART */
    printf("before double: pat %u bars %u\n", seq_cur_pat, g_pat[seq_cur_pat].bars);
    btn(HB_BTN_ENV); sim_event(HB_EV_KEY_DOWN | 9, 0);    /* white key 6: DOUBLE */
    CHECK(g_pat[0].bars == 8, "double: %u bars", g_pat[0].bars);
    btn(HB_BTN_ENV); sim_event(HB_EV_KEY_DOWN | 0, 0);    /* white key 1: CLR PART */
    for (i = 0; i < NSLOT; i++) if (g_pat[0].step[ui_part][i].fl) break;
    CHECK(i == NSLOT, "cleared");

    /* the LFO: its page, depth on knob 2, the value moves */
    btn(HB_BTN_LFO);
    sim_event(HB_EV_KEY_DOWN | 13, 0);           /* part 6 */
    sim_event(HB_EV_ENC | HB_ENC_KNOB2, 20);
    CHECK(g_pat[0].part[5].lfo_depth == 124, "lfo depth %u", g_pat[0].part[5].lfo_depth);
    sim_event(HB_EV_ENC | HB_ENC_KNOB1, -20);    /* the fastest: 1/32 */
    {
        int lo = 99, hi = -99, k;
        for (k = 0; k < 40; k++) { run(256); if (seq_lfo[5] < lo) lo = seq_lfo[5]; if (seq_lfo[5] > hi) hi = seq_lfo[5]; }
        CHECK(hi - lo > 30, "lfo moves %d..%d", lo, hi);
    }
    btn(HB_BTN_LFO);

    /* the arpeggiator: KEYS, ARP on, two keys held: notes go out one after the other */
    G.midi_out = 1; midi_n = 0;
    btn(HB_BTN_ARP);                             /* KEYS */
    btn(HB_BTN_ARP);                             /* ARP on */
    CHECK(G.arp_on, "arp on");
    sim_event(HB_EV_KEY_DOWN | 7, 100); sim_event(HB_EV_KEY_DOWN | 14, 100);   /* C and G */
    run(44100);
    {
        int ons = 0, a = 0, b = 0, first = -1;
        for (i = 0; i < (uint32_t)midi_n; i++)
            if ((midi_log[i] >> 16 & 0xF0) == 0x90) {
                int nt = (int)(midi_log[i] >> 8 & 0x7F);
                ons++;
                if (first < 0) first = nt;
                if (nt == first) a++; else b++;
            }
        CHECK(ons >= 6 && a > 0 && b > 0, "arp notes %d (%d / %d)", ons, a, b);
    }
    sim_event(HB_EV_KEY_UP | 7, 0); sim_event(HB_EV_KEY_UP | 14, 0);
    midi_n = 0; run(22050);
    {
        int ons = 0;
        for (i = 0; i < (uint32_t)midi_n; i++) if ((midi_log[i] >> 16 & 0xF0) == 0x90) ons++;
        CHECK(ons == 0, "arp stops when let go (%d)", ons);
    }
    btn(HB_BTN_SEQ);
    G.midi_out = 0;

    /* a saved LFO comes back */
    t_ms += 10000; sim_draw(0);
    btn(HB_BTN_SAVE); btn(HB_BTN_SAVE);
    g_pat[0].part[5].lfo_depth = 0;
    sim_init();
    CHECK(g_pat[0].part[5].lfo_depth == 124 && g_pat[0].part[5].lfo_rate == 0, "lfo saved %u %u", g_pat[0].part[5].lfo_depth, g_pat[0].part[5].lfo_rate);

    /* v2: 10 parts: black key 10 picks part 10; SCL twice = SOLO on white key 10 */
    sim_event(HB_EV_KEY_DOWN | 22, 0); sim_event(HB_EV_KEY_UP | 22, 0);
    CHECK(ui_part == 9, "part 10 selected (%u)", ui_part);
    btn(HB_BTN_SEL); btn(HB_BTN_SEL);
    sim_event(HB_EV_KEY_DOWN | 16, 0); sim_event(HB_EV_KEY_UP | 16, 0);   /* white key 10 */
    CHECK(seq_solo == (1u << 9), "solo part 10 (%x)", seq_solo);
    btn(HB_BTN_SEL);
    seq_solo = 0;
    /* PERFORM: the 11th black key; RETRIG at 1/32 on the part selected while held */
    G.perf_mode = PF_RETRIG; G.perf_rate = 5;
    sim_event(HB_EV_KEY_DOWN | 25, 0);
    CHECK(seq_roll == 1 && seq_roll_part == 9, "retrig held");
    sim_event(HB_EV_KEY_UP | 25, 0);
    CHECK(seq_roll == 0, "retrig let go");
    G.perf_mode = PF_HIPASS;
    sim_event(HB_EV_KEY_DOWN | 25, 0);
    CHECK(dsp_perf == PF_HIPASS + 1, "hipass held");
    sim_event(HB_EV_ENC | HB_ENC_KNOB3, 3);       /* while held, the knobs are PERFORM's */
    sim_event(HB_EV_KEY_UP | 25, 0);
    CHECK(dsp_perf == 0, "hipass let go");
    /* EQ, filter, pan pages: EDIT x2 = EQ, x3 = FILTER+PAN */
    btn(HB_BTN_HOME); btn(HB_BTN_EDIT); btn(HB_BTN_EDIT);
    sim_event(HB_EV_ENC | HB_ENC_KNOB1, -4);
    CHECK(g_pat[seq_cur_pat].part[9].eq_low < 64, "eq low cut %u", g_pat[seq_cur_pat].part[9].eq_low);
    btn(HB_BTN_EDIT);
    sim_event(HB_EV_ENC | HB_ENC_KNOB1, 4);
    sim_event(HB_EV_ENC | HB_ENC_KNOB4, 5);
    CHECK(g_pat[seq_cur_pat].part[9].flt_type == 2 && g_pat[seq_cur_pat].part[9].pan > 64, "filter %u pan %u",
          g_pat[seq_cur_pat].part[9].flt_type, g_pat[seq_cur_pat].part[9].pan);
    /* all 32 engines: one each, played a while */
    {
        uint32_t t2;
        for (t2 = 0; t2 < NTYPE; t2++) {
            part_default(&g_pat[seq_cur_pat].part[9], t2);
            seq_live_note(9, default_note(t2), 110);
            run(4410);
            seq_live_note(9, default_note(t2), 0);
            run(4410);
        }
    }
    /* the v2 set saves and comes back, with the EQ */
    g_pat[3].part[9].eq_high = 99;
    t_ms += 10000; sim_draw(0);
    btn(HB_BTN_SAVE); btn(HB_BTN_SAVE);
    g_pat[3].part[9].eq_high = 64;
    sim_init();
    CHECK(g_pat[3].part[9].eq_high == 99, "v2 set saved (%u)", g_pat[3].part[9].eq_high);

    /* SPEAKER: GLO, EDIT, knob 3 */
    btn(HB_BTN_HOME); btn(HB_BTN_GLO); btn(HB_BTN_EDIT);
    sim_event(HB_EV_ENC | HB_ENC_KNOB3, 3);
    CHECK(G.spk == 1, "speaker on %u", G.spk);
    run(4410);
    sim_event(HB_EV_ENC | HB_ENC_KNOB3, -3);
    CHECK(G.spk == 0, "speaker off %u", G.spk);

    printf(fails ? "%d FAILED\n" : "all checks passed\n", fails);
    return fails != 0;
}
