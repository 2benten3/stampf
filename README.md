# STAMPF

A groovebox for the **M-VAVE FM-1**, made for tekno and tribe.

Ten tracks, a 16-step sequencer and patterns up to 8 bars long, so a loop can actually go somewhere. Every sound is
synthesized on the FM-1 itself, no samples: four kicks from a long 808 boom to the overdriven 909 of hardcore, acid
lines with slide and accent, reese and hoover basses, and drones, rumble and choir voices for the dark, slow stuff.

The best part is the PERF key. Hold it and the selected track retriggers, from 1/4 down to 1/64, or the whole mix goes
through distortion, a bitcrusher, a filter sweep, a dub echo or a reverb wash. Let go and everything snaps back.

- 10 tracks, 16 steps, 1 to 8 bars, 16 patterns
- 32 engines (list below)
- Per step: note, velocity, chance, ratchet, slide
- Per track: EQ, filter, LFO, pan, drive, delay and reverb send, arpeggiator
- PERF key: retrigger (7 speeds, triplets included), distort, crush, high-pass, low-pass, dub, wash
- Mute and solo, DJ filter, MIDI in and out with clock sync
- SPEAKER mode for the built-in speaker
- A CPU guard: if the chip ever runs short, the quietest sound fades for a moment instead of the music stopping

Try it in the browser first: download `stampf-simulator.html` from the
[release](https://github.com/2benten3/stampf/releases/latest) and open it.

Built on [fm1-dock](https://github.com/joakimeriksson/fm1-dock) by Joakim Eriksson.

## Install

**As a module** (keeps fm1-dock and its other synths):

1. Download **[stampf.dock](https://github.com/2benten3/stampf/releases/latest/download/stampf.dock)**.
2. Connect the FM-1 by USB and open Chrome.
3. Once only: go to [fm1-dock install](https://joakimeriksson.github.io/fm1-dock/#install), click **Connect over USB**, then **Install fm1-dock**.
4. Go to the [fm1-dock console](https://joakimeriksson.github.io/fm1-dock/#console), click **Connect**, then under **Deploy a module** click **Choose .dock…** and pick `stampf.dock`.
5. STAMPF starts by itself. Press **PLAY**.

**As its own firmware:** flash `stampf-X.Y.fwsc` from the [release](https://github.com/2benten3/stampf/releases/latest)
with the [fm1-dock installer](https://joakimeriksson.github.io/fm1-dock/#install).

## Your first beat

1. Turn **PRESETS** to P02. It's empty.
2. **Black key 1** is the kick. Press white keys 1, 5, 9 and 13.
3. **Black key 3** is the hat. Press white keys 3, 7, 11 and 15.
4. **Black key 6** is the acid. Set a few steps, then hold a step and turn knob 1 for its note, knob 4 for slide.
5. Turn **ALGORITHM** to give a track another engine, for example a DRONE on track 8.
6. **GLO**, knob 3: set the bars to 4. **OCT − / +** moves between the bars.
7. Hold **PERF** (black key 11) for a retrigger. While you hold it, knob 2 sets the speed and knob 1 picks another effect.
8. Press **SAVE** twice, or it's gone when you switch off.

## Controls

| Control | Does |
| --- | --- |
| White keys | Steps 1–16. Hold a step + knobs: note, velocity, chance, ratchet / slide |
| Black keys 1–10 | Select track |
| Black key 11 (PERF) | Hold: retrigger or a momentary effect (distort, crush, high-pass, low-pass, dub, wash). While held, knobs 1–4 = mode, rate, amount, track/all |
| OCT − / + | Previous / next bar |
| SELECT | Track |
| PRESETS | Pattern |
| ALGORITHM | Engine of the track |
| KNOB 1–4 | Sound |
| EDIT | More pages: level/drive/delay/reverb · EQ (low, mid, mid freq, high) · filter (LP/HP/BP), cutoff, reso, pan |
| LFO | LFO of the track (targets: knobs 1–4, pitch, level, cutoff, pan) |
| FX | Filter, delay, reverb, master |
| GLO | Tempo, swing, bars, sync, MIDI |
| SCL | Once: mute, twice: solo (white keys 1–10) |
| ARP | Keyboard; press again for the arpeggiator |
| ENV | Tools: clear, copy, random, double, tap tempo |
| SAVE | Press twice to save |

## Engines

32 engines, in the order ALGORITHM steps through them:

- Kicks: KICK, KICK808, KICK909, 909 DIST (the overdriven 909 kick of gabber and hardcore)
- Snares: SNARE, CLAP, RIM
- Hats: HAT, SHAKER, CYMBAL
- Percussion: TOM, TABLA, PERC, COWBELL
- Bass: SUB, ACID, ACID SQ, REESE, FM BASS
- Synths: STAB, HOOVER, MALLET, BLEEP, ZAP
- Noise and atmosphere: NOISE, WIND, DRONE, RUMBLE, VOX, METAL, IMPACT, BITS

## The FM-1's own speaker

GLO → EDIT → SPEAKER ON, when you play on the built-in speaker: below ~220 Hz it cannot play and only rattles, so that
part is taken out and comes back as its overtones (after Hortator's BASS+), and the rest plays louder, up to full scale,
through a gentle limiter. OFF for headphones and line out (the default).

GLO → EDIT also shows the CPU peak. Saved sets from v1 still load.

## Back to the factory firmware

Use [M-VAVE's updater](https://open.m-vave.com/fm1-workbench). If the FM-1 doesn't start, hold **OCT −** while switching it on.

## License

GPL-3.0, like fm1-dock. Not affiliated with M-VAVE or Korg.
