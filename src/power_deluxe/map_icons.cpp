#include "map_icons.hpp"

#include "power_deluxe_log.hpp"
#include "icon_cache.hpp"
#include "icon_levels.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/zstd_codec.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>
#include <span>

namespace power_deluxe {

namespace {

constexpr int marker_layer_count = static_cast<int>(Marker_icon::count) * static_cast<int>(Marker_layer::count);

using Clock = std::chrono::steady_clock;

[[nodiscard]] auto get_milliseconds_since(const Clock::time_point start) -> double
{
    return std::chrono::duration<double, std::milli>{Clock::now() - start}.count();
}

}

auto c_str(const Icon_source source) -> const char*
{
    switch (source) {
        case Icon_source::none:  return "none";
        case Icon_source::cache: return "cache";
        case Icon_source::drawn: return "drawn";
    }
    ERHE_FATAL("unknown icon source");
}

Map_icons::Map_icons(erhe::graphics::Device& graphics_device, erhe::graphics::Command_buffer& init_command_buffer, const Svg_icons& svg_icons)
    : m_graphics_device{graphics_device}
    , m_svg_icons      {svg_icons}
    , m_unit_layers    (static_cast<std::size_t>(Svg_icons::get_unit_count()), 0)
{
    for (int unit = 0; unit < Svg_icons::get_unit_count(); ++unit) {
        if (svg_icons.has_unit(unit)) {
            m_unit_layers[static_cast<std::size_t>(unit)] = static_cast<int>(m_units.size());
            m_units.push_back(unit);
        }
    }
    m_layer_count = std::max(1, get_icon_count()); // the shader has the texture bound also when no quad uses it
    m_texture = std::make_unique<erhe::graphics::Texture>(
        graphics_device,
        erhe::graphics::Texture_create_info{
            .device            = graphics_device,
            .usage_mask        = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
            .type              = erhe::graphics::Texture_type::texture_2d_array,
            .pixelformat       = erhe::dataformat::Format::format_8_vec4_srgb,
            .use_mipmaps       = true,
            .width             = get_icon_level_size(0).x,
            .height            = get_icon_level_size(0).y,
            .depth             = 1,
            .array_layer_count = m_layer_count,
            .level_count       = icon_level_count,
            .debug_label       = erhe::utility::Debug_label{"map icons"}
        }
    );
    upload(init_command_buffer, (get_icon_count() > 0) ? load_pixels() : std::vector<uint8_t>(get_icon_byte_count(m_layer_count), uint8_t{0}));
}

Map_icons::~Map_icons() noexcept = default;

auto Map_icons::has_unit(const int unit) const -> bool
{
    return m_svg_icons.has_unit(unit);
}

auto Map_icons::has_markers() const -> bool
{
    return m_svg_icons.has_markers();
}

auto Map_icons::get_icon_count() const -> int
{
    return static_cast<int>(m_units.size()) + (has_markers() ? marker_layer_count : 0);
}

auto Map_icons::get_unit_layer(const int unit) const -> int
{
    ERHE_VERIFY(has_unit(unit));
    return m_unit_layers[static_cast<std::size_t>(unit)];
}

auto Map_icons::get_marker_layer(const Marker_icon marker, const Marker_layer layer) const -> int
{
    ERHE_VERIFY(has_markers());
    return static_cast<int>(m_units.size()) + (static_cast<int>(marker) * static_cast<int>(Marker_layer::count)) + static_cast<int>(layer);
}

auto Map_icons::get_texture() const -> const erhe::graphics::Texture&
{
    return *m_texture;
}

auto Map_icons::get_drawn_count() const -> int
{
    return m_drawn_count;
}

auto Map_icons::get_upload_count() const -> int
{
    return m_upload_count;
}

auto Map_icons::get_source() const -> Icon_source
{
    return m_source;
}

auto Map_icons::load_pixels() -> std::vector<uint8_t>
{
    const Clock::time_point                   start = Clock::now();
    const Icon_cache                          cache{std::filesystem::path{"cache"} / "map_icons"};
    const erhe::hash::Content_hash            key        = make_icon_cache_key(m_svg_icons.get_source_hashes(), Svg_icons::get_renderer_version());
    const std::optional<std::vector<uint8_t>> compressed = cache.load(key);
    if (compressed.has_value()) {
        std::vector<uint8_t> pixels(get_icon_byte_count(m_layer_count));
        if (erhe::graphics::zstd_decompress(compressed.value(), pixels)) {
            m_source = Icon_source::cache;
            log_startup->info("{} icons of the map from the cache in {:.1f} ms", m_layer_count, get_milliseconds_since(start));
            return pixels;
        }
    }
    std::vector<uint8_t> pixels = draw_pixels();
    m_source = Icon_source::drawn;
    const double                drawn_ms = get_milliseconds_since(start);
    const std::vector<uint8_t>  content  = erhe::graphics::zstd_compress(pixels, 1);
    if (!content.empty()) {
        cache.store(key, content);
    }
    log_startup->info(
        "{} icons of the map drawn in {:.1f} ms, kept in {:.1f} ms: {} bytes of {}",
        m_layer_count, drawn_ms, get_milliseconds_since(start) - drawn_ms, content.size(), pixels.size()
    );
    return pixels;
}

auto Map_icons::draw_pixels() -> std::vector<uint8_t>
{
    std::vector<uint8_t> pixels(get_icon_byte_count(m_layer_count), uint8_t{0});
    for (int level = 0; level < icon_level_count; ++level) {
        const auto get_target = [this, level, &pixels](const int layer) -> Icon_target {
            return Icon_target{
                .pixels        = std::span<uint8_t>{pixels}.subspan(get_icon_byte_offset(m_layer_count, level, layer), get_icon_layer_byte_count(level)),
                .bytes_per_row = 4 * static_cast<std::size_t>(get_icon_level_size(level).x),
                .size          = get_icon_level_size(level),
                .zoom          = static_cast<float>(get_icon_level_zoom(level)),
                .alpha         = Icon_alpha::premultiplied
            };
        };
        for (const int unit : m_units) {
            m_svg_icons.draw_unit(unit, get_target(get_unit_layer(unit)));
        }
        if (has_markers()) {
            for (int marker = 0; marker < static_cast<int>(Marker_icon::count); ++marker) {
                for (const Marker_layer layer : {Marker_layer::outline, Marker_layer::line}) {
                    const Marker_icon icon = static_cast<Marker_icon>(marker);
                    m_svg_icons.draw_marker(icon, layer, get_target(get_marker_layer(icon, layer)));
                }
            }
        }
        m_drawn_count += get_icon_count();
    }
    return pixels;
}

void Map_icons::upload(erhe::graphics::Command_buffer& command_buffer, const std::vector<uint8_t>& pixels)
{
    ERHE_VERIFY(pixels.size() == get_icon_byte_count(m_layer_count));
    erhe::graphics::Ring_buffer_client upload_buffer{m_graphics_device, erhe::graphics::Buffer_target::transfer_src, "Map_icons upload"};
    erhe::graphics::Ring_buffer_range  range = upload_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, pixels.size());
    std::memcpy(range.get_span().data(), pixels.data(), pixels.size());
    range.bytes_written(pixels.size());
    range.close();
    erhe::graphics::Blit_command_encoder encoder = m_graphics_device.make_blit_command_encoder(command_buffer);
    for (int level = 0; level < icon_level_count; ++level) {
        const glm::ivec2 size = get_icon_level_size(level);
        for (int layer = 0; layer < m_layer_count; ++layer) {
            encoder.copy_from_buffer(
                erhe::graphics::Buffer_texel_location{
                    .buffer          = range.get_buffer()->get_buffer(),
                    .offset          = range.get_byte_start_offset_in_buffer() + get_icon_byte_offset(m_layer_count, level, layer),
                    .bytes_per_row   = 4 * static_cast<std::size_t>(size.x),
                    .bytes_per_image = get_icon_layer_byte_count(level)
                },
                glm::ivec3{size, 1},
                erhe::graphics::Texture_location{
                    .texture = m_texture.get(),
                    .slice   = static_cast<std::uintptr_t>(layer),
                    .level   = static_cast<std::uintptr_t>(level),
                    .origin  = glm::ivec3{0, 0, 0}
                }
            );
        }
    }
    range.release();
    ++m_upload_count;
}

} // namespace power_deluxe
