#include "texture_graph/bake_compression.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "editor_log.hpp"

#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/image_encoder.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

using erhe::dataformat::Format;

[[nodiscard]] auto layout_properties() -> std::array<const erhe::property::Dependency_property*, 4>
{
    return {
        &erhe::primitive::Material::normalmap_encoding_property.get(),
        &erhe::primitive::Material::metallic_channel_property.get(),
        &erhe::primitive::Material::roughness_channel_property.get(),
        &erhe::primitive::Material::occlusion_channel_property.get()
    };
}

// The bake stores linear values in UNORM; an sRGB target stores their sRGB codes.
[[nodiscard]] auto linear_to_srgb_codes() -> const std::array<std::uint8_t, 256>&
{
    static const std::array<std::uint8_t, 256> table = []() {
        std::array<std::uint8_t, 256> result{};
        for (std::size_t i = 0; i < result.size(); ++i) {
            const float l = static_cast<float>(i) / 255.0f;
            const float s = (l <= 0.0031308f) ? (l * 12.92f) : ((1.055f * std::pow(l, 1.0f / 2.4f)) - 0.055f);
            result[i] = static_cast<std::uint8_t>(std::clamp(std::lround(s * 255.0f), 0L, 255L));
        }
        return result;
    }();
    return table;
}

[[nodiscard]] auto is_left_handed(const erhe::primitive::Normalmap_encoding encoding) -> bool
{
    return
        (encoding == erhe::primitive::Normalmap_encoding::left_handed_three_channel) ||
        (encoding == erhe::primitive::Normalmap_encoding::left_handed_two_channel_ga) ||
        (encoding == erhe::primitive::Normalmap_encoding::left_handed_two_channel_rg);
}

} // anonymous namespace

auto get_bake_slot_sampler(const erhe::primitive::Material& material, const Bake_slot slot) -> const erhe::primitive::Material_texture_sampler&
{
    const erhe::primitive::Material_texture_samplers& samplers = material.get_data().texture_samplers;
    switch (slot) {
        case Bake_slot::emissive:           return samplers.emissive;
        case Bake_slot::normal:             return samplers.normal;
        case Bake_slot::metallic_roughness: return samplers.metallic_roughness;
        case Bake_slot::occlusion:          return samplers.occlusion;
        case Bake_slot::base_color:
        default:                            return samplers.base_color;
    }
}

auto get_bake_source_channels(const erhe::primitive::Material& material, const Bake_slot slot) -> std::array<erhe::primitive::Texture_channel, 2>
{
    switch (slot) {
        case Bake_slot::metallic_roughness: return {material.get_metallic_channel(), material.get_roughness_channel()};
        case Bake_slot::occlusion:          return {material.get_occlusion_channel(), material.get_occlusion_channel()};
        default:                            return {erhe::primitive::Texture_channel::r, erhe::primitive::Texture_channel::g};
    }
}

auto get_bake_source_channels(const erhe::primitive::Material_values& values, const Bake_slot slot) -> std::array<erhe::primitive::Texture_channel, 2>
{
    switch (slot) {
        case Bake_slot::metallic_roughness: return {values.metallic_channel, values.roughness_channel};
        case Bake_slot::occlusion:          return {values.occlusion_channel, values.occlusion_channel};
        default:                            return {erhe::primitive::Texture_channel::r, erhe::primitive::Texture_channel::g};
    }
}

auto c_str(const Bake_slot slot) -> const char*
{
    switch (slot) {
        case Bake_slot::base_color:         return "base_color";
        case Bake_slot::emissive:           return "emissive";
        case Bake_slot::normal:             return "normal";
        case Bake_slot::metallic_roughness: return "metallic_roughness";
        case Bake_slot::occlusion:          return "occlusion";
        default:                            return "?";
    }
}

auto c_str(const Block_family family) -> const char*
{
    switch (family) {
        case Block_family::bc:       return "bc";
        case Block_family::astc_4x4: return "astc_4x4";
        default:                     return "?";
    }
}

auto get_bake_slot_policy(const Bake_slot slot, const Block_family family) -> Bake_slot_policy
{
    const bool bc = (family == Block_family::bc);
    switch (slot) {
        case Bake_slot::base_color:
        case Bake_slot::emissive:
            return Bake_slot_policy{.format = bc ? Format::format_bc7_srgb : Format::format_astc_4x4_srgb, .layout = Bake_channel_layout::rgba};
        case Bake_slot::normal:
        case Bake_slot::metallic_roughness:
            return Bake_slot_policy{.format = bc ? Format::format_bc5_unorm : Format::format_astc_4x4_unorm, .layout = Bake_channel_layout::rg};
        case Bake_slot::occlusion:
            return Bake_slot_policy{.format = bc ? Format::format_bc4_unorm : Format::format_astc_4x4_unorm, .layout = Bake_channel_layout::r};
        default:
            return Bake_slot_policy{};
    }
}

auto get_block_family(erhe::graphics::Device& device) -> std::optional<Block_family>
{
    constexpr std::array<Bake_slot, 5> slots{Bake_slot::base_color, Bake_slot::emissive, Bake_slot::normal, Bake_slot::metallic_roughness, Bake_slot::occlusion};
    for (const Block_family family : {Block_family::bc, Block_family::astc_4x4}) {
        const bool samples_all = std::all_of(slots.begin(), slots.end(), [&device, family](const Bake_slot slot) {
            const erhe::graphics::Format_properties properties = device.get_format_properties(get_bake_slot_policy(slot, family).format);
            return properties.supported && properties.filter;
        });
        if (samples_all) {
            return family;
        }
    }
    return std::nullopt;
}

void apply_compressed_layout(erhe::primitive::Material& material, const Bake_slot slot)
{
    using erhe::primitive::Material;
    using erhe::primitive::Normalmap_encoding;
    using erhe::primitive::Texture_channel;
    switch (slot) {
        case Bake_slot::normal: {
            const bool left_handed = is_left_handed(material.get_normalmap_encoding());
            material.set_normalmap_encoding(left_handed ? Normalmap_encoding::left_handed_two_channel_rg : Normalmap_encoding::right_handed_two_channel_rg);
            break;
        }
        case Bake_slot::metallic_roughness: {
            material.set_value(Material::metallic_channel_property,  Texture_channel::r);
            material.set_value(Material::roughness_channel_property, Texture_channel::g);
            break;
        }
        case Bake_slot::occlusion: {
            material.set_value(Material::occlusion_channel_property, Texture_channel::r);
            break;
        }
        default: {
            break;
        }
    }
}

void Material_layout_snapshot::capture(const std::shared_ptr<erhe::primitive::Material>& material)
{
    if (m_captured || !material) {
        return;
    }
    const std::array<const erhe::property::Dependency_property*, 4> properties = layout_properties();
    for (std::size_t i = 0; i < properties.size(); ++i) {
        m_values[i] = material->read_local_value(*properties[i]);
    }
    m_material = material;
    m_captured = true;
}

void Material_layout_snapshot::restore()
{
    if (!m_captured) {
        return;
    }
    const std::shared_ptr<erhe::primitive::Material> material = m_material.lock();
    if (material) {
        const std::array<const erhe::property::Dependency_property*, 4> properties = layout_properties();
        for (std::size_t i = 0; i < properties.size(); ++i) {
            if (m_values[i].has_value()) {
                material->set_value(*properties[i], m_values[i].value());
            } else {
                material->clear_value(*properties[i]);
            }
        }
    }
    m_material.reset();
    m_values = {};
    m_captured = false;
}

void Material_layout_snapshot::apply_captured(const erhe::primitive::Material& material, erhe::primitive::Material_values& values) const
{
    const std::shared_ptr<erhe::primitive::Material> captured = m_material.lock();
    if (!m_captured || (captured.get() != &material)) {
        return;
    }
    const erhe::primitive::Material_values defaults{};
    const auto read = [this](const std::size_t i, auto fallback) {
        using T = decltype(fallback);
        if (!m_values[i].has_value()) {
            return fallback;
        }
        const erhe::property::Enum_value* const value = std::get_if<erhe::property::Enum_value>(&m_values[i].value());
        return (value != nullptr) ? static_cast<T>(value->value) : fallback;
    };
    values.normalmap_encoding = read(0, defaults.normalmap_encoding);
    values.metallic_channel   = read(1, defaults.metallic_channel);
    values.roughness_channel  = read(2, defaults.roughness_channel);
    values.occlusion_channel  = read(3, defaults.occlusion_channel);
}

Bake_compressor::Bake_compressor(
    Texture_renderer&                 renderer,
    erhe::graphics::Block_compressor& block_compressor,
    const Block_family                family,
    Bake_compression_report&          report
)
    : m_renderer        {renderer}
    , m_block_compressor{block_compressor}
    , m_family          {family}
    , m_report          {report}
{
}

auto Bake_compressor::read_source(const erhe::graphics::Texture& source) -> bool
{
    if (m_read_source == &source) {
        return true;
    }
    m_read_source = nullptr;
    if (source.get_pixelformat() != Texture_renderer::color_format()) {
        log_textures->warn("Texture graph compression: bake '{}' is {}, not {}", source.get_name(), erhe::dataformat::c_str(source.get_pixelformat()), erhe::dataformat::c_str(Texture_renderer::color_format()));
        return false;
    }
    if (!m_renderer.read_level_0(source, m_source_pixels)) {
        log_textures->warn("Texture graph compression: reading back bake '{}' failed", source.get_name());
        return false;
    }
    m_read_source = &source;
    return true;
}

auto Bake_compressor::compress(
    const erhe::graphics::Texture&                          source,
    const Bake_slot                                         slot,
    const std::span<const erhe::primitive::Texture_channel> source_channels,
    const std::string&                                      name
) -> std::shared_ptr<erhe::graphics::Texture>
{
    if (!read_source(source)) {
        return {};
    }
    make_bake_layout_pixels(m_source_pixels, source.get_width(), source.get_height(), slot, m_family, source_channels, m_layout);
    std::string error;
    if (!encode_bake(m_layout, &m_block_compressor, m_blocks, error)) {
        log_textures->warn("Texture graph compression: '{}' to {} failed: {}", name, erhe::dataformat::c_str(m_layout.policy.format), error);
        return {};
    }
    std::shared_ptr<erhe::graphics::Texture> texture = m_renderer.make_texture(
        m_layout.policy.format, m_layout.width, m_layout.height, std::span<const std::uint8_t>{m_blocks.data(), m_blocks.size()}, name
    );
    if (!texture) {
        return {};
    }
    texture->set_texture_properties(get_bake_texture_properties(slot, m_family));
    m_report.compressed.push_back(Compressed_bake{.slot = slot, .format = texture->get_pixelformat(), .texture_name = name});
    log_textures->info("Texture graph compression: '{}' as {} ({})", name, erhe::dataformat::c_str(texture->get_pixelformat()), c_str(slot));
    return texture;
}

void apply_compressed_layout(erhe::primitive::Material_values& values, const Bake_slot slot)
{
    using erhe::primitive::Normalmap_encoding;
    using erhe::primitive::Texture_channel;
    switch (slot) {
        case Bake_slot::normal: {
            const bool left_handed = is_left_handed(values.normalmap_encoding);
            values.normalmap_encoding = left_handed ? Normalmap_encoding::left_handed_two_channel_rg : Normalmap_encoding::right_handed_two_channel_rg;
            break;
        }
        case Bake_slot::metallic_roughness: {
            values.metallic_channel  = Texture_channel::r;
            values.roughness_channel = Texture_channel::g;
            break;
        }
        case Bake_slot::occlusion: {
            values.occlusion_channel = Texture_channel::r;
            break;
        }
        default: {
            break;
        }
    }
}

auto get_bake_texture_properties(const Bake_slot slot, const Block_family family) -> erhe::graphics::Texture_properties
{
    const bool srgb = erhe::dataformat::is_srgb(get_bake_slot_policy(slot, family).format);
    return erhe::graphics::Texture_properties{
        .transfer_function = srgb ? erhe::graphics::Texture_transfer_function::srgb : erhe::graphics::Texture_transfer_function::linear,
        .normal_encoding   = (slot == Bake_slot::normal) ? erhe::graphics::Texture_normal_encoding::two_component : erhe::graphics::Texture_normal_encoding::none,
        .generate_mipmaps  = false
    };
}

void make_bake_layout_pixels(
    const std::span<const std::uint8_t>                     bake_pixels,
    const int                                               width,
    const int                                               height,
    const Bake_slot                                         slot,
    const Block_family                                      family,
    const std::span<const erhe::primitive::Texture_channel> source_channels,
    Bake_layout_pixels&                                     out
)
{
    out.policy    = get_bake_slot_policy(slot, family);
    out.width     = width;
    out.height    = height;
    out.has_alpha = false;
    const std::size_t pixel_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    ERHE_VERIFY(bake_pixels.size() >= (pixel_count * 4));

    // The encoder takes sRGB codes as stored, and the rg / r layouts take their
    // channels from the bake channels the material reads.
    out.pixels.resize(pixel_count * 4);
    const std::array<std::uint8_t, 256>& to_srgb = linear_to_srgb_codes();
    const bool srgb = erhe::dataformat::is_srgb(out.policy.format);
    const auto channel_index = [&source_channels](const std::size_t i) -> std::size_t {
        const erhe::primitive::Texture_channel channel = (i < source_channels.size()) ? source_channels[i] : erhe::primitive::Texture_channel::r;
        return (channel == erhe::primitive::Texture_channel::none) ? 0 : static_cast<std::size_t>(channel);
    };
    const std::size_t first  = channel_index(0);
    const std::size_t second = channel_index(1);
    for (std::size_t p = 0; p < pixel_count; ++p) {
        const std::uint8_t* const in  = &bake_pixels[p * 4];
        std::uint8_t* const       pixel = &out.pixels[p * 4];
        switch (out.policy.layout) {
            case Bake_channel_layout::rgba: {
                for (std::size_t c = 0; c < 3; ++c) {
                    pixel[c] = srgb ? to_srgb[in[c]] : in[c];
                }
                pixel[3] = in[3];
                out.has_alpha = out.has_alpha || (in[3] != 255);
                break;
            }
            case Bake_channel_layout::rg: {
                pixel[0] = in[first];
                pixel[1] = in[second];
                pixel[2] = 0;
                pixel[3] = 255;
                break;
            }
            case Bake_channel_layout::r:
            default: {
                pixel[0] = in[first];
                pixel[1] = in[first];
                pixel[2] = in[first];
                pixel[3] = 255;
                break;
            }
        }
    }
}

auto is_cpu_bake_encode(const Bake_layout_pixels& layout, const bool gpu_compressor_available) -> bool
{
    const bool astc = (layout.policy.format == Format::format_astc_4x4_srgb) || (layout.policy.format == Format::format_astc_4x4_unorm);
    return astc && (layout.has_alpha || !gpu_compressor_available);
}

auto encode_bake(
    const Bake_layout_pixels&         layout,
    erhe::graphics::Block_compressor* block_compressor,
    std::vector<std::uint8_t>&        out_blocks,
    std::string&                      out_error
) -> bool
{
    out_blocks.clear();
    const std::span<const std::uint8_t> pixels{layout.pixels.data(), layout.pixels.size()};
    const bool gpu_available = (block_compressor != nullptr) && block_compressor->is_available();
    if (is_cpu_bake_encode(layout, gpu_available)) {
        const bool srgb = erhe::dataformat::is_srgb(layout.policy.format);
        const erhe::graphics::Image_info source_info{
            .width       = layout.width,
            .height      = layout.height,
            .depth       = 1,
            .level_count = 1,
            .row_stride  = layout.width * 4,
            .format      = srgb ? Format::format_8_vec4_srgb : Format::format_8_vec4_unorm
        };
        erhe::graphics::Image_info out_info{};
        const erhe::graphics::Image_reduction reduction{.encode_format = erhe::graphics::Block_encode_format::astc_4x4, .downscale_levels = 0};
        if (!erhe::graphics::reduce_rgba8_image(source_info, pixels, reduction, out_info, out_blocks)) {
            out_error = "the CPU ASTC encode failed";
            return false;
        }
        // The reduction writes the mip chain; a bake has one level.
        const std::size_t extent      = erhe::dataformat::get_block_extent(layout.policy.format);
        const std::size_t level_bytes =
            ((static_cast<std::size_t>(layout.width)  + extent - 1) / extent) *
            ((static_cast<std::size_t>(layout.height) + extent - 1) / extent) *
            erhe::dataformat::get_block_size_bytes(layout.policy.format);
        if ((out_info.format != layout.policy.format) || (out_blocks.size() < level_bytes)) {
            out_error = fmt::format("the CPU ASTC encode wrote {} bytes of {}", out_blocks.size(), erhe::dataformat::c_str(out_info.format));
            out_blocks.clear();
            return false;
        }
        out_blocks.resize(level_bytes);
        return true;
    }
    if (!gpu_available) {
        out_error = fmt::format("{} needs the GPU block compressor, which is unavailable on this graphics backend (the CPU encoder writes ASTC only)", erhe::dataformat::c_str(layout.policy.format));
        return false;
    }
    erhe::graphics::Block_compression_result result = block_compressor->compress(
        erhe::graphics::Block_compression_request{
            .pixels = pixels,
            .width  = layout.width,
            .height = layout.height,
            .format = layout.policy.format,
            .effort = erhe::graphics::Block_compression_effort::high
        }
    );
    if ((result.status != erhe::graphics::Block_compression_status::ready) || (result.format != layout.policy.format)) {
        out_error = fmt::format("{} {}", erhe::graphics::c_str(result.status), result.error);
        return false;
    }
    out_blocks = std::move(result.blocks);
    return true;
}

} // namespace editor
