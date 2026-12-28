#pragma once

// What the game's thread and the control thread share - the runtimes and the resources they read -
// is touched under this one lock. The audio thread never takes it. Recursive: a generator's _update,
// called under it, may set a resource's value

#include <mutex>

namespace godot {

class SfxLock {
    static inline std::recursive_mutex mutex;
    std::lock_guard<std::recursive_mutex> guard{ mutex };
};

} // namespace godot
