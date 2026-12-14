#include "texture_graph/bake_compression.hpp"
#include "texture_graph/bake_encode_jobs.hpp"
#include "texture_graph/bake_profile.hpp"
#include "texture_graph/graph_bake_store.hpp"
#include "texture_graph/node_bake.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "editor_log.hpp"
#include "scene/generated/graph_bake_encoder.hpp"

#include "erhe_graphics/block_compressor.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/image_encoder.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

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

// The indices into layout_properties() of the settings apply_compressed_layout() writes for slot.
[[nodiscard]] auto get_layout_property_indices(const Bake_slot slot) -> std::span<const std::size_t>
{
    static constexpr std::array<std::size_t, 1> normal{0};
    static constexpr std::array<std::size_t, 2> metallic_roughness{1, 2};
    static constexpr std::array<std::size_t, 1> occlusion{3};
    switch (slot) {
        case Bake_slot::normal:             return normal;
        case Bake_slot::metallic_roughness: return metallic_roughness;
        case Bake_slot::occlusion:          return occlusion;
        default:                            return {};
    }
}

[[nodiscard]] auto is_left_handed(const erhe::primitive::Normalmap_encoding encoding) -> bool
{
    return
        (encoding == erhe::primitive::Normalmap_encoding::left_handed_three_channel) ||
        (encoding == erhe::primitive::Normalmap_encoding::left_handed_two_channel_ga) ||
        (encoding == erhe::primitive::Normalmap_encoding::left_handed_two_channel_rg);
}

// Whether pixels hold tangent-space unit vectors (doc/editor/graph_texture.md "Compressed bakes").
// A texel fails when its decoded Z is below -2 / 255 or its length is above 1 + 4 / 255; the
// slot fails when more than 1 % of the texels do, fewer being stray texels.
[[nodiscard]] auto check_unit_vector_pixels(const std::span<const std::uint8_t> pixels, const std::size_t pixel_count, std::string& out_error) -> bool
{
    constexpr float z_minimum      = -2.0f / 255.0f;
    constexpr float length_maximum = 1.0f + (4.0f / 255.0f);
    std::size_t     failed         = 0;
    for (std::size_t p = 0; p < pixel_count; ++p) {
        const std::uint8_t* const in = &pixels[p * 4];
        const float x = (2.0f * (static_cast<float>(in[0]) / 255.0f)) - 1.0f;
        const float y = (2.0f * (static_cast<float>(in[1]) / 255.0f)) - 1.0f;
        const float z = (2.0f * (static_cast<float>(in[2]) / 255.0f)) - 1.0f;
        if ((z < z_minimum) || (std::sqrt((x * x) + (y * y) + (z * z)) > length_maximum)) {
            ++failed;
        }
    }
    if ((failed * 100) <= pixel_count) {
        return true;
    }
    const double share = (100.0 * static_cast<double>(failed)) / static_cast<double>(pixel_count);
    out_error = fmt::format("not a three-channel normal bake ({:.1f} % of texels have Z below zero or a length above one)", share);
    return false;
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

auto get_bake_format(const Bake_slot slot) -> erhe::dataformat::Format
{
    const bool color = (slot == Bake_slot::base_color) || (slot == Bake_slot::emissive);
    return color ? erhe::dataformat::Format::format_8_vec4_srgb : erhe::dataformat::Format::format_8_vec4_unorm;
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

auto samples_block_family(const erhe::graphics::Device& device, const Block_family family) -> bool
{
    return std::all_of(c_bake_slots.begin(), c_bake_slots.end(), [&device, family](const Bake_slot slot) {
        const erhe::graphics::Format_properties properties = device.get_format_properties(get_bake_slot_policy(slot, family).format);
        return properties.supported && properties.filter;
    });
}

auto get_sampled_block_families(const erhe::graphics::Device& device) -> Sampled_block_families
{
    return Sampled_block_families{
        .bc       = samples_block_family(device, Block_family::bc),
        .astc_4x4 = samples_block_family(device, Block_family::astc_4x4)
    };
}

auto get_format_block_family(const erhe::dataformat::Format format) -> std::optional<Block_family>
{
    for (const Block_family family : {Block_family::bc, Block_family::astc_4x4}) {
        for (const Bake_slot slot : c_bake_slots) {
            if (get_bake_slot_policy(slot, family).format == format) {
                return family;
            }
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

void Material_layout_snapshot::capture(const std::shared_ptr<erhe::primitive::Material>& material, const Bake_slot slot)
{
    if (!material) {
        return;
    }
    const std::shared_ptr<erhe::primitive::Material> captured = m_material.lock();
    ERHE_VERIFY(!captured || (captured == material)); // one snapshot per material
    const std::array<const erhe::property::Dependency_property*, 4> properties = layout_properties();
    for (const std::size_t i : get_layout_property_indices(slot)) {
        if (!m_captured[i]) {
            m_values[i]   = material->read_local_value(*properties[i]);
            m_captured[i] = true;
        }
    }
    m_material = material;
}

void Material_layout_snapshot::restore(const Bake_slot slot)
{
    const std::shared_ptr<erhe::primitive::Material> material = m_material.lock();
    const std::array<const erhe::property::Dependency_property*, 4> properties = layout_properties();
    for (const std::size_t i : get_layout_property_indices(slot)) {
        if (material && m_captured[i]) {
            if (m_values[i].has_value()) {
                material->set_value(*properties[i], m_values[i].value());
            } else {
                material->clear_value(*properties[i]);
            }
        }
        m_values[i].reset();
        m_captured[i] = false;
    }
}

void Material_layout_snapshot::restore()
{
    for (const Bake_slot slot : c_bake_slots) {
        restore(slot);
    }
    m_material.reset();
}

auto Material_layout_snapshot::get_material() const -> std::shared_ptr<erhe::primitive::Material>
{
    return m_material.lock();
}

void Material_layout_snapshot::apply_captured(const erhe::primitive::Material& material, erhe::primitive::Material_values& values) const
{
    const std::shared_ptr<erhe::primitive::Material> captured = m_material.lock();
    if (captured.get() != &material) {
        return;
    }
    const erhe::primitive::Material_values defaults{};
    const auto read = [this](const std::size_t i, auto value, const auto fallback) {
        using T = decltype(value);
        if (!m_captured[i]) {
            return value;
        }
        if (!m_values[i].has_value()) {
            return static_cast<T>(fallback);
        }
        const erhe::property::Enum_value* const local = std::get_if<erhe::property::Enum_value>(&m_values[i].value());
        return (local != nullptr) ? static_cast<T>(local->value) : static_cast<T>(fallback);
    };
    values.normalmap_encoding = read(0, values.normalmap_encoding, defaults.normalmap_encoding);
    values.metallic_channel   = read(1, values.metallic_channel,   defaults.metallic_channel);
    values.roughness_channel  = read(2, values.roughness_channel,  defaults.roughness_channel);
    values.occlusion_channel  = read(3, values.occlusion_channel,  defaults.occlusion_channel);
}

Bake_compressor::Bake_compressor(
    Texture_renderer&                     renderer,
    Bake_encode_jobs&                     jobs,
    const std::shared_ptr<Graph_texture>& graph_texture,
    const Block_family                    family,
    const Missing_blocks                  missing_blocks,
    Bake_compression_report&              report,
    Stored_blocks_lookup&&                stored_blocks
)
    : m_renderer      {renderer}
    , m_jobs          {jobs}
    , m_graph_texture {graph_texture}
    , m_family        {family}
    , m_missing_blocks{missing_blocks}
    , m_report        {report}
    , m_stored_blocks {std::move(stored_blocks)}
{
}

auto Bake_compressor::read_source(const erhe::graphics::Texture& source) -> bool
{
    if (m_source.bake == &source) {
        return true;
    }
    m_source.bake = nullptr;
    if (!m_renderer.read_level_0(source, m_source.pixels)) {
        log_textures->warn("Texture graph compression: reading back bake '{}' failed", source.get_name());
        return false;
    }
    m_source.bake = &source;
    return true;
}

auto Bake_compressor::read_variance(const Bake_source& normal) -> bool
{
    if (!normal.has_bake()) {
        return false;
    }
    if (m_variance.bake == normal.get_identity()) {
        return true;
    }
    // The normal slot compresses before the metallic-roughness slot, so its pixels are usually the last ones read.
    if (m_source.bake == normal.get_identity()) {
        std::swap(m_source, m_variance);
        return true;
    }
    m_variance.bake = nullptr;
    Graph_bake_image image{.data = std::move(m_variance.pixels)};
    const bool       ok = read_bake_source(normal, m_renderer, image);
    m_variance.pixels = std::move(image.data);
    if (ok) {
        m_variance.bake = normal.get_identity();
    }
    return ok;
}

auto Bake_compressor::make_pending(Slot_blocks&& blocks) -> Slot_blocks
{
    ++m_node_pending_count;
    ++m_report.pending_count;
    blocks.state = Slot_blocks_state::pending;
    return std::move(blocks);
}

auto Bake_compressor::find_blocks(
    const erhe::graphics::Texture& source,
    const Bake_use&                use,
    const std::string&             name,
    Bake_refusal_cache&            refusals,
    const std::uint64_t            bake_serial
) -> Slot_blocks
{
    const Bake_slot slot = use.slot;
    Slot_blocks     blocks{.slot = slot, .name = name};
    // The encoder takes the bytes as stored, so the bake must be in the slot's own transfer.
    if (source.get_pixelformat() != get_bake_format(slot)) {
        log_textures->warn(
            "Texture graph compression: bake '{}' is {}, the {} slot samples {}",
            source.get_name(), erhe::dataformat::c_str(source.get_pixelformat()), c_str(slot), erhe::dataformat::c_str(get_bake_format(slot))
        );
        return blocks;
    }
    // Refused for this bake already: the slot stays uncompressed without a second error line.
    if (const std::string* const refused = refusals.find(bake_serial, slot); refused != nullptr) {
        m_report.refused.push_back(Refused_bake{.slot = slot, .texture_name = name, .reason = *refused});
        return blocks;
    }
    const erhe::asset_store::Key job_key = make_bake_encode_key(bake_serial, use, m_family);
    if (const std::shared_ptr<const Bake_encode_job> job = m_jobs.find(job_key); job) {
        m_node_jobs.push_back(job_key);
        if (!job->is_finished()) {
            return make_pending(std::move(blocks));
        }
        if (const Graph_bake_image* const image = job->get_blocks(); image != nullptr) {
            blocks.state = Slot_blocks_state::ready;
            blocks.image = std::shared_ptr<const Graph_bake_image>{job, image};
        }
        return blocks;
    }
    Graph_bake_image stored;
    if (m_stored_blocks && m_stored_blocks(source, use, stored)) {
        blocks.state  = Slot_blocks_state::ready;
        blocks.stored = true;
        blocks.image  = std::make_shared<const Graph_bake_image>(std::move(stored));
        return blocks;
    }
    if (m_missing_blocks == Missing_blocks::wait_for_store) {
        return make_pending(std::move(blocks));
    }
    if (use.variance.has_value() && !read_variance(use.variance->normal)) {
        log_textures->error("Texture graph compression: the normal bake that widens '{}' could not be read: the {} slot stays uncompressed", name, c_str(slot));
        return blocks;
    }
    if (!read_source(source)) {
        return blocks;
    }
    const std::span<const std::uint8_t> normal_pixels = use.variance.has_value() ? std::span<const std::uint8_t>{m_variance.pixels} : std::span<const std::uint8_t>{};
    Bake_layout_pixels layout;
    std::string        layout_error;
    if (!make_bake_layout_pixels(m_source.pixels, source.get_width(), source.get_height(), use, m_family, normal_pixels, layout, layout_error)) {
        log_textures->error("Texture graph compression: '{}' is {}: the {} slot stays uncompressed", name, layout_error, c_str(slot));
        m_report.refused.push_back(Refused_bake{.slot = slot, .texture_name = name, .reason = layout_error});
        refusals.store(bake_serial, slot, std::move(layout_error));
        return blocks;
    }
    // Reported already where the normal slot was refused for this bake.
    if (!layout.variance_refusal.empty() && (refusals.find(bake_serial, Bake_slot::normal) == nullptr)) {
        log_textures->error("Texture graph compression: the normal bake that widens '{}' is {}: its roughness is not widened", name, layout.variance_refusal);
        refusals.store(bake_serial, Bake_slot::normal, std::string{layout.variance_refusal});
    }
    m_jobs.queue(m_graph_texture, job_key, name, std::move(layout), use.encoder);
    m_node_jobs.push_back(job_key);
    return make_pending(std::move(blocks));
}

auto Bake_compressor::make_texture(const Slot_blocks& blocks) -> std::shared_ptr<erhe::graphics::Texture>
{
    if (blocks.state != Slot_blocks_state::ready) {
        return {};
    }
    const Graph_bake_image& image = *blocks.image;
    std::shared_ptr<erhe::graphics::Texture> texture = m_renderer.make_texture(image.format, image.width, image.height, image.level_count, image.data, blocks.name);
    if (!texture) {
        return {};
    }
    texture->set_texture_properties(get_bake_texture_properties(blocks.slot, m_family));
    m_report.compressed.push_back(Compressed_bake{.slot = blocks.slot, .format = texture->get_pixelformat(), .texture_name = blocks.name});
    log_textures->info(
        "Texture graph compression: '{}' as {} ({}, {})",
        blocks.name, erhe::dataformat::c_str(texture->get_pixelformat()), c_str(blocks.slot), blocks.stored ? "stored" : erhe::graphics::c_str(image.encoder)
    );
    return texture;
}

void Bake_compressor::end_node()
{
    if (m_node_pending_count > 0) {
        m_needed_jobs.insert(m_needed_jobs.end(), m_node_jobs.begin(), m_node_jobs.end());
    }
    m_node_pending_count = 0;
    m_node_jobs.clear();
}

auto Bake_compressor::get_needed_jobs() const -> std::span<const erhe::asset_store::Key>
{
    return m_needed_jobs;
}

void Bake_compressor::note_compressed(const Bake_slot slot, const erhe::graphics::Texture& texture)
{
    m_report.compressed.push_back(Compressed_bake{.slot = slot, .format = texture.get_pixelformat(), .texture_name = texture.get_name()});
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
        .normal_encoding   = (slot == Bake_slot::normal) ? erhe::graphics::Texture_normal_encoding::two_component_rg : erhe::graphics::Texture_normal_encoding::none,
        .generate_mipmaps  = false
    };
}

auto get_bake_filter_class(const Bake_slot slot) -> Bake_filter_class
{
    switch (slot) {
        case Bake_slot::normal:             return Bake_filter_class::normal;
        case Bake_slot::metallic_roughness:
        case Bake_slot::occlusion:          return Bake_filter_class::data;
        case Bake_slot::base_color:
        case Bake_slot::emissive:
        default:                            return Bake_filter_class::color;
    }
}

auto get_bake_mip_choice(const Bake_mip_settings& settings, const Bake_slot slot) -> const Bake_mip_choice&
{
    return settings.choices[static_cast<std::size_t>(get_bake_filter_class(slot))];
}

auto get_default_bake_mip_choice(const Bake_slot slot) -> Bake_mip_choice
{
    return get_bake_mip_choice(Bake_mip_settings{}, slot);
}

auto get_bake_mip_filtering(const Bake_slot slot, const Bake_mip_choice& mip) -> erhe::graphics::Mip_filtering
{
    return erhe::graphics::Mip_filtering{
        .content      = (slot == Bake_slot::normal) ? erhe::graphics::Mip_content::unit_vector_xy : erhe::graphics::Mip_content::color,
        .filter       = mip.filter,
        .edge_u       = erhe::graphics::Mip_edge::wrap,
        .edge_v       = erhe::graphics::Mip_edge::wrap,
        .lobes        = mip.lobes,
        .kaiser_alpha = mip.kaiser_alpha
    };
}

auto get_bake_sampler_state(const erhe::graphics::Device& device) -> erhe::primitive::Material_sampler_state
{
    return erhe::primitive::Material_sampler_state{
        .min_filter     = erhe::graphics::Filter::linear,
        .mag_filter     = erhe::graphics::Filter::linear,
        .mipmap_mode    = erhe::graphics::Sampler_mipmap_mode::linear,
        .max_anisotropy = device.get_info().max_texture_max_anisotropy
    };
}

auto make_bake_layout_pixels(
    const std::span<const std::uint8_t>                     bake_pixels,
    const int                                               width,
    const int                                               height,
    const Bake_use&                                         use,
    const Block_family                                      family,
    const std::span<const std::uint8_t>                     variance_normal_pixels,
    Bake_layout_pixels&                                     out,
    std::string&                                            out_error
) -> bool
{
    const Scoped_bake_span span{"layout", {}};
    out_error.clear();
    out.policy        = get_bake_slot_policy(use.slot, family);
    out.family        = family;
    out.mip_filtering = get_bake_mip_filtering(use.slot, use.mip);
    out.width         = width;
    out.height        = height;
    const std::size_t pixel_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    ERHE_VERIFY(bake_pixels.size() >= (pixel_count * 4));

    out.normal_pixels.clear();
    out.variance_refusal.clear();
    ERHE_VERIFY(use.variance.has_value() == !variance_normal_pixels.empty());
    if (use.variance.has_value()) {
        ERHE_VERIFY(use.slot == Bake_slot::metallic_roughness);
        ERHE_VERIFY(variance_normal_pixels.size() == (pixel_count * 4)); // a node's bakes have one size
        if (check_unit_vector_pixels(variance_normal_pixels, pixel_count, out.variance_refusal)) {
            out.normal_pixels.assign(variance_normal_pixels.begin(), variance_normal_pixels.end());
        }
        out.normal_scale      = use.variance->normal_scale;
        out.variance_strength = use.variance->strength;
    }

    // The bake is in the slot's transfer (get_bake_format), so the encoder takes the
    // codes as stored; the rg / r layouts take their channels from the bake channels the material reads.
    out.pixels.resize(pixel_count * 4);
    const auto channel_index = [&use](const std::size_t i) -> std::size_t {
        const erhe::primitive::Texture_channel channel = use.channels[i];
        return (channel == erhe::primitive::Texture_channel::none) ? 0 : static_cast<std::size_t>(channel);
    };
    const std::size_t first      = channel_index(0);
    const std::size_t second     = channel_index(1);
    // A unit vector bake keeps its Z: the levels are filtered as vectors and written as X and Y.
    const bool        unit_vector = (out.mip_filtering.content != erhe::graphics::Mip_content::color);
    for (std::size_t p = 0; p < pixel_count; ++p) {
        const std::uint8_t* const in  = &bake_pixels[p * 4];
        std::uint8_t* const       pixel = &out.pixels[p * 4];
        if (unit_vector) {
            for (std::size_t c = 0; c < 3; ++c) {
                pixel[c] = in[c];
            }
            pixel[3] = 255;
            continue;
        }
        switch (out.policy.layout) {
            case Bake_channel_layout::rgba: {
                for (std::size_t c = 0; c < 3; ++c) {
                    pixel[c] = in[c];
                }
                pixel[3] = in[3];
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
    return !unit_vector || check_unit_vector_pixels(out.pixels, pixel_count, out_error);
}

auto next_bake_serial() -> std::uint64_t
{
    static std::uint64_t serial = 0;
    return ++serial;
}

auto make_bake_layout_hash(const Bake_layout_pixels& layout) -> Bake_layout_hash
{
    erhe::hash::Xxh3_128_hasher hasher;
    hasher.update(std::as_bytes(std::span<const std::uint8_t>{layout.pixels}));
    if (!layout.normal_pixels.empty()) {
        hasher.update(std::as_bytes(std::span<const std::uint8_t>{layout.normal_pixels}));
        for (const float value : {layout.normal_scale, layout.variance_strength}) {
            hasher.update_u64_le(std::bit_cast<std::uint32_t>(value));
        }
    }
    return Bake_layout_hash{.hash = hasher.finish()};
}

auto Bake_layout_hash_cache::get_variance(const Bake_use& use) -> std::optional<Variance>
{
    if (!use.variance.has_value()) {
        return std::nullopt;
    }
    return Variance{
        .normal       = use.variance->normal.get_identity(),
        .normal_scale = use.variance->normal_scale,
        .strength     = use.variance->strength
    };
}

auto Bake_layout_hash_cache::find(
    const std::uint64_t bake_serial,
    const void* const   bake,
    const Bake_use&     use,
    const Block_family  family
) const -> std::optional<Bake_layout_hash>
{
    const std::optional<Variance> variance = get_variance(use);
    for (const Entry& entry : m_entries) {
        if (
            (entry.bake_serial == bake_serial) && (entry.bake == bake) && (entry.slot == use.slot) && (entry.family == family) &&
            (entry.channels == use.channels) && (entry.variance == variance)
        ) {
            return entry.value;
        }
    }
    return std::nullopt;
}

void Bake_layout_hash_cache::store(
    const std::uint64_t     bake_serial,
    const void* const       bake,
    const Bake_use&         use,
    const Block_family      family,
    const Bake_layout_hash& value
)
{
    std::erase_if(m_entries, [bake_serial](const Entry& entry) { return entry.bake_serial != bake_serial; });
    m_entries.push_back(Entry{.bake_serial = bake_serial, .bake = bake, .slot = use.slot, .family = family, .channels = use.channels, .variance = get_variance(use), .value = value});
}

auto Bake_refusal_cache::find(const std::uint64_t bake_serial, const Bake_slot slot) const -> const std::string*
{
    for (const Bake_refusal& refusal : m_refusals) {
        if ((refusal.bake_serial == bake_serial) && (refusal.slot == slot)) {
            return &refusal.reason;
        }
    }
    return nullptr;
}

void Bake_refusal_cache::store(const std::uint64_t bake_serial, const Bake_slot slot, std::string&& reason)
{
    std::erase_if(m_refusals, [bake_serial](const Bake_refusal& refusal) { return refusal.bake_serial != bake_serial; });
    m_refusals.push_back(Bake_refusal{.bake_serial = bake_serial, .slot = slot, .reason = std::move(reason)});
}

auto Bake_refusal_cache::get_refusals() const -> std::span<const Bake_refusal>
{
    return std::span<const Bake_refusal>{m_refusals};
}

namespace {

// The one mapping from a policy format to the encoder's format.
[[nodiscard]] auto get_block_encode_format(const erhe::dataformat::Format format) -> erhe::graphics::Block_encode_format
{
    switch (format) {
        case Format::format_bc7_srgb:
        case Format::format_bc7_unorm:      return erhe::graphics::Block_encode_format::bc7;
        case Format::format_bc5_unorm:      return erhe::graphics::Block_encode_format::bc5;
        case Format::format_bc4_unorm:      return erhe::graphics::Block_encode_format::bc4;
        case Format::format_astc_4x4_srgb:
        case Format::format_astc_4x4_unorm: return erhe::graphics::Block_encode_format::astc_4x4;
        default:                            return erhe::graphics::Block_encode_format::none;
    }
}

} // anonymous namespace

auto can_encode_bake(const erhe::dataformat::Format format) -> bool
{
    return get_block_encode_format(format) != erhe::graphics::Block_encode_format::none;
}

auto encode_bake(
    const Bake_layout_pixels&         layout,
    const Graph_bake_encoder          encoder,
    erhe::graphics::Block_compressor* block_compressor,
    std::vector<std::uint8_t>&        out_blocks,
    int&                              out_level_count,
    erhe::graphics::Block_encoder&    out_encoder,
    std::string&                      out_error
) -> bool
{
    out_blocks.clear();
    out_level_count = 0;
    out_encoder     = erhe::graphics::Block_encoder::none;
    if (!can_encode_bake(layout.policy.format)) {
        out_error = fmt::format("{} is not a block format of the bake policy", erhe::dataformat::c_str(layout.policy.format));
        return false;
    }
    const erhe::graphics::Block_encode_format encode_format = get_block_encode_format(layout.policy.format);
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
    const erhe::graphics::Image_reduction reduction{
        .encode_format      = encode_format,
        .cpu_astc_effort    = (layout.policy.layout == Bake_channel_layout::rg) ? erhe::graphics::Cpu_astc_effort::medium_dual_plane : erhe::graphics::Cpu_astc_effort::medium,
        .downscale_levels   = 0,
        .max_level_count    = 0,
        .mip_filtering      = layout.mip_filtering,
        .roughness_widening = erhe::graphics::Mip_roughness_widening{
            .unit_vectors     = std::span<const std::uint8_t>{layout.normal_pixels},
            .vector_xy_scale  = layout.normal_scale,
            .channel          = 1, // roughness in the rg layout of metallic_roughness
            .roughness_factor = 1.0f, // the bake holds the material's roughness
            .strength         = layout.variance_strength
        }
    };
    const std::string span_name = bake_profile::is_recording() ? fmt::format("{} {}", erhe::dataformat::c_str(layout.policy.format), layout.width) : std::string{};
    const Scoped_bake_span span{((encoder == Graph_bake_encoder::gpu) && (block_compressor != nullptr)) ? "encode gpu" : "encode cpu", span_name};
    const std::span<const std::uint8_t> pixels{layout.pixels.data(), layout.pixels.size()};
    erhe::graphics::Block_compressor* const gpu_encoder = (encoder == Graph_bake_encoder::gpu) ? block_compressor : nullptr;
    if (
        !erhe::graphics::reduce_rgba8_image(source_info, pixels, reduction, out_info, out_blocks, gpu_encoder, &out_encoder) ||
        (out_info.format != layout.policy.format)
    ) {
        out_error = fmt::format("the encode to {} failed", erhe::dataformat::c_str(layout.policy.format));
        out_blocks.clear();
        return false;
    }
    out_level_count = out_info.level_count;
    return true;
}

} // namespace editor
