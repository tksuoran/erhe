#pragma once

#include "erhe_item/item.hpp"
#include "erhe_item/typed.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/property_set.hpp"
// Complete types needed: Material is a Texture_reference_user (it registers
// with the reference a slot holds) and holds Texture_reference by shared_ptr.
#include "erhe_graphics/texture_reference.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace erhe::graphics {
    class Sampler_create_info;
}

namespace erhe::primitive {

// How a slot's texture is sampled: plain data, the values of the slot's
// sampler properties (section 4.1 of doc/erhe/property_system.md). The renderer
// resolves a GPU sampler from it (Material_sampler_cache); the defaults are
// those of erhe::graphics::Sampler_create_info, so a slot at its defaults
// samples as it did with no explicit sampler.
class Material_sampler_state
{
public:
    erhe::graphics::Sampler_address_mode wrap_u        {erhe::graphics::Sampler_address_mode::repeat};
    erhe::graphics::Sampler_address_mode wrap_v        {erhe::graphics::Sampler_address_mode::repeat};
    erhe::graphics::Filter               min_filter    {erhe::graphics::Filter::linear};
    erhe::graphics::Filter               mag_filter    {erhe::graphics::Filter::nearest};
    erhe::graphics::Sampler_mipmap_mode  mipmap_mode   {erhe::graphics::Sampler_mipmap_mode::linear};
    float                                max_anisotropy{1.0f};
    float                                lod_bias      {0.0f};

    [[nodiscard]] auto operator==(const Material_sampler_state&) const -> bool = default;
};

[[nodiscard]] auto to_sampler_create_info(const Material_sampler_state& state) -> erhe::graphics::Sampler_create_info;
[[nodiscard]] auto sampler_state_from    (const erhe::graphics::Sampler_create_info& create_info) -> Material_sampler_state;

class Material_texture_sampler
{
public:
    std::shared_ptr<erhe::graphics::Texture_reference> texture_reference{};
    Material_sampler_state                             sampler          {};
    Texgen_mode                                        texgen_mode      {Texgen_mode::uv0};
    float                                              rotation         {0.0f};
    glm::vec2                                          offset           {0.0f, 0.0f};
    glm::vec2                                          scale            {1.0f, 1.0f};
};

[[nodiscard]] auto operator==(const Material_texture_sampler& lhs, const Material_texture_sampler& rhs);
[[nodiscard]] auto operator!=(const Material_texture_sampler& lhs, const Material_texture_sampler& rhs);

class Material_texture_samplers
{
public:
    Material_texture_sampler base_color;
    Material_texture_sampler metallic_roughness;
    Material_texture_sampler normal;
    Material_texture_sampler occlusion;
    Material_texture_sampler emissive;
    // The detail blend height texture (doc/plans/detail_blend_weight.md B2.2).
    Material_texture_sampler detail_blend;
};

[[nodiscard]] auto operator==(const Material_texture_samplers& lhs, const Material_texture_samplers& rhs);
[[nodiscard]] auto operator!=(const Material_texture_samplers& lhs, const Material_texture_samplers& rhs);

// The material state whose storage is this struct: the texture slots.
// Every slot field is a mirror of a registered property of the Material
// (doc/erhe/property_system.md section 4.1): the texture_reference (D28), the
// texgen_mode, rotation, offset and scale, and the sampler state. Write
// them through the Material properties or set_data on a live material.
class Material_data
{
public:
    Material_texture_samplers texture_samplers{};
};

// Plain snapshot of every registered Material property, for code that reads
// or writes the whole set at once (renderer upload, glTF import / export,
// MCP edits). Material::get_values() / set_values() convert; the property
// store is the source of truth.
class Material_values
{
public:
    glm::vec3                 base_color                        {1.0f, 1.0f, 1.0f};
    float                     opacity                           {1.0f};
    glm::vec2                 roughness                         {0.5f, 0.5f};
    float                     metallic                          {0.0f};
    float                     reflectance                       {0.5f};
    glm::vec3                 emissive                          {0.0f, 0.0f, 0.0f};
    float                     ior                               {1.5f};
    float                     transmission                      {0.0f};
    float                     normal_texture_scale              {1.0f};
    // How a bound normal texture's texels become a tangent-space normal:
    // `texel * decode_scale + decode_bias`, the UsdUVTexture inputs:scale
    // and inputs:bias of the normal slot. The defaults are the
    // UsdPreviewSurface ones, which are also glTF's fixed mapping, so a
    // material at the defaults decodes as it always did. The scalar
    // normal_texture_scale above stays what glTF's normalTexture.scale is:
    // the bumpiness multiplier applied to the decoded X and Y.
    glm::vec4                 normal_texture_decode_scale       {2.0f, 2.0f, 2.0f, 2.0f};
    glm::vec4                 normal_texture_decode_bias        {-1.0f, -1.0f, -1.0f, -1.0f};
    // Storage encoding of the bound normal texture (handedness and, for
    // X+Y maps, the channel layout). Authorable in the Properties window;
    // a KTX2 normal-mode texture overrides the channel layout at shader
    // variant derivation (the flag travels on the texture), keeping the
    // authored handedness.
    Normalmap_encoding        normalmap_encoding                {Normalmap_encoding::right_handed_three_channel};
    float                     occlusion_texture_strength        {1.0f};
    // How much of the occlusion also darkens direct light (0: ambient only, as glTF; Godot's AO light affect).
    float                     occlusion_direct_strength         {0.0f};
    // Which channel of the bound texture each scalar input reads. The
    // defaults are glTF's fixed packing; a USD file names the channel in
    // the UsdPreviewSurface connection. metallic and roughness read the
    // metallic-roughness slot, occlusion the occlusion slot, and opacity
    // the base color slot (which is where erhe's alpha comes from).
    Texture_channel           metallic_channel                  {Texture_channel::b};
    Texture_channel           roughness_channel                 {Texture_channel::g};
    Texture_channel           occlusion_channel                 {Texture_channel::r};
    Texture_channel           opacity_channel                   {Texture_channel::a};
    // Where the base color and the fragment alpha come from: the material's
    // own value (the factor, the slot's texture and the mesh's vertex color
    // multiplied together) or the mesh's vertex color alone. A
    // `UsdPreviewSurface` input a `UsdPrimvarReader` of `displayColor` /
    // `displayOpacity` feeds is what names `vertex_color`.
    Material_input_source     base_color_source                 {Material_input_source::value};
    Material_input_source     opacity_source                    {Material_input_source::value};
    Bxdf_model                bxdf_model                        {Bxdf_model::isotropic_brdf};
    Material_blending_mode    blending_mode                     {Material_blending_mode::opaque};
    bool                      double_sided                      {false};
    // The leaf BxDF model (doc/plans/leaf_material.md): the back face's
    // reflective parameters (base_color, roughness.x and reflectance are the
    // front face's) and the diffuse transmission of
    // KHR_materials_diffuse_transmission.
    glm::vec3                 back_base_color                   {1.0f, 1.0f, 1.0f};
    float                     back_roughness                    {0.5f};
    float                     back_reflectance                  {0.5f};
    float                     diffuse_transmission              {0.0f};
    glm::vec3                 diffuse_transmission_color        {1.0f, 1.0f, 1.0f};
    // The leaf's thickness (0: a single-layer surface): transmitted light
    // enters through the far face, this far behind the visible one.
    float                     thickness                         {0.0f};
    float                     alpha_cutoff                      {0.5f};
    bool                      use_circular_brushed_metal        {false};
    // Texgen source for the in-shader circular brushed metal block
    // (T/B derivation and isotropy falloff). Defaults to uv1, matching the
    // default target of generate_mesh_facet_texture_coordinates().
    Texgen_mode               circular_brushed_metal_texgen_mode{Texgen_mode::uv1};
    bool                      use_aniso_control                 {false};
    // Detail blend (doc/plans/detail_blend_weight.md B1, B2): the switch, the
    // vertex color channel holding the weight, the height slot's channel and
    // the blend parameters.
    bool                      detail_blend                      {false};
    Texture_channel           detail_blend_weight_channel       {Texture_channel::r};
    Texture_channel           detail_blend_height_channel       {Texture_channel::r};
    float                     detail_blend_height_influence     {1.0f};
    float                     detail_blend_transition_width     {0.2f};
    float                     detail_blend_noise_amount         {0.0f};
    float                     detail_blend_noise_scale          {1.0f};
    Detail_blend_noise_space  detail_blend_noise_space          {Detail_blend_noise_space::node};
    // A layered material's layers meet in their order by the height of its own detail blend slot (doc/erhe/primitive.md
    // "Layer materials"); the transition width and height influence are detail_blend_transition_width and _height_influence.
    bool                      layer_height_blend                {false};
};

[[nodiscard]] auto operator==(const Material_values& lhs, const Material_values& rhs) -> bool;
[[nodiscard]] auto operator!=(const Material_values& lhs, const Material_values& rhs) -> bool;

class Material;

// The materials a layered material mixes by the mesh's layer weights (doc/erhe/primitive.md "Layer materials"); an
// empty entry is allowed.
static constexpr std::size_t max_layer_material_count = 8;
using Layer_materials = std::array<std::shared_ptr<Material>, max_layer_material_count>;

// Where a layered material's wetness comes from (doc/erhe/primitive.md "Layer materials").
enum class Layer_wetness_source : unsigned int
{
    none = 0,    // no wetness; the vertex color alpha is opacity as for any material
    vertex_alpha // the vertex color alpha is the wetness, the opacity ignores it
};

// The wetness of a layered material: roughness goes toward `roughness` (never up) and the base color loses the share
// `darkening`, both by the wetness. Each value is finite and in 0 .. 1.
class Layer_wetness
{
public:
    Layer_wetness_source source   {Layer_wetness_source::none};
    float                roughness{0.15f};
    float                darkening{0.4f};
};

[[nodiscard]] auto operator==(const Layer_wetness& lhs, const Layer_wetness& rhs) -> bool;
[[nodiscard]] auto operator!=(const Layer_wetness& lhs, const Layer_wetness& rhs) -> bool;

// Whether a material's base color is multiplied by the macro variation (doc/erhe/primitive.md "Macro variation").
enum class Macro_variation_mode : unsigned int
{
    off = 0,
    on
};

// Two colors driven by surface noise of the world position at two scales: colors linear 0 .. 1, scales in metres
// (finite, above 0), strength 0 .. 1.
class Macro_variation
{
public:
    Macro_variation_mode mode    {Macro_variation_mode::off};
    glm::vec3            color_0 {1.0f, 1.0f, 1.0f};
    glm::vec3            color_1 {1.0f, 1.0f, 1.0f};
    float                scale_0 {1.0f};
    float                scale_1 {1.0f};
    float                strength{1.0f};
};

[[nodiscard]] auto operator==(const Macro_variation& lhs, const Macro_variation& rhs) -> bool;
[[nodiscard]] auto operator!=(const Macro_variation& lhs, const Macro_variation& rhs) -> bool;

class Material_create_info
{
public:
    std::string     name  {};
    Material_values values{};
    Material_data   data  {};
};

class Material
    : public erhe::Item<erhe::Item_base, erhe::Typed, Material>
    , public erhe::graphics::Texture_reference_user
{
public:
    Material();
    explicit Material(const Material&);
    Material& operator=(const Material&);
    ~Material() noexcept override;

    // A full snapshot: every Material_values field that differs from the
    // property's default becomes a local value, a field equal to the default
    // clears it (see set_values).
    explicit Material(const Material_create_info& create_info);
    // No local values: the defaults, or a style (D25), supply every field.
    explicit Material(std::string_view name);

    // Implements Item_base
    static constexpr std::string_view static_type_name{"Material"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t { return erhe::Typed::get_static_type() | erhe::Item_type::material; }

    // Overrides erhe::Typed: the class fixes the token, which is USD
    // `UsdShadeMaterial`'s (doc/erhe/usd_compatibility.md, "Materials").
    [[nodiscard]] auto get_class_type_name() const -> std::string_view override { return "Material"; }

    // Registered properties (erhe::property, doc/erhe/property_system.md
    // section 4.1). The typed accessors below read and write these on the
    // item's property store.
    static const erhe::property::Property<glm::vec3>              base_color_property;
    static const erhe::property::Property<float>                  opacity_property;
    static const erhe::property::Property<glm::vec2>              roughness_property;
    static const erhe::property::Property<float>                  metallic_property;
    static const erhe::property::Property<float>                  reflectance_property;
    static const erhe::property::Property<glm::vec3>              emissive_property;
    static const erhe::property::Property<float>                  ior_property;
    static const erhe::property::Property<float>                  transmission_property;
    static const erhe::property::Property<float>                  normal_texture_scale_property;
    static const erhe::property::Property<glm::vec4>              normal_texture_decode_scale_property;
    static const erhe::property::Property<glm::vec4>              normal_texture_decode_bias_property;
    static const erhe::property::Property<Normalmap_encoding>     normalmap_encoding_property;
    static const erhe::property::Property<float>                  occlusion_texture_strength_property;
    static const erhe::property::Property<float>                  occlusion_direct_strength_property;
    static const erhe::property::Property<Texture_channel>        metallic_channel_property;
    static const erhe::property::Property<Texture_channel>        roughness_channel_property;
    static const erhe::property::Property<Texture_channel>        occlusion_channel_property;
    static const erhe::property::Property<Texture_channel>        opacity_channel_property;
    static const erhe::property::Property<Material_input_source>  base_color_source_property;
    static const erhe::property::Property<Material_input_source>  opacity_source_property;
    static const erhe::property::Property<Bxdf_model>             bxdf_model_property;
    static const erhe::property::Property<Material_blending_mode> blending_mode_property;
    static const erhe::property::Property<bool>                   double_sided_property;
    static const erhe::property::Property<glm::vec3>              back_base_color_property;
    static const erhe::property::Property<float>                  back_roughness_property;
    static const erhe::property::Property<float>                  back_reflectance_property;
    static const erhe::property::Property<float>                  diffuse_transmission_property;
    static const erhe::property::Property<glm::vec3>              diffuse_transmission_color_property;
    static const erhe::property::Property<float>                  thickness_property;
    static const erhe::property::Property<float>                  alpha_cutoff_property;
    static const erhe::property::Property<bool>                   use_circular_brushed_metal_property;
    static const erhe::property::Property<Texgen_mode>            circular_brushed_metal_texgen_mode_property;
    static const erhe::property::Property<bool>                   use_aniso_control_property;
    static const erhe::property::Property<bool>                     detail_blend_property;
    static const erhe::property::Property<Texture_channel>          detail_blend_weight_channel_property;
    static const erhe::property::Property<Texture_channel>          detail_blend_height_channel_property;
    static const erhe::property::Property<float>                    detail_blend_height_influence_property;
    static const erhe::property::Property<float>                    detail_blend_transition_width_property;
    static const erhe::property::Property<float>                    detail_blend_noise_amount_property;
    static const erhe::property::Property<float>                    detail_blend_noise_scale_property;
    static const erhe::property::Property<Detail_blend_noise_space> detail_blend_noise_space_property;
    static const erhe::property::Property<bool>                     layer_height_blend_property;
    // The texture slots (entry-store references that inherit, mirrored
    // into data.texture_samplers by on_property_changed): an
    // Object_reference whose pointee is a Texture_reference (a Texture, a
    // Graph_texture, a Rendergraph_node).
    static const erhe::property::Property<erhe::property::Object_reference> base_color_texture_property;
    static const erhe::property::Property<erhe::property::Object_reference> metallic_roughness_texture_property;
    static const erhe::property::Property<erhe::property::Object_reference> normal_texture_property;
    static const erhe::property::Property<erhe::property::Object_reference> occlusion_texture_property;
    static const erhe::property::Property<erhe::property::Object_reference> emissive_texture_property;
    static const erhe::property::Property<erhe::property::Object_reference> detail_blend_texture_property;
    // The slot transforms (member-backed over the same slots): the texgen
    // source and the UV rotation, offset and scale the shader applies.
    static const erhe::property::Property<Texgen_mode> base_color_texture_texgen_mode_property;
    static const erhe::property::Property<float>       base_color_texture_uv_rotation_property;
    static const erhe::property::Property<glm::vec2>   base_color_texture_uv_offset_property;
    static const erhe::property::Property<glm::vec2>   base_color_texture_uv_scale_property;
    static const erhe::property::Property<Texgen_mode> metallic_roughness_texture_texgen_mode_property;
    static const erhe::property::Property<float>       metallic_roughness_texture_uv_rotation_property;
    static const erhe::property::Property<glm::vec2>   metallic_roughness_texture_uv_offset_property;
    static const erhe::property::Property<glm::vec2>   metallic_roughness_texture_uv_scale_property;
    static const erhe::property::Property<Texgen_mode> normal_texture_texgen_mode_property;
    static const erhe::property::Property<float>       normal_texture_uv_rotation_property;
    static const erhe::property::Property<glm::vec2>   normal_texture_uv_offset_property;
    static const erhe::property::Property<glm::vec2>   normal_texture_uv_scale_property;
    static const erhe::property::Property<Texgen_mode> occlusion_texture_texgen_mode_property;
    static const erhe::property::Property<float>       occlusion_texture_uv_rotation_property;
    static const erhe::property::Property<glm::vec2>   occlusion_texture_uv_offset_property;
    static const erhe::property::Property<glm::vec2>   occlusion_texture_uv_scale_property;
    static const erhe::property::Property<Texgen_mode> emissive_texture_texgen_mode_property;
    static const erhe::property::Property<float>       emissive_texture_uv_rotation_property;
    static const erhe::property::Property<glm::vec2>   emissive_texture_uv_offset_property;
    static const erhe::property::Property<glm::vec2>   emissive_texture_uv_scale_property;
    static const erhe::property::Property<Texgen_mode> detail_blend_texture_texgen_mode_property;
    static const erhe::property::Property<float>       detail_blend_texture_uv_rotation_property;
    static const erhe::property::Property<glm::vec2>   detail_blend_texture_uv_offset_property;
    static const erhe::property::Property<glm::vec2>   detail_blend_texture_uv_scale_property;
    // The slot samplers (entry-store, inherit like the slot texture,
    // mirrored into the slot's Material_sampler_state): wrap, filters,
    // mipmap mode, anisotropy and the LOD bias.
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> base_color_texture_wrap_u_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> base_color_texture_wrap_v_property;
    static const erhe::property::Property<erhe::graphics::Filter>               base_color_texture_min_filter_property;
    static const erhe::property::Property<erhe::graphics::Filter>               base_color_texture_mag_filter_property;
    static const erhe::property::Property<erhe::graphics::Sampler_mipmap_mode>  base_color_texture_mipmap_mode_property;
    static const erhe::property::Property<float>                                base_color_texture_max_anisotropy_property;
    static const erhe::property::Property<float>                                base_color_texture_lod_bias_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> metallic_roughness_texture_wrap_u_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> metallic_roughness_texture_wrap_v_property;
    static const erhe::property::Property<erhe::graphics::Filter>               metallic_roughness_texture_min_filter_property;
    static const erhe::property::Property<erhe::graphics::Filter>               metallic_roughness_texture_mag_filter_property;
    static const erhe::property::Property<erhe::graphics::Sampler_mipmap_mode>  metallic_roughness_texture_mipmap_mode_property;
    static const erhe::property::Property<float>                                metallic_roughness_texture_max_anisotropy_property;
    static const erhe::property::Property<float>                                metallic_roughness_texture_lod_bias_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> normal_texture_wrap_u_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> normal_texture_wrap_v_property;
    static const erhe::property::Property<erhe::graphics::Filter>               normal_texture_min_filter_property;
    static const erhe::property::Property<erhe::graphics::Filter>               normal_texture_mag_filter_property;
    static const erhe::property::Property<erhe::graphics::Sampler_mipmap_mode>  normal_texture_mipmap_mode_property;
    static const erhe::property::Property<float>                                normal_texture_max_anisotropy_property;
    static const erhe::property::Property<float>                                normal_texture_lod_bias_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> occlusion_texture_wrap_u_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> occlusion_texture_wrap_v_property;
    static const erhe::property::Property<erhe::graphics::Filter>               occlusion_texture_min_filter_property;
    static const erhe::property::Property<erhe::graphics::Filter>               occlusion_texture_mag_filter_property;
    static const erhe::property::Property<erhe::graphics::Sampler_mipmap_mode>  occlusion_texture_mipmap_mode_property;
    static const erhe::property::Property<float>                                occlusion_texture_max_anisotropy_property;
    static const erhe::property::Property<float>                                occlusion_texture_lod_bias_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> emissive_texture_wrap_u_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> emissive_texture_wrap_v_property;
    static const erhe::property::Property<erhe::graphics::Filter>               emissive_texture_min_filter_property;
    static const erhe::property::Property<erhe::graphics::Filter>               emissive_texture_mag_filter_property;
    static const erhe::property::Property<erhe::graphics::Sampler_mipmap_mode>  emissive_texture_mipmap_mode_property;
    static const erhe::property::Property<float>                                emissive_texture_max_anisotropy_property;
    static const erhe::property::Property<float>                                emissive_texture_lod_bias_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> detail_blend_texture_wrap_u_property;
    static const erhe::property::Property<erhe::graphics::Sampler_address_mode> detail_blend_texture_wrap_v_property;
    static const erhe::property::Property<erhe::graphics::Filter>               detail_blend_texture_min_filter_property;
    static const erhe::property::Property<erhe::graphics::Filter>               detail_blend_texture_mag_filter_property;
    static const erhe::property::Property<erhe::graphics::Sampler_mipmap_mode>  detail_blend_texture_mipmap_mode_property;
    static const erhe::property::Property<float>                                detail_blend_texture_max_anisotropy_property;
    static const erhe::property::Property<float>                                detail_blend_texture_lod_bias_property;
    // The sampler state of one of this material's own slots, written through
    // the slot's seven sampler properties in one change batch (a field at its
    // default clears the local value, as set_data does).
    void set_slot_sampler(const Material_texture_sampler& slot, const Material_sampler_state& state);
    // The UV transform of one of this material's own slots, written through
    // the slot's rotation, offset and scale properties in one change batch
    // (a field at its default clears the local value, as set_data does).
    void set_slot_uv_transform(const Material_texture_sampler& slot, float rotation, const glm::vec2& offset, const glm::vec2& scale);
    // The texgen source of one of this material's own slots, written through
    // the slot's texgen mode property (uv0, the default, clears it).
    void set_slot_texgen_mode(const Material_texture_sampler& slot, Texgen_mode texgen_mode);

    [[nodiscard]] auto get_base_color                        () const -> glm::vec3              { return get_value(base_color_property); }
    [[nodiscard]] auto get_opacity                           () const -> float                  { return get_value(opacity_property); }
    [[nodiscard]] auto get_roughness                         () const -> glm::vec2              { return get_value(roughness_property); }
    [[nodiscard]] auto get_metallic                          () const -> float                  { return get_value(metallic_property); }
    [[nodiscard]] auto get_reflectance                       () const -> float                  { return get_value(reflectance_property); }
    [[nodiscard]] auto get_emissive                          () const -> glm::vec3              { return get_value(emissive_property); }
    [[nodiscard]] auto get_ior                               () const -> float                  { return get_value(ior_property); }
    [[nodiscard]] auto get_transmission                      () const -> float                  { return get_value(transmission_property); }
    [[nodiscard]] auto get_normal_texture_scale              () const -> float                  { return get_value(normal_texture_scale_property); }
    [[nodiscard]] auto get_normal_texture_decode_scale       () const -> glm::vec4              { return get_value(normal_texture_decode_scale_property); }
    [[nodiscard]] auto get_normal_texture_decode_bias        () const -> glm::vec4              { return get_value(normal_texture_decode_bias_property); }
    [[nodiscard]] auto get_normalmap_encoding                () const -> Normalmap_encoding     { return get_value(normalmap_encoding_property); }
    [[nodiscard]] auto get_occlusion_texture_strength        () const -> float                  { return get_value(occlusion_texture_strength_property); }
    [[nodiscard]] auto get_occlusion_direct_strength         () const -> float                  { return get_value(occlusion_direct_strength_property); }
    [[nodiscard]] auto get_metallic_channel                  () const -> Texture_channel        { return get_value(metallic_channel_property); }
    [[nodiscard]] auto get_roughness_channel                 () const -> Texture_channel        { return get_value(roughness_channel_property); }
    [[nodiscard]] auto get_occlusion_channel                 () const -> Texture_channel        { return get_value(occlusion_channel_property); }
    [[nodiscard]] auto get_opacity_channel                   () const -> Texture_channel        { return get_value(opacity_channel_property); }
    [[nodiscard]] auto get_base_color_source                 () const -> Material_input_source  { return get_value(base_color_source_property); }
    [[nodiscard]] auto get_opacity_source                    () const -> Material_input_source  { return get_value(opacity_source_property); }
    [[nodiscard]] auto get_bxdf_model                        () const -> Bxdf_model             { return get_value(bxdf_model_property); }
    [[nodiscard]] auto get_blending_mode                     () const -> Material_blending_mode { return get_value(blending_mode_property); }
    [[nodiscard]] auto get_double_sided                      () const -> bool                   { return get_value(double_sided_property); }
    [[nodiscard]] auto get_back_base_color                   () const -> glm::vec3              { return get_value(back_base_color_property); }
    [[nodiscard]] auto get_back_roughness                    () const -> float                  { return get_value(back_roughness_property); }
    [[nodiscard]] auto get_back_reflectance                  () const -> float                  { return get_value(back_reflectance_property); }
    [[nodiscard]] auto get_diffuse_transmission              () const -> float                  { return get_value(diffuse_transmission_property); }
    [[nodiscard]] auto get_diffuse_transmission_color        () const -> glm::vec3              { return get_value(diffuse_transmission_color_property); }
    [[nodiscard]] auto get_thickness                         () const -> float                  { return get_value(thickness_property); }
    [[nodiscard]] auto get_alpha_cutoff                      () const -> float                  { return get_value(alpha_cutoff_property); }
    [[nodiscard]] auto get_use_circular_brushed_metal        () const -> bool                   { return get_value(use_circular_brushed_metal_property); }
    [[nodiscard]] auto get_circular_brushed_metal_texgen_mode() const -> Texgen_mode            { return get_value(circular_brushed_metal_texgen_mode_property); }
    [[nodiscard]] auto get_use_aniso_control                 () const -> bool                   { return get_value(use_aniso_control_property); }
    [[nodiscard]] auto get_detail_blend                      () const -> bool                     { return get_value(detail_blend_property); }
    [[nodiscard]] auto get_detail_blend_weight_channel       () const -> Texture_channel          { return get_value(detail_blend_weight_channel_property); }
    [[nodiscard]] auto get_detail_blend_height_channel       () const -> Texture_channel          { return get_value(detail_blend_height_channel_property); }
    [[nodiscard]] auto get_detail_blend_height_influence     () const -> float                    { return get_value(detail_blend_height_influence_property); }
    [[nodiscard]] auto get_detail_blend_transition_width     () const -> float                    { return get_value(detail_blend_transition_width_property); }
    [[nodiscard]] auto get_detail_blend_noise_amount         () const -> float                    { return get_value(detail_blend_noise_amount_property); }
    [[nodiscard]] auto get_detail_blend_noise_scale          () const -> float                    { return get_value(detail_blend_noise_scale_property); }
    [[nodiscard]] auto get_detail_blend_noise_space          () const -> Detail_blend_noise_space { return get_value(detail_blend_noise_space_property); }
    [[nodiscard]] auto get_layer_height_blend                () const -> bool                     { return get_value(layer_height_blend_property); }
    [[nodiscard]] auto get_base_color_texture                () const -> const std::shared_ptr<erhe::graphics::Texture_reference>& { return m_data.texture_samplers.base_color.texture_reference; }
    [[nodiscard]] auto get_metallic_roughness_texture        () const -> const std::shared_ptr<erhe::graphics::Texture_reference>& { return m_data.texture_samplers.metallic_roughness.texture_reference; }
    [[nodiscard]] auto get_normal_texture                    () const -> const std::shared_ptr<erhe::graphics::Texture_reference>& { return m_data.texture_samplers.normal.texture_reference; }
    [[nodiscard]] auto get_occlusion_texture                 () const -> const std::shared_ptr<erhe::graphics::Texture_reference>& { return m_data.texture_samplers.occlusion.texture_reference; }
    [[nodiscard]] auto get_emissive_texture                  () const -> const std::shared_ptr<erhe::graphics::Texture_reference>& { return m_data.texture_samplers.emissive.texture_reference; }
    [[nodiscard]] auto get_detail_blend_texture              () const -> const std::shared_ptr<erhe::graphics::Texture_reference>& { return m_data.texture_samplers.detail_blend.texture_reference; }

    void set_base_color                        (const glm::vec3& value)      { set_value(base_color_property, value); }
    void set_opacity                           (float value)                 { set_value(opacity_property, value); }
    void set_roughness                         (const glm::vec2& value)      { set_value(roughness_property, value); }
    void set_metallic                          (float value)                 { set_value(metallic_property, value); }
    void set_reflectance                       (float value)                 { set_value(reflectance_property, value); }
    void set_emissive                          (const glm::vec3& value)      { set_value(emissive_property, value); }
    void set_ior                               (float value)                 { set_value(ior_property, value); }
    void set_transmission                      (float value)                 { set_value(transmission_property, value); }
    void set_normal_texture_scale              (float value)                 { set_value(normal_texture_scale_property, value); }
    void set_normal_texture_decode_scale       (const glm::vec4& value)      { set_value(normal_texture_decode_scale_property, value); }
    void set_normal_texture_decode_bias        (const glm::vec4& value)      { set_value(normal_texture_decode_bias_property, value); }
    void set_normalmap_encoding                (Normalmap_encoding value)    { set_value(normalmap_encoding_property, value); }
    void set_occlusion_texture_strength        (float value)                 { set_value(occlusion_texture_strength_property, value); }
    void set_occlusion_direct_strength         (float value)                 { set_value(occlusion_direct_strength_property, value); }
    void set_bxdf_model                        (Bxdf_model value)            { set_value(bxdf_model_property, value); }
    void set_blending_mode                     (Material_blending_mode value){ set_value(blending_mode_property, value); }
    void set_double_sided                      (bool value)                  { set_value(double_sided_property, value); }
    void set_back_base_color                   (glm::vec3 value)             { set_value(back_base_color_property, value); }
    void set_back_roughness                    (float value)                 { set_value(back_roughness_property, value); }
    void set_back_reflectance                  (float value)                 { set_value(back_reflectance_property, value); }
    void set_diffuse_transmission              (float value)                 { set_value(diffuse_transmission_property, value); }
    void set_diffuse_transmission_color        (glm::vec3 value)             { set_value(diffuse_transmission_color_property, value); }
    void set_thickness                         (float value)                 { set_value(thickness_property, value); }
    void set_alpha_cutoff                      (float value)                 { set_value(alpha_cutoff_property, value); }
    void set_use_circular_brushed_metal        (bool value)                  { set_value(use_circular_brushed_metal_property, value); }
    void set_circular_brushed_metal_texgen_mode(Texgen_mode value)           { set_value(circular_brushed_metal_texgen_mode_property, value); }
    void set_use_aniso_control                 (bool value)                  { set_value(use_aniso_control_property, value); }
    void set_detail_blend                      (bool value)                     { set_value(detail_blend_property, value); }
    void set_detail_blend_weight_channel       (Texture_channel value)          { set_value(detail_blend_weight_channel_property, value); }
    void set_detail_blend_height_channel       (Texture_channel value)          { set_value(detail_blend_height_channel_property, value); }
    void set_detail_blend_height_influence     (float value)                    { set_value(detail_blend_height_influence_property, value); }
    void set_detail_blend_transition_width     (float value)                    { set_value(detail_blend_transition_width_property, value); }
    void set_detail_blend_noise_amount         (float value)                    { set_value(detail_blend_noise_amount_property, value); }
    void set_detail_blend_noise_scale          (float value)                    { set_value(detail_blend_noise_scale_property, value); }
    void set_detail_blend_noise_space          (Detail_blend_noise_space value) { set_value(detail_blend_noise_space_property, value); }
    void set_layer_height_blend                (bool value)                     { set_value(layer_height_blend_property, value); }
    void set_base_color_texture                (const std::shared_ptr<erhe::graphics::Texture_reference>& texture);
    void set_metallic_roughness_texture        (const std::shared_ptr<erhe::graphics::Texture_reference>& texture);
    void set_normal_texture                    (const std::shared_ptr<erhe::graphics::Texture_reference>& texture);
    void set_occlusion_texture                 (const std::shared_ptr<erhe::graphics::Texture_reference>& texture);
    void set_emissive_texture                  (const std::shared_ptr<erhe::graphics::Texture_reference>& texture);
    void set_detail_blend_texture              (const std::shared_ptr<erhe::graphics::Texture_reference>& texture);

    // Whole Material_data in: every slot field goes through its property
    // (one change batch; a field at its default clears the local value).
    // The way undo applies a Material_data snapshot.
    void set_data(const Material_data& new_data);
    // The texture of one of this material's own slots
    // (get_data().texture_samplers.*), for a caller holding the slot by
    // reference; a slot of another material is rejected with a logged error.
    void set_slot_texture(const Material_texture_sampler& slot, const std::shared_ptr<erhe::graphics::Texture_reference>& texture);
    // The property of one of this material's own slots; nullptr for a slot
    // of another material.
    [[nodiscard]] auto get_slot_texture_property(const Material_texture_sampler& slot) const -> const erhe::property::Property<erhe::property::Object_reference>*;

    // Whole-set snapshot in and out of the property store. set_values()
    // writes the fields that differ from the property's default as local
    // values in one change batch and clears the local value of the rest
    // (doc/erhe/property_system.md D32: a local value is an authored value).
    [[nodiscard]] auto get_values() const -> Material_values;
    // get_values() without the animated layer: what a save writes.
    [[nodiscard]] auto get_authored_values() const -> Material_values;
    void               set_values(const Material_values& values);

    // The Material_values fields as a property bag (D17), e.g. for
    // Property_set::diff() between two snapshots.
    [[nodiscard]] static auto to_property_set(const Material_values& values) -> erhe::property::Property_set;

    // The texture slots, read-only: the mirror on_property_changed keeps of
    // the slot properties. Every write goes through a Material member
    // function - the slot setters above, the slot texture setters, set_data,
    // or the slot properties themselves - so that every change to what a
    // material's GPU record and shader variant are built from advances the
    // change serial below.
    //
    // No GPU slot here. A material's slot is a property of the Material_set
    // that issued it (doc/erhe/draw_list_material_set.md D0), not of the
    // material: the same Material is normally at a different slot in every set
    // it belongs to, and a single mutable field here is what made "slot 7"
    // mean different materials in different passes.
    [[nodiscard]] auto get_data() const -> const Material_data& { return m_data; }

    // Advances on every change to a record input of this material: any
    // property of it (a local, style, reference, inherited or default change,
    // so the slot mirrors and the values alike) and a texture graph bake that
    // lands a new texture behind a slot's Texture_reference. A reader that
    // recorded a serial and finds the same one has nothing to re-derive.
    [[nodiscard]] auto get_change_serial() const -> uint64_t { return m_change_serial; }

    // The layer materials: runtime state, not a registered property (not serialized, not styled); a change advances
    // the change serial. No entry is this material.
    void               set_layer_materials(const Layer_materials& layer_materials);
    [[nodiscard]] auto get_layer_materials() const -> const Layer_materials&;
    // True when an entry is set.
    [[nodiscard]] auto has_layer_materials() const -> bool;

    // Metres per texcoord 0 unit of the terrain_uv texgen mode (doc/erhe/primitive.md "Texgen modes"): runtime
    // state like the layer materials, default 1; finite and above 0. A change advances the change serial.
    void               set_terrain_uv_scale(float scale);
    [[nodiscard]] auto get_terrain_uv_scale() const -> float;
    // The wetness of a layered material: runtime state like the layer materials; a change advances the change serial.
    void               set_layer_wetness(const Layer_wetness& wetness);
    [[nodiscard]] auto get_layer_wetness() const -> const Layer_wetness&;
    // The macro variation: runtime state like the layer materials; a change advances the change serial.
    void               set_macro_variation(const Macro_variation& macro_variation);
    [[nodiscard]] auto get_macro_variation() const -> const Macro_variation&;

    // Implements erhe::graphics::Texture_reference_user: a slot's reference
    // resolves to a different texture now, so the record and the shader
    // variant this material feeds are stale.
    void on_referenced_texture_changed() override;
    // The same signal, for a caller that knows a bake landed.
    void notify_texture_rebaked();

protected:
    // Overrides Dependency_object: advances the change serial and keeps the
    // Material_data slot mirrors of the slot properties current (a local,
    // inherited or default change).
    void on_property_changed(const erhe::property::Property_changed_args& args) override;

private:
    // Registers this material with every slot's Texture_reference, or drops
    // those registrations; the pair maintains the bookkeeping of a copy.
    void register_slot_texture_users  ();
    void unregister_slot_texture_users();

    Material_data   m_data           {};
    Layer_materials m_layer_materials{};
    float           m_terrain_uv_scale{1.0f};
    Layer_wetness   m_layer_wetness  {};
    Macro_variation m_macro_variation{};
    uint64_t        m_change_serial  {0};
};

[[nodiscard]] auto operator==(const Material_data& lhs, const Material_data& rhs) -> bool;
[[nodiscard]] auto operator!=(const Material_data& lhs, const Material_data& rhs) -> bool;

[[nodiscard]] auto operator==(const Material& lhs, const Material& rhs) -> bool;
[[nodiscard]] auto operator!=(const Material& lhs, const Material& rhs) -> bool;

// The Blending_class of the material's blending mode; a primitive without
// a material draws with the default material record (Material_values
// defaults, opaque), so nullptr classifies as that default. The one
// classification the draw lists and the render buckets share.
[[nodiscard]] auto get_blending_class(const Material* material) -> Blending_class;

} // namespace erhe::primitive
