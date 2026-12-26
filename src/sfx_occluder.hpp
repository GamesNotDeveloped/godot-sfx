#pragma once

// What stands in the way of the sounds: gnd_sfx's own geometry, apart from the game's physics and the
// scene tree. GndSfxServer owns the occluders (occluder_create() and on) and looks at them from its own
// thread; SfxOccluder3D is a proxy of one, for those who want it as a node

#include "sfx_resources.hpp"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shape3d.hpp>

namespace godot {

// How much of a sound passes through, 0..1
class SfxOccluderMaterial : public Resource {
    GDCLASS(SfxOccluderMaterial, Resource);
    SFX_VALUE(double, transmission_low, 0.5)
    SFX_VALUE(double, transmission_high, 0.1)

protected:
    static void _bind_methods();
};

struct SfxOccluder {
    bool enabled = true;
    ObjectID world; // none: nowhere
    Transform3D transform;
    Ref<Shape3D> shape;
    Ref<SfxOccluderMaterial> material; // none: the project's defaults

    // Worked out of the above: the shape in its own space, a convex body as its planes or triangles,
    // which have no inside
    LocalVector<Plane> planes;
    LocalVector<Vector3> triangles;
    AABB shape_bounds, bounds; // of the shape; in the world
    Transform3D inverse;
    bool solid = false; // it has a shape and is not scaled to nothing
    void read_shape();
    void read_transform();

    // Whether the way enters the body, and, going through, leaves it again; one that begins inside does not
    bool crosses_body(const Vector3 &p_from, const Vector3 &p_to, bool p_through) const;
    static bool crosses_triangle(const Vector3 *p_corners, const Vector3 &p_from, const Vector3 &p_to);
};

class SfxOccluder3D : public Node3D {
    GDCLASS(SfxOccluder3D, Node3D);
    RID occluder;

public:
    SfxOccluder3D();
    ~SfxOccluder3D();
    void set_enabled(bool p_value);
    bool get_enabled() const;
    void set_shape(const Ref<Shape3D> &p_shape);
    Ref<Shape3D> get_shape() const;
    void set_material(const Ref<SfxOccluderMaterial> &p_material);
    Ref<SfxOccluderMaterial> get_material() const;
    RID get_occluder() const { return occluder; } // GndSfxServer's

protected:
    static void _bind_methods();
    void _notification(int p_what);
};

} // namespace godot
