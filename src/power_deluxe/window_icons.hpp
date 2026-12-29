#pragma once

#include "erhe_graphics/ring_buffer_client.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace erhe::graphics {
    class Command_buffer;
    class Device;
    class Texture;
}

namespace power_deluxe {

class Svg_icons;

enum class Icon_size : unsigned int {
    full = 0, // of a tile
    half
};

// Where an icon is in the texture, in texels of it
class Window_icon
{
public:
    glm::ivec2 position{0, 0};
    glm::ivec2 size    {0, 0};
};

// The icons of the units for the windows, in one 2D texture with straight alpha, drawn for the size of the images in the windows
class Window_icons
{
public:
    Window_icons(erhe::graphics::Device& graphics_device, const Svg_icons& svg_icons);
    ~Window_icons() noexcept;

    // Draws the icons again when the zoom is another one; outside of a render pass
    void prepare(erhe::graphics::Command_buffer& command_buffer, float zoom);

    [[nodiscard]] auto get_icon       (int unit, Icon_size size) const -> Window_icon;
    [[nodiscard]] auto get_texture    () const -> const std::shared_ptr<erhe::graphics::Texture>&; // nullptr before prepare()
    [[nodiscard]] auto get_drawn_count() const -> int; // icons drawn by the CPU since the start

private:
    void draw_icon(int unit, Window_icon icon, float zoom);

    erhe::graphics::Device&                  m_graphics_device;
    const Svg_icons&                         m_svg_icons;
    erhe::graphics::Ring_buffer_client       m_upload_buffer;
    std::shared_ptr<erhe::graphics::Texture> m_texture;
    std::vector<uint8_t>                     m_pixels; // scratch
    glm::ivec2                               m_texture_size{0, 0};
    float                                    m_zoom        {0.0f};
    int                                      m_drawn_count {0};
};

} // namespace power_deluxe
