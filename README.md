# Godot SFX

Simple Sound Effects System for Godot inspired by FMOD

![Screenshot 1](docs/screenshots/editor1.jpg)

## Features

* Sound effect banks for organization and reuse
* Sound events with multiple tracks and automation for sample blending
* Time based and parameter based playback
* Fade-in and fade-out curves
* Routing tracks to audio buses
* Uses built-in AudioStreams
* Player parameters read by every event, derived parameters (expressions, smoothing, rate of change)
  and triggers that start and stop events from them
* Random, shuffled or sequential takes from one recording
* A native mixer (C++ GDExtension) on the audio clock: sample-exact, not moved by the game's hitches
* 3D sound with optional occlusion and doppler
* Single and double precision builds, Linux (glibc 2.34), Windows and Android (arm64); web (single)
* Optionally linked into the export template: a game in a single executable
* Open source

## Installing

Download `gnd_sfx-<version>.zip` from [Releases](https://github.com/GamesNotDeveloped/godot-sfx/releases) and unpack it into
your project: it is `addons/gnd_sfx` with the libraries of every platform and precision
(Linux, Windows, Android: single and double; web: single). Enable the plugin (Project Settings > Plugins)
for the editor tools; nothing is added to the scene tree. Coming from 0.4: see [Moving to 0.5.0](docs/API.md#moving-to-050). A pushed tag builds the release (`.github/workflows/tests.yml`).

## API and building

See [docs/API.md](docs/API.md); the class reference is in the editor (F1). In short:

```sh
git submodule update --init --recursive
make compile-debug          # PRECISION=double for a double precision Godot
make import test
```

## Hints

* Use `SfxRandomClip` for takes within one recording, `AudioStreamRandomizer` for takes in separate files
* Use `AudioStreamPlaylist` to play multisample automatically ina a sequence

## TODO

* Custom loops for samples (independent from import time)
* Multiple samples per track
* Automation of Audio Bus and it's effects
* Standalone Sound Effect Maker (similar to Material Maker, inspired by FMOD)

## Credits

The demo project's sound effects are sourced from [Freesound.org](https://freesound.org) under various Creative Commons licenses - see [demo/sounds/assets/CREDITS.md](demo/sounds/assets/CREDITS.md) for per-file attribution.
