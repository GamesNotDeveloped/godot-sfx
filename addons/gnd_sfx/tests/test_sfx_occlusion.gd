extends GutTest

## gnd_sfx/occlusion: what stands between a player and its listener muffles it, heard on its bus

const BUS := &"SfxTest"
const SETTING := "gnd_sfx/occlusion"

var capture: AudioEffectCapture
var ears: SfxOcclusionListener3D


func before_each() -> void:
    capture = AudioEffectCapture.new()
    capture.buffer_length = 2.0
    AudioServer.add_bus()
    AudioServer.set_bus_name(AudioServer.bus_count - 1, BUS)
    AudioServer.add_bus_effect(AudioServer.bus_count - 1, capture)
    add_child_autofree(Camera3D.new())
    ears = SfxOcclusionListener3D.new()
    ears.make_current()
    add_child_autofree(ears)


func after_each() -> void:
    _switch(false)
    AudioServer.remove_bus(AudioServer.get_bus_index(BUS))


func _switch(on: bool) -> void:
    ProjectSettings.set_setting(SETTING, on)


func _wall(z: float, size: Vector3, layer := 1) -> StaticBody3D:
    var body := StaticBody3D.new()
    body.collision_layer = layer
    var shape := CollisionShape3D.new()
    shape.shape = BoxShape3D.new()
    shape.shape.size = size
    body.add_child(shape)
    body.position.z = z
    add_child_autofree(body)
    return body


func _wait(seconds := 0.35) -> void:
    await get_tree().create_timer(seconds, true, false, true).timeout


## A tone 6 m ahead, played once the physics knows the bodies
func _play(hz: float) -> SfxPlayer3D:
    var data := PackedByteArray()
    data.resize(8820)
    for i in 4410:
        data.encode_s16(i * 2, int(sin(TAU * hz * i / 44100.0) * 3000.0))
    var clip := SfxClip.new()
    var stream := AudioStreamWAV.new()
    stream.format = AudioStreamWAV.FORMAT_16_BITS
    stream.data = data
    stream.loop_mode = AudioStreamWAV.LOOP_FORWARD
    stream.loop_end = 4410
    clip.stream = stream
    var bank := SfxBank.new()
    bank.events = [SfxTestFixtures.make_event(&"tone", [clip])]
    var player := SfxPlayer3D.new()
    player.bus = BUS
    player.bank = bank
    player.position.z = -6.0
    add_child_autofree(player)
    await get_tree().physics_frame
    await get_tree().physics_frame
    player.play(&"tone")
    await _wait()
    return player


func _level() -> float:
    capture.clear_buffer()
    await _wait()
    var power := 0.0
    var frames := capture.get_buffer(capture.get_frames_available())
    for frame in frames:
        power += frame.x * frame.x
    return linear_to_db(sqrt(power / maxi(frames.size(), 1)))


func test_off_by_default_a_wall_changes_nothing() -> void:
    assert_false(ProjectSettings.get_setting(SETTING))
    await _play(5000.0)
    var clear := await _level()
    _wall(-3.0, Vector3(4, 4, 0.5))
    await _wait()
    assert_almost_eq(await _level(), clear, 0.1)


func test_wall_muffles_the_highs_most_and_lets_go_when_gone() -> void:
    _switch(true)
    for hz in [100.0, 6000.0]:
        var player := await _play(hz)
        var clear := await _level()
        var wall := _wall(-3.0, Vector3(4, 4, 0.5))
        await _wait()
        var drop := clear - await _level()
        if hz < 1000.0:
            assert_almost_eq(drop, 6.0, 1.5, "Lows: quieter")
        else:
            assert_gt(drop, 20.0, "Highs: gone")
        wall.free()
        await _wait(0.6)
        assert_almost_eq(await _level(), clear, 0.2, "The way is clear again")
        player.free()
        await _wait()


func test_setting_changed_while_it_plays_is_heard_at_once() -> void:
    await _play(6000.0)
    _wall(-3.0, Vector3(4, 4, 0.5))
    await _wait()
    var clear := await _level()
    for i in 2:
        _switch(true)
        await _wait(0.6)
        assert_lt(await _level(), clear - 20.0, "On")
        _switch(false)
        await _wait(0.6)
        assert_almost_eq(await _level(), clear, 0.2, "Off")


func test_sound_begun_behind_a_wall_is_muffled_from_its_first_frame() -> void:
    _switch(true)
    var wall := _wall(-3.0, Vector3(4, 4, 0.5))
    await _wait() # the test before it rings out
    assert_eq(await _level(), -INF)
    capture.clear_buffer()
    var player := await _play(6000.0)
    var frames := capture.get_buffer(capture.get_frames_available())
    var peak := 0.0
    for frame in frames:
        peak = maxf(peak, absf(frame.x))
    wall.free()
    await _wait()
    var clear := db_to_linear(await _level()) * sqrt(2.0)
    assert_between(peak, clear * 0.001, clear * 0.25)
    player.free()


func test_what_holds_the_sound_or_the_listener_is_no_wall() -> void:
    _switch(true)
    await _play(6000.0)
    var clear := await _level()
    _wall(-6.0, Vector3(2, 2, 0.5)) # the door the sound is in
    _wall(0.0, Vector3(1, 2, 1)) # the hero the listener is in
    await _wait()
    assert_almost_eq(await _level(), clear, 0.1)
    _wall(-3.0, Vector3(4, 4, 0.5), 2)
    await _wait()
    assert_almost_eq(await _level(), clear, 0.1, "Not in gnd_sfx/occlusion_mask")
    _wall(-3.0, Vector3(4, 4, 0.5))
    await _wait()
    assert_lt(await _level(), clear - 20.0, "A wall between the two is one all the same")


## The camera before a level cut open, the hero in it: heard from the one, looked for from the other
func test_occlusion_listener_is_where_the_rays_go_and_nothing_else() -> void:
    _switch(true)
    var player := await _play(6000.0)
    player.position = Vector3(4.0, 0.0, -6.0)
    var wall := _wall(-6.0, Vector3(0.3, 4, 2))
    wall.position.x = 2.0
    await _wait(0.6)
    var clear := await _level()
    var hero := SfxOcclusionListener3D.new()
    hero.position.z = -6.0
    hero.make_current()
    add_child_autofree(hero)
    assert_true(hero.is_current(), "Asked for before it was in the tree")
    await _wait(0.6)
    assert_lt(await _level(), clear - 20.0, "The wall is between the hero and the sound")
    hero.position.x = 3.0
    await _wait(0.6)
    assert_almost_eq(await _level(), clear, 0.2, "Past the wall, as loud as before: the camera did not move")
    var other := SfxOcclusionListener3D.new()
    other.position.z = -6.0
    add_child_autofree(other)
    assert_false(other.is_current())
    other.make_current()
    assert_false(hero.is_current(), "One at a time")
    await _wait(0.6)
    assert_lt(await _level(), clear - 20.0)
    other.free()
    await _wait(0.6)
    assert_almost_eq(await _level(), clear, 0.2, "None: nothing is looked for")
    _wall(-3.0, Vector3(12, 12, 0.5))
    await _wait(0.6)
    assert_almost_eq(await _level(), clear, 0.2, "Not even a wall before the camera")


## A shutter sliding down before the sound: the lows sink step by step, none of the steps a jump
func test_closing_shutter_muffles_as_it_goes() -> void:
    _switch(true)
    await _play(100.0)
    var shutter := _wall(-3.0, Vector3(8, 4, 0.2))
    shutter.position.y = 3.0 # its edge at 1.0: past the sound's radius on the way
    await _wait()
    var clear := await _level()
    var drops := []
    for edge in [0.4, 0.2, 0.0, -0.2, -0.4, -0.6]:
        shutter.position.y = edge + 2.0
        await _wait()
        drops.append(clear - await _level())
    for step in range(1, drops.size()):
        assert_between(drops[step] - drops[step - 1], -0.1, 2.6, "Steps %s" % [drops])
    assert_between(drops[2], 1.5, 4.5, "Half shut, half muffled")
    assert_almost_eq(drops[-1], 6.0, 1.5, "Shut")


func test_single_ray_is_all_or_nothing() -> void:
    _switch(true)
    await _play(100.0)
    ears.mode = SfxOcclusionListener3D.SINGLE_RAY
    var shutter := _wall(-3.0, Vector3(8, 4, 0.2))
    shutter.position.y = 2.1
    await _wait()
    var clear := await _level()
    shutter.position.y = 1.9
    await _wait()
    assert_almost_eq(clear - await _level(), 6.0, 1.5)


## A wall right before the sound hides all of it: what of the disc is past the wall does not count
func test_wall_at_the_sound_hides_it_whole() -> void:
    _switch(true)
    var player := await _play(100.0)
    player.position.x = 3.0
    var clear := await _level()
    _wall(-5.7, Vector3(12, 12, 0.2))
    await _wait()
    assert_almost_eq(clear - await _level(), 6.0, 1.5)


## How much a wall takes off a 100 Hz tone with the rays as they are set now
func _drop(clear: float) -> float:
    await _wait()
    return clear - await _level()


## A pillar, narrow across x and deep along y, the sound past it: a disc along the pillar is hidden
## whole, one across it only in part, and so is a sphere
func test_disc_plane_and_sphere() -> void:
    _switch(true)
    await _play(100.0)
    var clear := await _level()
    _wall(-5.0, Vector3(0.5, 8, 0.2))
    ears.disc_normal = Vector3.RIGHT
    assert_almost_eq(await _drop(clear), 6.0, 1.0, "The disc in the pillar's own plane")
    ears.disc_normal = Vector3.UP
    assert_between(await _drop(clear), 1.0, 4.5, "Across it")
    ears.disc_normal = Vector3.ZERO
    assert_between(await _drop(clear), 1.0, 4.5, "Facing the listener")
    ears.shape = SfxOcclusionListener3D.SPHERE
    assert_between(await _drop(clear), 1.0, 5.0, "In a sphere")


func test_arc_looks_at_its_part_only() -> void:
    _switch(true)
    await _play(100.0)
    var clear := await _level()
    _wall(-3.0, Vector3(8, 8, 0.2)).position.y = 4.05 # over the sound's middle, its upper half hidden
    ears.ray_count = 32
    ears.arc = 90.0
    for shape in [SfxOcclusionListener3D.DISC, SfxOcclusionListener3D.SPHERE]:
        ears.shape = shape
        ears.arc_direction = Vector3.UP
        assert_gt(await _drop(clear), 4.5, "Up: hidden, shape %d" % shape)
        ears.arc_direction = Vector3.DOWN
        assert_almost_eq(await _drop(clear), 0.0, 0.3, "Down: in the open, shape %d" % shape)
