#pragma once

#include <string>

namespace hextiles {

// Opens the list of programs that the text can be sent with; false where the system has none (all but Android). The text is not logged.
[[nodiscard]] auto share_text(const std::string& text) -> bool;

// A short vibration, 1 .. 100, when the device has a motor and its settings allow touch vibration; nothing elsewhere
void vibrate_for_press(int strength_percent);

enum class Device_vibration : int { // the values of HextilesActivity.getVibrationState()
    possible = 0,
    turned_off, // in the settings of the device
    no_motor
};

// Elsewhere than on Android it is possible, or turned_off with ERHE_HEXTILES_DEVICE_VIBRATION=off for tests
[[nodiscard]] auto get_device_vibration() -> Device_vibration;

// The page of the system with the touch vibration; false where there is none
[[nodiscard]] auto open_device_vibration_settings() -> bool;

enum class Background_hosting : unsigned int {
    off = 0,
    on
};

// With on Android keeps the program and its network running in the background, and shows a notification; nothing elsewhere (doc/hextiles.md "In the background")
void set_background_hosting(Background_hosting hosting);

} // namespace hextiles
