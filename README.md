# isospin

DSP instruments written in [Faust](https://faust.grame.fr) and hand-written C++. One source for each instrument, built for several hosts: SuperCollider UGens first, Pd externals and CLAP plugins later.

This repository holds the DSP sources and the scripts that make host code from them. The SuperCollider builds are here: a plugin to install in SuperCollider, and static UGen sources for engines that link the UGens into the server. The other builds are not here yet.

## Instruments

| UGen | Source | What it is |
|---|---|---|
| `IsoWoodbar` | `woodbar.dsp`, `wood.lib` | A struck wooden bar: claves, wood stick, xylophone or marimba bar. Modal bar with the wood damping law and a Hertz-timed mallet. See [`woodbar.md`](woodbar.md). |
| `IsoSuperPos`, `IsoSuperPosLive` | `native/superpos/` | Granular synthesis in the manner of Mutable Instruments Clouds: overlapping grains from a mono buffer, with random grain times, a window shape, level control and per-grain detune, scatter and pan. `IsoSuperPosLive` records its input into a circular buffer, with freeze. See [`native/superpos/README.md`](native/superpos/README.md). |
| `IsoPulsar` | `native/pulsar/` | Pulsar synthesis: three trains of sine grains (the fundamental and two formants) in stereo, after the pulsar SynthDef of Alik Rustamoff's *Musical sound design in SuperCollider*. An `energy` input sets the levels, the grain durations and the LFO rates, so the timbre follows the note. See [`native/pulsar/IsoPulsar.md`](native/pulsar/IsoPulsar.md). |

## Install

**SuperCollider:** each [GitHub release](https://github.com/aeskildsen/isospin/releases) has a plugin for scsynth and supernova, with the class files and help pages: `isospin-sc-<version>-linux-x86_64.zip`, `-macos-universal.zip` (Apple silicon and Intel) or `-windows-x86_64.zip`. Needs SuperCollider 3.14 or later. Put the `isospin` folder of the zip into your extension folder (`Platform.userExtensionDir.openOS;` opens it), then recompile the class library. The `README.md` in the zip has the details, also for macOS, where the plugin is not notarized.

**Engines that link UGens statically** (for example [SuperSonic](https://github.com/samaaron/supersonic), which cannot load plugins at run time): each release also has `isospin-sc-static-<version>.tar.gz`, with the C++ sources, a CMake file with the source list and build settings (`isospin.cmake`), a header with `Isospin_Load()` (`isospin_sc_static.h`), the class files and the help pages. [flux-engine](https://github.com/aeskildsen/flux-engine) uses it.

## Use

In SuperCollider, open the help page of a UGen (for example `IsoWoodbar`) for its arguments and examples.

To try the Faust source without SuperCollider, compile it with the Faust compiler. Give the repository as an include path, so that `woodbar.dsp` finds `wood.lib`:

```sh
faust -I . woodbar.dsp -o woodbar.cpp
```

You can also paste `woodbar.dsp` and `wood.lib` into the [Faust IDE](https://faustide.grame.fr).

## Documentation

- The help page of each UGen, in Markdown next to its source: [`woodbar.md`](woodbar.md), [`native/superpos/IsoSuperPos.md`](native/superpos/IsoSuperPos.md), [`native/superpos/IsoSuperPosLive.md`](native/superpos/IsoSuperPosLive.md), [`native/pulsar/IsoPulsar.md`](native/pulsar/IsoPulsar.md)
- [`CHANGELOG.md`](CHANGELOG.md): the changes in each release
- [`DEVELOPING.md`](DEVELOPING.md): the toolchain, the `just` recipes, the builds, the checks and the release
- [`CONTRIBUTING.md`](CONTRIBUTING.md): names, and the tests of hand-written UGens

## Licence

AGPL-3.0-or-later. See `LICENSE`. `scripts/faust-static-ugen.py` is GPL-3.0-or-later. The generated UGen sources contain code from the Faust `supercollider.cpp` architecture (GPL-3.0-or-later) and copies of Faust headers (LGPL-2.1-or-later with the Faust architecture exception); the `NOTICE.md` in each release gives the details.
