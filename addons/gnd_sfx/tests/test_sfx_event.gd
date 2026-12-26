extends GutTest

## An event made in code has no "Master" track: an object as a property's default makes Godot warn


func test_a_new_event_has_no_master_track() -> void:
    assert_null(SfxEvent.new().master_track)
    assert_null(ClassDB.class_get_property_default_value(&"SfxEvent", &"master_track"))


func test_without_a_master_track_a_clip_plays_at_unity() -> void:
    var runtime := SfxPlaybackRuntime.new()
    runtime.set_slot_capacity(1)
    runtime.play(SfxTestFixtures.make_event(&"plain", [SfxTestFixtures.make_clip(0.0)]))
    runtime.update(0.0)
    assert_almost_eq(float(runtime.get_debug_slots()[0]["volume_db"]), 0.0, 0.001)


func test_the_timeline_makes_the_master_track() -> void:
    var event := SfxEvent.new()
    var view: TimelineView = load("res://addons/gnd_sfx/ui/timeline_view.tscn").instantiate()
    add_child_autoqfree(view)
    view.event = event
    assert_not_null(event.master_track)
    assert_eq(event.master_track.track_name, &"Master")
