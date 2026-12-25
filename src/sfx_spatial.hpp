#pragma once

// How a sound at a place is heard by a listener: the formulas of the engine's AudioStreamPlayer3D
// for stereo (attenuation, panning, the high shelf that dulls what is quiet)

#include "sfx_voice_mixer.hpp"

#include <godot_cpp/variant/transform3d.hpp>

namespace godot {

struct SfxAttenuation {
    enum Model { INVERSE, INVERSE_SQUARE, LOGARITHMIC, DISABLED };
    int model = INVERSE;
    double unit_size = 10.0, max_distance = 0.0; // 0: heard at any distance
    double panning_strength = 1.0; // times the project's audio/general/3d_panning_strength
    bool operator==(const SfxAttenuation &p_other) const {
        return model == p_other.model && unit_size == p_other.unit_size && max_distance == p_other.max_distance && panning_strength == p_other.panning_strength;
    }
};

SfxPan sfx_spatial_pan(const SfxAttenuation &p_attenuation, const Vector3 &p_position, const Transform3D &p_listener);

} // namespace godot
