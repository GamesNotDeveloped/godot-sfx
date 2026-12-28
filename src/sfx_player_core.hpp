#pragma once

// What SfxPlayer and SfxPlayer3D share (composed: one extends Node, the other Node3D): the exported
// calls handed to the player GndSfxServer holds for it, and what is the node's own: when it is in the
// tree and paused, and the inspector with its preview

#include "gnd_sfx_server.hpp"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace godot {

class SfxPlayerCore {
public:
    static constexpr const char *NONE_OPTION = "<none>";

    Node *owner = nullptr;
    GndSfxServer *server;
    RID player;
    LocalVector<Ref<Resource>> watched; // editor: what the preview follows

    // The preview's
    bool playback_enabled = false;
    StringName playback_effect, playback_automation;
    double playback_automation_value = 0.0;

    SfxPlayerCore(Node *p_owner);
    ~SfxPlayerCore();

    // Node lifecycle
    void notification(int p_what);

    void set_bank(const Ref<SfxBank> &p_bank);
    void sync_values(bool p_rebuild = false);
    void set_playback_enabled(bool p_value);
    void set_playback_effect(const StringName &p_value);
    void set_playback_automation(const StringName &p_value);
    void set_playback_automation_value(double p_value);

    // Signal of the resources (bound on the owner as _sfx_source_changed)
    void source_changed();

    // Inspector: playback_* enum hints and the bank's parameters as "parameters/<name>"
    void validate_property(PropertyInfo &p_property) const;
    void get_property_list(List<PropertyInfo> *p_list) const;
    bool set(const StringName &p_name, const Variant &p_value);
    bool get(const StringName &p_name, Variant &r_ret);

private:
    bool preview_enabled = false;
    StringName preview_effect, preview_automation;
    double preview_value = 0.0;

    Ref<SfxEvent> find_event(const StringName &p_name) const;
    void sanitize_playback_selection();
    void notify_playback_property_list_changed();
    void watch_sources(bool p_watch);
    void sync_editor_playback();
};

// Binds the API the two players share; T forwards it to its SfxPlayerCore `core`
#define SFX_PLAYER_FORWARDS                                                                                                   \
public:                                                                                                                       \
    void set_bank(const Ref<SfxBank> &p_value) { core.set_bank(p_value); }                                                   \
    Ref<SfxBank> get_bank() const { return core.server->player_get_bank(core.player); }                                      \
    void set_max_tracks(int p_value) { core.server->player_set_max_tracks(core.player, p_value); }                           \
    int get_max_tracks() const { return core.server->player_get_max_tracks(core.player); }                                   \
    void set_bus(const StringName &p_value) { core.server->player_set_bus(core.player, p_value); }                           \
    StringName get_bus() const { return core.server->player_get_bus(core.player); }                                          \
    void set_playback_enabled(bool p_value) { core.set_playback_enabled(p_value); }                                          \
    bool get_playback_enabled() const { return core.playback_enabled; }                                                      \
    void set_playback_effect(const StringName &p_value) { core.set_playback_effect(p_value); }                               \
    StringName get_playback_effect() const { return core.playback_effect; }                                                 \
    void set_playback_automation(const StringName &p_value) { core.set_playback_automation(p_value); }                       \
    StringName get_playback_automation() const { return core.playback_automation; }                                         \
    void set_playback_automation_value(double p_value) { core.set_playback_automation_value(p_value); }                     \
    double get_playback_automation_value() const { return core.playback_automation_value; }                                 \
    void sync_values(bool p_rebuild) { core.sync_values(p_rebuild); }                                                        \
    void seek(const StringName &p_event, double p_offset) { core.server->player_seek(core.player, p_event, p_offset); }                                  \
    void modulate(const StringName &p_event, const Dictionary &p_parameters) { core.server->player_modulate(core.player, p_event, p_parameters); }       \
    void set_parameters(const Dictionary &p_parameters) { core.server->player_set_parameters(core.player, p_parameters); }                               \
    void set_parameter(const StringName &p_name, double p_value) { core.server->player_set_parameter(core.player, p_name, p_value); }                    \
    void set_parameter_values(const PackedFloat64Array &p_values) { core.server->player_set_parameter_values(core.player, p_values); }                  \
    double get_parameter(const StringName &p_name) { return core.server->player_get_parameter(core.player, p_name); }                                    \
    void stop(const Variant &p_event, bool p_immediate) { core.server->player_stop(core.player, p_event, p_immediate); }                                 \
    bool is_playing(const StringName &p_event) { return core.server->player_is_playing(core.player, p_event); }                                          \
    Dictionary get_event_visualization_state(const StringName &p_event) { return core.server->player_get_event_visualization_state(core.player, p_event); } \
    void play_automation(const StringName &p_event, const StringName &p_automation, double p_value, bool p_restart) {        \
        core.server->player_play_automation(core.player, p_event, p_automation, p_value, p_restart);                                                     \
    }                                                                                                                         \
    void stop_automation(const StringName &p_event, const StringName &p_automation, bool p_immediate) {                      \
        core.server->player_stop_automation(core.player, p_event, p_automation, p_immediate);                                                            \
    }                                                                                                                         \
    void set_cut(bool p_value) { core.server->player_set_cut(core.player, p_value); }                                                \
    bool get_cut() const { return core.server->player_get_cut(core.player); }                                                                         \
    void _sfx_source_changed() { core.source_changed(); }                                                                    \
    void _validate_property(PropertyInfo &p_property) const { core.validate_property(p_property); }                          \
    void _get_property_list(List<PropertyInfo> *p_list) const { core.get_property_list(p_list); }                            \
    bool _set(const StringName &p_name, const Variant &p_value) { return core.set(p_name, p_value); }                        \
    bool _get(const StringName &p_name, Variant &r_ret) const { return const_cast<SfxPlayerCore &>(core).get(p_name, r_ret); }

template <class T> void sfx_bind_player_api() {
    ClassDB::add_signal(T::get_class_static(), MethodInfo("finished"));
    ClassDB::bind_method(D_METHOD("sync_values", "rebuild"), &T::sync_values, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("play", "event_name", "offset_or_parameters", "parameters"), &T::play, DEFVAL(Variant()), DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("seek", "event_name", "offset"), &T::seek);
    ClassDB::bind_method(D_METHOD("modulate", "event_name", "parameters"), &T::modulate);
    ClassDB::bind_method(D_METHOD("set_parameters", "parameters"), &T::set_parameters);
    ClassDB::bind_method(D_METHOD("set_parameter", "name", "value"), &T::set_parameter);
    ClassDB::bind_method(D_METHOD("set_parameter_values", "values"), &T::set_parameter_values);
    ClassDB::bind_method(D_METHOD("get_parameter", "name"), &T::get_parameter);
    ClassDB::bind_method(D_METHOD("stop", "event_name_or_immediate", "immediate"), &T::stop, DEFVAL(Variant()), DEFVAL(false));
    ClassDB::bind_method(D_METHOD("is_playing", "event_name"), &T::is_playing);
    ClassDB::bind_method(D_METHOD("get_event_visualization_state", "event_name"), &T::get_event_visualization_state);
    ClassDB::bind_method(D_METHOD("play_automation", "event_name", "automation_name", "value", "restart"), &T::play_automation, DEFVAL(0.0), DEFVAL(false));
    ClassDB::bind_method(D_METHOD("stop_automation", "event_name", "automation_name", "immediate"), &T::stop_automation, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("_sfx_source_changed"), &T::_sfx_source_changed);
    ClassDB::bind_method(D_METHOD("set_bank", "value"), &T::set_bank);
    ClassDB::bind_method(D_METHOD("get_bank"), &T::get_bank);
    ClassDB::bind_method(D_METHOD("set_max_tracks", "value"), &T::set_max_tracks);
    ClassDB::bind_method(D_METHOD("get_max_tracks"), &T::get_max_tracks);
    ClassDB::bind_method(D_METHOD("set_cut", "value"), &T::set_cut);
    ClassDB::bind_method(D_METHOD("get_cut"), &T::get_cut);
    ClassDB::bind_method(D_METHOD("set_bus", "value"), &T::set_bus);
    ClassDB::bind_method(D_METHOD("get_bus"), &T::get_bus);
    ClassDB::add_property(T::get_class_static(), PropertyInfo(Variant::OBJECT, "bank", PROPERTY_HINT_RESOURCE_TYPE, "SfxBank"), "set_bank", "get_bank");
    ClassDB::add_property(T::get_class_static(), PropertyInfo(Variant::INT, "max_tracks", PROPERTY_HINT_RANGE, "1,32,1,or_greater"), "set_max_tracks", "get_max_tracks");
    ClassDB::add_property(T::get_class_static(), PropertyInfo(Variant::STRING_NAME, "bus", PROPERTY_HINT_ENUM_SUGGESTION, ""), "set_bus", "get_bus");
    ClassDB::add_property(T::get_class_static(), PropertyInfo(Variant::BOOL, "cut", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_EDITOR), "set_cut", "get_cut");
}

// The editor preview, last in the inspector
template <class T> void sfx_bind_player_playback() {
    ClassDB::bind_method(D_METHOD("set_playback_enabled", "value"), &T::set_playback_enabled);
    ClassDB::bind_method(D_METHOD("get_playback_enabled"), &T::get_playback_enabled);
    ClassDB::bind_method(D_METHOD("set_playback_effect", "value"), &T::set_playback_effect);
    ClassDB::bind_method(D_METHOD("get_playback_effect"), &T::get_playback_effect);
    ClassDB::bind_method(D_METHOD("set_playback_automation", "value"), &T::set_playback_automation);
    ClassDB::bind_method(D_METHOD("get_playback_automation"), &T::get_playback_automation);
    ClassDB::bind_method(D_METHOD("set_playback_automation_value", "value"), &T::set_playback_automation_value);
    ClassDB::bind_method(D_METHOD("get_playback_automation_value"), &T::get_playback_automation_value);
    ClassDB::add_property_group(T::get_class_static(), "Playback", "playback_");
    ClassDB::add_property(T::get_class_static(), PropertyInfo(Variant::BOOL, "playback_enabled"), "set_playback_enabled", "get_playback_enabled");
    ClassDB::add_property(T::get_class_static(), PropertyInfo(Variant::STRING_NAME, "playback_effect"), "set_playback_effect", "get_playback_effect");
    ClassDB::add_property(T::get_class_static(), PropertyInfo(Variant::STRING_NAME, "playback_automation"), "set_playback_automation", "get_playback_automation");
    ClassDB::add_property(T::get_class_static(), PropertyInfo(Variant::FLOAT, "playback_automation_value"), "set_playback_automation_value", "get_playback_automation_value");
}

} // namespace godot
