#pragma once

#include "touch_layout.hpp"

#include <optional>
#include <string>

namespace power_deluxe {

// Opens the list of programs that the text can be sent with; false where the system has none (all but Android). The text is not logged.
[[nodiscard]] auto share_text(const std::string& text) -> bool;

// Opens a mail program with the file attached; the program asks whom it goes to. False where there is none to open.
[[nodiscard]] auto email_file(const std::string& path) -> bool;

// Removes the copy that email_file() made of the file; nothing elsewhere than on Android
void remove_shared_file(const std::string& path);

// Shows the manual, the HTML file at an absolute path, over the game; false elsewhere than on Android
[[nodiscard]] auto show_manual(const std::string& path) -> bool;

// A short vibration, 1 .. 100, when the device has a motor; nothing elsewhere
void vibrate_for_press(int strength_percent);

[[nodiscard]] auto has_vibration_motor() -> bool; // true elsewhere than on Android, where nothing is known of it

// In pixels of the window; empty without a hole for the camera at the top, and elsewhere than on Android
[[nodiscard]] auto get_top_edge() -> std::optional<Top_edge>;

enum class Background_hosting : unsigned int {
    off = 0,
    on
};

// With on Android keeps the program and its network running in the background, and shows a notification; nothing elsewhere (doc/power_deluxe.md "In the background")
void set_background_hosting(Background_hosting hosting);

} // namespace power_deluxe
