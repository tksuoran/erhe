#include "erhe_primitive/material.hpp"

#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/primitive_log.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/gtc/constants.hpp>

namespace erhe::primitive {

namespace {

using erhe::property::Object_reference;
using erhe::property::Property;
using erhe::property::Property_flags;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;
using erhe::property::Property_value;

const erhe::property::Owner_type c_owner = Material::property_owner_type();

auto unit_range(const Property_value& v) -> bool
{
    const float f = std::get<float>(v);
    return (f >= 0.0f) && (f <= 1.0f);
}

// Coercions: a curve that overshoots is clamped silently, the validate callbacks refuse an authored write.
auto clamp_float(const float min_value, const float max_value) -> erhe::property::Coerce_callback
{
    return [min_value, max_value](const erhe::property::Dependency_object&, const Property_value& value) -> Property_value {
        return std::clamp(std::get<float>(value), min_value, max_value);
    };
}

template <typename T>
auto clamp_components_to_zero(const erhe::property::Dependency_object&, const Property_value& value) -> Property_value
{
    return glm::max(std::get<T>(value), T{0.0f});
}

constexpr float c_float_max       = std::numeric_limits<float>::max();
constexpr float c_max_reflectance = 2.5f; // F0 = 0.16 * reflectance^2 reaches 1 here

auto slider(
    const float                     min,
    const float                     max,
    const std::string_view          label,
    const std::string_view          tooltip      = {},
    const Property_ui::Visible_when visible_when = {}
) -> Property_ui
{
    return Property_ui{.min = min, .max = max, .presentation = Property_ui::Presentation::slider, .tooltip = tooltip, .label = label, .visible_when = visible_when};
}

// Flags: the draw lists partition by blending class, double-sidedness, the
// unlit shadow filter and the aniso control (Draw_list_scene, Draw_list_key);
// the shader variant key reads blending mode, BxDF model, normal map
// encoding and the brushed-metal block (Shader_key).
constexpr uint32_t c_partition = Property_flags::serialize | Property_flags::affects_draw_list_partition;
constexpr uint32_t c_variant   = Property_flags::serialize | Property_flags::affects_shader_variant;

// Property_flags::native_gltf: the exporter writes the value through a
// native glTF field or a typed ERHE_material field whenever it differs from
// the default (process_material / record_material_extensions). The fields
// whose carrier is conditional on something other than the value itself -
// alpha_cutoff (written only in the MASK alpha mode), normal_texture_scale
// and occlusion_texture_strength (only with that slot's texture bound),
// and circular_brushed_metal_texgen_mode (only with the brushed metal block
// on) - are deliberately NOT flagged.
constexpr uint32_t c_native                  = Property_flags::serialize | Property_flags::native_gltf;
constexpr uint32_t c_animatable              = Property_flags::serialize | Property_flags::animatable;
constexpr uint32_t c_animatable_native       = c_native | Property_flags::animatable;
constexpr uint32_t c_partition_native        = c_partition | Property_flags::native_gltf;
constexpr uint32_t c_variant_native          = c_variant   | Property_flags::native_gltf;
constexpr uint32_t c_partition_variant_native = c_partition | c_variant | Property_flags::native_gltf;

// Row visibility (Property_ui::visible_when): the PBR rows hide for unlit
// materials, the anisotropy rows show only for BxDF models that support
// anisotropy, and alpha cutoff only in the alpha-test blending mode.
auto is_lit(const erhe::property::Dependency_object& object) -> bool
{
    return static_cast<const Material&>(object).get_bxdf_model() != Bxdf_model::unlit;
}
auto is_anisotropic(const erhe::property::Dependency_object& object) -> bool
{
    return supports_anisotropy(static_cast<const Material&>(object).get_bxdf_model());
}
auto is_brushed_metal(const erhe::property::Dependency_object& object) -> bool
{
    const Material& material = static_cast<const Material&>(object);
    return supports_anisotropy(material.get_bxdf_model()) && material.get_use_circular_brushed_metal();
}
auto is_leaf(const erhe::property::Dependency_object& object) -> bool
{
    return static_cast<const Material&>(object).get_bxdf_model() == Bxdf_model::leaf;
}
auto is_alpha_test(const erhe::property::Dependency_object& object) -> bool
{
    return static_cast<const Material&>(object).get_blending_mode() == Material_blending_mode::alpha_test;
}

// Detail blend rows (doc/plans/detail_blend_weight.md B2.5): the "Detail
// Blend" group. The height texture and its channel always show: a layer reads them with the switch off.
constexpr std::string_view c_detail_blend_group{"Detail Blend"};

auto is_detail_blend(const erhe::property::Dependency_object& object) -> bool
{
    return static_cast<const Material&>(object).get_detail_blend();
}

auto is_layered(const erhe::property::Dependency_object& object) -> bool
{
    return static_cast<const Material&>(object).has_layer_materials();
}

// The transition width and the height influence are also the values of the layer height blend.
auto is_detail_or_layer_height_blend(const erhe::property::Dependency_object& object) -> bool
{
    const Material& material = static_cast<const Material&>(object);
    return material.get_detail_blend() || (material.has_layer_materials() && material.get_layer_height_blend());
}

// A weight or height channel is one of the four components; `none` reads nothing.
auto is_rgba_channel(const Property_value& v) -> bool
{
    const int32_t value = std::get<erhe::property::Enum_value>(v).value;
    return (value >= static_cast<int32_t>(Texture_channel::r)) && (value <= static_cast<int32_t>(Texture_channel::a));
}

auto is_positive(const Property_value& v) -> bool
{
    return std::get<float>(v) > 0.0f;
}

} // anonymous namespace

const Property<glm::vec3> Material::base_color_property = Property<glm::vec3>::register_property(
    "base_color", c_owner, Property_metadata{.default_value = glm::vec3{1.0f, 1.0f, 1.0f}, .coerce = clamp_components_to_zero<glm::vec3>, .inherits = true, .flags = c_animatable_native, .ui = Property_ui{.presentation = Property_ui::Presentation::color, .label = "Base Color"}}
);
const Property<float> Material::opacity_property = Property<float>::register_property(
    "opacity", c_owner, Property_metadata{.default_value = 1.0f, .coerce = clamp_float(0.0f, 1.0f), .inherits = true, .flags = c_animatable_native, .ui = slider(0.0f, 1.0f, "Opacity")}, unit_range
);
const Property<glm::vec2> Material::roughness_property = Property<glm::vec2>::register_property(
    "roughness", c_owner, Property_metadata{.default_value = glm::vec2{0.5f, 0.5f}, .coerce = clamp_components_to_zero<glm::vec2>, .inherits = true, .flags = c_animatable_native, .ui = Property_ui{.min = 0.001f, .max = 1.0f, .step = 0.005f, .tooltip = "X and Y roughness; Y is used by anisotropic BxDF models", .label = "Roughness", .visible_when = is_lit}}
);
const Property<float> Material::metallic_property = Property<float>::register_property(
    "metallic", c_owner, Property_metadata{.default_value = 0.0f, .coerce = clamp_float(0.0f, 1.0f), .inherits = true, .flags = c_animatable_native, .ui = slider(0.0f, 1.0f, "Metallic", {}, is_lit)}, unit_range
);
const Property<float> Material::reflectance_property = Property<float>::register_property(
    "reflectance", c_owner, Property_metadata{.default_value = 0.5f, .coerce = clamp_float(0.0f, c_max_reflectance), .inherits = true, .flags = c_animatable_native, .ui = slider(0.35f, 1.0f, "Reflectance", {}, is_lit)}
);
const Property<glm::vec3> Material::emissive_property = Property<glm::vec3>::register_property(
    "emissive", c_owner, Property_metadata{.default_value = glm::vec3{0.0f, 0.0f, 0.0f}, .coerce = clamp_components_to_zero<glm::vec3>, .inherits = true, .flags = c_animatable_native, .ui = Property_ui{.presentation = Property_ui::Presentation::color, .label = "Emissive"}}
);
const Property<float> Material::ior_property = Property<float>::register_property(
    "ior", c_owner, Property_metadata{.default_value = 1.5f, .inherits = true, .flags = c_animatable_native, .ui = slider(1.0f, 3.0f, "IOR", "Index of refraction", is_lit)}
);
const Property<float> Material::transmission_property = Property<float>::register_property(
    "transmission", c_owner, Property_metadata{.default_value = 0.0f, .coerce = clamp_float(0.0f, 1.0f), .inherits = true, .flags = c_animatable_native, .ui = slider(0.0f, 1.0f, "Transmission", {}, is_lit)}, unit_range
);
const Property<float> Material::normal_texture_scale_property = Property<float>::register_property(
    "normal_texture_scale", c_owner, Property_metadata{.default_value = 1.0f, .inherits = true, .flags = c_animatable, .ui = slider(0.0f, 1.0f, "Normal Map Scale", "Strength of the bound normal texture")}
);
// The decode of a bound normal texture: `texel * scale + bias`. The
// defaults are the UsdPreviewSurface ones and glTF's fixed mapping, so a
// material that authors neither decodes a 0..1 map into -1..1. glTF has no
// field for either, so neither is flagged native_gltf; USD writes them as
// the normal slot's UsdUVTexture inputs:scale and inputs:bias.
const Property<glm::vec4> Material::normal_texture_decode_scale_property = Property<glm::vec4>::register_property(
    "normal_texture_decode_scale", c_owner,
    Property_metadata{
        .default_value = glm::vec4{2.0f, 2.0f, 2.0f, 2.0f},
        .inherits      = true,
        .ui            = Property_ui{.min = -4.0f, .max = 4.0f, .step = 0.01f, .tooltip = "Per-channel scale applied to the normal texture's texels before the bias", .label = "Normal Map Decode Scale"}
    }
);
const Property<glm::vec4> Material::normal_texture_decode_bias_property = Property<glm::vec4>::register_property(
    "normal_texture_decode_bias", c_owner,
    Property_metadata{
        .default_value = glm::vec4{-1.0f, -1.0f, -1.0f, -1.0f},
        .inherits      = true,
        .ui            = Property_ui{.min = -4.0f, .max = 4.0f, .step = 0.01f, .tooltip = "Per-channel bias added to the scaled normal texture texels", .label = "Normal Map Decode Bias"}
    }
);
const Property<Normalmap_encoding> Material::normalmap_encoding_property = Property<Normalmap_encoding>::register_property(
    "normalmap_encoding", c_owner, c_normalmap_encoding_enum_info,
    Property_metadata{
        .default_value = erhe::property::make_value(Normalmap_encoding::right_handed_three_channel),
        .inherits      = true,
        .flags         = c_variant_native,
        .ui            = Property_ui{.tooltip = "Storage encoding of the bound normal texture. A KTX2 normal-mode texture overrides the channel layout; the handedness is always honored", .label = "Normal Map Encoding"}
    }
);
const Property<float> Material::occlusion_texture_strength_property = Property<float>::register_property(
    "occlusion_texture_strength", c_owner, Property_metadata{.default_value = 1.0f, .coerce = clamp_float(0.0f, 1.0f), .inherits = true, .flags = c_animatable, .ui = slider(0.0f, 1.0f, "Occlusion Strength")}, unit_range
);
const Property<float> Material::occlusion_direct_strength_property = Property<float>::register_property(
    "occlusion_direct_strength", c_owner, Property_metadata{.default_value = 0.0f, .coerce = clamp_float(0.0f, 1.0f), .inherits = true, .flags = c_animatable, .ui = slider(0.0f, 1.0f, "Occlusion On Direct Light", "How much the occlusion texture also darkens direct light; 0 occludes ambient light only", is_lit)}, unit_range
);
// Which channel of the slot's texture each scalar input reads. The visible
// rows follow the slot that supplies the channel, so a material with no
// texture in that slot does not offer a channel to pick.
const Property<Texture_channel> Material::metallic_channel_property = Property<Texture_channel>::register_property(
    "metallic_channel", c_owner, c_texture_channel_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Texture_channel::b), .inherits = true, .ui = Property_ui{.tooltip = "Channel of the metallic roughness texture the metallic factor multiplies", .label = "Metallic Channel", .visible_when = is_lit}}
);
const Property<Texture_channel> Material::roughness_channel_property = Property<Texture_channel>::register_property(
    "roughness_channel", c_owner, c_texture_channel_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Texture_channel::g), .inherits = true, .ui = Property_ui{.tooltip = "Channel of the metallic roughness texture the roughness factor multiplies", .label = "Roughness Channel", .visible_when = is_lit}}
);
const Property<Texture_channel> Material::occlusion_channel_property = Property<Texture_channel>::register_property(
    "occlusion_channel", c_owner, c_texture_channel_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Texture_channel::r), .inherits = true, .ui = Property_ui{.tooltip = "Channel of the occlusion texture the occlusion strength applies to", .label = "Occlusion Channel", .visible_when = is_lit}}
);
const Property<Texture_channel> Material::opacity_channel_property = Property<Texture_channel>::register_property(
    "opacity_channel", c_owner, c_texture_channel_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Texture_channel::a), .inherits = true, .ui = Property_ui{.tooltip = "Channel of the base color texture the fragment alpha comes from", .label = "Opacity Channel"}}
);
const Property<Material_input_source> Material::base_color_source_property = Property<Material_input_source>::register_property(
    "base_color_source", c_owner, c_material_input_source_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Material_input_source::value), .inherits = true, .ui = Property_ui{.tooltip = "Where the base color comes from: the material's own value, or the mesh vertex color alone", .label = "Base Color Source"}}
);
const Property<Material_input_source> Material::opacity_source_property = Property<Material_input_source>::register_property(
    "opacity_source", c_owner, c_material_input_source_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Material_input_source::value), .inherits = true, .ui = Property_ui{.tooltip = "Where the fragment alpha comes from: the material's own value, or the mesh vertex color alpha alone", .label = "Opacity Source"}}
);
const Property<Bxdf_model> Material::bxdf_model_property = Property<Bxdf_model>::register_property(
    "bxdf_model", c_owner, c_bxdf_model_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Bxdf_model::isotropic_brdf), .inherits = true, .flags = c_partition_variant_native, .ui = Property_ui{.label = "BxDF Model"}}
);
const Property<Material_blending_mode> Material::blending_mode_property = Property<Material_blending_mode>::register_property(
    "blending_mode", c_owner, c_material_blending_mode_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Material_blending_mode::opaque), .inherits = true, .flags = c_partition_variant_native, .ui = Property_ui{.label = "Blending Mode"}}
);
const Property<bool> Material::double_sided_property = Property<bool>::register_property(
    "double_sided", c_owner, Property_metadata{.default_value = false, .inherits = true, .flags = c_partition_native, .ui = Property_ui{.label = "Double Sided"}}
);
// The leaf model's rows (doc/plans/leaf_material.md): the back face and the
// diffuse transmission; base color, roughness and reflectance are the front's.
const Property<glm::vec3> Material::back_base_color_property = Property<glm::vec3>::register_property(
    "back_base_color", c_owner, Property_metadata{.default_value = glm::vec3{1.0f, 1.0f, 1.0f}, .coerce = clamp_components_to_zero<glm::vec3>, .inherits = true, .flags = c_animatable, .ui = Property_ui{.presentation = Property_ui::Presentation::color, .label = "Back Base Color", .visible_when = is_leaf}}
);
const Property<float> Material::back_roughness_property = Property<float>::register_property(
    "back_roughness", c_owner, Property_metadata{.default_value = 0.5f, .coerce = clamp_float(0.0f, c_float_max), .inherits = true, .flags = c_animatable, .ui = Property_ui{.min = 0.001f, .max = 1.0f, .presentation = Property_ui::Presentation::slider, .label = "Back Roughness", .visible_when = is_leaf}}
);
const Property<float> Material::back_reflectance_property = Property<float>::register_property(
    "back_reflectance", c_owner, Property_metadata{.default_value = 0.5f, .coerce = clamp_float(0.0f, 1.0f), .inherits = true, .flags = c_animatable, .ui = slider(0.0f, 1.0f, "Back Reflectance", {}, is_leaf)}, unit_range
);
const Property<float> Material::diffuse_transmission_property = Property<float>::register_property(
    "diffuse_transmission", c_owner, Property_metadata{.default_value = 0.0f, .coerce = clamp_float(0.0f, 1.0f), .inherits = true, .flags = c_animatable, .ui = slider(0.0f, 1.0f, "Diffuse Transmission", "Fraction of the diffuse lobe that passes through to the other face", is_leaf)}, unit_range
);
const Property<glm::vec3> Material::diffuse_transmission_color_property = Property<glm::vec3>::register_property(
    "diffuse_transmission_color", c_owner, Property_metadata{.default_value = glm::vec3{1.0f, 1.0f, 1.0f}, .coerce = clamp_components_to_zero<glm::vec3>, .inherits = true, .flags = c_animatable, .ui = Property_ui{.presentation = Property_ui::Presentation::color, .label = "Transmission Color", .visible_when = is_leaf}}
);
const Property<float> Material::thickness_property = Property<float>::register_property(
    "thickness", c_owner, Property_metadata{.default_value = 0.0f, .coerce = clamp_float(0.0f, c_float_max), .inherits = true, .flags = c_animatable, .ui = Property_ui{.min = 0.0f, .max = 0.2f, .step = 0.001f, .tooltip = "Distance from the visible face to the far face, in meters; 0 for a single-layer surface", .label = "Thickness", .visible_when = is_leaf}},
    [](const Property_value& v) -> bool { return std::get<float>(v) >= 0.0f; }
);
const Property<float> Material::alpha_cutoff_property = Property<float>::register_property(
    "alpha_cutoff", c_owner, Property_metadata{.default_value = 0.5f, .coerce = clamp_float(0.0f, 1.0f), .inherits = true, .flags = c_animatable, .ui = slider(0.0f, 1.0f, "Alpha Cutoff", "Used by the Alpha Test blending mode", is_alpha_test)}, unit_range
);
const Property<bool> Material::use_circular_brushed_metal_property = Property<bool>::register_property(
    "use_circular_brushed_metal", c_owner, Property_metadata{.default_value = false, .inherits = true, .flags = c_variant_native, .ui = Property_ui{.tooltip = "Anisotropic BxDF models only", .label = "Circular Brushed Metal", .visible_when = is_anisotropic}}
);
const Property<Texgen_mode> Material::circular_brushed_metal_texgen_mode_property = Property<Texgen_mode>::register_property(
    "circular_brushed_metal_texgen_mode", c_owner, c_texgen_mode_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Texgen_mode::uv1), .inherits = true, .flags = c_variant, .ui = Property_ui{.tooltip = "Texgen source for the circular brushed metal block", .label = "Brushed Metal Texgen", .visible_when = is_brushed_metal}}
);
const Property<bool> Material::use_aniso_control_property = Property<bool>::register_property(
    "use_aniso_control", c_owner, Property_metadata{.default_value = false, .inherits = true, .flags = c_partition_variant_native, .ui = Property_ui{.tooltip = "Anisotropic BxDF models only", .label = "Aniso Control", .visible_when = is_anisotropic}}
);
// Detail blend (doc/plans/detail_blend_weight.md B1, B2). The switch, the noise
// amount (its crossing of 0 adds the noise evaluation) and the noise space
// select shader variants; the rest are record values.
const Property<bool> Material::detail_blend_property = Property<bool>::register_property(
    "detail_blend", c_owner, Property_metadata{.default_value = false, .inherits = true, .flags = c_variant_native, .ui = Property_ui{.group = c_detail_blend_group, .tooltip = "Computes the detail weight from the painted vertex weight, the height texture and the surface noise", .label = "Detail Blend"}}
);
const Property<Texture_channel> Material::detail_blend_weight_channel_property = Property<Texture_channel>::register_property(
    "detail_blend_weight_channel", c_owner, c_texture_channel_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Texture_channel::r), .inherits = true, .flags = c_native, .ui = Property_ui{.group = c_detail_blend_group, .tooltip = "Channel of the mesh's vertex color 0 that holds the painted weight", .label = "Weight Channel", .visible_when = is_detail_blend}},
    is_rgba_channel
);
const Property<Texture_channel> Material::detail_blend_height_channel_property = Property<Texture_channel>::register_property(
    "detail_blend_height_channel", c_owner, c_texture_channel_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Texture_channel::r), .inherits = true, .flags = c_native, .ui = Property_ui{.group = c_detail_blend_group, .tooltip = "Channel of the height texture read as the height", .label = "Height Channel"}},
    is_rgba_channel
);
const Property<float> Material::detail_blend_height_influence_property = Property<float>::register_property(
    "detail_blend_height_influence", c_owner,
    Property_metadata{.default_value = 1.0f, .inherits = true, .flags = c_native, .ui = Property_ui{.min = 0.0f, .max = 1.0f, .presentation = Property_ui::Presentation::slider, .group = c_detail_blend_group, .tooltip = "0 makes the detail weight equal to the painted weight", .label = "Height Influence", .visible_when = is_detail_or_layer_height_blend}},
    unit_range
);
const Property<float> Material::detail_blend_transition_width_property = Property<float>::register_property(
    "detail_blend_transition_width", c_owner,
    Property_metadata{.default_value = 0.2f, .inherits = true, .flags = c_native, .ui = Property_ui{.min = 0.0f, .max = 1.0f, .presentation = Property_ui::Presentation::slider, .group = c_detail_blend_group, .tooltip = "Width of the blend's ramp: the share of the weight range (detail blend) or of the layer score range (layer height blend) over which a fragment goes from one side to the other", .label = "Transition Width", .visible_when = is_detail_or_layer_height_blend}},
    unit_range
);
const Property<float> Material::detail_blend_noise_amount_property = Property<float>::register_property(
    "detail_blend_noise_amount", c_owner,
    Property_metadata{.default_value = 0.0f, .inherits = true, .flags = c_variant_native, .ui = Property_ui{.min = 0.0f, .max = 1.0f, .presentation = Property_ui::Presentation::slider, .group = c_detail_blend_group, .tooltip = "Share of the surface noise in the combined height", .label = "Noise Amount", .visible_when = is_detail_blend}},
    unit_range
);
const Property<float> Material::detail_blend_noise_scale_property = Property<float>::register_property(
    "detail_blend_noise_scale", c_owner,
    Property_metadata{.default_value = 1.0f, .inherits = true, .flags = c_native, .ui = Property_ui{.min = 0.01f, .max = 100.0f, .presentation = Property_ui::Presentation::slider, .logarithmic = true, .group = c_detail_blend_group, .tooltip = "Surface noise frequency in cycles per meter", .label = "Noise Scale", .visible_when = is_detail_blend}},
    is_positive
);
const Property<Detail_blend_noise_space> Material::detail_blend_noise_space_property = Property<Detail_blend_noise_space>::register_property(
    "detail_blend_noise_space", c_owner, c_detail_blend_noise_space_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Detail_blend_noise_space::node), .inherits = true, .flags = c_variant_native, .ui = Property_ui{.group = c_detail_blend_group, .tooltip = "Node space noise moves with the node, world space noise stays in the world", .label = "Noise Space", .visible_when = is_detail_blend}}
);
// The layer height blend (doc/plans/terrain_height_blend.md H3.1) selects a shader variant of a layered material.
const Property<bool> Material::layer_height_blend_property = Property<bool>::register_property(
    "layer_height_blend", c_owner, Property_metadata{.default_value = false, .inherits = true, .flags = c_variant, .ui = Property_ui{.group = c_detail_blend_group, .tooltip = "Layers meet in their order by the height of this material's Height Texture", .label = "Layer Height Blend", .visible_when = is_layered}}
);

// Texture slots (D28): entry-store object references that inherit (a
// content-library folder can hold them for the materials below it,
// doc/erhe/property_system.md D30); Material::on_property_changed mirrors the
// effective value into the Material_data slot the per-frame readers use.
// A bound slot selects the texture-using shader variant and a normal
// texture's two-component flag rides the texture (Shader_key), so a change
// is a shader variant change.
using Texture_slot = std::shared_ptr<erhe::graphics::Texture_reference>;
using Slot_traits  = erhe::property::Member_value_traits<Texture_slot>;
// Any item that resolves to a texture (a Texture, or an application class
// implementing Texture_reference, which carries the same capability bit).
constexpr uint64_t c_texture_types = erhe::Item_type::texture_reference;

auto texture_ui(const std::string_view label, const Property_ui::Visible_when visible_when = {}) -> Property_ui
{
    return Property_ui{.group = "Textures", .label = label, .visible_when = visible_when, .reference_item_types = c_texture_types};
}

const Property<Object_reference> Material::base_color_texture_property = Property<Object_reference>::register_property(
    "base_color_texture", c_owner, Property_metadata{.inherits = true, .flags = c_variant_native, .ui = texture_ui("Base Color Texture")}, Slot_traits::validate
);
const Property<Object_reference> Material::metallic_roughness_texture_property = Property<Object_reference>::register_property(
    "metallic_roughness_texture", c_owner, Property_metadata{.inherits = true, .flags = c_variant_native, .ui = texture_ui("Metallic Roughness Texture", is_lit)}, Slot_traits::validate
);
const Property<Object_reference> Material::normal_texture_property = Property<Object_reference>::register_property(
    "normal_texture", c_owner, Property_metadata{.inherits = true, .flags = c_variant_native, .ui = texture_ui("Normal Texture", is_lit)}, Slot_traits::validate
);
const Property<Object_reference> Material::occlusion_texture_property = Property<Object_reference>::register_property(
    "occlusion_texture", c_owner, Property_metadata{.inherits = true, .flags = c_variant_native, .ui = texture_ui("Occlusion Texture", is_lit)}, Slot_traits::validate
);
const Property<Object_reference> Material::emissive_texture_property = Property<Object_reference>::register_property(
    "emissive_texture", c_owner, Property_metadata{.inherits = true, .flags = c_variant_native, .ui = texture_ui("Emissive Texture")}, Slot_traits::validate
);
// The detail blend height texture: the slot row of the other slots, in the
// "Detail Blend" group.
const Property<Object_reference> Material::detail_blend_texture_property = Property<Object_reference>::register_property(
    "detail_blend_texture", c_owner,
    Property_metadata{.inherits = true, .flags = c_variant_native, .ui = Property_ui{.group = c_detail_blend_group, .tooltip = "Height of the detail blend; on a layered material, the height map its layers meet by", .label = "Height Texture", .reference_item_types = c_texture_types}},
    Slot_traits::validate
);

namespace {

// Slot transforms: entry-store properties that inherit like the slot
// texture, mirrored into the same slot's texgen_mode, rotation, offset and
// scale by Material::on_property_changed; the rows show while the slot is
// bound (the PBR slots also only while lit, as the slot texture itself).
// The texgen source selects a shader variant (Shader_key), the UV
// transform is a uniform.
using Slot_pointer = Material_texture_sampler Material_texture_samplers::*;

enum class Slot_lighting : unsigned int { any = 0, lit = 1 };

auto slot_visible(const Slot_pointer slot, const Slot_lighting lighting) -> Property_ui::Visible_when
{
    return [slot, lighting](const erhe::property::Dependency_object& object) -> bool {
        const Material& material = static_cast<const Material&>(object);
        const bool bound = static_cast<bool>((material.get_data().texture_samplers.*slot).texture_reference);
        return bound && ((lighting == Slot_lighting::any) || is_lit(object));
    };
}

auto slot_texgen(const std::string_view name, const Slot_pointer slot, const std::string_view group, const Slot_lighting lighting) -> Property<Texgen_mode>
{
    return Property<Texgen_mode>::register_property(
        name, c_owner, c_texgen_mode_enum_info,
        Property_metadata{
            .default_value = erhe::property::make_value(Texgen_mode::uv0),
            .inherits      = true,
            .flags         = c_variant,
            .ui            = Property_ui{.group = group, .tooltip = "Texture coordinate source of the slot", .label = "Texgen", .visible_when = slot_visible(slot, lighting)}
        }
    );
}

auto slot_rotation(const std::string_view name, const Slot_pointer slot, const std::string_view group, const Slot_lighting lighting) -> Property<float>
{
    return Property<float>::register_property(
        name, c_owner,
        Property_metadata{
            .default_value = 0.0f,
            .inherits      = true,
            .ui            = Property_ui{.min = -glm::two_pi<float>(), .max = glm::two_pi<float>(), .presentation = Property_ui::Presentation::angle_degrees, .group = group, .label = "UV Rotation", .visible_when = slot_visible(slot, lighting)}
        }
    );
}

auto slot_offset(const std::string_view name, const Slot_pointer slot, const std::string_view group, const Slot_lighting lighting) -> Property<glm::vec2>
{
    return Property<glm::vec2>::register_property(
        name, c_owner,
        Property_metadata{
            .default_value = glm::vec2{0.0f, 0.0f},
            .inherits      = true,
            .ui            = Property_ui{.min = -10.0f, .max = 10.0f, .step = 0.01f, .group = group, .label = "UV Offset", .visible_when = slot_visible(slot, lighting)}
        }
    );
}

auto slot_scale(const std::string_view name, const Slot_pointer slot, const std::string_view group, const Slot_lighting lighting) -> Property<glm::vec2>
{
    return Property<glm::vec2>::register_property(
        name, c_owner,
        Property_metadata{
            .default_value = glm::vec2{1.0f, 1.0f},
            .inherits      = true,
            .ui            = Property_ui{.min = -10.0f, .max = 10.0f, .step = 0.01f, .group = group, .label = "UV Scale", .visible_when = slot_visible(slot, lighting)}
        }
    );
}

// Slot samplers: entry-store properties like the slot transforms, mirrored
// into the slot's Material_sampler_state; the rows sit under a
// "<Slot> Sampler" group while the slot is bound. Defaults are those of
// Material_sampler_state (= Sampler_create_info).
template <typename E>
auto slot_sampler_enum(
    const std::string_view                name,
    const Slot_pointer                    slot,
    const std::string_view                group,
    const Slot_lighting                   lighting,
    const erhe::property::Enum_info&      enum_info,
    const E                               default_value,
    const std::string_view                label
) -> Property<E>
{
    return Property<E>::register_property(
        name, c_owner, enum_info,
        Property_metadata{
            .default_value = erhe::property::Enum_value{static_cast<int32_t>(default_value)},
            .inherits      = true,
            .ui            = Property_ui{.group = group, .label = label, .visible_when = slot_visible(slot, lighting)}
        }
    );
}

auto slot_sampler_float(
    const std::string_view name,
    const Slot_pointer     slot,
    const std::string_view group,
    const Slot_lighting    lighting,
    const float            default_value,
    const float            min,
    const float            max,
    const std::string_view label,
    const bool             developer_only
) -> Property<float>
{
    return Property<float>::register_property(
        name, c_owner,
        Property_metadata{
            .default_value = default_value,
            .inherits      = true,
            .ui            = Property_ui{.min = min, .max = max, .presentation = Property_ui::Presentation::slider, .group = group, .developer_only = developer_only, .label = label, .visible_when = slot_visible(slot, lighting)}
        }
    );
}

} // anonymous namespace

const Property<Texgen_mode> Material::base_color_texture_texgen_mode_property        = slot_texgen  ("base_color_texture_texgen_mode",           &Material_texture_samplers::base_color,             "Base Color Texture",          Slot_lighting::any);
const Property<float>       Material::base_color_texture_uv_rotation_property           = slot_rotation("base_color_texture_uv_rotation",              &Material_texture_samplers::base_color,             "Base Color Texture",          Slot_lighting::any);
const Property<glm::vec2>   Material::base_color_texture_uv_offset_property             = slot_offset  ("base_color_texture_uv_offset",                &Material_texture_samplers::base_color,             "Base Color Texture",          Slot_lighting::any);
const Property<glm::vec2>   Material::base_color_texture_uv_scale_property              = slot_scale   ("base_color_texture_uv_scale",                 &Material_texture_samplers::base_color,             "Base Color Texture",          Slot_lighting::any);
const Property<Texgen_mode> Material::metallic_roughness_texture_texgen_mode_property = slot_texgen  ("metallic_roughness_texture_texgen_mode",   &Material_texture_samplers::metallic_roughness,     "Metallic Roughness Texture",  Slot_lighting::lit);
const Property<float>       Material::metallic_roughness_texture_uv_rotation_property   = slot_rotation("metallic_roughness_texture_uv_rotation",      &Material_texture_samplers::metallic_roughness,     "Metallic Roughness Texture",  Slot_lighting::lit);
const Property<glm::vec2>   Material::metallic_roughness_texture_uv_offset_property     = slot_offset  ("metallic_roughness_texture_uv_offset",        &Material_texture_samplers::metallic_roughness,     "Metallic Roughness Texture",  Slot_lighting::lit);
const Property<glm::vec2>   Material::metallic_roughness_texture_uv_scale_property      = slot_scale   ("metallic_roughness_texture_uv_scale",         &Material_texture_samplers::metallic_roughness,     "Metallic Roughness Texture",  Slot_lighting::lit);
const Property<Texgen_mode> Material::normal_texture_texgen_mode_property            = slot_texgen  ("normal_texture_texgen_mode",               &Material_texture_samplers::normal,                 "Normal Texture",              Slot_lighting::lit);
const Property<float>       Material::normal_texture_uv_rotation_property               = slot_rotation("normal_texture_uv_rotation",                  &Material_texture_samplers::normal,                 "Normal Texture",              Slot_lighting::lit);
const Property<glm::vec2>   Material::normal_texture_uv_offset_property                 = slot_offset  ("normal_texture_uv_offset",                    &Material_texture_samplers::normal,                 "Normal Texture",              Slot_lighting::lit);
const Property<glm::vec2>   Material::normal_texture_uv_scale_property                  = slot_scale   ("normal_texture_uv_scale",                     &Material_texture_samplers::normal,                 "Normal Texture",              Slot_lighting::lit);
const Property<Texgen_mode> Material::occlusion_texture_texgen_mode_property         = slot_texgen  ("occlusion_texture_texgen_mode",            &Material_texture_samplers::occlusion,              "Occlusion Texture",           Slot_lighting::lit);
const Property<float>       Material::occlusion_texture_uv_rotation_property            = slot_rotation("occlusion_texture_uv_rotation",               &Material_texture_samplers::occlusion,              "Occlusion Texture",           Slot_lighting::lit);
const Property<glm::vec2>   Material::occlusion_texture_uv_offset_property              = slot_offset  ("occlusion_texture_uv_offset",                 &Material_texture_samplers::occlusion,              "Occlusion Texture",           Slot_lighting::lit);
const Property<glm::vec2>   Material::occlusion_texture_uv_scale_property               = slot_scale   ("occlusion_texture_uv_scale",                  &Material_texture_samplers::occlusion,              "Occlusion Texture",           Slot_lighting::lit);
const Property<Texgen_mode> Material::emissive_texture_texgen_mode_property          = slot_texgen  ("emissive_texture_texgen_mode",             &Material_texture_samplers::emissive,               "Emissive Texture",            Slot_lighting::any);
const Property<float>       Material::emissive_texture_uv_rotation_property             = slot_rotation("emissive_texture_uv_rotation",                &Material_texture_samplers::emissive,               "Emissive Texture",            Slot_lighting::any);
const Property<glm::vec2>   Material::emissive_texture_uv_offset_property               = slot_offset  ("emissive_texture_uv_offset",                  &Material_texture_samplers::emissive,               "Emissive Texture",            Slot_lighting::any);
const Property<glm::vec2>   Material::emissive_texture_uv_scale_property                = slot_scale   ("emissive_texture_uv_scale",                   &Material_texture_samplers::emissive,               "Emissive Texture",            Slot_lighting::any);
const Property<Texgen_mode> Material::detail_blend_texture_texgen_mode_property      = slot_texgen  ("detail_blend_texture_texgen_mode",         &Material_texture_samplers::detail_blend,           "Detail Blend Texture",        Slot_lighting::any);
const Property<float>       Material::detail_blend_texture_uv_rotation_property         = slot_rotation("detail_blend_texture_uv_rotation",            &Material_texture_samplers::detail_blend,           "Detail Blend Texture",        Slot_lighting::any);
const Property<glm::vec2>   Material::detail_blend_texture_uv_offset_property           = slot_offset  ("detail_blend_texture_uv_offset",              &Material_texture_samplers::detail_blend,           "Detail Blend Texture",        Slot_lighting::any);
const Property<glm::vec2>   Material::detail_blend_texture_uv_scale_property            = slot_scale   ("detail_blend_texture_uv_scale",               &Material_texture_samplers::detail_blend,           "Detail Blend Texture",        Slot_lighting::any);
const Property<erhe::graphics::Sampler_address_mode> Material::base_color_texture_wrap_u_property         = slot_sampler_enum ("base_color_texture_wrap_u",         &Material_texture_samplers::base_color, "Base Color Sampler", Slot_lighting::any, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_u,      "Wrap U");
const Property<erhe::graphics::Sampler_address_mode> Material::base_color_texture_wrap_v_property         = slot_sampler_enum ("base_color_texture_wrap_v",         &Material_texture_samplers::base_color, "Base Color Sampler", Slot_lighting::any, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_v,      "Wrap V");
const Property<erhe::graphics::Filter>               Material::base_color_texture_min_filter_property     = slot_sampler_enum ("base_color_texture_min_filter",     &Material_texture_samplers::base_color, "Base Color Sampler", Slot_lighting::any, c_filter_enum_info,               Material_sampler_state{}.min_filter,  "Min Filter");
const Property<erhe::graphics::Filter>               Material::base_color_texture_mag_filter_property     = slot_sampler_enum ("base_color_texture_mag_filter",     &Material_texture_samplers::base_color, "Base Color Sampler", Slot_lighting::any, c_filter_enum_info,               Material_sampler_state{}.mag_filter,  "Mag Filter");
const Property<erhe::graphics::Sampler_mipmap_mode>  Material::base_color_texture_mipmap_mode_property    = slot_sampler_enum ("base_color_texture_mipmap_mode",    &Material_texture_samplers::base_color, "Base Color Sampler", Slot_lighting::any, c_sampler_mipmap_mode_enum_info,  Material_sampler_state{}.mipmap_mode, "Mipmap Mode");
const Property<float>                                Material::base_color_texture_max_anisotropy_property = slot_sampler_float("base_color_texture_max_anisotropy", &Material_texture_samplers::base_color, "Base Color Sampler", Slot_lighting::any, Material_sampler_state{}.max_anisotropy, 1.0f, 16.0f, "Max Anisotropy", false);
const Property<float>                                Material::base_color_texture_lod_bias_property       = slot_sampler_float("base_color_texture_lod_bias",       &Material_texture_samplers::base_color, "Base Color Sampler", Slot_lighting::any, Material_sampler_state{}.lod_bias, -4.0f, 4.0f, "LOD Bias", true);
const Property<erhe::graphics::Sampler_address_mode> Material::metallic_roughness_texture_wrap_u_property         = slot_sampler_enum ("metallic_roughness_texture_wrap_u",         &Material_texture_samplers::metallic_roughness, "Metallic Roughness Sampler", Slot_lighting::lit, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_u,      "Wrap U");
const Property<erhe::graphics::Sampler_address_mode> Material::metallic_roughness_texture_wrap_v_property         = slot_sampler_enum ("metallic_roughness_texture_wrap_v",         &Material_texture_samplers::metallic_roughness, "Metallic Roughness Sampler", Slot_lighting::lit, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_v,      "Wrap V");
const Property<erhe::graphics::Filter>               Material::metallic_roughness_texture_min_filter_property     = slot_sampler_enum ("metallic_roughness_texture_min_filter",     &Material_texture_samplers::metallic_roughness, "Metallic Roughness Sampler", Slot_lighting::lit, c_filter_enum_info,               Material_sampler_state{}.min_filter,  "Min Filter");
const Property<erhe::graphics::Filter>               Material::metallic_roughness_texture_mag_filter_property     = slot_sampler_enum ("metallic_roughness_texture_mag_filter",     &Material_texture_samplers::metallic_roughness, "Metallic Roughness Sampler", Slot_lighting::lit, c_filter_enum_info,               Material_sampler_state{}.mag_filter,  "Mag Filter");
const Property<erhe::graphics::Sampler_mipmap_mode>  Material::metallic_roughness_texture_mipmap_mode_property    = slot_sampler_enum ("metallic_roughness_texture_mipmap_mode",    &Material_texture_samplers::metallic_roughness, "Metallic Roughness Sampler", Slot_lighting::lit, c_sampler_mipmap_mode_enum_info,  Material_sampler_state{}.mipmap_mode, "Mipmap Mode");
const Property<float>                                Material::metallic_roughness_texture_max_anisotropy_property = slot_sampler_float("metallic_roughness_texture_max_anisotropy", &Material_texture_samplers::metallic_roughness, "Metallic Roughness Sampler", Slot_lighting::lit, Material_sampler_state{}.max_anisotropy, 1.0f, 16.0f, "Max Anisotropy", false);
const Property<float>                                Material::metallic_roughness_texture_lod_bias_property       = slot_sampler_float("metallic_roughness_texture_lod_bias",       &Material_texture_samplers::metallic_roughness, "Metallic Roughness Sampler", Slot_lighting::lit, Material_sampler_state{}.lod_bias, -4.0f, 4.0f, "LOD Bias", true);
const Property<erhe::graphics::Sampler_address_mode> Material::normal_texture_wrap_u_property         = slot_sampler_enum ("normal_texture_wrap_u",         &Material_texture_samplers::normal, "Normal Sampler", Slot_lighting::lit, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_u,      "Wrap U");
const Property<erhe::graphics::Sampler_address_mode> Material::normal_texture_wrap_v_property         = slot_sampler_enum ("normal_texture_wrap_v",         &Material_texture_samplers::normal, "Normal Sampler", Slot_lighting::lit, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_v,      "Wrap V");
const Property<erhe::graphics::Filter>               Material::normal_texture_min_filter_property     = slot_sampler_enum ("normal_texture_min_filter",     &Material_texture_samplers::normal, "Normal Sampler", Slot_lighting::lit, c_filter_enum_info,               Material_sampler_state{}.min_filter,  "Min Filter");
const Property<erhe::graphics::Filter>               Material::normal_texture_mag_filter_property     = slot_sampler_enum ("normal_texture_mag_filter",     &Material_texture_samplers::normal, "Normal Sampler", Slot_lighting::lit, c_filter_enum_info,               Material_sampler_state{}.mag_filter,  "Mag Filter");
const Property<erhe::graphics::Sampler_mipmap_mode>  Material::normal_texture_mipmap_mode_property    = slot_sampler_enum ("normal_texture_mipmap_mode",    &Material_texture_samplers::normal, "Normal Sampler", Slot_lighting::lit, c_sampler_mipmap_mode_enum_info,  Material_sampler_state{}.mipmap_mode, "Mipmap Mode");
const Property<float>                                Material::normal_texture_max_anisotropy_property = slot_sampler_float("normal_texture_max_anisotropy", &Material_texture_samplers::normal, "Normal Sampler", Slot_lighting::lit, Material_sampler_state{}.max_anisotropy, 1.0f, 16.0f, "Max Anisotropy", false);
const Property<float>                                Material::normal_texture_lod_bias_property       = slot_sampler_float("normal_texture_lod_bias",       &Material_texture_samplers::normal, "Normal Sampler", Slot_lighting::lit, Material_sampler_state{}.lod_bias, -4.0f, 4.0f, "LOD Bias", true);
const Property<erhe::graphics::Sampler_address_mode> Material::occlusion_texture_wrap_u_property         = slot_sampler_enum ("occlusion_texture_wrap_u",         &Material_texture_samplers::occlusion, "Occlusion Sampler", Slot_lighting::lit, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_u,      "Wrap U");
const Property<erhe::graphics::Sampler_address_mode> Material::occlusion_texture_wrap_v_property         = slot_sampler_enum ("occlusion_texture_wrap_v",         &Material_texture_samplers::occlusion, "Occlusion Sampler", Slot_lighting::lit, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_v,      "Wrap V");
const Property<erhe::graphics::Filter>               Material::occlusion_texture_min_filter_property     = slot_sampler_enum ("occlusion_texture_min_filter",     &Material_texture_samplers::occlusion, "Occlusion Sampler", Slot_lighting::lit, c_filter_enum_info,               Material_sampler_state{}.min_filter,  "Min Filter");
const Property<erhe::graphics::Filter>               Material::occlusion_texture_mag_filter_property     = slot_sampler_enum ("occlusion_texture_mag_filter",     &Material_texture_samplers::occlusion, "Occlusion Sampler", Slot_lighting::lit, c_filter_enum_info,               Material_sampler_state{}.mag_filter,  "Mag Filter");
const Property<erhe::graphics::Sampler_mipmap_mode>  Material::occlusion_texture_mipmap_mode_property    = slot_sampler_enum ("occlusion_texture_mipmap_mode",    &Material_texture_samplers::occlusion, "Occlusion Sampler", Slot_lighting::lit, c_sampler_mipmap_mode_enum_info,  Material_sampler_state{}.mipmap_mode, "Mipmap Mode");
const Property<float>                                Material::occlusion_texture_max_anisotropy_property = slot_sampler_float("occlusion_texture_max_anisotropy", &Material_texture_samplers::occlusion, "Occlusion Sampler", Slot_lighting::lit, Material_sampler_state{}.max_anisotropy, 1.0f, 16.0f, "Max Anisotropy", false);
const Property<float>                                Material::occlusion_texture_lod_bias_property       = slot_sampler_float("occlusion_texture_lod_bias",       &Material_texture_samplers::occlusion, "Occlusion Sampler", Slot_lighting::lit, Material_sampler_state{}.lod_bias, -4.0f, 4.0f, "LOD Bias", true);
const Property<erhe::graphics::Sampler_address_mode> Material::emissive_texture_wrap_u_property         = slot_sampler_enum ("emissive_texture_wrap_u",         &Material_texture_samplers::emissive, "Emissive Sampler", Slot_lighting::any, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_u,      "Wrap U");
const Property<erhe::graphics::Sampler_address_mode> Material::emissive_texture_wrap_v_property         = slot_sampler_enum ("emissive_texture_wrap_v",         &Material_texture_samplers::emissive, "Emissive Sampler", Slot_lighting::any, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_v,      "Wrap V");
const Property<erhe::graphics::Filter>               Material::emissive_texture_min_filter_property     = slot_sampler_enum ("emissive_texture_min_filter",     &Material_texture_samplers::emissive, "Emissive Sampler", Slot_lighting::any, c_filter_enum_info,               Material_sampler_state{}.min_filter,  "Min Filter");
const Property<erhe::graphics::Filter>               Material::emissive_texture_mag_filter_property     = slot_sampler_enum ("emissive_texture_mag_filter",     &Material_texture_samplers::emissive, "Emissive Sampler", Slot_lighting::any, c_filter_enum_info,               Material_sampler_state{}.mag_filter,  "Mag Filter");
const Property<erhe::graphics::Sampler_mipmap_mode>  Material::emissive_texture_mipmap_mode_property    = slot_sampler_enum ("emissive_texture_mipmap_mode",    &Material_texture_samplers::emissive, "Emissive Sampler", Slot_lighting::any, c_sampler_mipmap_mode_enum_info,  Material_sampler_state{}.mipmap_mode, "Mipmap Mode");
const Property<float>                                Material::emissive_texture_max_anisotropy_property = slot_sampler_float("emissive_texture_max_anisotropy", &Material_texture_samplers::emissive, "Emissive Sampler", Slot_lighting::any, Material_sampler_state{}.max_anisotropy, 1.0f, 16.0f, "Max Anisotropy", false);
const Property<float>                                Material::emissive_texture_lod_bias_property       = slot_sampler_float("emissive_texture_lod_bias",       &Material_texture_samplers::emissive, "Emissive Sampler", Slot_lighting::any, Material_sampler_state{}.lod_bias, -4.0f, 4.0f, "LOD Bias", true);
const Property<erhe::graphics::Sampler_address_mode> Material::detail_blend_texture_wrap_u_property         = slot_sampler_enum ("detail_blend_texture_wrap_u",         &Material_texture_samplers::detail_blend, "Detail Blend Sampler", Slot_lighting::any, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_u,      "Wrap U");
const Property<erhe::graphics::Sampler_address_mode> Material::detail_blend_texture_wrap_v_property         = slot_sampler_enum ("detail_blend_texture_wrap_v",         &Material_texture_samplers::detail_blend, "Detail Blend Sampler", Slot_lighting::any, c_sampler_address_mode_enum_info, Material_sampler_state{}.wrap_v,      "Wrap V");
const Property<erhe::graphics::Filter>               Material::detail_blend_texture_min_filter_property     = slot_sampler_enum ("detail_blend_texture_min_filter",     &Material_texture_samplers::detail_blend, "Detail Blend Sampler", Slot_lighting::any, c_filter_enum_info,               Material_sampler_state{}.min_filter,  "Min Filter");
const Property<erhe::graphics::Filter>               Material::detail_blend_texture_mag_filter_property     = slot_sampler_enum ("detail_blend_texture_mag_filter",     &Material_texture_samplers::detail_blend, "Detail Blend Sampler", Slot_lighting::any, c_filter_enum_info,               Material_sampler_state{}.mag_filter,  "Mag Filter");
const Property<erhe::graphics::Sampler_mipmap_mode>  Material::detail_blend_texture_mipmap_mode_property    = slot_sampler_enum ("detail_blend_texture_mipmap_mode",    &Material_texture_samplers::detail_blend, "Detail Blend Sampler", Slot_lighting::any, c_sampler_mipmap_mode_enum_info,  Material_sampler_state{}.mipmap_mode, "Mipmap Mode");
const Property<float>                                Material::detail_blend_texture_max_anisotropy_property = slot_sampler_float("detail_blend_texture_max_anisotropy", &Material_texture_samplers::detail_blend, "Detail Blend Sampler", Slot_lighting::any, Material_sampler_state{}.max_anisotropy, 1.0f, 16.0f, "Max Anisotropy", false);
const Property<float>                                Material::detail_blend_texture_lod_bias_property       = slot_sampler_float("detail_blend_texture_lod_bias",       &Material_texture_samplers::detail_blend, "Detail Blend Sampler", Slot_lighting::any, Material_sampler_state{}.lod_bias, -4.0f, 4.0f, "LOD Bias", true);

namespace {

// The seven sampler properties of one slot, for the mirror, the seed and
// set_data.
class Slot_sampler_properties
{
public:
    const Property<erhe::graphics::Sampler_address_mode>& wrap_u;
    const Property<erhe::graphics::Sampler_address_mode>& wrap_v;
    const Property<erhe::graphics::Filter>&               min_filter;
    const Property<erhe::graphics::Filter>&               mag_filter;
    const Property<erhe::graphics::Sampler_mipmap_mode>&  mipmap_mode;
    const Property<float>&                                max_anisotropy;
    const Property<float>&                                lod_bias;
};

auto sampler_properties_of(const Material_texture_samplers& samplers, const Material_texture_sampler& slot) -> const Slot_sampler_properties*
{
    static const Slot_sampler_properties c_base_color        {Material::base_color_texture_wrap_u_property,         Material::base_color_texture_wrap_v_property,         Material::base_color_texture_min_filter_property,         Material::base_color_texture_mag_filter_property,         Material::base_color_texture_mipmap_mode_property,         Material::base_color_texture_max_anisotropy_property,         Material::base_color_texture_lod_bias_property};
    static const Slot_sampler_properties c_metallic_roughness{Material::metallic_roughness_texture_wrap_u_property, Material::metallic_roughness_texture_wrap_v_property, Material::metallic_roughness_texture_min_filter_property, Material::metallic_roughness_texture_mag_filter_property, Material::metallic_roughness_texture_mipmap_mode_property, Material::metallic_roughness_texture_max_anisotropy_property, Material::metallic_roughness_texture_lod_bias_property};
    static const Slot_sampler_properties c_normal            {Material::normal_texture_wrap_u_property,             Material::normal_texture_wrap_v_property,             Material::normal_texture_min_filter_property,             Material::normal_texture_mag_filter_property,             Material::normal_texture_mipmap_mode_property,             Material::normal_texture_max_anisotropy_property,             Material::normal_texture_lod_bias_property};
    static const Slot_sampler_properties c_occlusion         {Material::occlusion_texture_wrap_u_property,          Material::occlusion_texture_wrap_v_property,          Material::occlusion_texture_min_filter_property,          Material::occlusion_texture_mag_filter_property,          Material::occlusion_texture_mipmap_mode_property,          Material::occlusion_texture_max_anisotropy_property,          Material::occlusion_texture_lod_bias_property};
    static const Slot_sampler_properties c_emissive          {Material::emissive_texture_wrap_u_property,           Material::emissive_texture_wrap_v_property,           Material::emissive_texture_min_filter_property,           Material::emissive_texture_mag_filter_property,           Material::emissive_texture_mipmap_mode_property,           Material::emissive_texture_max_anisotropy_property,           Material::emissive_texture_lod_bias_property};
    static const Slot_sampler_properties c_detail_blend      {Material::detail_blend_texture_wrap_u_property,       Material::detail_blend_texture_wrap_v_property,       Material::detail_blend_texture_min_filter_property,       Material::detail_blend_texture_mag_filter_property,       Material::detail_blend_texture_mipmap_mode_property,       Material::detail_blend_texture_max_anisotropy_property,       Material::detail_blend_texture_lod_bias_property};
    if (&slot == &samplers.base_color)         { return &c_base_color; }
    if (&slot == &samplers.metallic_roughness) { return &c_metallic_roughness; }
    if (&slot == &samplers.normal)             { return &c_normal; }
    if (&slot == &samplers.occlusion)          { return &c_occlusion; }
    if (&slot == &samplers.emissive)           { return &c_emissive; }
    if (&slot == &samplers.detail_blend)       { return &c_detail_blend; }
    return nullptr;
}

// Writes `state` through the slot's properties: a field at its default
// clears the local value (so a folder value shows through), any other
// value becomes local.
void apply_sampler_state(Material& material, const Slot_sampler_properties& properties, const Material_sampler_state& state)
{
    const Material_sampler_state defaults{};
    const auto apply = [&material]<typename T>(const Property<T>& property, const T value, const T default_value) {
        if (value != default_value) {
            material.set_value(property, value);
        } else {
            material.clear_value(property);
        }
    };
    apply(properties.wrap_u,         state.wrap_u,         defaults.wrap_u);
    apply(properties.wrap_v,         state.wrap_v,         defaults.wrap_v);
    apply(properties.min_filter,     state.min_filter,     defaults.min_filter);
    apply(properties.mag_filter,     state.mag_filter,     defaults.mag_filter);
    apply(properties.mipmap_mode,    state.mipmap_mode,    defaults.mipmap_mode);
    apply(properties.max_anisotropy, state.max_anisotropy, defaults.max_anisotropy);
    apply(properties.lod_bias,       state.lod_bias,       defaults.lod_bias);
}

// Mirrors the changed sampler property into the slot state; false when
// `changed` is not one of the slot's sampler properties.
auto mirror_sampler_state(const Material& material, const Slot_sampler_properties& properties, const erhe::property::Dependency_property* changed, Material_sampler_state& state) -> bool
{
    if (changed == properties.wrap_u.get_ptr())         { state.wrap_u         = material.get_value(properties.wrap_u);         return true; }
    if (changed == properties.wrap_v.get_ptr())         { state.wrap_v         = material.get_value(properties.wrap_v);         return true; }
    if (changed == properties.min_filter.get_ptr())     { state.min_filter     = material.get_value(properties.min_filter);     return true; }
    if (changed == properties.mag_filter.get_ptr())     { state.mag_filter     = material.get_value(properties.mag_filter);     return true; }
    if (changed == properties.mipmap_mode.get_ptr())    { state.mipmap_mode    = material.get_value(properties.mipmap_mode);    return true; }
    if (changed == properties.max_anisotropy.get_ptr()) { state.max_anisotropy = material.get_value(properties.max_anisotropy); return true; }
    if (changed == properties.lod_bias.get_ptr())       { state.lod_bias       = material.get_value(properties.lod_bias);       return true; }
    return false;
}

} // anonymous namespace

auto to_sampler_create_info(const Material_sampler_state& state) -> erhe::graphics::Sampler_create_info
{
    return erhe::graphics::Sampler_create_info{
        .min_filter     = state.min_filter,
        .mag_filter     = state.mag_filter,
        .mipmap_mode    = state.mipmap_mode,
        .address_mode   = { state.wrap_u, state.wrap_v, state.wrap_v },
        .lod_bias       = state.lod_bias,
        .max_anisotropy = state.max_anisotropy,
        .debug_label    = "Material sampler"
    };
}

auto sampler_state_from(const erhe::graphics::Sampler_create_info& create_info) -> Material_sampler_state
{
    return Material_sampler_state{
        .wrap_u         = create_info.address_mode[0],
        .wrap_v         = create_info.address_mode[1],
        .min_filter     = create_info.min_filter,
        .mag_filter     = create_info.mag_filter,
        .mipmap_mode    = create_info.mipmap_mode,
        .max_anisotropy = create_info.max_anisotropy,
        .lod_bias       = create_info.lod_bias
    };
}

void Material::set_slot_sampler(const Material_texture_sampler& slot, const Material_sampler_state& state)
{
    const Slot_sampler_properties* properties = sampler_properties_of(m_data.texture_samplers, slot);
    if (properties == nullptr) {
        log_primitive->error("Material '{}': set_slot_sampler with a slot of another material", get_name());
        return;
    }
    const erhe::property::Dependency_object::Change_batch batch{*this};
    apply_sampler_state(*this, *properties, state);
}

namespace {

// The three UV transform properties of one slot, for set_slot_uv_transform.
class Slot_uv_transform_properties
{
public:
    const Property<Texgen_mode>& texgen_mode;
    const Property<float>&       rotation;
    const Property<glm::vec2>&   offset;
    const Property<glm::vec2>&   scale;
};

auto uv_transform_properties_of(const Material_texture_samplers& samplers, const Material_texture_sampler& slot) -> const Slot_uv_transform_properties*
{
    static const Slot_uv_transform_properties c_base_color        {Material::base_color_texture_texgen_mode_property,         Material::base_color_texture_uv_rotation_property,         Material::base_color_texture_uv_offset_property,         Material::base_color_texture_uv_scale_property};
    static const Slot_uv_transform_properties c_metallic_roughness{Material::metallic_roughness_texture_texgen_mode_property, Material::metallic_roughness_texture_uv_rotation_property, Material::metallic_roughness_texture_uv_offset_property, Material::metallic_roughness_texture_uv_scale_property};
    static const Slot_uv_transform_properties c_normal            {Material::normal_texture_texgen_mode_property,             Material::normal_texture_uv_rotation_property,             Material::normal_texture_uv_offset_property,             Material::normal_texture_uv_scale_property};
    static const Slot_uv_transform_properties c_occlusion         {Material::occlusion_texture_texgen_mode_property,          Material::occlusion_texture_uv_rotation_property,          Material::occlusion_texture_uv_offset_property,          Material::occlusion_texture_uv_scale_property};
    static const Slot_uv_transform_properties c_emissive          {Material::emissive_texture_texgen_mode_property,           Material::emissive_texture_uv_rotation_property,           Material::emissive_texture_uv_offset_property,           Material::emissive_texture_uv_scale_property};
    static const Slot_uv_transform_properties c_detail_blend      {Material::detail_blend_texture_texgen_mode_property,       Material::detail_blend_texture_uv_rotation_property,       Material::detail_blend_texture_uv_offset_property,       Material::detail_blend_texture_uv_scale_property};
    if (&slot == &samplers.base_color)         { return &c_base_color; }
    if (&slot == &samplers.metallic_roughness) { return &c_metallic_roughness; }
    if (&slot == &samplers.normal)             { return &c_normal; }
    if (&slot == &samplers.occlusion)          { return &c_occlusion; }
    if (&slot == &samplers.emissive)           { return &c_emissive; }
    if (&slot == &samplers.detail_blend)       { return &c_detail_blend; }
    return nullptr;
}

} // anonymous namespace

void Material::set_slot_uv_transform(const Material_texture_sampler& slot, const float rotation, const glm::vec2& offset, const glm::vec2& scale)
{
    const Slot_uv_transform_properties* properties = uv_transform_properties_of(m_data.texture_samplers, slot);
    if (properties == nullptr) {
        log_primitive->error("Material '{}': set_slot_uv_transform with a slot of another material", get_name());
        return;
    }
    const erhe::property::Dependency_object::Change_batch batch{*this};
    if (rotation != 0.0f)                { set_value(properties->rotation, rotation); } else { clear_value(properties->rotation); }
    if (offset != glm::vec2{0.0f, 0.0f}) { set_value(properties->offset,   offset);   } else { clear_value(properties->offset);   }
    if (scale  != glm::vec2{1.0f, 1.0f}) { set_value(properties->scale,    scale);    } else { clear_value(properties->scale);    }
}

void Material::set_slot_texgen_mode(const Material_texture_sampler& slot, const Texgen_mode texgen_mode)
{
    const Slot_uv_transform_properties* properties = uv_transform_properties_of(m_data.texture_samplers, slot);
    if (properties == nullptr) {
        log_primitive->error("Material '{}': set_slot_texgen_mode with a slot of another material", get_name());
        return;
    }
    if (texgen_mode != Texgen_mode::uv0) {
        set_value(properties->texgen_mode, texgen_mode);
    } else {
        clear_value(properties->texgen_mode);
    }
}

// The registration a slot's Texture_reference needs to reach this material
// when the texture it resolves to changes (a texture graph bake). A slot
// binds and unbinds through on_property_changed, so these two are only for
// the whole-object events the property store does not announce: a copy and
// the destructor.
void Material::register_slot_texture_users()
{
    const Material_texture_samplers& slots = m_data.texture_samplers;
    for (const Material_texture_sampler* slot : {&slots.base_color, &slots.metallic_roughness, &slots.normal, &slots.occlusion, &slots.emissive, &slots.detail_blend}) {
        if (slot->texture_reference) {
            slot->texture_reference->add_user(*this);
        }
    }
}

void Material::unregister_slot_texture_users()
{
    const Material_texture_samplers& slots = m_data.texture_samplers;
    for (const Material_texture_sampler* slot : {&slots.base_color, &slots.metallic_roughness, &slots.normal, &slots.occlusion, &slots.emissive, &slots.detail_blend}) {
        if (slot->texture_reference) {
            slot->texture_reference->remove_user(*this);
        }
    }
}

Material::Material() = default;

Material::Material(const Material& other)
    : Item{other}
    , m_data{other.m_data}
    , m_layer_materials{other.m_layer_materials}
    , m_terrain_uv_scale{other.m_terrain_uv_scale}
    , m_layer_wetness{other.m_layer_wetness}
    , m_macro_variation{other.m_macro_variation}
{
    register_slot_texture_users();
}

Material& Material::operator=(const Material& other)
{
    if (this == &other) {
        return *this;
    }
    unregister_slot_texture_users();
    Item::operator=(other);
    m_data            = other.m_data;
    m_layer_materials = other.m_layer_materials;
    m_terrain_uv_scale = other.m_terrain_uv_scale;
    m_layer_wetness    = other.m_layer_wetness;
    m_macro_variation  = other.m_macro_variation;
    register_slot_texture_users();
    ++m_change_serial;
    return *this;
}

Material::~Material() noexcept
{
    unregister_slot_texture_users();
}

Material::Material(const Material_create_info& create_info)
    : Item{create_info.name}
{
    set_values(create_info.values);
    // The slot fields of the create info become local values through the
    // property store, so the slot mirrors and the reference registrations are
    // the ones on_property_changed made.
    set_data(create_info.data);
    enable_flag_bits(erhe::Item_flags::show_in_ui);
}

void Material::on_referenced_texture_changed()
{
    notify_texture_rebaked();
}

void Material::notify_texture_rebaked()
{
    ++m_change_serial;
}

void Material::set_layer_materials(const Layer_materials& layer_materials)
{
    for (const std::shared_ptr<Material>& layer : layer_materials) {
        ERHE_VERIFY(layer.get() != this);
    }
    if (layer_materials == m_layer_materials) {
        return;
    }
    m_layer_materials = layer_materials;
    ++m_change_serial;
}

auto Material::get_layer_materials() const -> const Layer_materials&
{
    return m_layer_materials;
}

void Material::set_terrain_uv_scale(const float scale)
{
    ERHE_VERIFY(std::isfinite(scale) && (scale > 0.0f));
    if (scale == m_terrain_uv_scale) {
        return;
    }
    m_terrain_uv_scale = scale;
    ++m_change_serial;
}

auto Material::get_terrain_uv_scale() const -> float
{
    return m_terrain_uv_scale;
}

void Material::set_layer_wetness(const Layer_wetness& wetness)
{
    const auto is_unit = [](const float value) -> bool { return std::isfinite(value) && (value >= 0.0f) && (value <= 1.0f); };
    ERHE_VERIFY(is_unit(wetness.roughness) && is_unit(wetness.darkening));
    if (wetness == m_layer_wetness) {
        return;
    }
    m_layer_wetness = wetness;
    ++m_change_serial;
}

auto Material::get_layer_wetness() const -> const Layer_wetness&
{
    return m_layer_wetness;
}

void Material::set_macro_variation(const Macro_variation& macro_variation)
{
    const auto is_unit = [](const float value) -> bool { return std::isfinite(value) && (value >= 0.0f) && (value <= 1.0f); };
    const auto is_scale = [](const float value) -> bool { return std::isfinite(value) && (value > 0.0f); };
    for (const glm::vec3& color : {macro_variation.color_0, macro_variation.color_1}) {
        ERHE_VERIFY(is_unit(color.r) && is_unit(color.g) && is_unit(color.b));
    }
    ERHE_VERIFY(is_scale(macro_variation.scale_0) && is_scale(macro_variation.scale_1) && is_unit(macro_variation.strength));
    if (macro_variation == m_macro_variation) {
        return;
    }
    m_macro_variation = macro_variation;
    ++m_change_serial;
}

auto Material::get_macro_variation() const -> const Macro_variation&
{
    return m_macro_variation;
}

auto operator==(const Macro_variation& lhs, const Macro_variation& rhs) -> bool
{
    return
        (lhs.mode == rhs.mode) && (lhs.color_0 == rhs.color_0) && (lhs.color_1 == rhs.color_1) &&
        (lhs.scale_0 == rhs.scale_0) && (lhs.scale_1 == rhs.scale_1) && (lhs.strength == rhs.strength);
}

auto operator!=(const Macro_variation& lhs, const Macro_variation& rhs) -> bool
{
    return !(lhs == rhs);
}

auto operator==(const Layer_wetness& lhs, const Layer_wetness& rhs) -> bool
{
    return (lhs.source == rhs.source) && (lhs.roughness == rhs.roughness) && (lhs.darkening == rhs.darkening);
}

auto operator!=(const Layer_wetness& lhs, const Layer_wetness& rhs) -> bool
{
    return !(lhs == rhs);
}

auto Material::has_layer_materials() const -> bool
{
    for (const std::shared_ptr<Material>& layer : m_layer_materials) {
        if (layer) {
            return true;
        }
    }
    return false;
}

// Advances the change serial - every property of a material is a record or
// shader variant input - and mirrors a changed slot property's effective
// value (local, inherited or default) into the Material_data slot the
// per-frame readers use.
void Material::on_property_changed(const erhe::property::Property_changed_args& args)
{
    ++m_change_serial;
    const erhe::property::Dependency_property* const changed = &args.property;
    const auto mirror_slot = [this, changed](
        Material_texture_sampler&         slot,
        const Property<Object_reference>& texture_property,
        const Property<Texgen_mode>&      texgen_mode_property,
        const Property<float>&            rotation_property,
        const Property<glm::vec2>&        offset_property,
        const Property<glm::vec2>&        scale_property
    ) -> bool {
        if (changed == texture_property.get_ptr()) {
            // The reference this slot holds is what tells the material that a
            // texture graph re-baked behind it, so the registration follows
            // the binding.
            const std::shared_ptr<erhe::graphics::Texture_reference> texture_reference = Slot_traits::from_value(get_value(texture_property));
            if (texture_reference != slot.texture_reference) {
                if (slot.texture_reference) {
                    slot.texture_reference->remove_user(*this);
                }
                slot.texture_reference = texture_reference;
                if (slot.texture_reference) {
                    slot.texture_reference->add_user(*this);
                }
            }
            return true;
        }
        if (changed == texgen_mode_property.get_ptr()) { slot.texgen_mode       = get_value(texgen_mode_property); return true; }
        if (changed == rotation_property.get_ptr())    { slot.rotation          = get_value(rotation_property);    return true; }
        if (changed == offset_property.get_ptr())      { slot.offset            = get_value(offset_property);      return true; }
        if (changed == scale_property.get_ptr())       { slot.scale             = get_value(scale_property);       return true; }
        return mirror_sampler_state(*this, *sampler_properties_of(m_data.texture_samplers, slot), changed, slot.sampler);
    };
    if (mirror_slot(m_data.texture_samplers.base_color,         base_color_texture_property,         base_color_texture_texgen_mode_property,         base_color_texture_uv_rotation_property,         base_color_texture_uv_offset_property,         base_color_texture_uv_scale_property)) { return; }
    if (mirror_slot(m_data.texture_samplers.metallic_roughness, metallic_roughness_texture_property, metallic_roughness_texture_texgen_mode_property, metallic_roughness_texture_uv_rotation_property, metallic_roughness_texture_uv_offset_property, metallic_roughness_texture_uv_scale_property)) { return; }
    if (mirror_slot(m_data.texture_samplers.normal,             normal_texture_property,             normal_texture_texgen_mode_property,             normal_texture_uv_rotation_property,             normal_texture_uv_offset_property,             normal_texture_uv_scale_property)) { return; }
    if (mirror_slot(m_data.texture_samplers.occlusion,          occlusion_texture_property,          occlusion_texture_texgen_mode_property,          occlusion_texture_uv_rotation_property,          occlusion_texture_uv_offset_property,          occlusion_texture_uv_scale_property)) { return; }
    if (mirror_slot(m_data.texture_samplers.emissive,           emissive_texture_property,           emissive_texture_texgen_mode_property,           emissive_texture_uv_rotation_property,           emissive_texture_uv_offset_property,           emissive_texture_uv_scale_property)) { return; }
    if (mirror_slot(m_data.texture_samplers.detail_blend,       detail_blend_texture_property,       detail_blend_texture_texgen_mode_property,       detail_blend_texture_uv_rotation_property,       detail_blend_texture_uv_offset_property,       detail_blend_texture_uv_scale_property)) { return; }
}

Material::Material(const std::string_view name)
    : Item{name}
{
    enable_flag_bits(erhe::Item_flags::show_in_ui);
}

namespace {

auto to_reference(const std::shared_ptr<erhe::graphics::Texture_reference>& texture) -> Object_reference
{
    return Object_reference{std::dynamic_pointer_cast<erhe::property::Dependency_object>(texture)};
}

} // anonymous namespace

void Material::set_base_color_texture        (const std::shared_ptr<erhe::graphics::Texture_reference>& texture) { set_value(base_color_texture_property,         to_reference(texture)); }
void Material::set_metallic_roughness_texture(const std::shared_ptr<erhe::graphics::Texture_reference>& texture) { set_value(metallic_roughness_texture_property, to_reference(texture)); }
void Material::set_normal_texture            (const std::shared_ptr<erhe::graphics::Texture_reference>& texture) { set_value(normal_texture_property,             to_reference(texture)); }
void Material::set_occlusion_texture         (const std::shared_ptr<erhe::graphics::Texture_reference>& texture) { set_value(occlusion_texture_property,          to_reference(texture)); }
void Material::set_emissive_texture          (const std::shared_ptr<erhe::graphics::Texture_reference>& texture) { set_value(emissive_texture_property,           to_reference(texture)); }
void Material::set_detail_blend_texture      (const std::shared_ptr<erhe::graphics::Texture_reference>& texture) { set_value(detail_blend_texture_property,       to_reference(texture)); }

auto Material::get_slot_texture_property(const Material_texture_sampler& slot) const -> const Property<Object_reference>*
{
    const Material_texture_samplers& s = m_data.texture_samplers;
    if (&slot == &s.base_color)         { return &base_color_texture_property;         }
    if (&slot == &s.metallic_roughness) { return &metallic_roughness_texture_property; }
    if (&slot == &s.normal)             { return &normal_texture_property;             }
    if (&slot == &s.occlusion)          { return &occlusion_texture_property;          }
    if (&slot == &s.emissive)           { return &emissive_texture_property;           }
    if (&slot == &s.detail_blend)       { return &detail_blend_texture_property;       }
    return nullptr;
}

void Material::set_slot_texture(const Material_texture_sampler& slot, const std::shared_ptr<erhe::graphics::Texture_reference>& texture)
{
    const Property<Object_reference>* property = get_slot_texture_property(slot);
    if (property == nullptr) {
        log_primitive->error("Material '{}': set_slot_texture with a slot of another material", get_name());
        return;
    }
    set_value(*property, to_reference(texture));
}

void Material::set_data(const Material_data& new_data)
{
    const erhe::property::Dependency_object::Change_batch batch{*this};
    const auto apply_slot = [this](
        const Material_texture_sampler&   slot,
        const Material_texture_sampler&   new_slot,
        const Property<Object_reference>& texture_property,
        const Property<Texgen_mode>&      texgen_mode_property,
        const Property<float>&            rotation_property,
        const Property<glm::vec2>&        offset_property,
        const Property<glm::vec2>&        scale_property
    ) {
        // A snapshot cannot say "inherit": a slot field at its default
        // (an unbound texture, an identity transform) clears the local value
        // so a folder value shows through; any other value becomes local.
        // The same rule seeds a material from its create info.
        if (new_slot.texture_reference) {
            set_value(texture_property, to_reference(new_slot.texture_reference));
        } else {
            clear_value(texture_property);
        }
        if (new_slot.texgen_mode != Texgen_mode::uv0) { set_value(texgen_mode_property, new_slot.texgen_mode); } else { clear_value(texgen_mode_property); }
        if (new_slot.rotation != 0.0f)                { set_value(rotation_property,    new_slot.rotation);    } else { clear_value(rotation_property);    }
        if (new_slot.offset != glm::vec2{0.0f, 0.0f}) { set_value(offset_property,      new_slot.offset);      } else { clear_value(offset_property);      }
        if (new_slot.scale  != glm::vec2{1.0f, 1.0f}) { set_value(scale_property,       new_slot.scale);       } else { clear_value(scale_property);       }
        apply_sampler_state(*this, *sampler_properties_of(m_data.texture_samplers, slot), new_slot.sampler);
    };
    apply_slot(m_data.texture_samplers.base_color,           new_data.texture_samplers.base_color,               base_color_texture_property,            base_color_texture_texgen_mode_property,            base_color_texture_uv_rotation_property,           base_color_texture_uv_offset_property,           base_color_texture_uv_scale_property);
    apply_slot(m_data.texture_samplers.metallic_roughness,   new_data.texture_samplers.metallic_roughness,       metallic_roughness_texture_property,    metallic_roughness_texture_texgen_mode_property,    metallic_roughness_texture_uv_rotation_property,   metallic_roughness_texture_uv_offset_property,   metallic_roughness_texture_uv_scale_property);
    apply_slot(m_data.texture_samplers.normal,               new_data.texture_samplers.normal,                   normal_texture_property,                normal_texture_texgen_mode_property,                normal_texture_uv_rotation_property,               normal_texture_uv_offset_property,               normal_texture_uv_scale_property);
    apply_slot(m_data.texture_samplers.occlusion,            new_data.texture_samplers.occlusion,                occlusion_texture_property,             occlusion_texture_texgen_mode_property,             occlusion_texture_uv_rotation_property,            occlusion_texture_uv_offset_property,            occlusion_texture_uv_scale_property);
    apply_slot(m_data.texture_samplers.emissive,             new_data.texture_samplers.emissive,                 emissive_texture_property,              emissive_texture_texgen_mode_property,              emissive_texture_uv_rotation_property,             emissive_texture_uv_offset_property,             emissive_texture_uv_scale_property);
    apply_slot(m_data.texture_samplers.detail_blend,         new_data.texture_samplers.detail_blend,             detail_blend_texture_property,          detail_blend_texture_texgen_mode_property,          detail_blend_texture_uv_rotation_property,         detail_blend_texture_uv_offset_property,         detail_blend_texture_uv_scale_property);
}

namespace {

template <typename Read>
[[nodiscard]] auto read_material_values(const Read& read) -> Material_values
{
    return Material_values{
        .base_color                         = read(Material::base_color_property),
        .opacity                            = read(Material::opacity_property),
        .roughness                          = read(Material::roughness_property),
        .metallic                           = read(Material::metallic_property),
        .reflectance                        = read(Material::reflectance_property),
        .emissive                           = read(Material::emissive_property),
        .ior                                = read(Material::ior_property),
        .transmission                       = read(Material::transmission_property),
        .normal_texture_scale               = read(Material::normal_texture_scale_property),
        .normal_texture_decode_scale        = read(Material::normal_texture_decode_scale_property),
        .normal_texture_decode_bias         = read(Material::normal_texture_decode_bias_property),
        .normalmap_encoding                 = read(Material::normalmap_encoding_property),
        .occlusion_texture_strength         = read(Material::occlusion_texture_strength_property),
        .occlusion_direct_strength          = read(Material::occlusion_direct_strength_property),
        .metallic_channel                   = read(Material::metallic_channel_property),
        .roughness_channel                  = read(Material::roughness_channel_property),
        .occlusion_channel                  = read(Material::occlusion_channel_property),
        .opacity_channel                    = read(Material::opacity_channel_property),
        .base_color_source                  = read(Material::base_color_source_property),
        .opacity_source                     = read(Material::opacity_source_property),
        .bxdf_model                         = read(Material::bxdf_model_property),
        .blending_mode                      = read(Material::blending_mode_property),
        .double_sided                       = read(Material::double_sided_property),
        .back_base_color                    = read(Material::back_base_color_property),
        .back_roughness                     = read(Material::back_roughness_property),
        .back_reflectance                   = read(Material::back_reflectance_property),
        .diffuse_transmission               = read(Material::diffuse_transmission_property),
        .diffuse_transmission_color         = read(Material::diffuse_transmission_color_property),
        .thickness                          = read(Material::thickness_property),
        .alpha_cutoff                       = read(Material::alpha_cutoff_property),
        .use_circular_brushed_metal         = read(Material::use_circular_brushed_metal_property),
        .circular_brushed_metal_texgen_mode = read(Material::circular_brushed_metal_texgen_mode_property),
        .use_aniso_control                  = read(Material::use_aniso_control_property),
        .detail_blend                       = read(Material::detail_blend_property),
        .detail_blend_weight_channel        = read(Material::detail_blend_weight_channel_property),
        .detail_blend_height_channel        = read(Material::detail_blend_height_channel_property),
        .detail_blend_height_influence      = read(Material::detail_blend_height_influence_property),
        .detail_blend_transition_width      = read(Material::detail_blend_transition_width_property),
        .detail_blend_noise_amount          = read(Material::detail_blend_noise_amount_property),
        .detail_blend_noise_scale           = read(Material::detail_blend_noise_scale_property),
        .detail_blend_noise_space           = read(Material::detail_blend_noise_space_property),
        .layer_height_blend                 = read(Material::layer_height_blend_property)
    };
}

} // anonymous namespace

auto Material::get_values() const -> Material_values
{
    return read_material_values([this](const auto& property) { return get_value(property); });
}

auto Material::get_authored_values() const -> Material_values
{
    return read_material_values([this](const auto& property) { return get_animation_base_value(property); });
}

namespace {

// A whole-Material_values snapshot cannot say "inherit", and a value equal
// to the material's own default (D31) is not an authored one
// (doc/erhe/property_system.md D32): it clears the local value, so a folder or
// style value shows through and an importer that fills every field from a
// file's defaults leaves the property at Value_source::default_value. The
// same rule set_data applies to the texture slots.
template <typename T>
void set_or_clear(Material& material, const erhe::property::Property<T>& property, const T& value)
{
    if (erhe::property::make_value(value) == material.get_default_value(property.get())) {
        static_cast<void>(material.clear_value(property.get()));
    } else {
        material.set_value(property, value);
    }
}

} // anonymous namespace

void Material::set_values(const Material_values& values)
{
    const erhe::property::Dependency_object::Change_batch batch{*this};
    set_or_clear(*this, base_color_property,                         values.base_color);
    set_or_clear(*this, opacity_property,                            values.opacity);
    set_or_clear(*this, roughness_property,                          values.roughness);
    set_or_clear(*this, metallic_property,                           values.metallic);
    set_or_clear(*this, reflectance_property,                        values.reflectance);
    set_or_clear(*this, emissive_property,                           values.emissive);
    set_or_clear(*this, ior_property,                                values.ior);
    set_or_clear(*this, transmission_property,                       values.transmission);
    set_or_clear(*this, normal_texture_scale_property,               values.normal_texture_scale);
    set_or_clear(*this, normal_texture_decode_scale_property,        values.normal_texture_decode_scale);
    set_or_clear(*this, normal_texture_decode_bias_property,         values.normal_texture_decode_bias);
    set_or_clear(*this, normalmap_encoding_property,                 values.normalmap_encoding);
    set_or_clear(*this, occlusion_texture_strength_property,         values.occlusion_texture_strength);
    set_or_clear(*this, occlusion_direct_strength_property,          values.occlusion_direct_strength);
    set_or_clear(*this, metallic_channel_property,                   values.metallic_channel);
    set_or_clear(*this, roughness_channel_property,                  values.roughness_channel);
    set_or_clear(*this, occlusion_channel_property,                  values.occlusion_channel);
    set_or_clear(*this, opacity_channel_property,                    values.opacity_channel);
    set_or_clear(*this, base_color_source_property,                  values.base_color_source);
    set_or_clear(*this, opacity_source_property,                     values.opacity_source);
    set_or_clear(*this, bxdf_model_property,                         values.bxdf_model);
    set_or_clear(*this, blending_mode_property,                      values.blending_mode);
    set_or_clear(*this, double_sided_property,                       values.double_sided);
    set_or_clear(*this, back_base_color_property,                    values.back_base_color);
    set_or_clear(*this, back_roughness_property,                     values.back_roughness);
    set_or_clear(*this, back_reflectance_property,                   values.back_reflectance);
    set_or_clear(*this, diffuse_transmission_property,               values.diffuse_transmission);
    set_or_clear(*this, diffuse_transmission_color_property,         values.diffuse_transmission_color);
    set_or_clear(*this, thickness_property,                          values.thickness);
    set_or_clear(*this, alpha_cutoff_property,                       values.alpha_cutoff);
    set_or_clear(*this, use_circular_brushed_metal_property,         values.use_circular_brushed_metal);
    set_or_clear(*this, circular_brushed_metal_texgen_mode_property, values.circular_brushed_metal_texgen_mode);
    set_or_clear(*this, use_aniso_control_property,                  values.use_aniso_control);
    set_or_clear(*this, detail_blend_property,                       values.detail_blend);
    set_or_clear(*this, detail_blend_weight_channel_property,        values.detail_blend_weight_channel);
    set_or_clear(*this, detail_blend_height_channel_property,        values.detail_blend_height_channel);
    set_or_clear(*this, detail_blend_height_influence_property,      values.detail_blend_height_influence);
    set_or_clear(*this, detail_blend_transition_width_property,      values.detail_blend_transition_width);
    set_or_clear(*this, detail_blend_noise_amount_property,          values.detail_blend_noise_amount);
    set_or_clear(*this, detail_blend_noise_scale_property,           values.detail_blend_noise_scale);
    set_or_clear(*this, detail_blend_noise_space_property,           values.detail_blend_noise_space);
    set_or_clear(*this, layer_height_blend_property,                 values.layer_height_blend);
}

auto Material::to_property_set(const Material_values& values) -> erhe::property::Property_set
{
    using erhe::property::make_value;
    erhe::property::Property_set result;
    result.set(base_color_property,                         make_value(values.base_color));
    result.set(opacity_property,                            make_value(values.opacity));
    result.set(roughness_property,                          make_value(values.roughness));
    result.set(metallic_property,                           make_value(values.metallic));
    result.set(reflectance_property,                        make_value(values.reflectance));
    result.set(emissive_property,                           make_value(values.emissive));
    result.set(ior_property,                                make_value(values.ior));
    result.set(transmission_property,                       make_value(values.transmission));
    result.set(normal_texture_scale_property,               make_value(values.normal_texture_scale));
    result.set(normal_texture_decode_scale_property,        make_value(values.normal_texture_decode_scale));
    result.set(normal_texture_decode_bias_property,         make_value(values.normal_texture_decode_bias));
    result.set(normalmap_encoding_property,                 make_value(values.normalmap_encoding));
    result.set(occlusion_texture_strength_property,         make_value(values.occlusion_texture_strength));
    result.set(occlusion_direct_strength_property,          make_value(values.occlusion_direct_strength));
    result.set(metallic_channel_property,                   make_value(values.metallic_channel));
    result.set(roughness_channel_property,                  make_value(values.roughness_channel));
    result.set(occlusion_channel_property,                  make_value(values.occlusion_channel));
    result.set(opacity_channel_property,                    make_value(values.opacity_channel));
    result.set(base_color_source_property,                  make_value(values.base_color_source));
    result.set(opacity_source_property,                     make_value(values.opacity_source));
    result.set(bxdf_model_property,                         make_value(values.bxdf_model));
    result.set(blending_mode_property,                      make_value(values.blending_mode));
    result.set(double_sided_property,                       make_value(values.double_sided));
    result.set(back_base_color_property,                    make_value(values.back_base_color));
    result.set(back_roughness_property,                     make_value(values.back_roughness));
    result.set(back_reflectance_property,                   make_value(values.back_reflectance));
    result.set(diffuse_transmission_property,               make_value(values.diffuse_transmission));
    result.set(diffuse_transmission_color_property,         make_value(values.diffuse_transmission_color));
    result.set(thickness_property,                          make_value(values.thickness));
    result.set(alpha_cutoff_property,                       make_value(values.alpha_cutoff));
    result.set(use_circular_brushed_metal_property,         make_value(values.use_circular_brushed_metal));
    result.set(circular_brushed_metal_texgen_mode_property, make_value(values.circular_brushed_metal_texgen_mode));
    result.set(use_aniso_control_property,                  make_value(values.use_aniso_control));
    result.set(detail_blend_property,                       make_value(values.detail_blend));
    result.set(detail_blend_weight_channel_property,        make_value(values.detail_blend_weight_channel));
    result.set(detail_blend_height_channel_property,        make_value(values.detail_blend_height_channel));
    result.set(detail_blend_height_influence_property,      make_value(values.detail_blend_height_influence));
    result.set(detail_blend_transition_width_property,      make_value(values.detail_blend_transition_width));
    result.set(detail_blend_noise_amount_property,          make_value(values.detail_blend_noise_amount));
    result.set(detail_blend_noise_scale_property,           make_value(values.detail_blend_noise_scale));
    result.set(detail_blend_noise_space_property,           make_value(values.detail_blend_noise_space));
    result.set(layer_height_blend_property,                 make_value(values.layer_height_blend));
    return result;
}

[[nodiscard]] auto operator==(const Material_texture_sampler& lhs, const Material_texture_sampler& rhs)
{
    return
        (lhs.texture_reference == rhs.texture_reference) &&
        (lhs.sampler           == rhs.sampler          ) &&
        (lhs.texgen_mode       == rhs.texgen_mode      ) &&
        (lhs.rotation          == rhs.rotation         ) &&
        (lhs.offset            == rhs.offset           ) &&
        (lhs.scale             == rhs.scale            );

}
[[nodiscard]] auto operator!=(const Material_texture_sampler& lhs, const Material_texture_sampler& rhs)
{
    return !(lhs == rhs);
}

[[nodiscard]] auto operator==(const Material_texture_samplers& lhs, const Material_texture_samplers& rhs)
{
    return
        (lhs.base_color         == rhs.base_color        ) &&
        (lhs.metallic_roughness == rhs.metallic_roughness) &&
        (lhs.normal             == rhs.normal            ) &&
        (lhs.occlusion          == rhs.occlusion         ) &&
        (lhs.emissive           == rhs.emissive          ) &&
        (lhs.detail_blend       == rhs.detail_blend      );
}

[[nodiscard]] auto operator!=(const Material_texture_samplers& lhs, const Material_texture_samplers& rhs)
{
    return !(lhs == rhs);
}

[[nodiscard]] auto operator==(const Material_values& lhs, const Material_values& rhs) -> bool
{
    return
        (lhs.base_color                         == rhs.base_color                        ) &&
        (lhs.opacity                            == rhs.opacity                           ) &&
        (lhs.roughness                          == rhs.roughness                         ) &&
        (lhs.metallic                           == rhs.metallic                          ) &&
        (lhs.reflectance                        == rhs.reflectance                       ) &&
        (lhs.emissive                           == rhs.emissive                          ) &&
        (lhs.ior                                == rhs.ior                               ) &&
        (lhs.transmission                       == rhs.transmission                      ) &&
        (lhs.normal_texture_scale               == rhs.normal_texture_scale              ) &&
        (lhs.normal_texture_decode_scale        == rhs.normal_texture_decode_scale       ) &&
        (lhs.normal_texture_decode_bias         == rhs.normal_texture_decode_bias        ) &&
        (lhs.normalmap_encoding                 == rhs.normalmap_encoding                ) &&
        (lhs.occlusion_texture_strength         == rhs.occlusion_texture_strength        ) &&
        (lhs.occlusion_direct_strength          == rhs.occlusion_direct_strength         ) &&
        (lhs.metallic_channel                   == rhs.metallic_channel                  ) &&
        (lhs.roughness_channel                  == rhs.roughness_channel                 ) &&
        (lhs.occlusion_channel                  == rhs.occlusion_channel                 ) &&
        (lhs.opacity_channel                    == rhs.opacity_channel                   ) &&
        (lhs.base_color_source                  == rhs.base_color_source                 ) &&
        (lhs.opacity_source                     == rhs.opacity_source                    ) &&
        (lhs.bxdf_model                         == rhs.bxdf_model                        ) &&
        (lhs.blending_mode                      == rhs.blending_mode                     ) &&
        (lhs.double_sided                       == rhs.double_sided                      ) &&
        (lhs.back_base_color                    == rhs.back_base_color                   ) &&
        (lhs.back_roughness                     == rhs.back_roughness                    ) &&
        (lhs.back_reflectance                   == rhs.back_reflectance                  ) &&
        (lhs.diffuse_transmission               == rhs.diffuse_transmission              ) &&
        (lhs.diffuse_transmission_color         == rhs.diffuse_transmission_color        ) &&
        (lhs.thickness                          == rhs.thickness                         ) &&
        (lhs.alpha_cutoff                       == rhs.alpha_cutoff                      ) &&
        (lhs.use_circular_brushed_metal         == rhs.use_circular_brushed_metal        ) &&
        (lhs.circular_brushed_metal_texgen_mode == rhs.circular_brushed_metal_texgen_mode) &&
        (lhs.use_aniso_control                  == rhs.use_aniso_control                 ) &&
        (lhs.detail_blend                       == rhs.detail_blend                      ) &&
        (lhs.detail_blend_weight_channel        == rhs.detail_blend_weight_channel       ) &&
        (lhs.detail_blend_height_channel        == rhs.detail_blend_height_channel       ) &&
        (lhs.detail_blend_height_influence      == rhs.detail_blend_height_influence     ) &&
        (lhs.detail_blend_transition_width      == rhs.detail_blend_transition_width     ) &&
        (lhs.detail_blend_noise_amount          == rhs.detail_blend_noise_amount         ) &&
        (lhs.detail_blend_noise_scale           == rhs.detail_blend_noise_scale          ) &&
        (lhs.detail_blend_noise_space           == rhs.detail_blend_noise_space          ) &&
        (lhs.layer_height_blend                 == rhs.layer_height_blend                );
}

[[nodiscard]] auto operator!=(const Material_values& lhs, const Material_values& rhs) -> bool
{
    return !(lhs == rhs);
}

[[nodiscard]] auto operator==(const Material_data& lhs, const Material_data& rhs) -> bool
{
    return lhs.texture_samplers == rhs.texture_samplers;
}

[[nodiscard]] auto operator!=(const Material_data& lhs, const Material_data& rhs) -> bool
{
    return !(lhs == rhs);
}

[[nodiscard]] auto operator==(const Material& lhs, const Material& rhs) -> bool
{
    return
        (lhs.get_name() == rhs.get_name()) &&
        (lhs.get_data() == rhs.get_data()) &&
        (lhs.get_layer_materials() == rhs.get_layer_materials()) &&
        (lhs.get_layer_wetness() == rhs.get_layer_wetness()) &&
        (lhs.get_macro_variation() == rhs.get_macro_variation()) &&
        (lhs.get_style() == rhs.get_style()) && // D25: the same shared style, or none
        (erhe::property::Property_set::read_local_values(lhs) == erhe::property::Property_set::read_local_values(rhs));
}

[[nodiscard]] auto operator!=(const Material& lhs, const Material& rhs) -> bool
{
    return !(lhs == rhs);
}

auto get_blending_class(const Material* const material) -> Blending_class
{
    const Material_blending_mode blending_mode = (material != nullptr)
        ? material->get_blending_mode()
        : Material_values{}.blending_mode;
    return get_blending_class(blending_mode);
}

} // namespace erhe::primitive
