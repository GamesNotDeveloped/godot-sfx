#pragma once

// The nodes a game plays a bank with: proxies of a player GndSfxServer holds

#include "sfx_player_core.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/node3d.hpp>

namespace godot {

class SfxPlayer : public Node {
    GDCLASS(SfxPlayer, Node);
    SfxPlayerCore core{ this };
    SFX_PLAYER_FORWARDS

public:
    void play(const StringName &p_event, const Variant &p_offset_or_parameters, const Dictionary &p_parameters);

protected:
    static void _bind_methods();
    void _notification(int p_what);
};

class SfxPlayer3D : public Node3D {
    GDCLASS(SfxPlayer3D, Node3D);
    SfxPlayerCore core{ this };
    SFX_PLAYER_FORWARDS

public:
    void play(const StringName &p_event, const Variant &p_offset_or_parameters, const Dictionary &p_parameters);
    void hard_cut_check(Camera3D *p_camera = nullptr);

    void set_attenuation_model(int p_value) { core.server->player_set_param(core.player, GndSfxServer::PLAYER_PARAM_ATTENUATION_MODEL, p_value); }
    int get_attenuation_model() const { return int(core.server->player_get_param(core.player, GndSfxServer::PLAYER_PARAM_ATTENUATION_MODEL)); }
    void set_unit_size(double p_value) { core.server->player_set_param(core.player, GndSfxServer::PLAYER_PARAM_UNIT_SIZE, p_value); }
    double get_unit_size() const { return core.server->player_get_param(core.player, GndSfxServer::PLAYER_PARAM_UNIT_SIZE); }
    void set_max_distance(int p_value) { core.server->player_set_param(core.player, GndSfxServer::PLAYER_PARAM_MAX_DISTANCE, p_value); }
    int get_max_distance() const { return int(core.server->player_get_param(core.player, GndSfxServer::PLAYER_PARAM_MAX_DISTANCE)); }
    void set_panning_strength(double p_value) { core.server->player_set_param(core.player, GndSfxServer::PLAYER_PARAM_PANNING_STRENGTH, p_value); }
    double get_panning_strength() const { return core.server->player_get_param(core.player, GndSfxServer::PLAYER_PARAM_PANNING_STRENGTH); }
    // Silent beyond gnd_sfx/hard_cut_distance of the camera. Off for a player whose events carry
    // their own places (SfxSpatialConfig.position): its own place says nothing of its voices'
    void set_hard_cut_enabled(bool p_value) { core.server->player_set_param(core.player, GndSfxServer::PLAYER_PARAM_HARD_CUT_ENABLED, p_value); }
    bool get_hard_cut_enabled() const { return core.server->player_get_param(core.player, GndSfxServer::PLAYER_PARAM_HARD_CUT_ENABLED) > 0.0; }
    void set_occlusion_radius(double p_value) { core.server->player_set_param(core.player, GndSfxServer::PLAYER_PARAM_OCCLUSION_RADIUS, p_value); }
    double get_occlusion_radius() const { return core.server->player_get_param(core.player, GndSfxServer::PLAYER_PARAM_OCCLUSION_RADIUS); }
    void set_occlusion_enabled(bool p_value) { core.server->player_set_param(core.player, GndSfxServer::PLAYER_PARAM_OCCLUSION_ENABLED, p_value); }
    bool get_occlusion_enabled() const { return core.server->player_get_param(core.player, GndSfxServer::PLAYER_PARAM_OCCLUSION_ENABLED) > 0.0; }

protected:
    static void _bind_methods();
    void _notification(int p_what);
};

} // namespace godot
