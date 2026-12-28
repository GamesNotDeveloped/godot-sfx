#include "sfx_spatial.hpp"

#include <godot_cpp/core/math.hpp>

using namespace godot;

static constexpr double MAX_DB = 3.0; // AudioStreamPlayer3D.max_db

SfxPan godot::sfx_spatial_pan(const SfxAttenuation &p_attenuation, const Vector3 &p_position, const Transform3D &p_listener) {
    Vector3 local = p_listener.orthonormalized().affine_inverse().xform(p_position);
    double distance = local.length(), units = distance / MAX(p_attenuation.unit_size, 0.001);
    if (p_attenuation.max_distance > 0.0 && distance > p_attenuation.max_distance) {
        return SfxPan{ 0.0f, 0.0f, true };
    }
    double db = p_attenuation.model == SfxAttenuation::INVERSE        ? Math::linear_to_db(1.0 / (units + CMP_EPSILON))
            : p_attenuation.model == SfxAttenuation::INVERSE_SQUARE ? Math::linear_to_db(1.0 / (units * units + CMP_EPSILON))
            : p_attenuation.model == SfxAttenuation::LOGARITHMIC    ? -20.0 * Math::log(units + CMP_EPSILON)
                                                                    : 0.0;
    double gain = Math::db_to_linear(MIN(db, MAX_DB));
    if (p_attenuation.max_distance > 0.0) {
        gain *= MAX(0.0, 1.0 - distance / p_attenuation.max_distance);
    }
    double flat = Math::sqrt(double(local.x) * local.x + double(local.z) * local.z);
    double g = CLAMP((1.0 - p_attenuation.panning_strength) * (1.0 - p_attenuation.panning_strength), 0.0, 1.0);
    double side = CLAMP(flat > 0.0 ? local.x / flat : 0.0, -1.0, 1.0) * (1.0 - g) / (1.0 + g);
    return SfxPan{ float(gain * Math::sqrt((1.0 - side) / 2.0)), float(gain * Math::sqrt((1.0 + side) / 2.0)), true };
}
