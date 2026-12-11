#pragma once

#include "erhe_graphics/device.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/shader_resource.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace erhe::graphics {
    class Sampler;
    class Texture;
    class Texture_heap;
}
namespace erhe::primitive {
    class Material;
}

namespace erhe::scene_renderer {

class Program_interface;
class Shader_resources;

class Material_struct
{
public:
    std::size_t roughness;                  // vec2
    std::size_t metallic;                   // float
    std::size_t reflectance;                // float

    std::size_t base_color;                 // vec4
    std::size_t emissive;                   // vec4

    std::size_t base_color_texture;         // uvec2
    std::size_t metallic_roughness_texture; // uvec2

    std::size_t normal_texture;             // uvec2
    std::size_t occlusion_texture;          // uvec2

    std::size_t emissive_texture;           // uvec2
    std::size_t opacity;                    // float
    std::size_t normal_texture_scale;       // float
    std::size_t alpha_cutoff;               // float

    std::size_t base_color_rotation_scale;         // uvec4
    std::size_t metallic_roughness_rotation_scale; // uvec4
    std::size_t normal_rotation_scale;             // uvec4
    std::size_t occlusion_rotation_scale;          // uvec4
    std::size_t emissive_rotation_scale;           // uvec4

    std::size_t base_color_offset;                 // uvec2
    std::size_t metallic_roughness_offset;         // uvec2

    std::size_t normal_offset;                     // uvec2
    std::size_t occlusion_offset;                  // uvec2

    std::size_t emissive_offset;                   // uvec2
    std::size_t occlusion_texture_strength;        // float

    std::size_t ior;                               // float
    std::size_t transmission;                      // float
    // Bxdf_model as uint, for shaders that select the BxDF at runtime (the
    // ray tracer); the raster path keeps its compile-time variant axis.
    std::size_t bxdf_model;                        // uint
    std::size_t occlusion_direct_strength;         // float

    // The normal texture decode (`texel * scale + bias`). Two vec4s, both
    // vec4-aligned, keeping the struct size a multiple of 16 bytes.
    std::size_t normal_texture_decode_scale;       // vec4
    std::size_t normal_texture_decode_bias;        // vec4

    // Which channel of the slot's texture each scalar input reads, as the
    // component index the shader indexes the sampled vec4 with:
    // (metallic, roughness, occlusion, opacity). One uvec4, vec4-aligned,
    // so the struct size stays a multiple of 16 bytes.
    std::size_t texture_channels;                  // uvec4

    // Where the base color and the fragment alpha come from
    // (erhe::primitive::Material_input_source, as its enumerator value):
    // (base_color, opacity).
    std::size_t input_sources;                     // uvec2

    // Detail blend (doc/plans/detail_blend_weight_design.md BD2): the weight
    // and height channels as component indices, which complete the 16 bytes
    // of input_sources; the height slot's transform; (height influence,
    // transition width, noise amount, noise scale); the height slot's handle
    // and offset. The struct size rounds up to a multiple of 16 bytes.
    std::size_t detail_blend_channels;             // uvec2
    std::size_t detail_blend_rotation_scale;       // vec4
    std::size_t detail_blend_parameters;           // vec4
    std::size_t detail_blend_texture;              // uvec2
    std::size_t detail_blend_offset;               // vec2

    // The leaf BxDF (doc/plans/leaf_material.md): the back face's
    // reflectance, which completes the 16 bytes of detail_blend_offset;
    // (back base color, back roughness); (diffuse transmission color,
    // diffuse transmission).
    std::size_t back_reflectance;                  // float
    // The macro variation's strength (erhe::primitive::Macro_variation), in the padding after back_reflectance.
    std::size_t macro_strength;                    // float
    std::size_t back_base_color_roughness;         // vec4
    std::size_t diffuse_transmission;              // vec4
    std::size_t thickness;                         // float
    // Metres per texcoord 0 unit of the terrain_uv texgen mode; in the padding after thickness.
    std::size_t terrain_uv_scale;                  // float
    // A layered material's wet roughness and wet darkening (erhe::primitive::Layer_wetness), in the padding after
    // terrain_uv_scale.
    std::size_t wet_roughness;                     // float
    std::size_t wet_darkening;                     // float

    // The record indices of the layer materials 0 .. 3 and 4 .. 7 in the same buffer, 0xffffffff for an empty
    // entry (doc/erhe/scene_renderer.md "Material records"); the first starts at the 16-byte boundary after
    // wet_darkening.
    std::size_t layer_materials_low;               // uvec4
    std::size_t layer_materials_high;              // uvec4
    // The macro variation's (color, scale in metres) of its two noise scales.
    std::size_t macro_color_scale_0;               // vec4
    std::size_t macro_color_scale_1;               // vec4
};

// The texture half of one material record, resolved: the exact texture and
// sampler the heap allocation is made from, and the packed rotation / scale /
// offset the record carries.
class Material_texture_record_inputs
{
public:
    const erhe::graphics::Texture* texture          {nullptr};
    const erhe::graphics::Sampler* sampler          {nullptr};
    float                          rotation_scale[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float                          offset        [2]{0.0f, 0.0f};
};

// Everything one material record is written from, and nothing else.
//
// The record writer reads this struct and only this struct. A field that
// dirties the buffer is a field that appears here; a material field that does
// not - the shader-variant axes (blending mode, double_sided, normalmap
// encoding, the texgen modes, use_aniso_control) - reaches the shader by
// another route and is the draw list's identity hash to notice. Which of the
// two a change belongs to is decided by that split; that a change happened at
// all is what erhe::primitive::Material's change serial reports.
class Material_record_inputs
{
public:
    glm::vec2 roughness                 {0.0f, 0.0f};
    float     metallic                  {0.0f};
    float     reflectance               {0.0f};
    glm::vec3 base_color                {0.0f, 0.0f, 0.0f};
    float     opacity                   {0.0f};
    glm::vec3 emissive                  {0.0f, 0.0f, 0.0f};
    float     normal_texture_scale      {0.0f};
    float     alpha_cutoff              {0.0f};
    float     occlusion_texture_strength{0.0f};
    float     ior                       {0.0f};
    float     transmission              {0.0f};
    uint32_t  bxdf_model                {0};
    float     occlusion_direct_strength {0.0f};
    glm::vec4 normal_texture_decode_scale{0.0f, 0.0f, 0.0f, 0.0f};
    glm::vec4 normal_texture_decode_bias {0.0f, 0.0f, 0.0f, 0.0f};
    glm::uvec4 texture_channels          {0u, 0u, 0u, 0u};
    glm::uvec2 input_sources             {0u, 0u};
    glm::uvec2 detail_blend_channels     {0u, 0u};
    // (height influence, transition width, noise amount, noise scale)
    glm::vec4  detail_blend_parameters   {0.0f, 0.0f, 0.0f, 0.0f};
    float      back_reflectance          {0.0f};
    float      macro_strength            {0.0f};
    // (back base color, back roughness)
    glm::vec4  back_base_color_roughness {0.0f, 0.0f, 0.0f, 0.0f};
    // (diffuse transmission color, diffuse transmission)
    glm::vec4  diffuse_transmission      {0.0f, 0.0f, 0.0f, 0.0f};
    float      thickness                 {0.0f};
    float      terrain_uv_scale          {1.0f};
    float      wet_roughness             {0.0f};
    float      wet_darkening             {0.0f};
    // The layer materials' slots in the set the record is written for; not gathered from the material.
    glm::uvec4 layer_materials_low       {0xffffffffu};
    glm::uvec4 layer_materials_high      {0xffffffffu};
    glm::vec4  macro_color_scale_0       {1.0f, 1.0f, 1.0f, 1.0f};
    glm::vec4  macro_color_scale_1       {1.0f, 1.0f, 1.0f, 1.0f};

    Material_texture_record_inputs base_color_texture        {};
    Material_texture_record_inputs metallic_roughness_texture{};
    Material_texture_record_inputs normal_texture            {};
    Material_texture_record_inputs occlusion_texture         {};
    Material_texture_record_inputs emissive_texture          {};
    Material_texture_record_inputs detail_blend_texture      {};
};

// GPU samplers for the slot sampler states (erhe::primitive::
// Material_sampler_state): one Sampler per distinct state, created on
// first use and kept for the life of the cache, so a state always resolves
// to the same pointer (the texture heap keys its allocations by it).
class Material_sampler_cache
{
public:
    explicit Material_sampler_cache(erhe::graphics::Device& graphics_device);

    [[nodiscard]] auto get(const erhe::primitive::Material_sampler_state& state) -> const erhe::graphics::Sampler&;

private:
    erhe::graphics::Device& m_graphics_device;
    std::vector<std::pair<erhe::primitive::Material_sampler_state, std::unique_ptr<erhe::graphics::Sampler>>> m_samplers;
};

// Resolves a material to its record inputs. Texture references are resolved
// here, so a re-baked editor Graph_texture yields a different Texture pointer
// and therefore a different record; the slot sampler states resolve through
// the cache the same way.
[[nodiscard]] auto gather_material_record_inputs(
    const erhe::primitive::Material& material,
    Material_sampler_cache&          sampler_cache
) -> Material_record_inputs;

// The record inputs a primitive with no material of its own renders with:
// erhe::primitive::Material_values at its defaults - roughness 0.5,
// metallic 0, opaque, no textures - with UsdPreviewSurface's unbound
// diffuseColor 0.18 grey as the base color. This is what slot
// Material_set::default_material_slot_index carries, so an unbound mesh is
// lit like any other surface instead of reading a zeroed record (black) or
// whichever material happened to hold slot 0.
[[nodiscard]] auto get_default_material_record_inputs() -> Material_record_inputs;

// The same record with a white base color, for an unbound primitive whose
// source authored vertex colors: the shader multiplies the base color by the
// vertex color, so white makes the vertex color the albedo. This is what slot
// Material_set::vertex_colored_default_material_slot_index carries.
[[nodiscard]] auto get_vertex_colored_default_material_record_inputs() -> Material_record_inputs;

// Whether this device's material records store their float fields as 16-bit
// floats (Graphics_config::material_record_half; doc/erhe/scene_renderer.md
// "Material records"): the setting, gated on the device's 16-bit storage
// buffer access and shader float16. The shaders read every float field
// through a conversion, so both layouts compile from the same sources.
[[nodiscard]] auto use_half_material_records(const erhe::graphics::Device& graphics_device) -> bool;

class Material_interface
{
public:
    Material_interface(erhe::graphics::Device& graphics_device, int max_material_count);

    erhe::graphics::Shader_resource material_block;
    erhe::graphics::Shader_resource material_struct;
    Material_struct                 offsets;
    std::size_t                     max_material_count;
    // The float fields are 16-bit (use_half_material_records()).
    bool                            half_records;
};

// Writes material records. Owned by a Material_set, which owns the storage it
// writes into and the texture heap the handles come from; it is not a
// Ring_buffer_client, because the records persist across frames and are
// rewritten only when their inputs change.
class Material_buffer
{
public:
    Material_buffer(erhe::graphics::Device& graphics_device, Material_interface& material_interface);

    // Slot-table-driven record writer (doc/erhe/draw_list_material_set.md D2).
    // Writes one record per entry of slot_materials, in slot order, into
    // storage the caller owns; a null entry is a hole and is zero-filled. It
    // assigns no slot and writes nothing on the Material - the slot IS the
    // index into slot_materials, issued by the Material_set that owns this
    // buffer. slot_layers holds each record's layer material slots, as many
    // entries as slot_materials.
    void write_records(
        std::span<std::byte>                              gpu_data,
        erhe::graphics::Texture_heap&                     texture_heap,
        std::span<const erhe::primitive::Material* const> slot_materials,
        std::span<const std::array<uint32_t, 8>>          slot_layers
    );

    [[nodiscard]] auto get_record_byte_count() const -> std::size_t;

private:
    void write_record(
        std::span<std::byte>          gpu_data,
        std::size_t                   write_offset,
        const Material_record_inputs& inputs,
        erhe::graphics::Texture_heap& texture_heap
    );

    erhe::graphics::Device& m_graphics_device;
    Material_interface&     m_material_interface;

    Material_sampler_cache m_sampler_cache;
};

} // namespace erhe::scene_renderer
