#pragma once

/* Safe mode: the program without what others wrote and runs inside it
 * (plugins, VST3 effects) and without browser docks, for when one of them
 * keeps it from working. Nothing of the collection is removed. Set once,
 * before anything loads. */

#include <atomic>

namespace flux::broadcaster {

inline std::atomic<bool> g_safeMode{false};
inline bool safe_mode() { return g_safeMode.load(std::memory_order_relaxed); }

} // namespace flux::broadcaster
