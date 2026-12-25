#include "sfx_player.hpp"

using namespace godot;

// --- SfxPlayer ---------------------------------------------------------------------------------

void SfxPlayer::play(const StringName &p_event, const Variant &p_offset_or_parameters, const Dictionary &p_parameters) {
    core.play(p_event, p_offset_or_parameters, p_parameters);
}

void SfxPlayer::_notification(int p_what) {
    core.notification(p_what);
}

void SfxPlayer::_bind_methods() {
    sfx_bind_player_api<SfxPlayer>();
    sfx_bind_player_playback<SfxPlayer>();
}

// --- SfxPlayer3D -------------------------------------------------------------------------------

void SfxPlayer3D::play(const StringName &p_event, const Variant &p_offset_or_parameters, const Dictionary &p_parameters) {
    if (is_inside_tree()) { // moved this frame, it has not been told yet
        core.server->set_player_transform(core.player, get_global_transform());
    }
    hard_cut_check();
    core.play(p_event, p_offset_or_parameters, p_parameters);
}

void SfxPlayer3D::hard_cut_check(Camera3D *p_camera) {
    core.server->check_hard_cut(core.player, p_camera);
}

void SfxPlayer3D::update_attenuation() {
    core.server->set_player_attenuation(core.player, SfxAttenuation{ attenuation_model, unit_size, double(max_distance), panning_strength });
}

void SfxPlayer3D::set_attenuation_model(int p_value) {
    attenuation_model = p_value;
    update_attenuation();
}

void SfxPlayer3D::set_unit_size(double p_value) {
    unit_size = p_value;
    update_attenuation();
}

void SfxPlayer3D::set_max_distance(int p_value) {
    max_distance = p_value;
    update_attenuation();
}

void SfxPlayer3D::set_panning_strength(double p_value) {
    panning_strength = p_value;
    update_attenuation();
}

void SfxPlayer3D::_notification(int p_what) {
    if (p_what == NOTIFICATION_ENTER_TREE) {
        set_notify_transform(true);
        update_attenuation();
    }
    if (p_what == NOTIFICATION_ENTER_TREE || p_what == NOTIFICATION_TRANSFORM_CHANGED) {
        core.server->set_player_transform(core.player, get_global_transform());
    }
    core.notification(p_what);
    if (p_what == NOTIFICATION_READY) {
        hard_cut_check();
    }
}

void SfxPlayer3D::_bind_methods() {
    sfx_bind_player_api<SfxPlayer3D>();
    ClassDB::bind_method(D_METHOD("hard_cut_check", "camera"), &SfxPlayer3D::hard_cut_check, DEFVAL(Variant()));
    ClassDB::bind_method(D_METHOD("set_attenuation_model", "value"), &SfxPlayer3D::set_attenuation_model);
    ClassDB::bind_method(D_METHOD("get_attenuation_model"), &SfxPlayer3D::get_attenuation_model);
    ClassDB::bind_method(D_METHOD("set_unit_size", "value"), &SfxPlayer3D::set_unit_size);
    ClassDB::bind_method(D_METHOD("get_unit_size"), &SfxPlayer3D::get_unit_size);
    ClassDB::bind_method(D_METHOD("set_max_distance", "value"), &SfxPlayer3D::set_max_distance);
    ClassDB::bind_method(D_METHOD("get_max_distance"), &SfxPlayer3D::get_max_distance);
    ClassDB::bind_method(D_METHOD("set_panning_strength", "value"), &SfxPlayer3D::set_panning_strength);
    ClassDB::bind_method(D_METHOD("get_panning_strength"), &SfxPlayer3D::get_panning_strength);
    ClassDB::bind_method(D_METHOD("set_hard_cut_enabled", "value"), &SfxPlayer3D::set_hard_cut_enabled);
    ClassDB::bind_method(D_METHOD("get_hard_cut_enabled"), &SfxPlayer3D::get_hard_cut_enabled);
    ClassDB::bind_method(D_METHOD("set_occlusion_radius", "value"), &SfxPlayer3D::set_occlusion_radius);
    ClassDB::bind_method(D_METHOD("get_occlusion_radius"), &SfxPlayer3D::get_occlusion_radius);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "attenuation_model", PROPERTY_HINT_ENUM, "Inverse Distance,Inverse Square Distance,Logarithmic,Disabled"),
            "set_attenuation_model", "get_attenuation_model");
    ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "unit_size", PROPERTY_HINT_RANGE, "0.01,100,0.01"), "set_unit_size", "get_unit_size");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "max_distance", PROPERTY_HINT_RANGE, "0,4096,1,or_greater"), "set_max_distance", "get_max_distance");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "hard_cut_enabled"), "set_hard_cut_enabled", "get_hard_cut_enabled");
    ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "panning_strength", PROPERTY_HINT_RANGE, "0,3,0.01"), "set_panning_strength", "get_panning_strength");
    ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "occlusion_radius", PROPERTY_HINT_RANGE, "0,10,0.01,or_greater,suffix:m"), "set_occlusion_radius", "get_occlusion_radius");
    sfx_bind_player_playback<SfxPlayer3D>();
}
