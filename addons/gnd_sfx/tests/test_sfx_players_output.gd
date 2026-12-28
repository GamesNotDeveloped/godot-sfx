extends GutTest

## Players of the game's tree, heard where the engine mixes: on their audio bus

const BUS := &"SfxTest"

var capture: AudioEffectCapture


func before_each() -> void:
    capture = AudioEffectCapture.new()
    capture.buffer_length = 2.0
    AudioServer.add_bus()
    AudioServer.set_bus_name(AudioServer.bus_count - 1, BUS)
    AudioServer.add_bus_effect(AudioServer.bus_count - 1, capture)


func after_each() -> void:
    AudioServer.remove_bus(AudioServer.get_bus_index(BUS))


func _bank() -> SfxBank:
    var clip := SfxTestFixtures.make_clip(0.0, 1.0, true) # a constant, so a level is a gain
    var bank := SfxBank.new()
    bank.events = [SfxTestFixtures.make_event(&"loop", [clip])]
    return bank


func _add(player: Node) -> Node:
    player.bus = BUS
    player.bank = _bank()
    add_child_autofree(player)
    return player


func _wait(seconds := 0.35) -> void:
    await get_tree().create_timer(seconds, true, false, true).timeout


## The last frame of what the bus got since the last look
func _heard() -> Vector2:
    capture.clear_buffer()
    await _wait()
    var frames := capture.get_buffer(capture.get_frames_available())
    return frames[-1].abs() if frames else Vector2.ZERO


func test_player_is_heard_on_its_bus() -> void:
    var player: SfxPlayer = _add(SfxPlayer.new())
    assert_eq(await _heard(), Vector2.ZERO)
    player.play(&"loop")
    assert_gt((await _heard()).x, 0.1)
    player.bus = &"Master"
    assert_eq(await _heard(), Vector2.ZERO, "Moved to another bus while it plays")


func test_paused_player_is_silent_and_goes_on() -> void:
    var player: SfxPlayer = _add(SfxPlayer.new())
    player.play(&"loop")
    assert_gt((await _heard()).x, 0.1)
    player.process_mode = Node.PROCESS_MODE_DISABLED
    assert_eq(await _heard(), Vector2.ZERO)
    var before: float = player.get_event_visualization_state(&"loop")["event_time"]
    await _wait()
    assert_almost_eq(float(player.get_event_visualization_state(&"loop")["event_time"]), before, 0.001, "Its time stands")
    player.process_mode = Node.PROCESS_MODE_INHERIT
    assert_gt((await _heard()).x, 0.1)


func test_player_moved_in_the_tree_plays_on() -> void:
    var player: SfxPlayer = _add(SfxPlayer.new())
    player.play(&"loop")
    await _wait()
    remove_child(player)
    assert_eq(await _heard(), Vector2.ZERO, "Out of the tree it is silent")
    add_child(player)
    assert_gt((await _heard()).x, 0.1, "Back in, it plays on")


## A level still being built: its players have their banks, the camera moves, nothing has a place yet
## (an error of the engine fails the test)
func test_player_out_of_the_tree_is_not_asked_for_its_place() -> void:
    var camera := Camera3D.new()
    add_child_autofree(camera)
    camera.make_current()
    var player: SfxPlayer3D = autofree(SfxPlayer3D.new())
    player.bank = _bank()
    player.bus = BUS
    player.play(&"loop")
    assert_eq(await _heard(), Vector2.ZERO, "Out of the tree it is silent")
    for i in 3:
        camera.position.x += 500.0 # looked at again at once: hard_cut_check_distance
        await get_tree().process_frame
    camera.position = Vector3.ZERO
    add_child(player)
    player.play(&"loop")
    assert_gt((await _heard()).x, 0.1, "In the tree it is heard")


func test_freed_player_falls_silent() -> void:
    var player := SfxPlayer.new()
    player.bus = BUS
    player.bank = _bank()
    add_child(player)
    player.play(&"loop")
    assert_gt((await _heard()).x, 0.1)
    player.free()
    assert_eq(await _heard(), Vector2.ZERO)


func test_3d_player_follows_its_place_and_the_camera() -> void:
    var camera := Camera3D.new()
    add_child_autofree(camera)
    camera.make_current()
    var player: SfxPlayer3D = SfxPlayer3D.new()
    player.position = Vector3(20.0, 0.0, 0.0)
    _add(player)
    player.play(&"loop")
    var right := await _heard()
    assert_gt(right.x, 0.01)
    assert_almost_eq(right.y / right.x, 2.0, 0.05, "sqrt(0.8) to sqrt(0.2): as AudioStreamPlayer3D pans it")
    player.position = Vector3(-20.0, 0.0, 0.0)
    var left := await _heard()
    assert_almost_eq(left.x / left.y, 2.0, 0.05)
    player.position = Vector3(-40.0, 0.0, 0.0)
    assert_almost_eq((await _heard()).x / left.x, 0.5, 0.05, "Twice as far, half as loud")


func test_player_freed_at_finished_is_heard_to_the_end() -> void:
    var player := SfxPlayer.new()
    player.bus = BUS
    var bank := SfxBank.new()
    bank.events = [SfxTestFixtures.make_event(&"shot", [SfxTestFixtures.make_clip(0.0, 0.2)])]
    player.bank = bank
    add_child(player)
    player.finished.connect(player.queue_free)
    assert_eq(await _heard(), Vector2.ZERO, "The test before it has rung out")
    capture.clear_buffer()
    player.play(&"shot")
    await _wait(0.7)
    assert_false(is_instance_valid(player))
    var loud := 0
    for frame in capture.get_buffer(capture.get_frames_available()):
        loud += int(absf(frame.x) > 0.1)
    assert_almost_eq(loud, int(0.2 * AudioServer.get_mix_rate()), 8, "Not a frame of it is lost")


## A steady loop leaves its player with nothing to do; what is asked of it then is done from now,
## not from when it was last looked at (0.4.0 spent the whole release, and began a play() late)
func test_steady_player_releases_and_plays_from_the_moment_it_is_told() -> void:
    var player := SfxPlayer.new()
    var bank := _bank()
    var track := SfxTrack.new()
    track.adsr_enabled = true
    track.release = 0.6
    bank.events[0].clips[0].track = track
    bank.events[0].tracks = [track]
    bank.events.append(SfxTestFixtures.make_event(&"other", [SfxTestFixtures.make_clip(0.0, 1.0, true)]))
    player.bus = BUS
    player.bank = bank
    add_child_autofree(player)
    player.play(&"loop")
    await _wait(1.2)
    player.play(&"other")
    assert_lt(float(player.get_event_visualization_state(&"other")["event_time"]), 0.05)
    player.stop(&"other", true)
    await _wait(1.0)
    capture.clear_buffer()
    player.stop(&"loop")
    await _wait(1.2)
    var fading := 0
    var peak := 0.0
    for frame in capture.get_buffer(capture.get_frames_available()):
        peak = maxf(peak, absf(frame.x))
        fading += int(absf(frame.x) > 0.02 * peak and absf(frame.x) < 0.98 * peak)
    assert_almost_eq(fading / AudioServer.get_mix_rate(), 0.6, 0.05, "The track's whole release is heard")


## A distant sound is dulled by the level it is heard at, its own volume included, exactly as
## AudioStreamPlayer3D dulls it (played beside it)
func test_distant_treble_is_dulled_as_the_engine_dulls_it() -> void:
    add_child_autofree(Camera3D.new())
    var data := PackedByteArray()
    data.resize(176400) # not looped: AudioStreamPlayer3D clicks at the seam
    for i in 88200:
        data.encode_s16(i * 2, int(sin(TAU * 12000.0 * i / 44100.0) * 3000.0))
    var stream := AudioStreamWAV.new()
    stream.format = AudioStreamWAV.FORMAT_16_BITS
    stream.data = data
    for volume in [-10.0, 0.0, 10.0]:
        var engine := AudioStreamPlayer3D.new()
        engine.stream = stream
        engine.volume_db = volume
        engine.max_db = 3.0 + volume
        var level := await _treble(engine, func() -> void: engine.play())
        var player := SfxPlayer3D.new()
        var clip := SfxClip.new()
        clip.stream = stream
        clip.track = SfxTrack.new()
        clip.track.volume_db = volume
        var bank := SfxBank.new()
        bank.events = [SfxTestFixtures.make_event(&"tone", [clip])]
        bank.events[0].tracks = [clip.track]
        player.bank = bank
        assert_almost_eq(await _treble(player, func() -> void: player.play(&"tone")), level, 0.5, "At %s dB" % volume)


func _treble(player: Node3D, play: Callable) -> float:
    player.bus = BUS
    player.attenuation_model = 1
    player.max_distance = 22.0
    player.position = Vector3(0.0, 0.0, -12.0)
    add_child(player)
    play.call()
    await _wait()
    capture.clear_buffer()
    await _wait()
    var power := 0.0
    var frames := capture.get_buffer(capture.get_frames_available())
    for frame in frames:
        power += frame.x * frame.x
    player.free()
    await _wait()
    return linear_to_db(sqrt(power / maxi(frames.size(), 1)))


func _camera() -> Camera3D:
    var camera := Camera3D.new()
    add_child_autofree(camera)
    camera.make_current()
    return camera


## A recording that ends in the last frames of a block, unheard: its voice comes back all the same
func test_unheard_one_shots_give_their_voices_back() -> void:
    _camera()
    var stream := AudioStreamWAV.new()
    stream.format = AudioStreamWAV.FORMAT_16_BITS
    stream.mix_rate = 32000
    stream.data = SfxTestFixtures.make_wav(0.1).data.slice(0, 1450) # 999.1 frames of 44100 Hz: 25 before a multiple of 256
    var clip := SfxClip.new()
    clip.stream = stream
    var bank := SfxBank.new()
    bank.events = [SfxTestFixtures.make_event(&"shot", [clip])]
    var player := SfxPlayer3D.new()
    player.max_distance = 1
    player.max_tracks = 32
    player.position.z = -50.0
    player.bank = bank
    add_child_autofree(player)
    for i in 40:
        for k in 16:
            player.play(&"shot")
        await _wait(0.02 + randf() * 0.01)
    await _wait()
    assert_eq(GndSfxServer.get_stats().held, 0)


func test_as_many_equal_voices_as_there_is_room_for_are_mixed() -> void:
    ProjectSettings.set_setting("gnd_sfx/max_real_voices", 8)
    var players := []
    for i in 12:
        players.append(_add(SfxPlayer.new()))
        players[-1].play(&"loop")
    await _wait()
    assert_eq(GndSfxServer.get_stats().audible, 8)
    ProjectSettings.set_setting("gnd_sfx/max_real_voices", 128)


func test_finished_waits_for_what_has_begun_meanwhile() -> void:
    var player: SfxPlayer = _add(SfxPlayer.new())
    watch_signals(player)
    player.play(&"loop")
    await _wait()
    player.stop(&"loop", true)
    player.play(&"loop")
    await _wait()
    assert_signal_not_emitted(player, "finished")
    player.stop(&"loop", true)
    await _wait()
    assert_signal_emit_count(player, "finished", 1)


func test_player_with_a_place_but_no_viewport_is_silent() -> void:
    _camera()
    var player: RID = GndSfxServer.player_create()
    GndSfxServer.player_set_bus(player, BUS)
    GndSfxServer.player_set_bank(player, _bank())
    GndSfxServer.player_set_viewport(player, get_viewport())
    GndSfxServer.player_set_transform(player, Transform3D())
    GndSfxServer.player_play(player, &"loop")
    assert_gt((await _heard()).x, 0.1)
    GndSfxServer.player_set_viewport(player, null)
    assert_eq(await _heard(), Vector2.ZERO)
    GndSfxServer.player_free(player)


func test_hard_cut_switched_off_lets_it_play_again() -> void:
    _camera()
    var player: SfxPlayer3D = SfxPlayer3D.new()
    player.position.z = -2000.0
    player.attenuation_model = 3
    _add(player)
    player.play(&"loop")
    assert_false(player.is_playing(&"loop"), "Too far")
    player.hard_cut_enabled = false
    player.play(&"loop")
    assert_gt((await _heard()).x, 0.1)


func test_recording_changed_in_place_is_decoded_anew() -> void:
    var player: SfxPlayer = _add(SfxPlayer.new())
    var stream: AudioStreamWAV = player.bank.events[0].clips[0].stream
    player.play(&"loop")
    var before := (await _heard()).x
    var data := stream.data
    data.fill(0)
    stream.data = data
    GndSfxServer.recordings_reload()
    player.stop(&"loop", true)
    player.play(&"loop")
    assert_gt(before, 0.1)
    assert_eq(await _heard(), Vector2.ZERO)


func test_curve_edited_while_it_plays_is_heard() -> void:
    var player: SfxPlayer = _add(SfxPlayer.new())
    var modulation := SfxParameterModulation.new()
    modulation.parameter_name = &"level"
    modulation.default_value = 1.0
    modulation.curve = SfxTestFixtures.make_constant_curve(1.0)
    player.bank.events[0].parameter_modulations = [modulation]
    player.play(&"loop")
    var before := (await _heard()).x
    for i in modulation.curve.point_count:
        modulation.curve.set_point_value(i, 0.5)
    player.modulate(&"loop", {&"level": 0.9})
    assert_almost_eq((await _heard()).x, before * 0.5, 0.01)
