#pragma once

#include "svg_icons.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace erhe::graphics {
    class Command_buffer;
    class Device;
    class Texture;
}

namespace power_deluxe {

enum class Icon_source : unsigned int {
    none = 0, // no icon can be read
    cache,
    drawn
};

[[nodiscard]] auto c_str(Icon_source source) -> const char*;

// The icons of the units and the markers for every zoom of the map: one array texture that is made once (doc/power_deluxe.md "Icons of the map")
class Map_icons
{
public:
    Map_icons(erhe::graphics::Device& graphics_device, erhe::graphics::Command_buffer& init_command_buffer, const Svg_icons& svg_icons);
    ~Map_icons() noexcept;

    [[nodiscard]] auto has_unit        (int unit) const -> bool;
    [[nodiscard]] auto has_markers     () const -> bool;
    [[nodiscard]] auto get_unit_layer  (int unit) const -> int; // of the texture
    [[nodiscard]] auto get_marker_layer(Marker_icon marker, Marker_layer layer) const -> int;
    [[nodiscard]] auto get_texture     () const -> const erhe::graphics::Texture&; // has an empty layer without icons
    [[nodiscard]] auto get_drawn_count () const -> int; // icons drawn by the CPU since the start, each level on its own
    [[nodiscard]] auto get_upload_count() const -> int; // of the whole texture, since the start
    [[nodiscard]] auto get_source      () const -> Icon_source;

private:
    [[nodiscard]] auto get_icon_count() const -> int; // layers with an icon
    [[nodiscard]] auto load_pixels   () -> std::vector<uint8_t>;
    [[nodiscard]] auto draw_pixels   () -> std::vector<uint8_t>;
    void upload(erhe::graphics::Command_buffer& command_buffer, const std::vector<uint8_t>& pixels);

    erhe::graphics::Device&                  m_graphics_device;
    const Svg_icons&                         m_svg_icons;
    std::vector<int>                         m_units;       // with an icon, by layer
    std::vector<int>                         m_unit_layers; // by the place in the unit tiles
    int                                      m_layer_count {1};
    std::unique_ptr<erhe::graphics::Texture> m_texture;
    int                                      m_drawn_count {0};
    int                                      m_upload_count{0};
    Icon_source                              m_source      {Icon_source::none};
};

} // namespace power_deluxe
