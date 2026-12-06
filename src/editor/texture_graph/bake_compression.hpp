#pragma once

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/texture_properties.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_property/property_value.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics  { class Block_compressor; class Device; class Texture; }
namespace erhe::primitive { class Material; class Material_texture_sampler; class Material_values; }

namespace editor {

class Texture_renderer;

// The material slot a bake feeds; the slot decides its block format and channel layout.
enum class Bake_slot : unsigned int {
    base_color = 0,
    emissive,
    normal,
    metallic_roughness,
    occlusion
};

enum class Block_family : unsigned int {
    bc = 0,
    astc_4x4
};

// Channels of the compressed texture the shader reads.
enum class Bake_channel_layout : unsigned int {
    rgba = 0, // color + alpha
    rg,       // two independent channels, B zero
    r         // one channel, replicated to G and B
};

class Bake_slot_policy
{
public:
    erhe::dataformat::Format format{erhe::dataformat::Format::format_undefined};
    Bake_channel_layout      layout{Bake_channel_layout::rgba};
};

inline constexpr std::array<Bake_slot, 5> c_bake_slots{Bake_slot::base_color, Bake_slot::emissive, Bake_slot::normal, Bake_slot::metallic_roughness, Bake_slot::occlusion};

[[nodiscard]] auto get_bake_slot_sampler(const erhe::primitive::Material& material, Bake_slot slot) -> const erhe::primitive::Material_texture_sampler&;

// The bake channels material reads in slot: metallic and roughness, occlusion twice, else R and G.
[[nodiscard]] auto get_bake_source_channels(const erhe::primitive::Material& material, Bake_slot slot) -> std::array<erhe::primitive::Texture_channel, 2>;
[[nodiscard]] auto get_bake_source_channels(const erhe::primitive::Material_values& values, Bake_slot slot) -> std::array<erhe::primitive::Texture_channel, 2>;

[[nodiscard]] auto c_str(Bake_slot slot) -> const char*;
[[nodiscard]] auto c_str(Block_family family) -> const char*;

// Decision D2 of doc/plans/mango_texture_compression.md; the only place that names block formats.
[[nodiscard]] auto get_bake_slot_policy(Bake_slot slot, Block_family family) -> Bake_slot_policy;

// BC when the device samples every BC format of the policy, else ASTC 4x4 when it samples those; nullopt otherwise.
[[nodiscard]] auto get_block_family(erhe::graphics::Device& device) -> std::optional<Block_family>;

// The material settings that read a compressed slot in the policy's layout.
void apply_compressed_layout(erhe::primitive::Material& material, Bake_slot slot);
void apply_compressed_layout(erhe::primitive::Material_values& values, Bake_slot slot);

// The texture properties of a bake encoded in the policy of slot and family.
[[nodiscard]] auto get_bake_texture_properties(Bake_slot slot, Block_family family) -> erhe::graphics::Texture_properties;

// A bake's level 0 in its slot's policy layout: the encoders' input.
class Bake_layout_pixels
{
public:
    Bake_slot_policy          policy;
    int                       width    {0};
    int                       height   {0};
    bool                      has_alpha{false}; // an alpha below one (rgba layout)
    std::vector<std::uint8_t> pixels;           // RGBA8; sRGB codes for an sRGB policy format
};

// bake_pixels: RGBA8 UNORM level 0 (Texture_renderer::read_level_0()); source_channels: one per
// layout channel, the bake channels the material reads (rgba ignores them).
void make_bake_layout_pixels(
    std::span<const std::uint8_t>                     bake_pixels,
    int                                               width,
    int                                               height,
    Bake_slot                                         slot,
    Block_family                                      family,
    std::span<const erhe::primitive::Texture_channel> source_channels,
    Bake_layout_pixels&                               out
);

// True where encode_bake() runs the CPU astc-encoder: ASTC with alpha (B8 of
// doc/plans/mango_texture_compression.md), or ASTC without a GPU compressor.
[[nodiscard]] auto is_cpu_bake_encode(const Bake_layout_pixels& layout, bool gpu_compressor_available) -> bool;

// Level 0 blocks in the policy format; block_compressor null or unavailable leaves the CPU
// astc-encoder, which writes ASTC only. Thread-safe on the CPU path.
[[nodiscard]] auto encode_bake(
    const Bake_layout_pixels&         layout,
    erhe::graphics::Block_compressor* block_compressor,
    std::vector<std::uint8_t>&        out_blocks,
    std::string&                      out_error
) -> bool;

// The material's local values of the settings apply_compressed_layout() writes, put back by restore().
class Material_layout_snapshot
{
public:
    // No-op once captured, so the state before the first apply_compressed_layout() is kept.
    void capture(const std::shared_ptr<erhe::primitive::Material>& material);
    void restore();
    // Writes the captured settings into values (a setting not set locally as its default) when material is the captured one.
    void apply_captured(const erhe::primitive::Material& material, erhe::primitive::Material_values& values) const;

private:
    std::weak_ptr<erhe::primitive::Material>                        m_material;
    std::array<std::optional<erhe::property::Property_value>, 4>   m_values;
    bool                                                            m_captured{false};
};

class Compressed_bake
{
public:
    Bake_slot                slot  {Bake_slot::base_color};
    erhe::dataformat::Format format{erhe::dataformat::Format::format_undefined};
    std::string              texture_name;
};

class Bake_compression_report
{
public:
    std::string                  error;
    Block_family                 family{Block_family::bc};
    std::vector<Compressed_bake> compressed;
};

// Encodes bakes for one compress request (doc/editor/graph_texture.md "Compressed bakes").
class Bake_compressor
{
public:
    Bake_compressor(
        Texture_renderer&                  renderer,
        erhe::graphics::Block_compressor&  block_compressor,
        Block_family                       family,
        Bake_compression_report&           report
    );

    // Reads source back, puts source_channels (one per layout channel; rgba ignores them) into the
    // slot's layout, encodes and uploads; nullptr (logged) on failure.
    [[nodiscard]] auto compress(
        const erhe::graphics::Texture&                    source,
        Bake_slot                                         slot,
        std::span<const erhe::primitive::Texture_channel> source_channels,
        const std::string&                                name
    ) -> std::shared_ptr<erhe::graphics::Texture>;

private:
    [[nodiscard]] auto read_source(const erhe::graphics::Texture& source) -> bool;

    Texture_renderer&                 m_renderer;
    erhe::graphics::Block_compressor& m_block_compressor;
    Block_family                      m_family;
    Bake_compression_report&          m_report;
    const erhe::graphics::Texture*    m_read_source{nullptr}; // whose pixels m_source_pixels holds
    std::vector<std::uint8_t>         m_source_pixels;
    Bake_layout_pixels                m_layout;
    std::vector<std::uint8_t>         m_blocks;
};

} // namespace editor
