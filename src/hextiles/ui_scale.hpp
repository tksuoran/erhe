#pragma once

namespace hextiles {

// The sizes in the code of the windows are for a font of 24 pixels (doc/hextiles.md "Size of the user interface")
void set_ui_font_size(float pixels);

[[nodiscard]] auto scaled(float size) -> float; // for the current font, in whole pixels

// Pixels for each texel of an image that has image_scale of them with a font of 24 pixels; whole, so that texels stay even
[[nodiscard]] auto get_image_texel_size(int image_scale) -> int;

} // namespace hextiles
