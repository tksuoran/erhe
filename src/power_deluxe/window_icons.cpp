#include "window_icons.hpp"

#include "svg_icons.hpp"
#include "tile_shape.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/texture.hpp"

#include <algorithm>
#include <cstring>
#include <span>

namespace power_deluxe {

namespace {

constexpr float highest_zoom = 16.0f; // the icons are enlarged above it, so that the texture stays small enough
constexpr int   column_count = Unit_group::width;

[[nodiscard]] auto get_icon_size(const float zoom, const Icon_size size) -> glm::ivec2
{
    const float scale = (size == Icon_size::half) ? (0.5f * zoom) : zoom;
    return glm::ivec2{glm::ceil(scale * glm::vec2{Tile_shape::full_width, Tile_shape::height})};
}

}

Window_icons::Window_icons(erhe::graphics::Device& graphics_device, const Svg_icons& svg_icons)
    : m_graphics_device{graphics_device}
    , m_svg_icons      {svg_icons}
    , m_upload_buffer  {graphics_device, erhe::graphics::Buffer_target::transfer_src, "Window_icons::m_upload_buffer"}
{
}

Window_icons::~Window_icons() noexcept = default;

auto Window_icons::get_icon(const int unit, const Icon_size size) const -> Window_icon
{
    const glm::ivec2 full = get_icon_size(m_zoom, Icon_size::full);
    const glm::ivec2 cell = get_icon_size(m_zoom, size);
    const glm::ivec2 place{unit % column_count, unit / column_count};
    const int        top  = (size == Icon_size::half) ? (Unit_group::height * full.y) : 0; // below the full ones
    return Window_icon{.position = (place * cell) + glm::ivec2{0, top}, .size = cell};
}

auto Window_icons::get_texture() const -> const std::shared_ptr<erhe::graphics::Texture>&
{
    return m_texture;
}

auto Window_icons::get_drawn_count() const -> int
{
    return m_drawn_count;
}

void Window_icons::draw_icon(const int unit, const Window_icon icon, const float zoom)
{
    const std::size_t bytes_per_row = 4 * static_cast<std::size_t>(m_texture_size.x);
    const std::size_t offset        = (static_cast<std::size_t>(icon.position.y) * bytes_per_row) + (4 * static_cast<std::size_t>(icon.position.x));
    m_svg_icons.draw_unit(
        unit,
        Icon_target{
            .pixels        = std::span<uint8_t>{m_pixels}.subspan(offset),
            .bytes_per_row = bytes_per_row,
            .size          = icon.size,
            .zoom          = zoom,
            .alpha         = Icon_alpha::straight
        }
    );
    ++m_drawn_count;
}

void Window_icons::prepare(erhe::graphics::Command_buffer& command_buffer, const float zoom)
{
    const float drawn_zoom = std::min(zoom, highest_zoom);
    if (drawn_zoom == m_zoom) {
        return;
    }
    m_zoom = drawn_zoom;
    const glm::ivec2 full = get_icon_size(m_zoom, Icon_size::full);
    const glm::ivec2 half = get_icon_size(m_zoom, Icon_size::half);
    m_texture_size = glm::ivec2{column_count * full.x, Unit_group::height * (full.y + half.y)};
    m_pixels.assign(static_cast<std::size_t>(4 * m_texture_size.x * m_texture_size.y), uint8_t{0});
    for (int unit = 0; unit < Svg_icons::get_unit_count(); ++unit) {
        if (m_svg_icons.has_unit(unit)) {
            draw_icon(unit, get_icon(unit, Icon_size::full), m_zoom);
            draw_icon(unit, get_icon(unit, Icon_size::half), 0.5f * m_zoom);
        }
    }

    m_texture = std::make_shared<erhe::graphics::Texture>(
        m_graphics_device,
        erhe::graphics::Texture_create_info{
            .device      = m_graphics_device,
            .usage_mask  = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
            .type        = erhe::graphics::Texture_type::texture_2d,
            .pixelformat = erhe::dataformat::Format::format_8_vec4_srgb,
            .use_mipmaps = false,
            .width       = m_texture_size.x,
            .height      = m_texture_size.y,
            .depth       = 1,
            .level_count = 1,
            .debug_label = erhe::utility::Debug_label{"window icons"}
        }
    );
    const std::size_t                 byte_count = m_pixels.size();
    erhe::graphics::Ring_buffer_range range      = m_upload_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, byte_count);
    std::memcpy(range.get_span().data(), m_pixels.data(), byte_count);
    range.bytes_written(byte_count);
    range.close();
    erhe::graphics::Blit_command_encoder encoder = m_graphics_device.make_blit_command_encoder(command_buffer);
    encoder.copy_from_buffer(
        erhe::graphics::Buffer_texel_location{
            .buffer          = range.get_buffer()->get_buffer(),
            .offset          = range.get_byte_start_offset_in_buffer(),
            .bytes_per_row   = static_cast<std::size_t>(4 * m_texture_size.x),
            .bytes_per_image = byte_count
        },
        glm::ivec3{m_texture_size, 1},
        erhe::graphics::Texture_location{.texture = m_texture.get(), .slice = 0, .level = 0, .origin = glm::ivec3{0, 0, 0}}
    );
    range.release();
}

} // namespace power_deluxe
