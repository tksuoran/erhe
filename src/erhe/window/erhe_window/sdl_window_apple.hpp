#pragma once

namespace erhe::window {

// NSScreen maximumPotentialExtendedDynamicRangeColorComponentValue of the screen
// the NSWindow is on; 1.0 when the window is on no screen. Main thread.
[[nodiscard]] auto get_potential_edr_headroom(void* ns_window) -> float;

} // namespace erhe::window
