extends GutTest

## What the native mixer puts out, rendered offline and looked at frame by frame

const RATE := 44100

var mixer: SfxMixer
var runtime: SfxPlaybackRuntime


func before_each() -> void:
    mixer = SfxMixer.new()
    mixer.configure(RATE, 1.0, 128)
    runtime = SfxPlaybackRuntime.new()
    runtime.set_slot_capacity(8)
    mixer.add_runtime(runtime)


## 16 bit mono; `value` gives the sample of a frame, -1..1
func _wav(frames: int, value: Callable, loop := false, begin := 0, end := 0) -> AudioStreamWAV:
    var data := PackedByteArray()
    data.resize(frames * 2)
    for frame in range(frames):
        data.encode_s16(frame * 2, int(round(value.call(frame) * 32767.0)))
    var stream := AudioStreamWAV.new()
    stream.format = AudioStreamWAV.FORMAT_16_BITS
    stream.mix_rate = RATE
    stream.data = data
    stream.loop_mode = AudioStreamWAV.LOOP_FORWARD if loop else AudioStreamWAV.LOOP_DISABLED
    stream.loop_begin = begin
    stream.loop_end = end if end else frames
    return stream


func _dc(frames: int, loop := false) -> AudioStreamWAV:
    return _wav(frames, func(_frame: int) -> float: return 0.5, loop)


func _clip(stream: AudioStream, offset := 0.0) -> SfxClip:
    var clip := SfxClip.new()
    clip.stream = stream
    clip.offset = offset
    return clip


func _play(clips: Array[SfxClip]) -> SfxEvent:
    var event := SfxTestFixtures.make_event(&"event", clips)
    mixer.prepare_event(event)
    runtime.play(event)
    return event


func _first_sound(frames: PackedVector2Array, from := 0) -> int:
    for frame in range(from, frames.size()):
        if absf(frames[frame].x) > 0.001:
            return frame
    return -1


func _last_sound(frames: PackedVector2Array) -> int:
    for frame in range(frames.size() - 1, -1, -1):
        if absf(frames[frame].x) > 0.001:
            return frame
    return -1


func _biggest_step(frames: PackedVector2Array) -> float:
    var biggest := 0.0
    for frame in range(1, frames.size()):
        biggest = maxf(biggest, absf(frames[frame].x - frames[frame - 1].x))
    return biggest


func test_recording_comes_out_sample_for_sample() -> void:
    var value := func(frame: int) -> float: return sin(frame * 0.05) * 0.8
    _play([_clip(_wav(3000, value))])
    var frames := mixer.render(4000)
    var worst := 0.0
    for frame in range(3000):
        worst = maxf(worst, absf(frames[frame].x - value.call(frame)))
    assert_lt(worst, 0.0002, "Every frame is the recording's own")
    assert_eq(_last_sound(frames.slice(3000)), -1, "Nothing after its end")
    assert_false(runtime.is_playing(&"event"), "The runtime knows it ended")


func test_clip_starts_on_the_frame_of_its_offset() -> void:
    _play([_clip(_dc(1000), 0.1234)])
    assert_almost_eq(_first_sound(mixer.render(RATE / 2)), int(round(0.1234 * RATE)), 1)


func test_loop_cut_by_its_length_meets_the_next_clip() -> void:
    var loop := _clip(_dc(5000, true))
    loop.length = 0.1
    var ending := _clip(_wav(4410, func(_frame: int) -> float: return -0.5), 0.1)
    _play([loop, ending])
    var frames := mixer.render(RATE / 2)
    assert_almost_eq(frames[4405].x, 0.5, 0.001, "The loop plays up to its length")
    assert_almost_eq(frames[4410 + 70].x, -0.5, 0.001, "The ending is alone once the cut is over")
    assert_almost_eq(_last_sound(frames), 8819, 2, "The ending plays whole from there")


func test_loop_seam_is_exact() -> void:
    # a whole number of periods in the loop: any seam error shows as a step
    var value := func(frame: int) -> float: return sin(TAU * frame / 100.0) * 0.9
    _play([_clip(_wav(2000, value, true, 500, 1500))])
    var frames := mixer.render(20000)
    var worst := 0.0
    for frame in range(20000):
        worst = maxf(worst, absf(frames[frame].x - value.call(frame)))
    assert_lt(worst, 0.0002, "Lap after lap it is one sine")


func test_block_size_does_not_change_the_sound() -> void:
    var rendered: Array[PackedVector2Array] = []
    for block in [64, 512, 1000]:
        before_each()
        var clip := _clip(_wav(9000, func(frame: int) -> float: return sin(frame * 0.03)), 0.05)
        clip.fade_in_curve = SfxTestFixtures.make_linear_curve(0.0, 0.05, 0.0, 1.0)
        clip.fade_out_curve = SfxTestFixtures.make_linear_curve(0.0, 0.05, 1.0, 0.0)
        clip.pitch_curve = SfxTestFixtures.make_linear_curve(0.0, 0.1, 1.0, 1.5)
        _play([clip])
        rendered.append(mixer.render(16000, block))
    for other in [1, 2]:
        var worst := 0.0
        for frame in range(16000):
            worst = maxf(worst, absf(rendered[0][frame].x - rendered[other][frame].x))
        assert_lt(worst, 0.0001, "Same event, same sound")


func test_fade_at_length_reaches_silence_at_the_length() -> void:
    var clip := _clip(_dc(30000, true))
    clip.length = 0.5
    clip.fade_at_length = true
    clip.fade_out_curve = SfxTestFixtures.make_linear_curve(0.0, 0.2, 1.0, 0.0)
    _play([clip])
    var frames := mixer.render(RATE)
    assert_almost_eq(frames[int(0.29 * RATE)].x, 0.5, 0.005, "Full before the fade")
    assert_almost_eq(frames[int(0.4 * RATE)].x, 0.25, 0.005, "Half way half as loud")
    assert_almost_eq(_last_sound(frames), int(0.5 * RATE), 250, "Silent at the length")
    assert_lt(_biggest_step(frames.slice(1)), 0.001, "And even all along")


func test_adsr_is_even() -> void:
    var event := SfxTestFixtures.make_event(&"event", [_clip(_dc(5000, true))])
    event.adsr_enabled = true
    event.attack = 0.1
    event.release = 0.1
    mixer.prepare_event(event)
    runtime.play(event)
    var frames := mixer.render(8960)
    assert_almost_eq(frames[2205].x, 0.25, 0.005, "Half way through the attack")
    assert_almost_eq(frames[8000].x, 0.5, 0.001)
    runtime.stop(&"event")
    var tail := mixer.render(8820)
    assert_almost_eq(tail[2205].x, 0.25, 0.01, "Half way through the release")
    assert_almost_eq(_last_sound(tail), 4410, 300)
    assert_lt(maxf(_biggest_step(frames.slice(1)), _biggest_step(tail)), 0.001)


func test_immediate_stop_does_not_click() -> void:
    _play([_clip(_dc(5000, true))])
    mixer.render(5120)
    runtime.stop(&"event", true)
    var frames := mixer.render(2048)
    assert_lt(_biggest_step(frames), 0.02, "A cut is a short fade")
    assert_lt(_last_sound(frames), 400, "Yet it is a cut")


func test_drained_loop_plays_out_its_lap() -> void:
    var event := SfxTestFixtures.make_event(&"event")
    var automation := SfxTestFixtures.make_automation(&"rpm", 0.0, 1000.0, 500.0)
    var clip: SfxClip = automation.clips[0]
    clip.stream = _dc(10000, true)
    clip.length = 100.0
    clip.cut = false
    event.automations = [automation]
    mixer.prepare_event(event)
    runtime.play(event, 0.0, {"rpm": 550.0})
    mixer.render(12032)
    runtime.modulate(&"event", {"rpm": 650.0})
    var frames := mixer.render(20000)
    assert_almost_eq(_last_sound(frames) + 12032, 20000, 2, "To the end of the second lap, no further")
    assert_lt(_biggest_step(frames.slice(0, 7000)), 0.001, "With no restart on the way")


func test_quietest_voices_go_virtual_and_come_back_in_place() -> void:
    mixer.configure(RATE, 1.0, 1)
    var value := func(frame: int) -> float: return frame / 40000.0
    var loud_clip := _clip(_dc(4096))
    loud_clip.track = SfxTrack.new()
    loud_clip.track.volume_db = 12.0
    _play([_clip(_wav(40000, value)), loud_clip])
    mixer.render(2048)
    assert_eq(mixer.get_stats().voices, 2)
    assert_eq(mixer.get_stats().audible, 1, "Only the loudest is mixed")
    mixer.render(8192)
    var frames := mixer.render(1024)
    assert_almost_eq(frames[1000].x, value.call(2048 + 8192 + 1000), 0.001, "Back where it would have been")


func test_long_stream_is_decoded_while_it_plays() -> void:
    mixer.set_decode_max_seconds(0.1)
    var value := func(frame: int) -> float: return sin(frame * 0.05) * 0.8
    _play([_clip(_wav(30000, value))])
    var frames := mixer.render(40000)
    assert_eq(mixer.get_stats().decoded_bytes, 0, "Nothing is kept decoded")
    assert_eq(mixer.get_stats().underruns, 0)
    if is_equal_approx(AudioServer.get_mix_rate(), RATE):
        var worst := 0.0
        for frame in range(29000):
            worst = maxf(worst, absf(frames[frame + 2].x - value.call(frame)))
        assert_lt(worst, 0.001, "It sounds as the recording, the engine's two frames later")


func test_stream_of_unknown_length_ends_the_event() -> void:
    var randomizer := AudioStreamRandomizer.new()
    randomizer.add_stream(0, _dc(4000))
    _play([_clip(randomizer)])
    var frames := mixer.render(16384)
    assert_gt(_last_sound(frames), 3000, "It is heard")
    assert_false(runtime.is_playing(&"event"), "And its end ends the event")


func test_qoa_decodes_to_the_whole_recording() -> void:
    var path := ProjectSettings.globalize_path("res://sounds/assets/91512__timkahn__switch_01-on.wav")
    var plain := AudioStreamWAV.load_from_file(path, {"compress/mode": 0})
    var packed := AudioStreamWAV.load_from_file(path, {"compress/mode": 2})
    assert_eq(packed.format, AudioStreamWAV.FORMAT_QOA)
    var rendered: Array[PackedVector2Array] = []
    for stream in [plain, packed]:
        before_each()
        mixer.configure(stream.mix_rate, 1.0, 128)
        _play([_clip(stream)])
        rendered.append(mixer.render(int(stream.get_length() * stream.mix_rate)))
    var error := 0.0
    var power := 0.0
    for frame in range(rendered[0].size()):
        error += rendered[0][frame].distance_squared_to(rendered[1][frame])
        power += rendered[0][frame].length_squared()
    assert_gt(power, 0.0)
    assert_lt(error / power, 0.1, "The same sound at the same frames (one frame off the error is above 1)")


func test_place_is_heard_as_the_engine_would() -> void:
    var ear := Transform3D.IDENTITY
    var ahead := SfxMixer.get_spatial_pan(0, 10.0, 0.0, 0.5, Vector3(0, 0, -20), ear)
    assert_almost_eq(float(ahead.left), 0.5 * sqrt(0.5), 0.001, "Twice the unit size: half as loud")
    assert_almost_eq(float(ahead.left), float(ahead.right), 0.0001)
    var square := SfxMixer.get_spatial_pan(1, 10.0, 0.0, 0.5, Vector3(0, 0, -20), ear)
    assert_almost_eq(float(square.left), 0.25 * sqrt(0.5), 0.001)
    var right := SfxMixer.get_spatial_pan(3, 10.0, 0.0, 0.5, Vector3(20, 0, 0), ear)
    assert_almost_eq(float(right.right), sqrt(0.8), 0.001, "f = 0.6 at the default panning strength")
    assert_almost_eq(float(right.left), sqrt(0.2), 0.001)
    var near := SfxMixer.get_spatial_pan(0, 10.0, 0.0, 0.5, Vector3.ZERO, ear)
    assert_almost_eq(float(near.left), db_to_linear(3.0) * sqrt(0.5), 0.001, "Never louder than max_db")
    var far := SfxMixer.get_spatial_pan(0, 10.0, 30.0, 0.5, Vector3(0, 0, -31), ear)
    assert_eq(float(far.left), 0.0, "Beyond max_distance it is silent")
    var turned := Transform3D(Basis(Vector3.UP, PI / 2.0), Vector3.ZERO)
    var pan := SfxMixer.get_spatial_pan(3, 10.0, 0.0, 0.5, Vector3(0, 0, -20), turned)
    assert_gt(float(pan.right), float(pan.left), "The listener's own right")


## A gain reaches the voice after the attenuation and its max_db clamp: a clip muted by its curve
## stays silent even at the listener
func test_muted_automation_clip_stays_silent() -> void:
    var muted := _clip(_dc(5000, true))
    muted.fade_in_curve = SfxTestFixtures.make_linear_curve(0.5, 1.0, 0.0, 1.0)
    var event := SfxTestFixtures.make_event(&"event")
    var automation := SfxAutomation.new()
    automation.parameter_name = &"toggle"
    automation.clips = [muted]
    event.automations = [automation]
    mixer.prepare_event(event)
    runtime.play(event, 0.0, {"toggle": 0.0})
    assert_eq(_first_sound(mixer.render(4096)), -1)


func test_hitch_of_the_game_does_not_move_a_clip() -> void:
    var bank := SfxBank.new()
    var event := SfxTestFixtures.make_event(&"event", [_clip(_dc(4410)), _clip(_dc(4410), 0.1), _clip(_dc(44100, true), 0.15)])
    bank.events = [event]
    var player := SfxPlayer.new()
    player.bank = bank
    add_child_autoqfree(player)
    await get_tree().create_timer(0.3, true, false, true).timeout
    var before: Dictionary = GndSfxServer.get_stats()
    player.play(&"event")
    OS.delay_msec(400) # the main thread is stuck
    var after: Dictionary = GndSfxServer.get_stats()
    assert_eq(after.voices, 1, "The third clip plays, the first two are over: nobody waited for a frame")
    assert_eq(after.late, before.late, "And nothing was late")
    assert_eq(after.underruns, before.underruns)


# --- SfxRandomClip: regions of one recording ----------------------------------------------------

## Three takes of 0.1 s in one recording, each at a level of its own; the level jumps up at 0.05 s
## into a take (its anchor)
func _takes(offset := 0.0) -> SfxRandomClip:
    var clip := SfxRandomClip.new()
    clip.stream = _wav(RATE, func(frame: int) -> float:
        var take := frame / 11025
        var at := frame % 11025
        return 0.0 if at >= 4410 or take > 2 else 0.2 * (take + 1) * (1.0 if at >= 2205 else 0.25))
    clip.offset = offset
    var regions: Array[SfxRegion] = []
    for take in 3:
        var region := SfxRegion.new()
        region.start = take * 0.25
        region.length = 0.1
        regions.append(region)
    clip.regions = regions
    return clip


func _peak(frames: PackedVector2Array) -> float:
    var top := 0.0
    for frame in frames:
        top = maxf(top, absf(frame.x))
    return top


## Which take (1..3) each of `turns` plays was
func _heard(clip: SfxRandomClip, turns: int) -> Array:
    var event := _play([clip])
    var heard := []
    for turn in turns:
        if turn:
            runtime.play(event)
        var frames := mixer.render(8960)
        heard.append(roundi(_peak(frames) / 0.2))
        assert_almost_eq(_last_sound(frames), 4410, 300, "The region's length ends it")
    return heard


func _repeats(heard: Array) -> int:
    return range(1, heard.size()).filter(func(turn: int) -> bool: return heard[turn] == heard[turn - 1]).size()


func test_random_clip_modes() -> void:
    var clip := _takes()
    var heard := _heard(clip, 30)
    assert_eq(_repeats(heard), 0, "No repeats by default")
    for take in [1, 2, 3]:
        assert_has(heard, take)
    clip = _takes()
    clip.playback_mode = SfxRandomClip.SEQUENTIAL
    assert_eq(_heard(clip, 7), [1, 2, 3, 1, 2, 3, 1])
    clip = _takes()
    clip.playback_mode = SfxRandomClip.RANDOM
    assert_gt(_repeats(_heard(clip, 40)), 0, "Plain random may repeat")
    clip = _takes()
    clip.playback_mode = SfxRandomClip.SHUFFLE
    heard = _heard(clip, 30)
    assert_eq(_repeats(heard), 0)
    for turn in range(0, 30, 3):
        var together := heard.slice(turn, turn + 3)
        together.sort()
        assert_eq(together, [1, 2, 3], "Each once a round")


func test_region_weight() -> void:
    var clip := _takes()
    clip.playback_mode = SfxRandomClip.RANDOM
    clip.regions[0].weight = 0.0
    clip.regions[1].weight = 9.0
    var heard := _heard(clip, 60)
    assert_does_not_have(heard, 1, "Weight 0: never")
    assert_gt(heard.count(2), 2 * heard.count(3), "The heavier one oftener")


func _jump(frames: PackedVector2Array) -> int:
    var top := _peak(frames)
    for frame in frames.size():
        if absf(frames[frame].x) > 0.6 * top:
            return frame
    return -1


func test_anchor_falls_on_the_offset() -> void:
    for case in [[0.2, 0.0, 0.2], [0.02, 0.0, 0.02], [0.3, 0.25, 0.05], [0.3, 0.28, 0.02]]:
        before_each()
        var clip := _takes(case[0])
        for region in clip.regions:
            region.anchor = 0.05
        var event := SfxTestFixtures.make_event(&"event", [clip] as Array[SfxClip])
        mixer.prepare_event(event)
        runtime.play(event, case[1])
        assert_almost_eq(_jump(mixer.render(22050)), int(case[2] * RATE), 3, "Offset %s played from %s" % [case[0], case[1]])


func test_anchor_counts_from_the_stop_on_a_sustain_clip() -> void:
    for offset in [0.02, 0.2]:
        before_each()
        var clip := _takes(offset)
        clip.trigger_mode = SfxClip.TRIGGER_SUSTAIN
        for region in clip.regions:
            region.anchor = 0.05
        _play([clip])
        assert_eq(_first_sound(mixer.render(4608)), -1, "Silent until the stop")
        runtime.stop(&"event")
        assert_almost_eq(_jump(mixer.render(22272)), int(offset * RATE), 3, "Offset %s" % offset)


func test_random_pitch_keeps_the_anchor_and_gain_scales_the_region() -> void:
    var clip := _takes(0.2)
    clip.random_pitch = 1.5
    clip.regions = [clip.regions[2]] as Array[SfxRegion]
    clip.regions[0].anchor = 0.05
    clip.regions[0].gain_db = -6.0
    var event := SfxTestFixtures.make_event(&"event", [clip] as Array[SfxClip])
    mixer.prepare_event(event)
    var starts := {}
    for turn in 6:
        runtime.play(event)
        var frames := mixer.render(22272)
        assert_almost_eq(_jump(frames), int(0.2 * RATE), 3, "The anchor, at any pitch")
        assert_almost_eq(_peak(frames), 0.6 * db_to_linear(-6.0), 0.05)
        starts[_first_sound(frames)] = true
    assert_gt(starts.size(), 1, "The pitch differs")


func test_anchor_counts_the_pitch_curve() -> void:
    for pitches in [[0.9, 0.9], [1.2, 1.2], [0.6, 1.6]]:
        before_each()
        var clip := _takes(1.5)
        clip.random_pitch = 1.1
        clip.pitch_curve = Curve.new()
        clip.pitch_curve.max_value = 2.0
        clip.pitch_curve.max_domain = 0.1
        var slope: float = (pitches[1] - pitches[0]) / 0.1
        clip.pitch_curve.add_point(Vector2(0.0, pitches[0]), 0.0, slope)
        clip.pitch_curve.add_point(Vector2(0.1, pitches[1]), slope, 0.0)
        for region in clip.regions:
            region.anchor = 0.05
        var event := SfxTestFixtures.make_event(&"event", [clip] as Array[SfxClip])
        mixer.prepare_event(event)
        runtime.play(event, 1.0)
        assert_almost_eq(_jump(mixer.render(44032)), int(0.5 * RATE), 3 if slope == 0.0 else 100, "Pitch %s" % [pitches])


# --- Regions that loop --------------------------------------------------------------------------

const REGION_START := 0.15
const REGION_LENGTH := 0.6
const CROSSFADE := 0.05


func _noise(frame: float) -> float:
    return 0.3 * sin(frame * 0.031) + 0.2 * sin(frame * 0.0473 + 1.0) + frame / 400000.0


func _looping_clip(stream: AudioStream, crossfade := CROSSFADE, start := REGION_START) -> SfxRandomClip:
    var region := SfxRegion.new()
    region.start = start
    region.length = REGION_LENGTH
    region.loop = true
    region.loop_crossfade = crossfade
    var clip := SfxRandomClip.new()
    clip.stream = stream
    clip.regions = [region] as Array[SfxRegion]
    return clip


## The sample `travel` frames of the recording after the region began
func _lapped(travel: float, crossfade: float) -> float:
    var begin := REGION_START * RATE
    var fade := crossfade * RATE
    var lap := REGION_LENGTH * RATE - fade
    var at := travel if travel < lap + fade else fade + fmod(travel - fade, lap)
    var way := (at - lap) / fade if fade and at > lap else 0.0
    return _noise(begin + at) * sqrt(1.0 - way) + (_noise(begin + at - lap) * sqrt(way) if way else 0.0)


func _worst_lapped(frames: PackedVector2Array, crossfade: float, rate := 1.0, from := 100) -> float:
    var worst := 0.0
    for frame in range(from, frames.size()):
        worst = maxf(worst, absf(frames[frame].x - _lapped(frame * rate, crossfade)))
    return worst


func test_region_loops_whatever_the_loop_of_its_stream() -> void:
    for looped: bool in [false, true]:
        for crossfade: float in [0.0, CROSSFADE]:
            before_each()
            _play([_looping_clip(_wav(2 * RATE, _noise, looped), crossfade)])
            assert_lt(_worst_lapped(mixer.render(3 * RATE), crossfade), 0.001, "Lap after lap, crossfade %s" % crossfade)
            assert_true(runtime.is_playing(&"event"))


func test_region_loop_at_another_pitch() -> void:
    var clip := _looping_clip(_wav(2 * RATE, _noise))
    clip.pitch_curve = SfxTestFixtures.make_linear_curve(0.0, 1.0, 0.8, 0.8)
    _play([clip])
    assert_lt(_worst_lapped(mixer.render(4 * RATE), CROSSFADE, 0.8), 0.001, "The seam keeps its place in the recording")


func test_region_loop_of_a_long_stream() -> void:
    mixer.set_decode_max_seconds(0.1)
    _play([_looping_clip(_wav(2 * RATE, _noise))])
    var frames := mixer.render(3 * RATE)
    assert_eq(mixer.get_stats().decoded_bytes, 0)
    assert_eq(mixer.get_stats().underruns, 0)
    if is_equal_approx(AudioServer.get_mix_rate(), RATE):
        assert_lt(_worst_lapped(frames, CROSSFADE), 0.002, "The same laps, decoded while it plays")


func test_region_loop_fades_in_once() -> void:
    var clip := _looping_clip(_wav(2 * RATE, func(_frame: int) -> float: return 0.5), 0.0)
    clip.fade_in_curve = SfxTestFixtures.make_linear_curve(0.0, 0.2, 0.0, 1.0)
    _play([clip])
    var frames := mixer.render(2 * RATE)
    assert_lt(frames[RATE / 20].x, 0.2, "It fades in")
    var lowest := 1.0
    for frame in range(RATE / 4, frames.size(), 100):
        lowest = minf(lowest, frames[frame].x)
    assert_almost_eq(lowest, 0.5, 0.001, "Not again on the next laps")


func _engine(cut: bool) -> SfxEvent:
    var stream := _wav(3 * RATE, _noise)
    var automation := SfxAutomation.new()
    automation.parameter_name = &"distance"
    automation.max_domain = 3.0
    var clips: Array[SfxClip] = []
    for part in 2:
        var clip := _looping_clip(stream, CROSSFADE, REGION_START + part)
        clip.offset = part * 2.0
        clip.length = 1.0
        clip.cut = cut
        clips.append(clip)
    automation.clips = clips
    var event := SfxTestFixtures.make_event(&"event")
    event.automations = [automation] as Array[SfxAutomation]
    var parameter := SfxParameter.new()
    parameter.parameter_name = &"distance"
    var bank := SfxBank.new()
    bank.parameters = [parameter] as Array[SfxParameter]
    bank.events = [event] as Array[SfxEvent]
    runtime.set_bank(bank)
    mixer.prepare_event(event)
    return event


func test_region_loop_in_an_automation_is_not_started_again_by_its_parameter() -> void:
    var event := _engine(true)
    runtime.play(event)
    var frames := PackedVector2Array()
    for step in 200:
        runtime.set_parameter(&"distance", step / 200.0)
        frames.append_array(mixer.render(735))
    assert_lt(_worst_lapped(frames, CROSSFADE), 0.001, "One voice, lap after lap")
    runtime.stop(&"event")
    assert_lt(_last_sound(mixer.render(RATE / 10)), 400, "Stopped at once")
    runtime.play(event)
    var again := mixer.render(2 * RATE)
    var ahead := range(400).filter(func(from: int) -> bool: return _worst_lapped(again.slice(from, from + 300), CROSSFADE) < 0.0005)
    assert_eq(ahead.size(), 1, "Heard within the mixer's lookahead")
    assert_lt(_worst_lapped(again.slice(ahead[0] if ahead else 0), CROSSFADE), 0.001, "Played again, from the region's start")


func test_region_loop_without_a_cut_ends_with_its_lap() -> void:
    for leave: float in [0.3, 0.57]: # before the crossfade, and in the middle of it
        before_each()
        runtime.play(_engine(false))
        var frames := mixer.render(int(leave * RATE))
        runtime.set_parameter(&"distance", 1.5)
        frames.append_array(mixer.render(RATE))
        assert_almost_eq(_last_sound(frames), int(REGION_LENGTH * RATE), 300, "Left at %s" % leave)
        assert_lt(_biggest_step(frames.slice(100)), 0.03, "No click")
