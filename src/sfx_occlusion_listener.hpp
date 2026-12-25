#pragma once

// Where the players of its viewport are looked for from when gnd_sfx/occlusion asks what stands in
// their way, while it is the current one, and how closely; without one nothing is looked for. How far
// a sound is and on which side stays the audio listener's. A proxy: GndSfxServer holds the place

#include "sfx_occlusion_rays.hpp"

#include <godot_cpp/classes/node3d.hpp>

namespace godot {

class SfxOcclusionListener3D : public Node3D {
    GDCLASS(SfxOcclusionListener3D, Node3D);
    bool current = false; // out of the tree: to be, once in it
    SfxOcclusionRays rays;
    void update(); // tells the server, if it is the current one

public:
    enum Mode { SINGLE_RAY, VOLUMETRIC };
    enum Shape { DISC, SPHERE };
    void make_current();
    void clear_current();
    bool is_current() const;
    void set_mode(Mode p_value);
    Mode get_mode() const { return rays.volumetric ? VOLUMETRIC : SINGLE_RAY; }
    void set_ray_count(int p_value);
    int get_ray_count() const { return rays.count; }
    void set_shape(Shape p_value);
    Shape get_shape() const { return rays.sphere ? SPHERE : DISC; }
    void set_disc_normal(const Vector3 &p_value);
    Vector3 get_disc_normal() const { return rays.disc_normal; }
    void set_arc(double p_value);
    double get_arc() const { return rays.arc; }
    void set_arc_direction(const Vector3 &p_value);
    Vector3 get_arc_direction() const { return rays.arc_direction; }

protected:
    static void _bind_methods();
    void _notification(int p_what);
};

} // namespace godot

VARIANT_ENUM_CAST(SfxOcclusionListener3D::Mode);
VARIANT_ENUM_CAST(SfxOcclusionListener3D::Shape);
