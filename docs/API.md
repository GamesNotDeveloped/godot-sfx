# gnd_sfx API

The addon is a GDExtension (`addons/gnd_sfx/libgndsfx.gdextension`, sources in `src/`) plus the
editor tools in GDScript. Every class below also has its reference in the editor (F1 / Help).

## Classes

| Class | What it is |
|---|---|
| `SfxPlayer`, `SfxPlayer3D` | Nodes that play the events of a bank (`SfxPlayer3D` at its place in the world) |
| `SfxBank` | Events plus the parameters a player of the bank has |
| `SfxEvent` | One playable sound: timeline clips, automations, modulations, triggers |
| `SfxClip` | One audio (or synthesized) segment of an event or automation |
| `SfxRandomClip`, `SfxRegion` | A clip that plays another part of one recording each time, and such a part |
| `SfxTrack` | Mixer channel: mute/solo/volume and an envelope |
| `SfxAutomation` | Clips that follow a parameter instead of the clock (crossfaded) |
| `SfxParameterModulation` | Parameter → gain / pitch / unit size of an event's voices |
| `SfxSpatialConfig` | Per-event overrides of the 3D voices |
| `SfxParameter` | A parameter of the player, declared by the bank |
| `SfxDerivedParameter` | A parameter computed from others (Expression + smoothing/derivative) |
| `SfxParameterTrigger` | Starts/stops its event from a parameter (gate, cross, step, every) |
| `SfxGeneratorPlayback` | Base of a synthesized clip (`AudioStreamGenerator`) |
| `SfxOccluder3D`, `SfxOccluderMaterial` | What muffles the sounds behind it, and how much passes |
| `SfxOcclusionListener3D` | Where occluders between it and the sounds are looked for from |
| `GndSfxServer` | The Engine singleton that holds and plays every player, usable without nodes |
| `SfxMixer` | The mixer, exposed for tests and tools: renders a runtime offline |
| `SfxPlaybackRuntime` | The engine of one player, exposed for tests and tools |
| `SfxStreamLoopSupport` | Loop helpers for WAV / Ogg Vorbis / MP3 |

## Playing an event

```gdscript
@onready var player: SfxPlayer3D = $Engine

player.play(&"horn")                    # an instance of the event "horn"
player.play(&"horn", 1.5)               # ... 1.5 s into its timeline
player.play(&"horn", {&"pitch": 2.0})   # ... with instance parameters
player.stop(&"horn")                    # release: ADSR, fade-outs, then its sustain clips
player.stop(&"horn", true)              # cut at once
player.stop()                           # every event
player.is_playing(&"horn")
player.finished.connect(_on_silent)     # the last voice and instance are gone
```

An instance runs its event's timeline. A `TRIGGER_TIMELINE` clip starts when the clock reaches its
`offset`; a `TRIGGER_SUSTAIN` clip starts when the instance is released (a tail, a closing bookend).
A released instance ends with its last voice, but waits for a `TRIGGER_SUSTAIN` clip still to come.
With `polyphony_enabled` off a new `play()` replaces the playing instance.

## Parameters

A value can come from three places, looked up in this order:

1. **the instance**: `play(name, {...})`, `modulate(name, {...})`, `set_parameters({name: {...}})`;
2. **the player**: `set_parameter(name, value)`, read by every event of the bank;
3. **the default**: `SfxParameter.default_value`, else `SfxAutomation.min_domain` /
   `SfxParameterModulation.default_value`.

Player parameters are declared by the bank (`SfxBank.parameters`). The player shows them as
properties `parameters/<name>`, so the inspector, an `AnimationPlayer` or a `Tween` can drive them:

```gdscript
player.set_parameter(&"speed", velocity.length())   # from code, every frame is fine
player.set("parameters/speed", 12.0)                # the same, as a property
player.get_parameter(&"speed")
```

From C++ (a GDExtension of the game) every value is a `call()` through a Variant, so a game feeding
many values every step sets them all at once, in the bank's declaration order:

```cpp
PackedFloat64Array values;            // SfxBank.parameters order: speed, rpm, pressure, ...
values.push_back(speed); values.push_back(rpm); values.push_back(pressure);
player->call("set_parameter_values", values);
```

`set_parameter` only stores the value. The control thread works out what
reads it: a derived parameter is evaluated again only when one of its inputs changed (or while it
still moves), an automation and a trigger only when their own parameter changed. An undeclared name
is refused with a warning.

### Derived parameters

`SfxBank.derived_parameters` are computed every tick, in order, so one may read those before it.
`expression` is a Godot `Expression` of its `inputs`, plus `previous` (its own last value) and
`delta` (seconds since):

| Need | `expression` | `filter` |
|---|---|---|
| sum of several parameters | `ao + af * (power + 60 * rpm)` | `NONE` |
| function of two variables | `sqrt(fr * lerp(0.4, 1, v / (1 + vmax)))` | `NONE` |
| smoothing (lerp toward the value) | `volume` | `SMOOTH`, `time_constant` |
| rate of change (Δp/dt) | `pressure` | `DERIVATIVE` |
| slew rate, separate up/down | `previous + clamp(goal - previous, -0.2 * delta, 0.4 * delta)` | `NONE` |
| decay only under a condition | `previous - previous * 2.5 * delta if v < 2.5 else squeal` | `NONE` |

There is no integral: feed a counter the game integrates (distance run, momentum) as a raw parameter.
A derived parameter that keeps moving (smoothing, a slew) is worked out again and again until it settles.

### Triggers

`SfxEvent.triggers` start and stop their event from a player parameter, raw or derived. They are
evaluated after the value changes, not every frame:

| `mode` | Fires | Uses |
|---|---|---|
| `GATE` | plays while `value >= on_threshold`, releases below `off_threshold` (hysteresis) | squeal 0.075/0.05, valve 0.025/0.015 |
| `CROSS` | a one-shot when the value crosses `on_threshold` (`direction`) | |
| `STEP` | a one-shot when `floor(value / step)` changes (`direction`) | cylinder click at `int(15 * p / pmax)` |
| `EVERY` | a one-shot every `step` units the value travels | wheel clatter every rail length of a distance counter |

`min_interval` drops a fire too soon after the last, `exclusive` drops one while the event still
plays, `resume_offset` is where a gate starts its event again after a cut (past its opening). To
start an event "from its resulting gain", derive the gain and gate on it.

### Chunks chosen at start

`SfxAutomation.latch_on_start` picks the automation's clip by the value when the instance starts and
never again. An event made of such an automation over one-shot clips is a chunked one-shot (clatter
by speed, click by step) that ends with its chunk. Fire it with a `STEP` / `CROSS` / `EVERY` trigger.

## Cutting a player

`cut = true` silences a player at once: its sounds stop, `play()` is ignored, its triggers start
nothing. With `cut = false` it comes back: open gates start their events again at
`resume_offset`, and step/cross/every edges restart from the values found then. `SfxPlayer3D` is
also cut beyond `gnd_sfx/hard_cut_distance` of the camera (unless `hard_cut_enabled` is off),
looked at every `gnd_sfx/hard_cut_check_interval` and at once when the camera is switched or has
moved farther than `gnd_sfx/hard_cut_check_distance` since the last look. The effective cut is
either of the two.

## Random takes from one recording

`SfxRandomClip` extends `SfxClip`: its `stream` is one recording that holds several takes, its
`regions` say where they are, and every voice plays one of them.

| `playback_mode` | The next region |
|---|---|
| `RANDOM_NO_REPEATS` (default) | any but the last |
| `RANDOM` | any |
| `SHUFFLE` | each once before any comes back |
| `SEQUENTIAL` | in their order, over and over |

A region (`SfxRegion`) has a `start` and a `length` in the stream (0: to its end), a `gain_db`, a
`weight` (how often against the others; 0: never) and an `anchor`: the point of the take, in seconds
into it, that falls on the clip's `offset` - on the timeline, or after the stop for a
`TRIGGER_SUSTAIN` clip. `random_pitch` and the clip's `pitch_curve` are counted in; the pitch of the
event and of its modulations is not. An `offset` shorter than the way to the anchor starts the take
that much later inside itself. To place an anchor a varying `lead` after `play()`, give the clip the
longest lead as its `offset` and call `play(name, longest_lead - lead)`.

With `loop` on, a region plays over and over, whatever the stream's own loop is, until it is stopped
or its automation leaves the clip (with the clip's `cut` off: to the end of that lap). `loop_crossfade`
mixes that many seconds of the end of a lap, at equal power, into the beginning of the next, using only
what is inside the region: 0.6 s with 0.05 s laps every 0.55 s. An engine is one recording, with one
`SfxRandomClip` of one looping region per clip of an `SfxAutomation`.

The regions stand in for `stream_offset` and, on a timeline, for `length`. The last region played is
kept by the clip, so the players of one bank do not repeat each other. The timeline of the editor
draws the first region.

## Occlusion

With `gnd_sfx/occlusion` on, the occluders between a playing `SfxPlayer3D` and the current
`SfxOcclusionListener3D` of its viewport (`make_current()`) muffle it. Without such a node nothing is
looked for: put one at the camera or in the hero's head. Loudness and direction still follow the
`AudioListener3D` or the camera.

Occluders are gnd_sfx's own, the game's physics has no part in it: an `SfxOccluder3D` node, or an
occluder made on the server ([below](#without-nodes)), which costs less when there are many.

| Property of `SfxOccluder3D` | |
|---|---|
| `enabled` | off: as if it were not there, ready to be switched on again |
| `shape` | a `BoxShape3D`, sphere, capsule, cylinder, convex (up to 64 points) or concave polygon; it may be shared and may change |
| `material` | an `SfxOccluderMaterial`: `transmission_low` and `transmission_high`, how much of the sound below and above about 800 Hz passes (0..1); none: `gnd_sfx/occlusion_transmission_low` and `_high` |

Occluders one behind another add up, so make one wall one occluder. A shape that holds the sound or
the listener itself does not count; a concave polygon has no inside, any crossing of it counts, once.
`SfxPlayer3D.occlusion_enabled` switches it off for one player.

How closely it is looked for is set on the `SfxOcclusionListener3D`, for all sounds:

| Property | Default | |
|---|---|---|
| `mode` | `VOLUMETRIC` | `SINGLE_RAY`: the sound's middle alone, all or nothing |
| `ray_count` | 16 | points of the sound looked at |
| `shape` | `DISC` | where they lie: over a `DISC` or in a `SPHERE` around the sound |
| `disc_normal` | zero | the plane of the disc, in world space; zero: it faces the listener |
| `arc` | 360 | degrees of the disc or the sphere used |
| `arc_direction` | zero | the middle of that part, in world space; zero: towards the listener |

The effect grows with the share of the points that is hidden, so a door that shuts muffles the sound
as it goes. Their shape is `SfxPlayer3D.occlusion_radius` big (1 m): something narrower than that hides
less of the sound the farther the listener is from it. In a level whose walls are thin across the
plane it is played in, lay the disc in that plane (`disc_normal` across it), and no ray passes beside them.
Each sound is looked at about every 100 ms by the server's own thread. Off by default, never in the
editor.

## Without nodes

`GndSfxServer` holds the players, the occluders and the occlusion listeners; `SfxPlayer`, `SfxPlayer3D`,
`SfxOccluder3D` and `SfxOcclusionListener3D` are proxies that make one each and call the methods below.
A game may call them itself, as with the engine's servers: `*_create()` gives a `RID`, and whoever made
it frees it. Banks, events and shapes are resources either way.

```gdscript
var horn := GndSfxServer.player_create()
GndSfxServer.player_set_bank(horn, bank)
GndSfxServer.player_set_viewport(horn, get_viewport())   # these two make it 3D;
GndSfxServer.player_set_transform(horn, global_transform) # without them it is heard straight through
GndSfxServer.player_play(horn, &"horn")
GndSfxServer.player_free(horn)

var wall := GndSfxServer.occluder_create()
GndSfxServer.occluder_set_shape(wall, box)                # the server keeps the shape
GndSfxServer.occluder_set_transform(wall, global_transform)
GndSfxServer.occluder_set_world(wall, get_world_3d())
GndSfxServer.occluder_set_enabled(wall, false)
GndSfxServer.occluder_free(wall)
```

`player_set_finished_callback()` stands in for the signal `finished`; the rest is named after the
node's own methods and properties.

## Mixing and threading

`GndSfxServer` is an Engine singleton made with the library, not a node: `SfxPlayer` and
`SfxPlayer3D` are proxies of what it holds. Voices are not nodes either, the mixer is the addon's own.

```
game thread      play(), stop(), set_parameter(); once a frame: places, listeners, `finished`
control thread   runs the events ahead of the audio clock and says "at sample N do X"; occlusion
audio thread     mixes the voices, to the sample; never waits, never allocates
```

- Time is the audio clock's, not the frames': a hitch of the game does not move a sound, and what an
  event times against itself is exact to the sample. A `play()` is heard up to
  `gnd_sfx/lookahead_ms` later (or one block of the audio driver, if that is longer).
- Recordings up to `gnd_sfx/decode_max_seconds` are decoded as the bank is set; longer ones and
  generators are decoded by the control thread while they play.
- Beyond `gnd_sfx/max_real_voices` the quietest voices only keep their place and come back in it.
- The sound of a bus enters it through one internal `AudioStreamPlayer`, the only way the engine
  takes it, so the effects of the bus work as always.
- A recording changed in place is decoded anew by `GndSfxServer.recordings_reload()`; the editor calls it
  after a reimport.
- The API is main-thread only. `SfxGeneratorPlayback._update` runs on the control thread.
- `Engine.time_scale` does not slow the sounds, `AudioServer.playback_speed_scale` does. A paused
  player (`can_process()` false) stops its clock.
- `GndSfxServer.get_stats()` tells how it copes: `voices`, `audible`, `late` (commands that missed
  their sample), `underruns` (streams not decoded in time), `refused`, `decoded_bytes`.

## Project settings

| Setting | Default | |
|---|---|---|
| `gnd_sfx/lookahead_ms` | 20 | how far ahead of the audio clock events are worked out |
| `gnd_sfx/decode_max_seconds` | 10 | recordings up to this long are kept decoded |
| `gnd_sfx/max_real_voices` | 128 | voices mixed at once |
| `gnd_sfx/doppler` | off | pitch follows the speed towards the listener |
| `gnd_sfx/occlusion` | off | occluders muffle what is behind them |
| `gnd_sfx/occlusion_transmission_low`, `_high` | 0.5, 0.1 | what passes an occluder without a material |
| `gnd_sfx/hard_cut_distance` | 1000 | `SfxPlayer3D` falls silent beyond this distance of the camera |
| `gnd_sfx/hard_cut_check_interval` | 5 | seconds between distance checks (of the playing players) |
| `gnd_sfx/hard_cut_check_distance` | 100 | a camera switched or moved this far since the last check is checked at once |

## Synthesized clips

Give the clip an `AudioStreamGenerator` stream and an `SfxGeneratorPlayback` subclass:

```gdscript
extends SfxGeneratorPlayback

func _create_state(playback: AudioStreamGeneratorPlayback, clip: SfxClip):
    return {"phase": 0.0}

func _update(state, context: Dictionary) -> void:
    var playback: AudioStreamGeneratorPlayback = context.stream_playback
    ...  # push_buffer() what get_frames_available() allows

func _cleanup(state) -> void:
    pass
```

`context` holds `delta`, `playback_position`, `event_name`, `clip`, `stream_playback`, `event_time`,
`parameters`, `automation_name` and `automation_value`.

## Known engine bug

`AudioEffectStereoEnhance` with `time_pullout_ms` above 0 reads its buffer before clearing it (Godot
4.8). A stray NaN there, kept by an EQ or a reverb after it, silences the bus for good. The engine
makes a bus's effects anew whenever one is added at run time, so avoid that on such a bus.

## Web

- Godot's web templates load an extension only with **Extensions Support** on in the export preset. There
  is a library for each setting of **Thread Support**, single precision.
- With threads the page has to be cross-origin isolated (`Cross-Origin-Opener-Policy: same-origin`,
  `Cross-Origin-Embedder-Policy: require-corp`): the browser gives `SharedArrayBuffer` to no other.
- Without threads any server will do. The mixer then runs on the page's one thread, as the whole game
  does: a hitch longer than the audio buffer is heard, whatever `gnd_sfx/lookahead_ms`.
- The mixer plays as a stream, through the `AudioWorklet` of Godot's driver, also where the project's
  default playback type is Sample. As for any page, the browser starts sound with the player's first input.

## A single executable

By default an exported game has gnd_sfx's library beside it. Optionally the library is linked into the
export template, and the game is one file (with `binary_format/embed_pck`):

1. `make template-linux template-windows` builds Godot's release templates with gnd_sfx in them and
   leaves them in `~/.cache/gnd_sfx_templates/4.8.stable/` (`TEMPLATES_DIR=`): Linux needs Docker,
   Windows MinGW and scons.
2. In the export preset set `custom_template/release` to the template, and add
   `addons/gnd_sfx/libgndsfx.gdextension,addons/gnd_sfx/bin/*` to `exclude_filter`: with both the
   classes would be registered twice.

The editor, and a game run from it, stay on the GDExtension. A debug export of such a preset has no
gnd_sfx. A new version of Godot or of gnd_sfx needs new templates.

An engine built elsewhere takes the module from `module/gnd_sfx` (`custom_modules=<gnd_sfx>/module`),
with the static libraries of a `-DGND_SFX_STATIC=ON` build in `GND_SFX_LIBS`. They have to come from the
engine's compiler and precision. Another extension linked in the same way has a godot-cpp of its own;
two of them in one executable are not tested.

## Building

```sh
git submodule update --init --recursive
make compile-debug                          # the editor's library, single precision
make compile-debug PRECISION=double         # for a double precision Godot (godot-double)
make compile-release-linux [PRECISION=...]  # in ci/docker/linux-sdk: glibc 2.34, checked
make compile-windows-release [PRECISION=...]  # MinGW
make compile-android-release [PRECISION=...]  # arm64 (ANDROID_ARCH=x86_64: an emulator), ANDROID_NDK_ROOT=<ndk> (API 24, ANDROID_API=...)
make compile-web-release                    # with and without threads, EMSDK_ROOT=<emsdk 6.0.12>
make template-linux template-windows        # export templates with gnd_sfx in them, see above
make import test                            # the GUT tests (GODOT=godot-double for double)
make docs                                   # refresh doc_classes/ after an API change
```

`compile-debug` builds the debug library optimized with symbols (`RelWithDebInfo`), like the
engine's own template_debug: it is what the editor and a game started from it load.
`BUILD_TYPE=Debug` builds it unoptimized for stepping through it.

The libraries land in `addons/gnd_sfx/bin/<platform>/libgndsfx.<platform>.<target>[.double].<arch>`.
`libgndsfx.gdextension` picks the double ones by the `double` feature tag. The double precision API
is dumped from `godot-double` into `extension_api.double.json` (not versioned).

## Moving from the GDScript version

- Resources are native classes now. Run `tools/migrate_tres.py <dir>` over your banks and scenes:
  `script = ExtResource("…/sfx_*.gd")` becomes the native type, and `Array[ExtResource(…)]` becomes
  `Array[SfxClip]` etc.
- `SfxGeneratorPlayback` subclasses rename `create_state` / `update` / `cleanup` to `_create_state` /
  `_update` / `_cleanup`.
- The old `GndSfxServer` autoload of the GDScript version goes (the plugin removes it).
- An `SfxEvent` made in code has no `master_track` (the editor's timeline makes one): a clip without
  a track then plays at unity.
- Resource arrays (`clips`, `events`, …) must be assigned, not changed in place.

## Moving to 0.5.0

Banks and scenes keep their format. What breaks:

- **No autoload.** Remove `GndSfx` from the project's autoloads (Project Settings > Globals): its
  scene is gone, and the engine reports an error for it at every start. `/root/GndSfx` is no more.
- **No voice nodes.** Voices are not children of their player any more.
- `max_polyphony` of the players and `SfxPlaybackRuntime.tail_start_position()` are removed, and so is
  the setting `gnd_sfx/worker_threads`.
- 3D is stereo, also on a surround output, and heard by one listener per viewport. The bus override
  and the reverb of an `Area3D` do not reach it.
- After `stop()` an event waits for its `TRIGGER_SUSTAIN` clips still to come. They used to be lost
  when nothing else was playing, so an old bank may turn out to have a tail nobody heard.
- `SfxEvent.new()` makes no `master_track` any more: set one (`event.master_track = SfxTrack.new()`)
  before you change its `volume_db`, mute, … Saved banks keep theirs.
- In GDScript call the singleton as `GndSfxServer.get_stats()`; a variable typed `GndSfxServer` fails
  at run time (the class and the singleton share the name).

New: `SfxRandomClip`, occlusion, doppler, sample-exact timing.

## 0.4.1

- A player asleep over a held loop catches up with the time it slept through before it is asked
  anything: `stop()` releases through its tracks' release from that moment (in 0.4.0 the sleep was
  spent on it and the sound was cut at once), `play()` starts the new sound at its start.

## Moving to 0.4.0

- **Names (breaking).** `SfxEvent.name` is `event_name`, `SfxParameter.name` and
  `SfxDerivedParameter.name` are `parameter_name`: Godot 4.8 binds no `set_name`/`get_name` over
  `Resource`'s, so the old ones went to `resource_name` and no event was ever found. A bank saved
  before has `name = &"…"` in its events and parameters: rename the key in the `.tres` files
  (nothing reads the old one).
- **The server (breaking).** No player makes a server on the fly any more: the plugin adds the
  `GndSfx` autoload (`addons/gnd_sfx/gnd_sfx_server.tscn`), also in a project it was enabled in
  before (as the editor opens). In game it is the Engine singleton `GndSfxServer`. Without it
  nothing is played, and the first player to play says so once.
- Built against Godot 4.8 (`compatibility_minimum = "4.8"`).
- `SfxRegion.loop` and `loop_crossfade` (new, off by default): a part of a recording that loops.
- `SfxClip.fade_at_length` (new, off by default): a looping timeline clip cut short by its `length`
  fades out through its `fade_out_curve` towards that end, as a one-shot does; a clip at that
  `offset` then plays the ending - a loop and its end timed by the bank alone.

## Behaviour changes

- A looping timeline clip no longer dips at the end of every lap through its `fade_out_curve`; the
  curve fades it only when it is stopped.
- A drained loop (`SfxClip.cut` off) plays its tail at its pitch; it used to be cut short (pitch < 1)
  or held past its end (pitch > 1).
- A time-domain `pitch_curve` may raise the pitch above 1 (it was clamped to 0..1).
- The runtime runs on audio time, not on `Engine.time_scale`.
