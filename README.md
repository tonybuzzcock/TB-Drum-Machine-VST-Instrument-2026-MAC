# TB Drum Machine (instrument plugin), current Macs

The TB Drum Machine app as an instrument plugin: **CLAP, VST3 and AU**,
universal (Apple Silicon + Intel), macOS 11 and later. The same kits,
patterns, song, mixer, M-50 Master sidecar and panel as the stand-alone app
(TB-Drum-Machine-2026-MAC), playing inside Reaper, Logic, FL Studio and so on,
and the same as the Mountain Lion VST (TB-Drum-Machine-VST-Instrument-MOUNTAIN-LION).

## In the DAW

- **SYNC at HOST** (the default): the drum machine follows the DAW. Its
  tempo, play and stop, locating, loops and pre-roll. Patterns line up with
  the DAW's bars, so bar 1 of the session is step 1 of the pattern. In SONG
  mode the song plays through the DAW's bars in order.
- **SYNC at INT**: PLAY on the panel runs it at its own TEMPO.
- **MIDI notes play the pads** (any channel), on the kit's General MIDI drum
  notes as in the app (kick 35/36, snare 37-40, hats 42/44/46...). A MIDI file
  from another drum machine plays the kit; with REC on, notes record into
  the pattern.
- **EXPORT MIDI** and **EXPORT AUDIO** on the panel, as in the app.
- Stereo mix out through the M-50 sidecar. Use the DAW's own inserts.
- Everything is saved with the DAW session (the app's Session.txt text, the
  same as the Mountain Lion VST).
- The panel opens at 80% (it is wide, and this fits a MacBook screen) and the
  plugin window drags to any size from 50% to 150%, keeping its proportions.

## Kits

The app's Kits folder: `~/Library/Application Support/TB/TB Drum Machine/Kits`.

## Install

Actions -> newest green run -> Artifacts -> `TB-Drum-Machine-VST-Instrument-mac`.
See INSTALL.txt in the zip (where to copy, the Terminal lines that let macOS
load unsigned plugins, rescanning).

## Building and tests

    cmake -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release

`build/engine_test` (sequencer, following the DAW), `build/clap_host_test` (the
CLAP played like a DAW: transport, notes at their sample, state), and on the
Mac `build/panel_test` (the panel offscreen, resizing, exports, screenshots).
GitHub Actions also runs auval, clap-validator and pluginval (VST3 and AU),
checks both architectures and macOS 11.0, ad-hoc signs and zips.

clap-wrapper (MIT) builds the VST3 and AU from the CLAP.
