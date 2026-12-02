#include "erhe_window/sdl_window_apple.hpp"

#import <AppKit/AppKit.h>

namespace erhe::window {

auto get_potential_edr_headroom(void* const ns_window) -> float
{
    if (ns_window == nullptr) {
        return 1.0f;
    }
    NSWindow* const window = (__bridge NSWindow*)ns_window;
    NSScreen* const screen = [window screen];
    if (screen == nil) {
        return 1.0f;
    }
    return static_cast<float>([screen maximumPotentialExtendedDynamicRangeColorComponentValue]);
}

} // namespace erhe::window
