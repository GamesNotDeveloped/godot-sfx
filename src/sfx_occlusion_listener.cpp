#include "sfx_occlusion_listener.hpp"

#include <godot_cpp/classes/viewport.hpp>

using namespace godot;

SfxOcclusionListener3D::SfxOcclusionListener3D() :
        server(GndSfxServer::get_singleton()), listener(server->occlusion_listener_create()) {
}

SfxOcclusionListener3D::~SfxOcclusionListener3D() {
    server->occlusion_listener_free(listener);
}

void SfxOcclusionListener3D::_notification(int p_what) {
    switch (p_what) {
        case NOTIFICATION_ENTER_WORLD:
            set_notify_transform(true);
            server->occlusion_listener_set_position(listener, get_global_position());
            server->occlusion_listener_set_viewport(listener, get_viewport());
            break;
        case NOTIFICATION_TRANSFORM_CHANGED:
            server->occlusion_listener_set_position(listener, get_global_position());
            break;
        case NOTIFICATION_EXIT_WORLD:
            server->occlusion_listener_set_viewport(listener, nullptr);
            break;
    }
}

void SfxOcclusionListener3D::_bind_methods() {
    ClassDB::bind_method(D_METHOD("make_current"), &SfxOcclusionListener3D::make_current);
    ClassDB::bind_method(D_METHOD("clear_current"), &SfxOcclusionListener3D::clear_current);
    ClassDB::bind_method(D_METHOD("is_current"), &SfxOcclusionListener3D::is_current);
    ClassDB::bind_method(D_METHOD("set_mode", "value"), &SfxOcclusionListener3D::set_mode);
    ClassDB::bind_method(D_METHOD("get_mode"), &SfxOcclusionListener3D::get_mode);
    ClassDB::bind_method(D_METHOD("set_ray_count", "value"), &SfxOcclusionListener3D::set_ray_count);
    ClassDB::bind_method(D_METHOD("get_ray_count"), &SfxOcclusionListener3D::get_ray_count);
    ClassDB::bind_method(D_METHOD("set_shape", "value"), &SfxOcclusionListener3D::set_shape);
    ClassDB::bind_method(D_METHOD("get_shape"), &SfxOcclusionListener3D::get_shape);
    ClassDB::bind_method(D_METHOD("set_disc_normal", "value"), &SfxOcclusionListener3D::set_disc_normal);
    ClassDB::bind_method(D_METHOD("get_disc_normal"), &SfxOcclusionListener3D::get_disc_normal);
    ClassDB::bind_method(D_METHOD("set_arc", "value"), &SfxOcclusionListener3D::set_arc);
    ClassDB::bind_method(D_METHOD("get_arc"), &SfxOcclusionListener3D::get_arc);
    ClassDB::bind_method(D_METHOD("set_arc_direction", "value"), &SfxOcclusionListener3D::set_arc_direction);
    ClassDB::bind_method(D_METHOD("get_arc_direction"), &SfxOcclusionListener3D::get_arc_direction);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "mode", PROPERTY_HINT_ENUM, "Single Ray,Volumetric"), "set_mode", "get_mode");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "ray_count", PROPERTY_HINT_RANGE, "1,64,1,or_greater"), "set_ray_count", "get_ray_count");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "shape", PROPERTY_HINT_ENUM, "Disc,Sphere"), "set_shape", "get_shape");
    ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "disc_normal"), "set_disc_normal", "get_disc_normal");
    ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "arc", PROPERTY_HINT_RANGE, "0,360,1,suffix:deg"), "set_arc", "get_arc");
    ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "arc_direction"), "set_arc_direction", "get_arc_direction");
    BIND_ENUM_CONSTANT(SINGLE_RAY);
    BIND_ENUM_CONSTANT(VOLUMETRIC);
    BIND_ENUM_CONSTANT(DISC);
    BIND_ENUM_CONSTANT(SPHERE);
}
