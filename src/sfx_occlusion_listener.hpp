#pragma once

// Where the players of its viewport are looked for from when gnd_sfx/occlusion asks what stands in
// their way, while it is the current one; without one that is the audio listener. How far a sound is
// and on which side stays the audio listener's. A proxy: GndSfxServer holds the place

#include <godot_cpp/classes/node3d.hpp>

namespace godot {

class SfxOcclusionListener3D : public Node3D {
    GDCLASS(SfxOcclusionListener3D, Node3D);
    bool current = false; // out of the tree: to be, once in it

public:
    void make_current();
    void clear_current();
    bool is_current() const;

protected:
    static void _bind_methods();
    void _notification(int p_what);
};

} // namespace godot
