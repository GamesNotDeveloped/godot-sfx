#include "sfx_occlusion_listener.hpp"

#include "gnd_sfx_server.hpp"

#include <godot_cpp/classes/viewport.hpp>

using namespace godot;

void SfxOcclusionListener3D::make_current() {
    current = true;
    if (is_inside_tree()) {
        GndSfxServer::get_singleton()->set_occlusion_listener(get_viewport(), this, get_global_position());
    }
}

void SfxOcclusionListener3D::clear_current() {
    current = false;
    if (is_inside_tree()) {
        GndSfxServer::get_singleton()->clear_occlusion_listener(get_viewport(), this);
    }
}

bool SfxOcclusionListener3D::is_current() const {
    return is_inside_tree() ? GndSfxServer::get_singleton()->is_occlusion_listener(get_viewport(), this) : current;
}

void SfxOcclusionListener3D::_notification(int p_what) {
    switch (p_what) {
        case NOTIFICATION_ENTER_TREE:
            set_notify_transform(true);
            if (current) {
                make_current();
            }
            break;
        case NOTIFICATION_TRANSFORM_CHANGED:
            if (is_current()) {
                make_current();
            }
            break;
        case NOTIFICATION_EXIT_TREE:
            current = is_current();
            GndSfxServer::get_singleton()->clear_occlusion_listener(get_viewport(), this);
            break;
    }
}

void SfxOcclusionListener3D::_bind_methods() {
    ClassDB::bind_method(D_METHOD("make_current"), &SfxOcclusionListener3D::make_current);
    ClassDB::bind_method(D_METHOD("clear_current"), &SfxOcclusionListener3D::clear_current);
    ClassDB::bind_method(D_METHOD("is_current"), &SfxOcclusionListener3D::is_current);
}
