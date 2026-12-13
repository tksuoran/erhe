#pragma once

#include "texture_graph/block_family.hpp"

#include "erhe_asset_store/key.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/image_encoder.hpp"
#include "erhe_graphics/texture_properties.hpp"
#include "erhe_hash/content_hash.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_property/property_value.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics  { class Block_compressor; class Device; class Texture; }
namespace erhe::primitive { class Material; class Material_sampler_state; class Material_texture_sampler; class Material_values; }

enum class Graph_bake_encoder : unsigned int; // scene/generated/graph_bake_encoder.hpp

namespace editor {

class Bake_encode_jobs;
class Bake_source;
class Bake_use;
class Graph_bake_image;
class Graph_texture;
class Texture_renderer;

// The material slot a bake feeds; the slot decides its block format and channel layout.
enum class Bake_slot : unsigned int {
    base_color = 0,
    emissive,
    normal,
    metallic_roughness,
    occlusion
};

// Which mip filter setting a slot follows: the metallic-roughness and occlusion slots share one bake.
enum class Bake_filter_class : unsigned int {
    color = 0,
    normal,
    data
};

[[nodiscard]] auto get_bake_filter_class(Bake_slot slot) -> Bake_filter_class;

class Bake_mip_choice
{
public:
    [[nodiscard]] auto operator==(const Bake_mip_choice& other) const -> bool = default;

    erhe::graphics::Mip_filter filter      {erhe::graphics::Mip_filter::lanczos};
    float                      lobes       {3.0f};
    float                      kaiser_alpha{4.0f};
};

// By Bake_filter_class; the defaults are lanczos with 3 lobes for color and normal, box for data.
class Bake_mip_settings
{
public:
    std::array<Bake_mip_choice, 3> choices{
        Bake_mip_choice{.filter = erhe::graphics::Mip_filter::lanczos},
        Bake_mip_choice{.filter = erhe::graphics::Mip_filter::lanczos},
        Bake_mip_choice{.filter = erhe::graphics::Mip_filter::box}
    };
};

[[nodiscard]] auto get_bake_mip_choice(const Bake_mip_settings& settings, Bake_slot slot) -> const Bake_mip_choice&;
// The choice of default settings, for a caller that has none.
[[nodiscard]] auto get_default_bake_mip_choice(Bake_slot slot) -> Bake_mip_choice;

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

// The format of the bake a slot samples: an sRGB format for the color slots,
// whose graph values are sRGB-encoded, else UNORM (doc/editor/texture_graph.md "Color encoding").
[[nodiscard]] auto get_bake_format(Bake_slot slot) -> erhe::dataformat::Format;

// Decision D2 of doc/plans/mango_texture_compression.md; the only place that names block formats.
[[nodiscard]] auto get_bake_slot_policy(Bake_slot slot, Block_family family) -> Bake_slot_policy;

// Whether the device samples (with filtering) every format of the policy in family.
[[nodiscard]] auto samples_block_family(const erhe::graphics::Device& device, Block_family family) -> bool;

[[nodiscard]] auto get_sampled_block_families(const erhe::graphics::Device& device) -> Sampled_block_families;

// The family whose policy names format; nullopt for a format that is not block-compressed.
[[nodiscard]] auto get_format_block_family(erhe::dataformat::Format format) -> std::optional<Block_family>;

// The material settings that read a compressed slot in the policy's layout.
void apply_compressed_layout(erhe::primitive::Material& material, Bake_slot slot);
void apply_compressed_layout(erhe::primitive::Material_values& values, Bake_slot slot);

// The texture properties of a bake encoded in the policy of slot and family.
[[nodiscard]] auto get_bake_texture_properties(Bake_slot slot, Block_family family) -> erhe::graphics::Texture_properties;

// The level filtering of a slot's bake: the filter, lobes and kaiser alpha of mip; the content
// and the wrap edges follow the slot, since the bakes tile (doc/editor/graph_texture.md "Compressed bakes").
[[nodiscard]] auto get_bake_mip_filtering(Bake_slot slot, const Bake_mip_choice& mip) -> erhe::graphics::Mip_filtering;

// The sampler of a bound bake: trilinear over its mip chain with the device's maximum anisotropy.
[[nodiscard]] auto get_bake_sampler_state(const erhe::graphics::Device& device) -> erhe::primitive::Material_sampler_state;

// A bake's level 0 in its slot's policy layout: the encoders' input.
class Bake_layout_pixels
{
public:
    Bake_slot_policy              policy;
    Block_family                  family       {Block_family::bc};
    erhe::graphics::Mip_filtering mip_filtering{};
    int                           width        {0};
    int                           height       {0};
    std::vector<std::uint8_t>     pixels; // RGBA8; sRGB codes for an sRGB policy format
    // The roughness widening of a use with a variance; no pixels: none.
    std::vector<std::uint8_t>     normal_pixels; // level 0 of the normal bake, RGBA8 of the same size
    float                         normal_scale     {1.0f};
    float                         variance_strength{1.0f};
    std::string                   variance_refusal; // why the normal bake of the use widens nothing
};

// bake_pixels: RGBA8 UNORM level 0 (Texture_renderer::read_level_0()). False with a reason in
// out_error for a normal bake that does not hold three-channel unit vectors, which the slot's
// level filtering needs (doc/editor/graph_texture.md "Compressed bakes").
// variance_normal_pixels: level 0 of use.variance's normal bake, empty without a variance; one that
// is no unit vector bake leaves the roughness as it is, with the reason in out.variance_refusal.
[[nodiscard]] auto make_bake_layout_pixels(
    std::span<const std::uint8_t>                     bake_pixels,
    int                                               width,
    int                                               height,
    const Bake_use&                                   use,
    Block_family                                      family,
    std::span<const std::uint8_t>                     variance_normal_pixels,
    Bake_layout_pixels&                               out,
    std::string&                                      out_error
) -> bool;

// A new serial per bake a node renders (main thread); 0 is no bake.
[[nodiscard]] auto next_bake_serial() -> std::uint64_t;

class Bake_layout_hash
{
public:
    erhe::hash::Content_hash hash; // of Bake_layout_pixels::pixels, and of the widening inputs where it has them
};

[[nodiscard]] auto make_bake_layout_hash(const Bake_layout_pixels& layout) -> Bake_layout_hash;

// The layout hashes of a node's bakes, so an unchanged bake is keyed without a read back.
class Bake_layout_hash_cache
{
public:
    [[nodiscard]] auto find(
        std::uint64_t   bake_serial,
        const void*     bake, // Bake_source::get_identity()
        const Bake_use& use,
        Block_family    family
    ) const -> std::optional<Bake_layout_hash>;
    // Drops the entries of other bake serials.
    void store(
        std::uint64_t           bake_serial,
        const void*             bake,
        const Bake_use&         use,
        Block_family            family,
        const Bake_layout_hash& value
    );

private:
    // What a variance adds to the layout hash; holds no bake, so a released one leaves the GPU.
    class Variance
    {
    public:
        [[nodiscard]] auto operator==(const Variance& other) const -> bool = default;

        const void* normal{nullptr}; // Bake_source::get_identity()
        float       normal_scale{1.0f};
        float       strength    {1.0f};
    };
    [[nodiscard]] static auto get_variance(const Bake_use& use) -> std::optional<Variance>;

    class Entry
    {
    public:
        std::uint64_t                                   bake_serial{0};
        const void*                                     bake{nullptr};
        Bake_slot                                       slot{Bake_slot::base_color};
        Block_family                                    family{Block_family::bc};
        std::array<erhe::primitive::Texture_channel, 2> channels{};
        std::optional<Variance>                         variance;
        Bake_layout_hash                                value;
    };
    std::vector<Entry> m_entries;
};

// Bumped when encode_bake() writes other bytes for the same input (mip filter, encoder settings).
inline constexpr std::uint32_t c_bake_encode_recipe_version = 5;

// True where encode_bake() can encode format: every block format of the slot policy has a CPU encoder.
[[nodiscard]] auto can_encode_bake(erhe::dataformat::Format format) -> bool;

// The full mip chain in the policy format, resampled on the CPU with layout.mip_filtering
// (reduce_rgba8_image()), largest first; false where can_encode_bake() is, or where a level
// fails on every encoder. block_compressor is the GPU encoder, which encoder gpu tries first; null without one.
// out_encoder is what ran.
[[nodiscard]] auto encode_bake(
    const Bake_layout_pixels&         layout,
    Graph_bake_encoder                encoder,
    erhe::graphics::Block_compressor* block_compressor,
    std::vector<std::uint8_t>&        out_blocks,
    int&                              out_level_count,
    erhe::graphics::Block_encoder&    out_encoder,
    std::string&                      out_error
) -> bool;

// One material's local values of the settings apply_compressed_layout() writes for the
// slots captured, put back by restore(); a setting is captured once, before its first change.
class Material_layout_snapshot
{
public:
    void capture(const std::shared_ptr<erhe::primitive::Material>& material, Bake_slot slot);
    void restore();
    // The settings of slot alone; the others stay captured.
    void restore(Bake_slot slot);
    // Writes the captured settings into values (a setting not set locally as its default) when material is the captured one.
    void apply_captured(const erhe::primitive::Material& material, erhe::primitive::Material_values& values) const;
    [[nodiscard]] auto get_material() const -> std::shared_ptr<erhe::primitive::Material>;

private:
    std::weak_ptr<erhe::primitive::Material>                        m_material;
    std::array<std::optional<erhe::property::Property_value>, 4>   m_values;
    std::array<bool, 4>                                             m_captured{};
};

// The stored blocks of source encoded for use; false when there are none.
using Stored_blocks_lookup = std::function<bool(const erhe::graphics::Texture& source, const Bake_use& use, Graph_bake_image& out)>;

class Compressed_bake
{
public:
    Bake_slot                slot  {Bake_slot::base_color};
    erhe::dataformat::Format format{erhe::dataformat::Format::format_undefined};
    std::string              texture_name;
};

// A slot make_bake_layout_pixels() refused: it keeps sampling the uncompressed bake.
class Refused_bake
{
public:
    Bake_slot   slot{Bake_slot::base_color};
    std::string texture_name;
    std::string reason;
};

class Bake_compression_report
{
public:
    std::string                  error;
    bool                         bake_pending{false}; // refused until the graph's pending bake has run
    Block_family                 family{Block_family::bc};
    std::vector<Compressed_bake> compressed;
    std::vector<Refused_bake>    refused;
    std::size_t                  pending_count{0}; // slots whose blocks come later; their node keeps its uncompressed bakes
};

class Bake_refusal
{
public:
    std::uint64_t bake_serial{0};
    Bake_slot     slot{Bake_slot::base_color};
    std::string   reason;
};

// The slots of a node's bakes compression refused, by bake serial: the node shows them and one bake reports once.
class Bake_refusal_cache
{
public:
    // The reason slot was refused for bake_serial, or nullptr.
    [[nodiscard]] auto find(std::uint64_t bake_serial, Bake_slot slot) const -> const std::string*;
    // Drops the entries of other bake serials.
    void store(std::uint64_t bake_serial, Bake_slot slot, std::string&& reason);
    [[nodiscard]] auto get_refusals() const -> std::span<const Bake_refusal>;

private:
    std::vector<Bake_refusal> m_refusals;
};

// What a slot without stored blocks does.
enum class Missing_blocks : unsigned int {
    encode = 0,    // queues an encode job
    wait_for_store // the graph's bakes are being stored, with their blocks
};

enum class Slot_blocks_state : unsigned int {
    none = 0, // the slot stays uncompressed
    pending,  // an encode or a store makes them
    ready
};

// The blocks of one slot's bake, encoded by a job or stored.
class Slot_blocks
{
public:
    Slot_blocks_state                       state {Slot_blocks_state::none};
    Bake_slot                               slot  {Bake_slot::base_color};
    bool                                    stored{false};
    std::string                             name;
    std::shared_ptr<const Graph_bake_image> image; // while ready
};

// Finds the blocks of a graph's bakes for one compress request (doc/editor/graph_texture.md "Encode jobs"). Per node:
// find_blocks() of each slot, then make_texture() of each unless one is pending, since a node's slots change together.
class Bake_compressor
{
public:
    Bake_compressor(
        Texture_renderer&                     renderer,
        Bake_encode_jobs&                     jobs,
        const std::shared_ptr<Graph_texture>& graph_texture,
        Block_family                          family,
        Missing_blocks                        missing_blocks,
        Bake_compression_report&              report,
        Stored_blocks_lookup&&                stored_blocks
    );

    // Takes the blocks of a finished job, else stored_blocks; else reads source back (and the normal bake of use.variance),
    // puts the channels of use into its slot's layout and queues a job. Logs why the slot stays uncompressed.
    // refusals: the node's, with the serial of the bake; a slot refused for it is skipped and reported again.
    [[nodiscard]] auto find_blocks(
        const erhe::graphics::Texture& source,
        const Bake_use&                use,
        const std::string&             name,
        Bake_refusal_cache&            refusals,
        std::uint64_t                  bake_serial
    ) -> Slot_blocks;
    // Uploads and reports ready blocks; nullptr for others.
    [[nodiscard]] auto make_texture(const Slot_blocks& blocks) -> std::shared_ptr<erhe::graphics::Texture>;
    // Reports a bake that is compressed already.
    void note_compressed(Bake_slot slot, const erhe::graphics::Texture& texture);

    // After each node: its jobs are still needed when a slot of it is pending.
    void end_node();
    // The jobs (make_bake_encode_key()) the nodes still need.
    [[nodiscard]] auto get_needed_jobs() const -> std::span<const erhe::asset_store::Key>;

private:
    class Read_pixels
    {
    public:
        const void*               bake{nullptr}; // whose pixels these are, null for none
        std::vector<std::uint8_t> pixels;
    };
    [[nodiscard]] auto read_source  (const erhe::graphics::Texture& source) -> bool;
    [[nodiscard]] auto read_variance(const Bake_source& normal) -> bool;
    [[nodiscard]] auto make_pending (Slot_blocks&& blocks) -> Slot_blocks;

    Texture_renderer&                   m_renderer;
    Bake_encode_jobs&                   m_jobs;
    std::shared_ptr<Graph_texture>      m_graph_texture;
    Block_family                        m_family;
    Missing_blocks                      m_missing_blocks;
    Bake_compression_report&            m_report;
    Stored_blocks_lookup                m_stored_blocks;
    Read_pixels                         m_source;
    Read_pixels                         m_variance; // the normal bake of a use with a variance
    std::size_t                         m_node_pending_count{0};
    std::vector<erhe::asset_store::Key> m_node_jobs;
    std::vector<erhe::asset_store::Key> m_needed_jobs;
};

} // namespace editor
