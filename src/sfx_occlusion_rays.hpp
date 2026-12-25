#pragma once

// Which points of a sound are looked at from an SfxOcclusionListener3D: its share that is hidden is
// how much it is muffled. World space throughout

#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/vector3.hpp>

namespace godot {

struct SfxOcclusionRays {
    bool volumetric = true, sphere = false; // else the sound's middle alone; else a disc
    int count = 16;
    Vector3 disc_normal; // zero: the disc faces the listener
    double arc = 360.0; // degrees of the disc or the sphere, around arc_direction
    Vector3 arc_direction; // zero: towards the listener

    int size() const { return volumetric ? count : 1; }

    // From the middle of a sound `p_radius` big, which is the first of them; `p_way` leads to the listener
    Vector3 point(int p_index, double p_radius, const Vector3 &p_way) const {
        auto fraction = [p_index](double p_step) { return Math::fposmod(p_index * p_step, 1.0); };
        auto across = [](const Vector3 &p_axis) { return p_axis.cross(Math::abs(p_axis.y) < 0.9 ? Vector3(0, 1, 0) : Vector3(1, 0, 0)).normalized(); };
        Vector3 axis = arc_direction.is_zero_approx() ? p_way : arc_direction.normalized();
        if (sphere) {
            Vector3 side = across(axis);
            double height = Math::lerp(1.0, Math::cos(Math::deg_to_rad(arc / 2.0)), fraction(0.8191725)), turn = fraction(0.6710436) * Math::TAU;
            double flat = Math::sqrt(MAX(1.0 - height * height, 0.0));
            return (axis * height + (side * Math::cos(turn) + side.cross(axis) * Math::sin(turn)) * flat) * p_radius * Math::pow(fraction(0.5497005), 1.0 / 3.0);
        }
        Vector3 normal = disc_normal.is_zero_approx() ? p_way : disc_normal.normalized();
        Vector3 middle = axis.slide(normal);
        middle = middle.is_zero_approx() ? across(normal) : middle.normalized();
        double angle = (fraction(0.6180340) - 0.5) * Math::deg_to_rad(arc), radius = p_radius * Math::sqrt(double(p_index) / count);
        return (middle * Math::cos(angle) + middle.cross(normal) * Math::sin(angle)) * radius;
    }
};

} // namespace godot
