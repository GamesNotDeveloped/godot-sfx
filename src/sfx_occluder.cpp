#include "sfx_occluder.hpp"

#include "gnd_sfx_server.hpp"

#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/capsule_shape3d.hpp>
#include <godot_cpp/classes/concave_polygon_shape3d.hpp>
#include <godot_cpp/classes/convex_polygon_shape3d.hpp>
#include <godot_cpp/classes/cylinder_shape3d.hpp>
#include <godot_cpp/classes/sphere_shape3d.hpp>
#include <godot_cpp/classes/world3d.hpp>

using namespace godot;

// --- SfxOccluder -------------------------------------------------------------------------------

static constexpr int AROUND = 16, RINGS = 8; // facets of what is round

// The planes of a convex cloud of points: every three that have all the others on one side
static void hull(const PackedVector3Array &p_points, LocalVector<Plane> &r_planes) {
    ERR_FAIL_COND_MSG(p_points.size() > 64, "gnd_sfx: a convex SfxOccluder3D may have 64 points; use boxes or a concave polygon");
    for (int64_t i = 0; i < p_points.size(); i++) {
        for (int64_t j = i + 1; j < p_points.size(); j++) {
            for (int64_t k = j + 1; k < p_points.size(); k++) {
                Vector3 normal = (p_points[j] - p_points[i]).cross(p_points[k] - p_points[i]);
                if (normal.length_squared() < 1e-12) {
                    continue;
                }
                Plane plane(normal.normalized(), p_points[i]);
                bool over = false, under = false;
                for (const Vector3 &point : p_points) {
                    double height = plane.distance_to(point);
                    over = over || height > 1e-4;
                    under = under || height < -1e-4;
                }
                plane = over ? -plane : plane;
                bool known = over == under;
                for (const Plane &other : r_planes) {
                    known = known || other.is_equal_approx(plane);
                }
                if (!known) {
                    r_planes.push_back(plane);
                }
            }
        }
    }
}

void SfxOccluder::read_shape() {
    planes.clear();
    triangles.clear();
    shape_bounds = AABB();
    if (const BoxShape3D *box = Object::cast_to<BoxShape3D>(shape.ptr())) {
        Vector3 half = box->get_size() / 2.0;
        shape_bounds = AABB(-half, half * 2.0);
        for (int axis = 0; axis < 3; axis++) {
            Vector3 normal;
            normal[axis] = 1.0;
            planes.push_back(Plane(normal, half[axis]));
            planes.push_back(Plane(-normal, half[axis]));
        }
    } else if (const ConcavePolygonShape3D *concave = Object::cast_to<ConcavePolygonShape3D>(shape.ptr())) {
        for (const Vector3 &corner : concave->get_faces()) {
            shape_bounds = triangles.is_empty() ? AABB(corner, Vector3()) : shape_bounds.expand(corner);
            triangles.push_back(corner);
        }
    } else if (const ConvexPolygonShape3D *convex = Object::cast_to<ConvexPolygonShape3D>(shape.ptr())) {
        PackedVector3Array points = convex->get_points();
        hull(points, planes);
        for (int64_t i = 0; i < points.size(); i++) {
            shape_bounds = i == 0 ? AABB(points[i], Vector3()) : shape_bounds.expand(points[i]);
        }
    } else if (shape.is_valid()) {
        const SphereShape3D *sphere = Object::cast_to<SphereShape3D>(shape.ptr());
        const CapsuleShape3D *capsule = Object::cast_to<CapsuleShape3D>(shape.ptr());
        const CylinderShape3D *cylinder = Object::cast_to<CylinderShape3D>(shape.ptr());
        ERR_FAIL_COND_MSG(!sphere && !capsule && !cylinder, "gnd_sfx: an SfxOccluder3D takes a box, a sphere, a capsule, a cylinder, a convex or a concave polygon");
        double radius = sphere ? sphere->get_radius() : capsule ? capsule->get_radius() : cylinder->get_radius();
        double half = sphere ? radius : (capsule ? capsule->get_height() : cylinder->get_height()) / 2.0;
        shape_bounds = AABB(Vector3(-radius, -half, -radius), Vector3(radius, half, radius) * 2.0);
        planes.push_back(Plane(Vector3(0, 1, 0), half));
        planes.push_back(Plane(Vector3(0, -1, 0), half));
        for (int ring = cylinder ? RINGS / 2 : 1; ring < (cylinder ? RINGS / 2 + 1 : RINGS); ring++) {
            double up = Math::PI * (double(ring) / RINGS - 0.5);
            for (int i = 0; i < AROUND; i++) {
                double turn = Math::TAU * i / AROUND;
                Vector3 normal(Math::cos(up) * Math::cos(turn), Math::sin(up), Math::cos(up) * Math::sin(turn));
                planes.push_back(Plane(normal, radius + Math::abs(normal.y) * (half - radius)));
            }
        }
    }
}

void SfxOccluder::read_transform() {
    solid = !(planes.is_empty() && triangles.is_empty()) && Math::abs(transform.basis.determinant()) > 1e-20;
    if (solid) {
        inverse = transform.affine_inverse();
        bounds = transform.xform(shape_bounds).grow(0.001);
    }
}

bool SfxOccluder::crosses_body(const Vector3 &p_from, const Vector3 &p_to, bool p_through) const {
    double enter = 0.0, leave = 1.0;
    for (const Plane &plane : planes) {
        double from = plane.distance_to(p_from), to = plane.distance_to(p_to);
        if (from > 0.0 && to > 0.0) {
            return false;
        }
        if (from > 0.0) {
            enter = MAX(enter, from / (from - to));
        } else if (to > 0.0) {
            leave = MIN(leave, from / (from - to));
        }
    }
    return enter > 0.0 && enter <= leave && (leave < 1.0 || !p_through);
}

bool SfxOccluder::crosses_triangle(const Vector3 *p_corners, const Vector3 &p_from, const Vector3 &p_to) {
    Vector3 way = p_to - p_from, a = p_corners[1] - p_corners[0], b = p_corners[2] - p_corners[0], h = way.cross(b);
    double facing = a.dot(h);
    if (Math::abs(facing) < 1e-12) {
        return false;
    }
    Vector3 s = p_from - p_corners[0], q = s.cross(a);
    double u = s.dot(h) / facing, v = way.dot(q) / facing, at = b.dot(q) / facing;
    return u >= 0.0 && v >= 0.0 && u + v <= 1.0 && at > 0.0 && at < 1.0;
}

// --- The proxy ---------------------------------------------------------------------------------

SfxOccluder3D::SfxOccluder3D() :
        occluder(GndSfxServer::get_singleton()->occluder_create()) {
}

SfxOccluder3D::~SfxOccluder3D() {
    GndSfxServer::get_singleton()->occluder_free(occluder);
}

void SfxOccluder3D::set_enabled(bool p_value) {
    GndSfxServer::get_singleton()->occluder_set_enabled(occluder, p_value);
}

bool SfxOccluder3D::get_enabled() const {
    return GndSfxServer::get_singleton()->occluder_is_enabled(occluder);
}

void SfxOccluder3D::set_shape(const Ref<Shape3D> &p_shape) {
    Callable redraw = callable_mp(static_cast<Node3D *>(this), &Node3D::update_gizmos);
    Ref<Shape3D> before = get_shape();
    if (before.is_valid()) {
        before->disconnect("changed", redraw);
    }
    if (p_shape.is_valid()) {
        p_shape->connect("changed", redraw);
    }
    GndSfxServer::get_singleton()->occluder_set_shape(occluder, p_shape);
    update_gizmos();
}

Ref<Shape3D> SfxOccluder3D::get_shape() const {
    return GndSfxServer::get_singleton()->occluder_get_shape(occluder);
}

void SfxOccluder3D::set_material(const Ref<SfxOccluderMaterial> &p_material) {
    GndSfxServer::get_singleton()->occluder_set_material(occluder, p_material);
}

Ref<SfxOccluderMaterial> SfxOccluder3D::get_material() const {
    return GndSfxServer::get_singleton()->occluder_get_material(occluder);
}

void SfxOccluder3D::_notification(int p_what) {
    GndSfxServer *server = GndSfxServer::get_singleton();
    switch (p_what) {
        case NOTIFICATION_ENTER_WORLD:
            set_notify_transform(true);
            server->occluder_set_transform(occluder, get_global_transform());
            server->occluder_set_world(occluder, get_world_3d());
            break;
        case NOTIFICATION_TRANSFORM_CHANGED:
            server->occluder_set_transform(occluder, get_global_transform());
            break;
        case NOTIFICATION_EXIT_WORLD:
            server->occluder_set_world(occluder, Ref<World3D>());
            break;
    }
}
