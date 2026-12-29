#include "svg_icons.hpp"

#include "core_log.hpp"
#include "tile_shape.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_verify/verify.hpp"

#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
#   include <plutosvg.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <optional>
#include <system_error>
#include <utility>

namespace power_deluxe {

namespace {

constexpr int unit_count = Unit_group::width * Unit_group::height;

#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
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

// plutovg multiplies sRGB values by alpha. The sampler decodes sRGB, so the product for the map is made in linear light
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

void draw(const plutosvg_document_t* const document, const char* const id, const Icon_target& target)
{
    plutovg_surface_t* const surface = plutovg_surface_create(target.size.x, target.size.y); // transparent
    ERHE_VERIFY(surface != nullptr);
    plutovg_canvas_t* const  canvas  = plutovg_canvas_create(surface);
    plutovg_canvas_scale(canvas, target.zoom, target.zoom);
    if (!plutosvg_document_render(document, id, canvas, nullptr, nullptr, nullptr)) {
        log_tiles->warn("The icon {} cannot be drawn", (id != nullptr) ? id : "of a unit");
    }
    const unsigned char* const data   = plutovg_surface_get_data(surface);
    const int                  stride = plutovg_surface_get_stride(surface);
    ERHE_VERIFY(target.pixels.size() >= ((static_cast<std::size_t>(target.size.y - 1) * target.bytes_per_row) + (4 * static_cast<std::size_t>(target.size.x))));
    for (int y = 0; y < target.size.y; ++y) {
        uint8_t* pixel = target.pixels.data() + (static_cast<std::size_t>(y) * target.bytes_per_row);
        for (int x = 0; x < target.size.x; ++x, pixel += 4) {
            uint32_t argb = 0;
            std::memcpy(&argb, data + (y * stride) + (x * 4), sizeof(argb));
            const unsigned int alpha = argb >> 24u;
            pixel[0] = convert_color((argb >> 16u) & 0xffu, alpha, target.alpha);
            pixel[1] = convert_color((argb >>  8u) & 0xffu, alpha, target.alpha);
            pixel[2] = convert_color( argb         & 0xffu, alpha, target.alpha);
            pixel[3] = static_cast<uint8_t>(alpha);
        }
    }
    plutovg_canvas_destroy(canvas);
    plutovg_surface_destroy(surface);
}
#endif

}

void Svg_icons::Document_deleter::operator()(plutosvg_document* const document) const noexcept
{
#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
    plutosvg_document_destroy(document);
#else
    static_cast<void>(document);
#endif
}

auto Svg_icons::load(const std::filesystem::path& path, erhe::hash::Content_hash& out_hash) -> Document
{
#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
    std::optional<std::string> text = erhe::file::read("unit icon", path);
    if (!text.has_value()) {
        return Document{};
    }
    const erhe::hash::Content_hash hash      = erhe::hash::Xxh3_128_hasher::hash(std::as_bytes(std::span<const char>{text.value()}));
    std::string* const             kept_text = new std::string{std::move(text.value())}; // the document refers to it
    Document                       document{
        plutosvg_document_load_from_data(
            kept_text->data(), static_cast<int>(kept_text->size()), -1.0f, -1.0f,
            [](void* const closure) -> void { delete static_cast<std::string*>(closure); },
            kept_text
        )
    };
    if (document) {
        out_hash = hash;
    }
    return document;
#else
    static_cast<void>(path);
    static_cast<void>(out_hash);
    return Document{};
#endif
}

Svg_icons::Svg_icons()
    : m_units        (static_cast<std::size_t>(unit_count))
    , m_source_hashes(static_cast<std::size_t>(unit_count) + 1)
{
#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
    const std::filesystem::path directory = erhe::file::get_resource_path("res/power_deluxe/unit_icons");
    std::error_code             error;
    for (const std::filesystem::directory_entry& entry : erhe::file::list_directory(directory, error)) {
        const std::string name = entry.path().filename().string();
        int               unit = 0;
        const bool        has_place = std::from_chars(name.data(), name.data() + name.size(), unit).ec == std::errc{};
        if (!has_place || (unit <= 0) || (unit >= unit_count) || (entry.path().extension() != ".svg")) {
            continue;
        }
        const std::size_t place = static_cast<std::size_t>(unit);
        m_units[place] = load(entry.path(), m_source_hashes[place]);
        if (!m_units[place]) {
            log_tiles->warn("The unit icon {} cannot be read", erhe::file::to_string(entry.path()));
        }
    }
    if (error) {
        log_tiles->warn("No unit icons at {}: {}", erhe::file::to_string(directory), error.message());
    }
    const std::filesystem::path markers_path = directory / "markers.svg";
    m_markers = load(markers_path, m_source_hashes.back());
    if (!m_markers) {
        log_tiles->warn("The markers {} cannot be read; the markers of the tileset are drawn", erhe::file::to_string(markers_path));
    }
#endif
}

Svg_icons::~Svg_icons() noexcept = default;

auto Svg_icons::get_unit_count() -> int
{
    return unit_count;
}

auto Svg_icons::has_unit(const int unit) const -> bool
{
    return (unit >= 0) && (unit < unit_count) && (m_units[static_cast<std::size_t>(unit)] != nullptr);
}

auto Svg_icons::has_markers() const -> bool
{
    return m_markers != nullptr;
}

auto Svg_icons::get_source_hashes() const -> const std::vector<erhe::hash::Content_hash>&
{
    return m_source_hashes;
}

void Svg_icons::draw_unit(const int unit, const Icon_target& target) const
{
    ERHE_VERIFY(has_unit(unit));
#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
    draw(m_units[static_cast<std::size_t>(unit)].get(), nullptr, target);
#else
    static_cast<void>(target);
#endif
}

void Svg_icons::draw_marker(const Marker_icon marker, const Marker_layer layer, const Icon_target& target) const
{
    ERHE_VERIFY(has_markers());
#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
    draw(m_markers.get(), c_marker_ids[static_cast<std::size_t>(marker)][static_cast<std::size_t>(layer)], target);
#else
    static_cast<void>(marker);
    static_cast<void>(layer);
    static_cast<void>(target);
#endif
}

auto Svg_icons::get_renderer_version() -> std::string
{
#if defined(ERHE_SVG_LIBRARY_PLUTOSVG)
    return std::string{"plutosvg "} + plutosvg_version_string() + ", plutovg " + plutovg_version_string();
#else
    return "none";
#endif
}

} // namespace power_deluxe
