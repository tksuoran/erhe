#pragma once

#include <string>

namespace hextiles {

// Opens the list of programs that the text can be sent with; false where the system has none (all but Android). The text is not logged.
[[nodiscard]] auto share_text(const std::string& text) -> bool;

// The slight vibration of a key of the on-screen keyboard, when the device has one and its settings allow it; nothing elsewhere
void vibrate_for_press();

enum class Background_hosting : unsigned int {
    off = 0,
    on
};

// With on Android keeps the program and its network running in the background, and shows a notification; nothing elsewhere (doc/hextiles.md "In the background")
void set_background_hosting(Background_hosting hosting);

} // namespace hextiles
