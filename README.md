# Voice2Midi

Voice2Midi is a VST3 plugin. It listens to your voice and sends MIDI notes in real time.
Use it in Ableton Live to play an instrument with your voice and to record melodies and chords as MIDI.

- Formats: VST3 (macOS universal, Windows 64-bit, Linux) and a Standalone app.
- Voice: one note at a time. The chord generator adds chord notes that stay in your scale.

## Features

| Feature | What it does |
|---|---|
| Low-latency pitch tracking | YIN pitch detection, analysed every 64 samples. A short analysis frame after each attack. Typical note-on delay: 7–11 ms above A3, about 15 ms at C3, about 25 ms at E2. |
| Sensitivity | One knob sets the level gate and the pitch confidence together. "Advanced gate" gives two separate knobs. |
| Scale lock | Key + 13 scales (Major, minors, modes, pentatonics, Blues) or a Custom scale (click the 12 note buttons). |
| Intended-note correction | Flat or sharp singing snaps to the nearest scale note. "Note Hold" (hysteresis) stops flicker between notes on vibrato or unsteady pitch. |
| Snap Strength | 100 %: only scale notes. Lower: an off-scale note passes if you sing it accurately. |
| Attack Settle | Singers often slide ("scoop") up into a note. This waits up to the set time for the slide to end. Steady attacks still start immediately. 0 ms = fastest. |
| Drift compensation | Learns your slow tuning drift (for example, a phrase that goes 40 cents flat) and moves the reference with you. "Reset drift" sets it back to 0. |
| Pitch bend output | Sends pitch bend that follows your real pitch around the note (glides, vibrato). Set "Bend Range" to the same value as the instrument. |
| Chord generator | Power, Triad, Seventh, Octave, Sus2, Sus4. Chords use the notes of the locked scale. Inversion and open voicing. |
| Output | MIDI channel, octave, transpose, dynamic or fixed velocity, legato mode. |
| Retrigger on attack | A new syllable on the same pitch ("da da da") gives a new note. |

## Web app (browser test version)

A browser version of the same engine is in `web/`. It uses Web Audio and Web MIDI. No install.

- Live page: published by GitHub Pages from the `main` branch (see **Settings > Pages** for the address).
- Click **Start microphone**. Click **Demo voice** to test without a microphone.
- A built-in synth plays the notes. Use headphones.
- MIDI out to a DAW: Chrome or Edge on a computer. Create a virtual MIDI port first (loopMIDI on Windows, IAC Driver on macOS). Then choose it in **MIDI out**.
- Safari and iOS: the audio and the built-in synth work. Web MIDI is not available.
- Engine tests: `node web/test/engine.test.mjs`. Run the page locally: `python3 -m http.server --directory web`, then open `http://localhost:8000`.
- The web engine is a JavaScript port of `src/dsp`. Behaviour matches the plugin. Keep both in step when you change one.
- Browser audio adds delay (input and output buffers). The plugin is faster for live playing.

## Install

1. Open the latest successful run on the **Actions** tab of this repository.
2. Download the artefact for your system: `Voice2Midi-VST3-macOS` or `Voice2Midi-VST3-Windows`.
3. Unzip it. You get a `Voice2Midi.vst3` folder.
4. Copy `Voice2Midi.vst3` to the VST3 folder:
   - macOS: `~/Library/Audio/Plug-Ins/VST3/`
   - Windows: `C:\Program Files\Common Files\VST3\`
5. macOS only: the build is not notarised. Open Terminal and run:
   ```
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Voice2Midi.vst3
   ```
6. In Ableton Live: **Settings > Plug-Ins**. Turn on **Use VST3 Plug-In System Folders**. Click **Rescan**.

## Set up in Ableton Live

1. Create an **audio track**. Set its input to your microphone.
2. Put **Voice2Midi** on the audio track (Plug-Ins > VST3 > Voice2Midi).
3. Set the audio track **Monitor** to **In**. The plugin must receive the microphone signal.
4. Create a **MIDI track**. Put an instrument on it.
5. On the MIDI track, set **MIDI From** to the audio track. In the second menu, select **Voice2Midi**.
6. Set the MIDI track **Monitor** to **In**, or arm the track. Now you hear the instrument when you sing.
7. To record: arm the MIDI track and press Record.
8. For the lowest delay: **Settings > Audio > Buffer Size** = 64 or 128 samples.

Tips:
- Use headphones. Speaker sound in the microphone gives false notes.
- If you do not want to hear your dry voice, turn off **Pass audio through**.
- If your instrument plays notes when you are silent, turn **Sensitivity** down.
- If quiet notes are missed, turn **Sensitivity** up or increase **Input Gain**.

## Controls

**Input**
- Sensitivity: higher = quieter and less clear sounds also make notes.
- Input Gain: boosts or cuts the signal before analysis.
- Lowest / Highest Pitch: the range of your voice. Notes outside are ignored. A narrow range gives fewer errors.
- Advanced gate: separate Gate (dB) and Confidence controls. A note starts at the Confidence value. A sounding note keeps tracking down to 20 points lower while the pitch stays near the note.
- Confidence meter: shows the pitch clarity. It reads zero while the level is under the gate.
- Min Length: a note must sound this long before it can change to a different note. Default 60 ms.
- Release Hold: short breaks (consonants) shorter than this do not stop the note.

**Notes & Scale**
- Key, Scale, Custom scale notes: the notes that are allowed.
- Snap Strength, Note Hold, Attack Settle: see Features.
- Note change time (plugin: "Change Time"): how long a new pitch must hold before the note changes. Default 15 ms. A glide between two notes passes other notes. They do not hold long enough, so they make no extra notes. Lower = faster note changes, more passing notes.
- Start stability (web slider; plugin: host automation only): the number of analysis steps (1.3 ms each) a first note must hold before it starts. Default 4. Higher = fewer wrong notes, more delay.
- Attack Settle: default 20 ms. A first note that starts on a scoop (a slide up into the note) waits up to this time for the pitch to arrive. A steady attack starts at once. 0 = fastest start, more wrong first notes.
- Drift guard (always on): slow pitch drift inside a long note does not change the note. A note changes after a fast pitch move or a new syllable, or when the pitch moves more than 1.2 semitones away.

**Drift & Pitch Bend**
- Drift compensation, Drift Speed (seconds to adapt), Reset drift.
- Pitch bend output, Bend Range, Bend Amount, Smoothing.
- Pass audio through: on = the voice continues to the track output.
- Report latency to host: off (default) = fastest live playing. On = Ableton moves recorded notes earlier by the detection delay. This can add delay to other tracks.

**Output**
- Chord, Inversion, Open voicing, Octave, Transpose, MIDI Channel, Velocity (Dynamic or Fixed), Legato.
- Legato: a new note starts before the old note stops. Use it with mono synths that have glide.

## About latency

A pitch tracker must hear about 1.75 cycles of a sound wave before it knows the pitch. Low notes have longer cycles, so low notes have more delay. This is physics, not a setting.
Total delay you hear = Ableton input buffer + Voice2Midi detection + instrument attack + Ableton output buffer.

Measured detection delay with the fastest settings (Attack Settle 0, Start stability 2; tests in `tests/test_main.cpp`, 48 kHz).
The defaults add about 3 to 5 ms on a clean tone. On real singing they find the right note sooner, see the benchmark below.

| Note | Delay |
|---|---|
| E2 (82 Hz) | about 25 ms |
| C3 (131 Hz) | about 15–17 ms |
| C4 (262 Hz) | about 10 ms |
| C5 (523 Hz) and higher | about 7–8 ms |

CPU use: about 2–4 % of one CPU core.

## Debug takes (send me a problem)

When a note goes wrong, click **Save debug take** at the top right of the plugin.
The plugin saves the last 30 seconds to `Documents/Voice2Midi/Debug Takes/`. **Open folder** shows the folder.

Each take has four files:

| File | Content |
|---|---|
| `take-…wav` | Your voice as the plugin heard it (before Input Gain) |
| `take-…-params.txt` | All plugin settings |
| `take-…-hops.csv` | Pitch, confidence, level and note decision every 64 samples |
| `take-…-midi.csv` | The MIDI notes the plugin sent |

Send the files and say what went wrong (for example "at 12 s the long note breaks into 3 notes").
The offline runner replays the take with the same settings:

```
build/v2m_offline take-….wav --params take-…-params.txt --notes notes.csv --hops hops.csv
```

## Real-voice benchmark

`bench/run_bench.py` scores the engine on real singing: the
[vocadito](https://zenodo.org/records/5578807) data set (40 solo singers, note labels by 2 people, CC BY 4.0).
CI runs it on every push and fails if the result is worse than `bench/baseline.json`.

```
pip install -r bench/requirements.txt
python bench/run_bench.py --runner build/v2m_offline --data path/to/vocadito --per-track
```

| Metric | Meaning | Better |
|---|---|---|
| noteF | Notes with the right pitch and a start within 50 ms (F-measure) | Higher |
| noteF_off | The same, and the note also ends at the right time | Higher |
| onsetF | Note starts within 50 ms, pitch ignored | Higher |
| coverage | Share of sung time with the right note sounding | Higher |
| extraPerMin | Played notes that match no sung note, per minute | Lower |
| fragments | Extra notes per sung note (broken long notes, passing notes) | Lower |
| breaks | New notes that start inside a sung note (after its first 60 ms) | Lower |
| shortPerMin | Notes shorter than 30 ms per minute (clicks) | Lower |
| latencyMs | Median delay of note starts after the label | Lower |

Two human annotators agree at about noteF 0.63, coverage 0.76, 0.08 fragments and 0.08 breaks. That is the practical best score.

Results (40 tracks):

| Metric | v0.1 (before) | Now | Humans |
|---|---|---|---|
| noteF | 0.154 | 0.285 | 0.63 |
| onsetF | 0.408 | 0.565 | 0.82 |
| coverage | 0.559 | 0.534 | 0.76 |
| extraPerMin | 175 | 148 | 45 |
| breaks | 0.67 | 0.47 | 0.08 |
| latencyMs (median) | 65 | 45 | 0 |

The pitch detector is accurate on these voices (89 % of frames within 50 cents of the labels, 2 % octave errors).
Most errors come from note decisions in smooth singing: glides, scoops and slow drift. That is the next area of work.

## Build from source

Requirements: CMake 3.22+, a C++17 compiler (Xcode, Visual Studio 2022, or GCC/Clang). CMake downloads JUCE 8.0.9.

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release
```

The plugin is in `build/Voice2Midi_artefacts/Release/VST3/`.
Linux needs these packages: `libasound2-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxcomposite-dev libxext-dev libfreetype-dev libfontconfig1-dev`.

## Code layout

```
src/dsp/            Sound analysis. Plain C++17, no JUCE. Tested on its own.
  PitchDetector     YIN pitch detection with filtering, decimation and adaptive frames
  OnsetGate         Level gate and attack detection
  VoiceEngine       Note decisions, scale lock, drift, pitch bend, MIDI events
  ChordGenerator    Scale-aware chords
  Scales            Scale tables
src/PluginProcessor JUCE plugin: parameters, audio to MIDI
src/PluginEditor    User interface
  EngineParamsIO    Settings as text (debug takes, offline runner)
src/DebugRecorder   Keeps the last 30 s for "Save debug take"
tools/v2m_offline   Plays a WAV file through the engine, writes notes and analysis
bench/              Real-voice benchmark (vocadito + mir_eval)
tests/              Unit tests with synthetic voice signals
```

## Licence

Voice2Midi uses JUCE. JUCE 8 is free for personal use under its Personal licence (revenue limit), or under AGPLv3.
If you sell this plugin, check the JUCE licence terms first.
