#pragma once

namespace power_deluxe {

// Fixed for the run (doc/power_deluxe.md "Touch style")
enum class Ui_mode : unsigned int {
    desktop = 0,
    touch
};

void set_ui_mode(Ui_mode mode);
[[nodiscard]] auto get_ui_mode() -> Ui_mode;

// The sizes in the code of the windows are for a font of 24 pixels (doc/power_deluxe.md "Size of the user interface")
void set_ui_font_size(float pixels);

[[nodiscard]] auto scaled(float size) -> float; // for the current font, in whole pixels

// A length in dp, in whole pixels of the display; unlike scaled() it does not follow the font size
void set_pixels_per_dp(float pixels_per_dp);
[[nodiscard]] auto dp(float size) -> float;
[[nodiscard]] auto get_pixels_per_dp() -> float;

// The least width and height of an item that a finger presses: 48 dp in touch mode, 0 (no change) otherwise
[[nodiscard]] auto get_touch_item_size() -> float;

// Pixels for each texel of an image that has image_scale of them with a font of 24 pixels; whole, so that texels stay even
[[nodiscard]] auto get_image_texel_size(int image_scale) -> int;

} // namespace power_deluxe
