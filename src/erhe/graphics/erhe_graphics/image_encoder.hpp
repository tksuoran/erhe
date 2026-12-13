#pragma once

#include "erhe_graphics/image_loader.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace erhe::graphics {

class Block_compressor;

// Target of a load-time texture reduction (doc/plans/memory_budget.md).
enum class Block_encode_format : unsigned int {
    none = 0, // keep RGBA8
    bc7,
    astc_4x4,
    bc5, // R and G
    bc4  // R
};

// The resampling filter of the levels (doc/erhe/graphics.md "Image reduction").
enum class Mip_filter : unsigned int {
    box = 0, // 2x2 average on even sizes; no ringing, for masks and packed data
    lanczos, // LANCIR sinc windowed by sinc over lobes: the sharpest levels, slight ringing (clamped to [0, 1])
    kaiser,  // sinc windowed by a Kaiser window of kaiser_alpha over lobes: lanczos with a softer window
    mitchell // Mitchell-Netravali B = C = 1/3, support 2: the least ringing of the sinc filters, softer levels
};

// How the filter reads past an edge, per axis: wrap for a tiling texture.
enum class Mip_edge : unsigned int {
    clamp = 0,
    wrap,
    mirror
};

// What the channels of an image mean (doc/erhe/graphics.md "Image content").
enum class Mip_content : unsigned int {
    color = 0,       // independent channels
    unit_vector_xyz, // a unit vector, 0.5 is 0: every level normalized, X Y Z in R G B
    unit_vector_xy   // the same vector written X in R, Y in G, B zero, A one; Z >= 0
};

class Mip_filtering
{
public:
    Mip_content content{Mip_content::color}; // a unit vector mode needs srgb false
    Mip_filter  filter {Mip_filter::box};
    Mip_edge    edge_u {Mip_edge::clamp};
    Mip_edge    edge_v {Mip_edge::clamp};
    float       lobes       {3.0f}; // half the width of lanczos and kaiser, clamped to [2, 4]
    float       kaiser_alpha{4.0f}; // kaiser only, clamped to [0, 16]: higher is softer
};

// Widens one channel by the spread of unit vectors (doc/erhe/graphics.md "Normal variance into roughness").
class Mip_roughness_widening
{
public:
    std::span<const std::uint8_t> unit_vectors;          // RGBA8 level 0 of the image's size, biased XYZ; empty for none
    float                         vector_xy_scale {1.0f};
    int                           channel         {1};   // of the image
    float                         roughness_factor{1.0f};
    float                         strength        {1.0f};
};

// The astc-encoder config of the CPU ASTC levels (doc/plans/metal_block_compression.md "ASTC dual plane on the CPU").
enum class Cpu_astc_effort : unsigned int {
    fast = 0,         // preset fastest
    medium,           // preset medium
    medium_dual_plane // preset medium searching dual plane blocks always; for two channel images (R and G)
};

class Image_reduction
{
public:
    Block_encode_format    encode_format    {Block_encode_format::none};
    Cpu_astc_effort        cpu_astc_effort  {Cpu_astc_effort::fast}; // astc_4x4 levels the CPU encodes
    int                    downscale_levels {0}; // halvings of the source before anything else
    int                    max_level_count  {0}; // encoded levels at most; 0 for the full chain
    Mip_filtering          mip_filtering    {};
    Mip_roughness_widening roughness_widening{}; // levels below 0 only, so no change to is_identity()
};

[[nodiscard]] auto is_identity(const Image_reduction& reduction) -> bool;

// Which encoder wrote the levels of a reduced image.
enum class Block_encoder : unsigned int {
    none = 0, // no level is encoded
    cpu,
    gpu,
    gpu_then_cpu // a GPU encode failed mid chain
};

[[nodiscard]] auto c_str(Block_encoder encoder) -> const char*;

// The full mip chain of the downscaled size, in the encoded or source format.
[[nodiscard]] auto get_reduced_byte_count(const Image_info& source_info, const Image_reduction& reduction) -> std::size_t;

// False unless source_info is a single-level RGBA8 image (doc/plans/memory_budget.md step 6).
// block_compressor: encodes the levels on the GPU where it can (doc/erhe/graphics.md "Image reduction").
[[nodiscard]] auto reduce_rgba8_image(
    const Image_info&             source_info,
    std::span<const std::uint8_t> source_pixels,
    const Image_reduction&        reduction,
    Image_info&                   out_info,
    std::vector<std::uint8_t>&    out_pixels,
    Block_compressor*             block_compressor = nullptr,
    Block_encoder*                out_encoder      = nullptr // of the levels, on success
) -> bool;

// The levels of an RGBA8 image, largest first, level 0 copied: each level resampled
// from the one above in float, RGB in linear light when srgb (alpha is linear).
// level_count 0 is the full chain.
void make_rgba8_mip_chain(
    std::span<const std::uint8_t>           level_0,
    int                                     width,
    int                                     height,
    bool                                    srgb,
    const Mip_filtering&                    filtering,
    int                                     level_count,
    std::vector<std::vector<std::uint8_t>>& out_levels,
    const Mip_roughness_widening&           widening = {}
);

} // namespace erhe::graphics
