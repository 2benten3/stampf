# STAMPF

A 10-track groovebox for the **M-VAVE FM-1**, made for tekno, tribe and acid.
It runs as a module on [fm1-dock](https://github.com/joakimeriksson/fm1-dock).

## Install

1. Download **[stampf.dock](https://github.com/2benten3/stampf/releases/latest/download/stampf.dock)**.
2. Connect the FM-1 by USB and open Chrome.
3. Once only: go to [fm1-dock install](https://joakimeriksson.github.io/fm1-dock/#install), click **Connect over USB**, then **Install fm1-dock**.
4. Go to the [fm1-dock console](https://joakimeriksson.github.io/fm1-dock/#console), click **Connect**, then under **Deploy a module** click **Choose .dock…** and pick `stampf.dock`.
5. STAMPF starts by itself. Press **PLAY**.

Or flash `stampf-X.Y.fwsc` from the [release](https://github.com/2benten3/stampf/releases/latest) as its own firmware, with the [fm1-dock installer](https://joakimeriksson.github.io/fm1-dock/#install).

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

Saved sets from v1 still load.

If the FM-1 ever runs short of CPU, STAMPF fades out the quietest sound for a moment instead of being stopped. GLO → EDIT shows the CPU peak.

## Back to the factory firmware

Use [M-VAVE's updater](https://open.m-vave.com/fm1-workbench). If the FM-1 doesn't start, hold **OCT −** while switching it on.

## License

GPL-3.0, like fm1-dock. Not affiliated with M-VAVE or Korg.
