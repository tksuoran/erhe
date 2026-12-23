#include "unit_icons.hpp"

#include "core_log.hpp"
#include "tile_shape.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_verify/verify.hpp"

#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
#   include <plutosvg.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace hextiles {

namespace {

constexpr float highest_render_zoom = 16.0f; // the icons are enlarged above it, so that the texture stays small enough
constexpr int   column_count        = Unit_group::width;
constexpr int   unit_count          = Unit_group::width * Unit_group::height;
constexpr int   marker_cell_count   = static_cast<int>(Marker_icon::count) * static_cast<int>(Marker_layer::count);
constexpr int   marker_row_count    = (marker_cell_count + column_count - 1) / column_count;

// The ids of the elements in markers.svg, by Marker_icon and Marker_layer
constexpr std::array<std::array<const char*, 2>, static_cast<std::size_t>(Marker_icon::count)> c_marker_ids{{
    {"corners_outline", "corners"},
    {"dot_outline",     "dot"    },
    {"edge_0_outline",  "edge_0" },
    {"edge_1_outline",  "edge_1" },
    {"edge_2_outline",  "edge_2" },
    {"edge_3_outline",  "edge_3" },
    {"edge_4_outline",  "edge_4" },
    {"edge_5_outline",  "edge_5" },
    {"mark_nw_outline", "mark_nw"},
    {"mark_ne_outline", "mark_ne"}
}};

[[nodiscard]] auto get_icon_size(const float zoom, const Icon_size size) -> glm::ivec2
{
    const float scale = (size == Icon_size::half) ? (0.5f * zoom) : zoom;
    return glm::ivec2{glm::ceil(scale * glm::vec2{Tile_shape::full_width, Tile_shape::height})};
}

#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
// plutovg multiplies sRGB values by alpha. The sampler decodes sRGB, so the product for the zoom shader is made in linear light
[[nodiscard]] auto convert_color(const unsigned int premultiplied_srgb, const unsigned int alpha, const Icon_alpha icon_alpha) -> uint8_t
{
    if ((alpha == 0u) || (alpha == 255u)) {
        return static_cast<uint8_t>(premultiplied_srgb);
    }
    const float a     = static_cast<float>(alpha) / 255.0f;
    const float color = std::min(static_cast<float>(premultiplied_srgb) / static_cast<float>(alpha), 1.0f);
    if (icon_alpha == Icon_alpha::straight) {
        return static_cast<uint8_t>(std::lround(255.0f * color));
    }
    return static_cast<uint8_t>(std::lround(255.0f * erhe::dataformat::linear_rgb_to_srgb(a * erhe::dataformat::srgb_to_linear(color))));
}

[[nodiscard]] auto load_document(const std::filesystem::path& path) -> plutosvg_document_t*
{
    std::optional<std::string> text = erhe::file::read("unit icon", path);
    if (!text.has_value()) {
        return nullptr;
    }
    std::string* const kept_text = new std::string{std::move(text.value())}; // the document refers to it
    return plutosvg_document_load_from_data(
        kept_text->data(), static_cast<int>(kept_text->size()), -1.0f, -1.0f,
        [](void* const closure) -> void { delete static_cast<std::string*>(closure); },
        kept_text
    );
}
#endif

}

void Unit_icons::Document_deleter::operator()(plutosvg_document* const document) const noexcept
{
#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
    plutosvg_document_destroy(document);
#else
    static_cast<void>(document);
#endif
}

Unit_icons::Unit_icons(erhe::graphics::Device& graphics_device, const Icon_alpha alpha)
    : m_graphics_device{graphics_device}
    , m_alpha          {alpha}
    , m_upload_buffer  {graphics_device, erhe::graphics::Buffer_target::transfer_src, "Unit_icons::m_upload_buffer"}
    , m_documents      (static_cast<std::size_t>(unit_count))
{
#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
    const std::filesystem::path directory = erhe::file::get_resource_path("res/hextiles/unit_icons");
    std::error_code             error;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{directory, error}) {
        const std::string name = entry.path().filename().string();
        int               unit = 0;
        const bool        has_place = std::from_chars(name.data(), name.data() + name.size(), unit).ec == std::errc{};
        if (!has_place || (unit <= 0) || (unit >= unit_count) || (entry.path().extension() != ".svg")) {
            continue;
        }
        Document document{load_document(entry.path())};
        if (!document) {
            log_tiles->warn("The unit icon {} can not be read", erhe::file::to_string(entry.path()));
            continue;
        }
        m_documents[static_cast<std::size_t>(unit)] = std::move(document);
    }
    if (error) {
        log_tiles->warn("No unit icons at {}: {}", erhe::file::to_string(directory), error.message());
    }
    const std::filesystem::path markers_path = directory / "markers.svg";
    m_markers = Document{load_document(markers_path)};
    if (!m_markers) {
        log_tiles->warn("The markers {} can not be read; the markers of the tileset are drawn", erhe::file::to_string(markers_path));
    }
#endif
}

Unit_icons::~Unit_icons() noexcept = default;

auto Unit_icons::has_icon(const int unit) const -> bool
{
    return (unit >= 0) && (unit < unit_count) && (m_documents[static_cast<std::size_t>(unit)] != nullptr);
}

auto Unit_icons::get_icon(const int unit, const Icon_size size) const -> Unit_icon
{
    const glm::ivec2 full = get_icon_size(m_zoom, Icon_size::full);
    const glm::ivec2 cell = get_icon_size(m_zoom, size);
    const glm::ivec2 place{unit % column_count, unit / column_count};
    const int        top  = (size == Icon_size::half) ? (Unit_group::height * full.y) : 0; // below the full ones
    return Unit_icon{.position = (place * cell) + glm::ivec2{0, top}, .size = cell};
}

auto Unit_icons::has_markers() const -> bool
{
    return m_markers != nullptr;
}

auto Unit_icons::get_marker(const Marker_icon marker, const Marker_layer layer) const -> Unit_icon
{
    const glm::ivec2 full = get_icon_size(m_zoom, Icon_size::full);
    const glm::ivec2 half = get_icon_size(m_zoom, Icon_size::half);
    const int        cell = (static_cast<int>(marker) * static_cast<int>(Marker_layer::count)) + static_cast<int>(layer);
    const glm::ivec2 place{cell % column_count, cell / column_count};
    const int        top  = Unit_group::height * (full.y + half.y); // below the half ones
    return Unit_icon{.position = (place * full) + glm::ivec2{0, top}, .size = full};
}

auto Unit_icons::get_render_zoom() const -> float
{
    return m_zoom;
}

auto Unit_icons::get_texture() const -> const std::shared_ptr<erhe::graphics::Texture>&
{
    return m_texture;
}

void Unit_icons::draw_icon(const plutosvg_document* const document, const char* const id, const Unit_icon icon, const float scale)
{
#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
    plutovg_surface_t* const surface = plutovg_surface_create(icon.size.x, icon.size.y); // transparent
    ERHE_VERIFY(surface != nullptr);
    plutovg_canvas_t* const  canvas  = plutovg_canvas_create(surface);
    plutovg_canvas_scale(canvas, scale, scale);
    if (!plutosvg_document_render(document, id, canvas, nullptr, nullptr, nullptr)) {
        log_tiles->warn("The icon {} can not be drawn", (id != nullptr) ? id : "of a unit");
    }
    const unsigned char* const data   = plutovg_surface_get_data(surface);
    const int                  stride = plutovg_surface_get_stride(surface);
    for (int y = 0; y < icon.size.y; ++y) {
        for (int x = 0; x < icon.size.x; ++x) {
            uint32_t argb = 0;
            std::memcpy(&argb, data + (y * stride) + (x * 4), sizeof(argb));
            const unsigned int alpha = argb >> 24u;
            uint8_t* const     pixel = m_pixels.data() + (4 * (((icon.position.y + y) * m_texture_size.x) + icon.position.x + x));
            pixel[0] = convert_color((argb >> 16u) & 0xffu, alpha, m_alpha);
            pixel[1] = convert_color((argb >>  8u) & 0xffu, alpha, m_alpha);
            pixel[2] = convert_color( argb         & 0xffu, alpha, m_alpha);
            pixel[3] = static_cast<uint8_t>(alpha);
        }
    }
    plutovg_canvas_destroy(canvas);
    plutovg_surface_destroy(surface);
#else
    static_cast<void>(document);
    static_cast<void>(id);
    static_cast<void>(icon);
    static_cast<void>(scale);
#endif
}

void Unit_icons::prepare(erhe::graphics::Command_buffer& command_buffer, const float zoom)
{
    const float render_zoom = std::min(zoom, highest_render_zoom);
    if (render_zoom == m_zoom) {
        return;
    }
    m_zoom = render_zoom;
    const glm::ivec2 full = get_icon_size(m_zoom, Icon_size::full);
    const glm::ivec2 half = get_icon_size(m_zoom, Icon_size::half);
    m_texture_size = glm::ivec2{column_count * full.x, (Unit_group::height * (full.y + half.y)) + (marker_row_count * full.y)};
    m_pixels.assign(static_cast<std::size_t>(4 * m_texture_size.x * m_texture_size.y), uint8_t{0});
    for (int unit = 0; unit < unit_count; ++unit) {
        if (has_icon(unit)) {
            const plutosvg_document* const document = m_documents[static_cast<std::size_t>(unit)].get();
            draw_icon(document, nullptr, get_icon(unit, Icon_size::full), m_zoom);
            draw_icon(document, nullptr, get_icon(unit, Icon_size::half), 0.5f * m_zoom);
        }
    }
    if (has_markers()) {
        for (std::size_t marker = 0; marker < c_marker_ids.size(); ++marker) {
            for (std::size_t layer = 0; layer < c_marker_ids[marker].size(); ++layer) {
                const Unit_icon cell = get_marker(static_cast<Marker_icon>(marker), static_cast<Marker_layer>(layer));
                draw_icon(m_markers.get(), c_marker_ids[marker][layer], cell, m_zoom);
            }
        }
    }

    constexpr erhe::dataformat::Format format = erhe::dataformat::Format::format_8_vec4_srgb;
    m_texture = std::make_shared<erhe::graphics::Texture>(
        m_graphics_device,
        erhe::graphics::Texture_create_info{
            .device      = m_graphics_device,
            .usage_mask  = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
            .type        = erhe::graphics::Texture_type::texture_2d,
            .pixelformat = format,
            .use_mipmaps = false,
            .width       = m_texture_size.x,
            .height      = m_texture_size.y,
            .depth       = 1,
            .level_count = 1,
            .debug_label = erhe::utility::Debug_label{"unit icons"}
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

} // namespace hextiles
