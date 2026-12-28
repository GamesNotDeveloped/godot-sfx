#pragma once

// Where the players of its viewport are looked for from when gnd_sfx/occlusion asks what stands in
// their way, while it is the current one, and how closely; without one nothing is looked for. How far
// a sound is and on which side stays the audio listener's. A proxy of a listener GndSfxServer holds

#include "gnd_sfx_server.hpp"

#include <godot_cpp/classes/node3d.hpp>

namespace godot {

class SfxOcclusionListener3D : public Node3D {
    GDCLASS(SfxOcclusionListener3D, Node3D);
    GndSfxServer *server;
    RID listener;

public:
    enum Mode { SINGLE_RAY, VOLUMETRIC };
    enum Shape { DISC, SPHERE };
    SfxOcclusionListener3D();
    ~SfxOcclusionListener3D();
    void make_current() { server->occlusion_listener_set_current(listener, true); }
    void clear_current() { server->occlusion_listener_set_current(listener, false); }
    bool is_current() const { return server->occlusion_listener_is_current(listener); }
    void set_mode(Mode p_value) { server->occlusion_listener_set_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_MODE, int(p_value)); }
    Mode get_mode() const { return Mode(int(server->occlusion_listener_get_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_MODE))); }
    void set_ray_count(int p_value) { server->occlusion_listener_set_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_RAY_COUNT, p_value); }
    int get_ray_count() const { return server->occlusion_listener_get_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_RAY_COUNT); }
    void set_shape(Shape p_value) { server->occlusion_listener_set_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_SHAPE, int(p_value)); }
    Shape get_shape() const { return Shape(int(server->occlusion_listener_get_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_SHAPE))); }
    void set_disc_normal(const Vector3 &p_value) { server->occlusion_listener_set_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_DISC_NORMAL, p_value); }
    Vector3 get_disc_normal() const { return server->occlusion_listener_get_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_DISC_NORMAL); }
    void set_arc(double p_value) { server->occlusion_listener_set_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_ARC, p_value); }
    double get_arc() const { return server->occlusion_listener_get_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_ARC); }
    void set_arc_direction(const Vector3 &p_value) { server->occlusion_listener_set_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_ARC_DIRECTION, p_value); }
    Vector3 get_arc_direction() const { return server->occlusion_listener_get_param(listener, GndSfxServer::OCCLUSION_LISTENER_PARAM_ARC_DIRECTION); }

protected:
    static void _bind_methods();
    void _notification(int p_what);
};

} // namespace godot

VARIANT_ENUM_CAST(SfxOcclusionListener3D::Mode);
VARIANT_ENUM_CAST(SfxOcclusionListener3D::Shape);
