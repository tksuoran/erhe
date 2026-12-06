#include "texture_graph/bake_compression.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "editor_log.hpp"

#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/image_encoder.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"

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
    const Bake_slot_policy policy = get_bake_slot_policy(slot, m_family);
    if (!read_source(source)) {
        return {};
    }
    const int         width       = source.get_width();
    const int         height      = source.get_height();
    const std::size_t pixel_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);

    // Host pixels in the policy's layout: the encoder takes sRGB codes as stored, and the rg / r
    // layouts take their channels from the bake channels the material reads.
    m_encoder_pixels.resize(pixel_count * 4);
    const std::array<std::uint8_t, 256>& to_srgb = linear_to_srgb_codes();
    const bool srgb      = erhe::dataformat::is_srgb(policy.format);
    bool       has_alpha = false;
    const auto channel_index = [&source_channels](const std::size_t i) -> std::size_t {
        const erhe::primitive::Texture_channel channel = (i < source_channels.size()) ? source_channels[i] : erhe::primitive::Texture_channel::r;
        return (channel == erhe::primitive::Texture_channel::none) ? 0 : static_cast<std::size_t>(channel);
    };
    const std::size_t first  = channel_index(0);
    const std::size_t second = channel_index(1);
    for (std::size_t p = 0; p < pixel_count; ++p) {
        const std::uint8_t* const in  = &m_source_pixels[p * 4];
        std::uint8_t* const       out = &m_encoder_pixels[p * 4];
        switch (policy.layout) {
            case Bake_channel_layout::rgba: {
                for (std::size_t c = 0; c < 3; ++c) {
                    out[c] = srgb ? to_srgb[in[c]] : in[c];
                }
                out[3] = in[3];
                has_alpha = has_alpha || (in[3] != 255);
                break;
            }
            case Bake_channel_layout::rg: {
                out[0] = in[first];
                out[1] = in[second];
                out[2] = 0;
                out[3] = 255;
                break;
            }
            case Bake_channel_layout::r:
            default: {
                out[0] = in[first];
                out[1] = in[first];
                out[2] = in[first];
                out[3] = 255;
                break;
            }
        }
    }

    const std::span<const std::uint8_t> pixels{m_encoder_pixels.data(), m_encoder_pixels.size()};
    std::shared_ptr<erhe::graphics::Texture> texture;
    const bool astc = (policy.format == Format::format_astc_4x4_srgb) || (policy.format == Format::format_astc_4x4_unorm);
    if (astc && has_alpha) {
        // The GPU ASTC encoders write no alpha (B8 of doc/plans/mango_texture_compression.md).
        const erhe::graphics::Image_info source_info{
            .width       = width,
            .height      = height,
            .depth       = 1,
            .level_count = 1,
            .row_stride  = width * 4,
            .format      = srgb ? Format::format_8_vec4_srgb : Format::format_8_vec4_unorm
        };
        erhe::graphics::Image_info out_info{};
        std::vector<std::uint8_t>  out_blocks;
        const erhe::graphics::Image_reduction reduction{.encode_format = erhe::graphics::Block_encode_format::astc_4x4, .downscale_levels = 0};
        if (!erhe::graphics::reduce_rgba8_image(source_info, pixels, reduction, out_info, out_blocks)) {
            log_textures->warn("Texture graph compression: CPU ASTC encode of '{}' failed", name);
            return {};
        }
        // The reduction writes the mip chain; the bake has one level.
        texture = m_renderer.make_texture(out_info.format, width, height, std::span<const std::uint8_t>{out_blocks.data(), out_blocks.size()}, name);
    } else {
        const erhe::graphics::Block_compression_result result = m_block_compressor.compress(
            erhe::graphics::Block_compression_request{
                .pixels = pixels,
                .width  = width,
                .height = height,
                .format = policy.format,
                .effort = erhe::graphics::Block_compression_effort::high
            }
        );
        if (result.status != erhe::graphics::Block_compression_status::ready) {
            log_textures->warn("Texture graph compression: '{}' to {} failed: {} {}", name, erhe::dataformat::c_str(policy.format), erhe::graphics::c_str(result.status), result.error);
            return {};
        }
        texture = m_renderer.make_texture(result.format, width, height, std::span<const std::uint8_t>{result.blocks.data(), result.blocks.size()}, name);
    }
    if (!texture) {
        return {};
    }
    texture->set_texture_properties(erhe::graphics::Texture_properties{
        .transfer_function = srgb ? erhe::graphics::Texture_transfer_function::srgb : erhe::graphics::Texture_transfer_function::linear,
        .normal_encoding   = (slot == Bake_slot::normal) ? erhe::graphics::Texture_normal_encoding::two_component : erhe::graphics::Texture_normal_encoding::none,
        .generate_mipmaps  = false
    });
    m_report.compressed.push_back(Compressed_bake{.slot = slot, .format = texture->get_pixelformat(), .texture_name = name});
    log_textures->info("Texture graph compression: '{}' as {} ({})", name, erhe::dataformat::c_str(texture->get_pixelformat()), c_str(slot));
    return texture;
}

} // namespace editor
