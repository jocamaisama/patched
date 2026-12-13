# PATCHED: Virtual Rack System

A VST3 instrument that hosts, layers and mixes other VST3 instruments inside one plugin, with a vintage studio rack look.

![Rack tab, phase 0](docs/rack-tab-phase0.png)

## Status: phase 0 (skeleton)

Working now:

- VST3 instrument + standalone app, built with JUCE 9.0.7 and CMake.
- 8 rack slots. Each slot hosts one VST3 instrument and has gain, pan, mute, solo, an AHDSR amp envelope, a key range (splits) and a velocity range (velocity layers).
- Layer modes: layer all, round robin, random.
- Plugin scanning on a background thread with a crash blocklist ("dead man's pedal").
- Async plugin loading; a slow load can't overwrite a newer choice.
- Full rack save/restore inside the DAW project, and as `.patched` rack preset files. A plugin missing on this machine keeps its saved data, so re-saving does not lose it.
- Tabs: Rack, Mixer, Browser, plus placeholders for Modulation, Effects and Sampler. Resizable window, pitch wheel, mod wheel and keyboard along the bottom.
- Unit tests for the envelope, the layer router, splits/velocity routing and rack state.

Not yet (see the plan doc): out-of-process plugin sandbox, glide, filters, LFOs, macros, inserts and sends, native sampler, resampling heavy plugins, automatic faceplate colours (a stable colour per plugin name stands in for now).

## Build

Requirements: CMake 3.24+, a C++20 compiler (Visual Studio 2022, Xcode 15+, or GCC 11+/Clang 14+). JUCE is downloaded automatically.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Outputs:

- `build/Patched_artefacts/Release/VST3/PATCHED.vst3` - copy into your VST3 folder (Windows: `C:\Program Files\Common Files\VST3`, macOS: `~/Library/Audio/Plug-Ins/VST3`).
- `build/Patched_artefacts/Release/Standalone/` - the standalone app, handy for quick testing.
- `build/PatchedTests_artefacts/Release/PatchedTests` - run it to check the engine.

To use a JUCE checkout you already have: `-DPATCHED_JUCE_PATH=/path/to/JUCE`.

Linux needs JUCE's usual packages: `libasound2-dev libjack-jackd2-dev libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libxi-dev`.

## Layout

| Folder | What lives there |
| --- | --- |
| `Source/Engine` | Audio thread code: `RackEngine` (routing + mixing), `Slot` (one hosted instrument and its chain), `LayerRouter`, `Ahdsr`. No allocation or locks on the audio thread. |
| `Source/Hosting` | `PluginHost`: scanning, the known-plugin list, async plugin creation. |
| `Source/State` | `RackState`: XML for slots and hosted plugin state. |
| `Source/UI` | Editor, tabs, `RackLookAndFeel` (faceplates, knobs, LCDs, LEDs), faceplates, mixer, browser. |
| `Source/Parameters.h` | All automatable parameters (`s<N>_<name>`, plus layer mode and master gain). |
| `Tests` | JUCE `UnitTest` suite. |

## Threading rules

- Plugins are created, swapped and destroyed on the message thread only.
- The audio thread takes a slot's spin lock with try-lock only. If a swap is in progress, that slot is silent for one block instead of blocking.
- Async callbacks hold a weak token, so they do nothing if PATCHED has been closed.

## Licences

- JUCE is AGPLv3 or commercial. Selling PATCHED as closed-source needs a JUCE licence (free Starter tier below a revenue limit).
- The VST3 SDK is MIT-licensed since version 3.8.
