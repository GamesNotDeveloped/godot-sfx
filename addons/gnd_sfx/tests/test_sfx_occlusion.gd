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


func _wall(z: float, size: Vector3) -> SfxOccluder3D:
    var shape := BoxShape3D.new()
    shape.size = size
    var wall := SfxOccluder3D.new()
    wall.shape = shape
    wall.position.z = z
    add_child_autofree(wall)
    return wall


## A wall is all heard after about 0.36 s: the wait for a look, the easing and the lookahead
func _wait(seconds := 0.5) -> void:
    await get_tree().create_timer(seconds, true, false, true).timeout


## A tone 6 m ahead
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
            assert_almost_eq(drop, 20.0, 1.5, "Highs: nearly gone")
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
        assert_lt(await _level(), clear - 15.0, "On")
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
    _wall(-3.0, Vector3(4, 4, 0.5))
    await _wait()
    assert_lt(await _level(), clear - 15.0, "A wall between the two is one all the same")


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
    assert_lt(await _level(), clear - 15.0, "The wall is between the hero and the sound")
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
    assert_lt(await _level(), clear - 15.0)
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


func _material(low: float, high: float) -> SfxOccluderMaterial:
    var material := SfxOccluderMaterial.new()
    material.transmission_low = low
    material.transmission_high = high
    return material


func test_material_says_how_much_passes_and_walls_add_up() -> void:
    _switch(true)
    await _play(100.0)
    var clear := await _level()
    var wall := _wall(-2.0, Vector3(8, 8, 0.2))
    wall.material = _material(0.25, 0.1)
    assert_almost_eq(await _drop(clear), 12.0, 1.0, "A quarter of the lows")
    _wall(-4.0, Vector3(8, 8, 0.2))
    assert_almost_eq(await _drop(clear), 18.0, 1.0, "And half of that")
    wall.material.transmission_low = 1.0
    wall.material.transmission_high = 1.0
    await _wait()
    assert_almost_eq(await _drop(clear), 6.0, 1.0, "The first lets everything through now")


## What the wall takes off is the wall's, not the distance's
func test_wall_takes_the_same_near_and_far() -> void:
    _switch(true)
    var player := await _play(2500.0)
    var drops := []
    for z in [-3.0, -12.0, -30.0]:
        player.position.z = z
        await _wait()
        var clear := await _level()
        var wall := _wall(-1.0, Vector3(20, 20, 0.2))
        drops.append(await _drop(clear))
        wall.free()
        await _wait()
    assert_almost_eq(drops[1], drops[0], 0.5, str(drops))
    assert_almost_eq(drops[2], drops[0], 0.5, str(drops))


func test_switch_of_one_player() -> void:
    _switch(true)
    var player := await _play(100.0)
    var clear := await _level()
    _wall(-3.0, Vector3(8, 8, 0.2))
    assert_almost_eq(await _drop(clear), 6.0, 1.0)
    player.occlusion_enabled = false
    await _wait()
    assert_almost_eq(await _level(), clear, 0.1)


func test_every_shape_stands_in_the_way() -> void:
    _switch(true)
    await _play(100.0)
    ears.mode = SfxOcclusionListener3D.SINGLE_RAY
    var clear := await _level()
    var sphere := SphereShape3D.new()
    var capsule := CapsuleShape3D.new()
    var cylinder := CylinderShape3D.new()
    var convex := ConvexPolygonShape3D.new()
    convex.points = [Vector3(-1, -1, 0), Vector3(1, -1, 0), Vector3(0, 1, 0), Vector3(0, 0, 0.5), Vector3(0, 0, -0.5)] as PackedVector3Array
    var concave := ConcavePolygonShape3D.new()
    concave.set_faces([Vector3(-1, -1, 0), Vector3(1, -1, 0), Vector3(0, 1, 0)] as PackedVector3Array)
    for shape: Shape3D in [sphere, capsule, cylinder, convex, concave]:
        var wall := _wall(-3.0, Vector3.ONE)
        wall.shape = shape
        assert_almost_eq(await _drop(clear), 6.0, 1.0, "%s in the way" % shape.get_class())
        wall.position.x = 1.2
        await _wait()
        assert_almost_eq(await _level(), clear, 0.1, "%s moved aside" % shape.get_class())
        wall.free()


## No node: a shape on the server, shared by two and changing
func test_occluders_live_on_the_server() -> void:
    _switch(true)
    await _play(100.0)
    var clear := await _level()
    var shape := BoxShape3D.new()
    shape.size = Vector3(8, 8, 0.2)
    var walls: Array[RID] = []
    for z in [-2.0, -4.0]:
        var wall := GndSfxServer.occluder_create()
        GndSfxServer.occluder_set_shape(wall, shape)
        GndSfxServer.occluder_set_transform(wall, Transform3D(Basis(), Vector3(0, 0, z)))
        GndSfxServer.occluder_set_world(wall, get_tree().root.find_world_3d())
        walls.append(wall)
    assert_almost_eq(await _drop(clear), 12.0, 1.0, "Two walls of one shape")
    shape.size = Vector3(0.01, 0.01, 0.01)
    shape.size.y = 0.02
    await _wait()
    assert_almost_eq(await _level(), clear, 0.5, "Both shrank with it")
    GndSfxServer.occluder_free(walls[0])
    shape.size = Vector3(8, 8, 0.2)
    assert_almost_eq(await _drop(clear), 6.0, 1.0, "The one left still follows the shape")
    GndSfxServer.occluder_free(walls[1])
    await _wait()
    assert_almost_eq(await _level(), clear, 0.1)


func _tone_bank(hz: float) -> SfxBank:
    var player := await _play(hz)
    var bank: SfxBank = player.bank
    player.free()
    return bank


## Everything on the server: the player, the wall and where it is listened from
func test_no_node_at_all() -> void:
    _switch(true)
    var bank := await _tone_bank(100.0)
    ears.free()
    var player: RID = GndSfxServer.player_create()
    var done := [0]
    GndSfxServer.player_set_finished_callback(player, func() -> void: done[0] += 1)
    GndSfxServer.player_set_bus(player, BUS)
    GndSfxServer.player_set_bank(player, bank)
    GndSfxServer.player_set_viewport(player, get_viewport())
    GndSfxServer.player_set_transform(player, Transform3D(Basis(), Vector3(0, 0, -6)))
    GndSfxServer.player_play(player, &"tone")
    assert_true(GndSfxServer.player_is_playing(player, &"tone"))
    await _wait()
    var clear := await _level()
    assert_gt(clear, -60.0, "Heard")
    var listener := GndSfxServer.occlusion_listener_create()
    GndSfxServer.occlusion_listener_set_viewport(listener, get_viewport())
    GndSfxServer.occlusion_listener_set_current(listener, true)
    var shape := BoxShape3D.new()
    shape.size = Vector3(8, 8, 0.2)
    var wall := GndSfxServer.occluder_create()
    GndSfxServer.occluder_set_shape(wall, shape)
    GndSfxServer.occluder_set_transform(wall, Transform3D(Basis(), Vector3(0, 0, -3)))
    GndSfxServer.occluder_set_world(wall, get_viewport().find_world_3d())
    assert_almost_eq(await _drop(clear), 6.0, 1.0, "Muffled")
    GndSfxServer.player_set_param(player, GndSfxServer.PLAYER_PARAM_OCCLUSION_ENABLED, 0)
    await _wait()
    assert_almost_eq(await _level(), clear, 0.1, "Not this one")
    GndSfxServer.player_stop(player, &"tone", true)
    await _wait()
    assert_eq(done[0], 1, "finished")
    GndSfxServer.occluder_free(wall)
    GndSfxServer.occlusion_listener_free(listener)
    GndSfxServer.player_free(player)


func test_one_occlusion_listener_is_current_at_a_time() -> void:
    var other := SfxOcclusionListener3D.new()
    other.make_current()
    assert_true(other.is_current(), "To be, once in the tree")
    add_child_autofree(other)
    assert_true(other.is_current())
    assert_false(ears.is_current())
    remove_child(other)
    add_child(other)
    assert_true(other.is_current(), "Back in the tree")
    other.clear_current()
    assert_false(other.is_current())


func test_occluder_switched_off_is_not_there() -> void:
    _switch(true)
    await _play(100.0)
    var clear := await _level()
    var wall := _wall(-3.0, Vector3(8, 8, 0.2))
    assert_true(wall.enabled)
    for turn in 2:
        wall.enabled = false
        await _wait()
        assert_almost_eq(await _level(), clear, 0.1, "Off")
        wall.enabled = true
        assert_almost_eq(await _drop(clear), 6.0, 1.0, "On")


func test_material_that_takes_the_lows_only() -> void:
    _switch(true)
    for hz: float in [100.0, 6000.0]:
        var player := await _play(hz)
        var clear := await _level()
        var wall := _wall(-3.0, Vector3(8, 8, 0.2))
        wall.material = _material(0.1, 0.8)
        assert_almost_eq(await _drop(clear), 20.0 if hz < 800.0 else 1.9, 1.0, "%d Hz" % int(hz))
        wall.free()
        player.free()


func test_small_and_flat_scales() -> void:
    _switch(true)
    var player := await _play(100.0)
    player.position.z = -3.0
    ears.position.z = 3.0
    await _wait()
    var clear := await _level()
    var wall := _wall(-1.0, Vector3(800, 800, 20))
    wall.scale = Vector3.ONE * 0.01
    assert_almost_eq(await _drop(clear), 6.0, 1.0, "Imported small, it stands there all the same")
    GndSfxServer.occluder_set_transform(wall.get_occluder(), Transform3D(Basis.from_scale(Vector3.ZERO), Vector3.ZERO))
    await _wait()
    assert_almost_eq(await _level(), clear, 0.1, "Scaled to nothing, it is nowhere")


## A sound just over a floor: the part of its disc that is in the floor is not heard as open air
func test_sound_close_to_a_floor_is_muffled_whole() -> void:
    _switch(true)
    ears.disc_normal = Vector3(0, 0, 1)
    var player := await _play(100.0)
    ears.position = Vector3(0, -2.5, -6)
    var clear := await _level()
    _wall(-6.0, Vector3(40, 1, 8))
    for height: float in [0.7, 1.2]:
        player.position.y = height
        await _wait()
        assert_almost_eq(await _drop(clear), 6.0, 1.0, "%.1f m over it" % (height - 0.5))
