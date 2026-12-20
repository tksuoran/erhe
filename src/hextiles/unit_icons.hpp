#pragma once

#include "erhe_graphics/ring_buffer_client.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

struct plutosvg_document;

namespace erhe::graphics {
    class Command_buffer;
    class Device;
    class Texture;
}

namespace hextiles {

// How the units are drawn that have both images
enum class Unit_images : unsigned int {
    tileset = 0,
    icons
};

enum class Icon_alpha : unsigned int {
    premultiplied = 0, // for the zoom shader
    straight           // for ImGui
};

enum class Icon_size : unsigned int {
    full = 0, // of a tile
    half
};

// Where an icon is in the texture, in texels of it
class Unit_icon
{
public:
    glm::ivec2 position{0, 0};
    glm::ivec2 size    {0, 0};
};

// The units as vector images, drawn into one texture for one zoom (doc/hextiles.md "Drawing the map").
// They are white on transparent with black lines; the color of the player multiplies them.
class Unit_icons
{
public:
    Unit_icons(erhe::graphics::Device& graphics_device, Icon_alpha alpha); // reads res/hextiles/unit_icons/<place in the unit tiles>_<name>.svg
    ~Unit_icons() noexcept;

    // Draws the icons again when the zoom is another one; outside of a render pass
    void prepare(erhe::graphics::Command_buffer& command_buffer, float zoom);

    [[nodiscard]] auto has_icon       (int unit) const -> bool;
    [[nodiscard]] auto get_icon       (int unit, Icon_size size) const -> Unit_icon;
    [[nodiscard]] auto get_render_zoom() const -> float;                          // pixels of an icon for each texel of a tile; 0 before prepare()
    [[nodiscard]] auto get_texture    () const -> const std::shared_ptr<erhe::graphics::Texture>&; // nullptr before prepare()

private:
    class Document_deleter
    {
    public:
        void operator()(plutosvg_document* document) const noexcept;
    };
    using Document = std::unique_ptr<plutosvg_document, Document_deleter>;

    void draw_icon(int unit, Icon_size size);

    erhe::graphics::Device&                  m_graphics_device;
    Icon_alpha                               m_alpha;
    erhe::graphics::Ring_buffer_client       m_upload_buffer;
    std::vector<Document>                    m_documents; // by the place in the unit tiles; nullptr where there is no icon
    std::shared_ptr<erhe::graphics::Texture> m_texture;
    std::vector<uint8_t>                     m_pixels;    // scratch
    glm::ivec2                               m_texture_size{0, 0};
    float                                    m_zoom       {0.0f};
};

} // namespace hextiles
