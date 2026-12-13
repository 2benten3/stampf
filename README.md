# STAMPF

Eine 8-Spur-Groovebox für das **M-VAVE FM-1**, angelehnt an die Korg electribe 2 (die blaue).
Gemacht für Tekno, Tribe und Acid. STAMPF ist ein Modul für [fm1-dock](https://github.com/joakimeriksson/fm1-dock):
fm1-dock installierst du einmal, STAMPF kommt dann per Drag & Drop drauf.

- 8 Spuren, jede wählbar (ALGORITHM-Regler) als KICK, SNARE, CLAP, HAT, PERC, ACID, STAB, NOISE,
  DRONE, RUMBLE, METAL oder VOX
- Pro Spur: Level, Drive, Delay- und Reverb-Send
- 16 Steps pro Bar, 1–8 Bars pro Pattern, 16 Patterns
- Pro Step: Note, Velocity/Accent, Wahrscheinlichkeit, Ratchet (Drums) oder Slide (Acid/Stab)
- Mute, Solo, Roll (1/8, 1/16, 1/32), Swing, Tap-Tempo
- Ein LFO pro Spur, im Tempo (1/32 bis 8 Bars): auf Knob 1–4, Tonhöhe oder Lautstärke, 5 Formen
- Arpeggiator im KEYS-Modus: Up, Down, Up-Down, Random, wie gespielt; 1/32 bis 1/4; 1–4 Oktaven; Hold
- Master: DJ-Filter (Low-/High-Pass), Ping-Pong-Delay, dunkler Hall (SPACE), Drive
- MIDI: Kanal 1–8 spielt die Spuren, Kanal 10 Noten 36–43 als Drum-Pads, CC 74/71/73/72 = Knob 1–4, CC 1 = LFO-Tiefe, CC 91 = Reverb, CC 94 = Delay,
  Program Change = Pattern, Clock rein (Sync) und raus, Noten raus

## Dateien

| Ordner | Was |
| --- | --- |
| `modules/stampf/` | das Modul (C). `stampf.c` verbindet es mit fm1-dock |
| `sim/` | der Browser-Simulator: `host.c` spielt fm1-dock nach, `page.html` ist das Gerät |
| `tools/mksim.sh` | baut den Simulator (`build/stampf-simulator.html`) |
| `tools/mkgfx.py` | Schrift und Icons (`gfx_data.h`): Bilder als Text, zum Selbst-Malen |
| `tests/` | Tests am Computer: Sound als WAV, Screenshots, Speichern/Laden, CPU-Messung |
| `.github/workflows/build.yml` | GitHub baut daraus `stampf.dock` und den Simulator |

## Bauen

Das Modul baut GitHub für dich (der Compiler für den FM-1-Chip läuft nur unter Linux), bei jedem Push.
Die neueste fertige Datei: **Releases > latest > stampf.dock**
(direkt: <https://github.com/2benten3/stampf/releases/latest/download/stampf.dock>).

Den Simulator kannst du auch am Mac bauen: `brew install llvm`, dann `./tools/mksim.sh`.

## Aufs FM-1

1. Einmal fm1-dock installieren: <https://joakimeriksson.github.io/fm1-dock/#install> (Chrome, USB-Datenkabel).
2. `stampf.dock` auf die Konsole ziehen: <https://joakimeriksson.github.io/fm1-dock/#console>.
3. Am FM-1 HOME 1,5 s halten, STAMPF wählen.

Zurück zur Werks-Firmware geht immer über M-VAVEs Updater. Notfall: OCT− beim Einschalten halten startet
den USB-Rettungsmodus von fm1-dock.

## Lizenz

GPL-3.0-only, wie fm1-dock. `sim/hb_module.h` ist aus fm1-dock (Joakim Eriksson). Nicht verbunden mit M-VAVE oder Korg.
