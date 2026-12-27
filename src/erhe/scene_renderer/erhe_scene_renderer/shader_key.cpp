#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/shadow_extra_casters.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_item/item_flags.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <optional>
#include <sstream>

namespace erhe::scene_renderer {

auto Shader_key_hash::operator()(const Shader_key& key) const noexcept -> std::size_t
{
    return static_cast<std::size_t>(key.get_hash());
}

Shader_key::Shader_key()
{
    std::fill(int_values.begin(), int_values.end(), 0);
}

Shader_key::~Shader_key() noexcept = default;

namespace {

// The words a generic shader reads a run-time axis from (doc/erhe/shader_variants.md "Axis forms").
[[nodiscard]] auto get_axis_word_name(const Shader_axis_info& info) -> std::string
{
    const char* const source = (info.axis_class == Shader_axis_class::primitive) ? "PRIMITIVE" : "ENVIRONMENT";
    return fmt::format("ERHE_{}_AXES_{}", source, info.word);
}

void append_bool_axis_forms(
    std::vector<std::pair<std::string, std::string>>& defines,
    const std::string_view                            name,
    const Shader_axis_info&                           info,
    const bool                                        value,
    const bool                                        run_time
)
{
    if (run_time) {
        defines.emplace_back(fmt::format("ERHE_HAS_{}", name), "1");
        defines.emplace_back(fmt::format("ERHE_IS_{}", name), fmt::format("(({} & {}u) != 0u)", get_axis_word_name(info), 1u << info.shift));
    } else {
        defines.emplace_back(fmt::format("ERHE_HAS_{}", name), value ? "1" : "0");
        defines.emplace_back(fmt::format("ERHE_IS_{}", name), value ? "true" : "false");
    }
}

void append_int_axis_forms(
    std::vector<std::pair<std::string, std::string>>& defines,
    const std::string_view                            name,
    const Shader_axis_info&                           info,
    const uint32_t                                    value,
    const bool                                        run_time
)
{
    const bool enumerated = (info.value_count != 0);
    if (enumerated) {
        defines.emplace_back(
            fmt::format("ERHE_HAS_{}(value)", name),
            run_time ? std::string{"1"} : fmt::format("(ERHE_{} == (value))", name)
        );
    } else {
        defines.emplace_back(fmt::format("ERHE_HAS_{}", name), run_time ? std::string{"1"} : fmt::format("{}", value));
    }
    if (!run_time) {
        defines.emplace_back(fmt::format("ERHE_VALUE_{}", name), fmt::format("{}", value));
    } else if (info.width != 0) {
        defines.emplace_back(
            fmt::format("ERHE_VALUE_{}", name),
            fmt::format("int(({} >> {}u) & {}u)", get_axis_word_name(info), info.shift, (1u << info.width) - 1u)
        );
    } else {
        // A count has no packed bits: the shader names the light block member.
        defines.emplace_back(fmt::format("ERHE_VALUE_{}", name), fmt::format("ERHE_RUNTIME_{}", name));
    }
}

} // anonymous namespace

auto Shader_key::get_defines(const Shader_axis_table& table) const -> std::vector<std::pair<std::string, std::string>>
{
    std::vector<std::pair<std::string, std::string>> defines;
    const bool generic = get(Shader_bool::GENERIC);

    // A run-time axis of a generic shader has no ERHE_<AXIS> define, so an unconverted use fails to compile.
#define ERHE_X(PARAM, CLASS) \
    { \
        const bool run_time = generic && table.is_run_time(Shader_bool::PARAM); \
        if (!run_time && get(Shader_bool::PARAM)) { \
            defines.emplace_back(std::string{"ERHE_" #PARAM}, std::string{"1"}); \
        } \
        append_bool_axis_forms(defines, #PARAM, table.get(Shader_bool::PARAM), get(Shader_bool::PARAM), run_time); \
    }

    ERHE_SHADER_BOOL(ERHE_X)
#undef ERHE_X

    // VERTEX_POSITION_ENCODING, VERTEX_TEXCOORD_ENCODING and VERTEX_TBN_ENCODING
    // are deliberately excluded from the ERHE_<AXIS> defines: they are emitted by
    // Shader_stages_create_info::attributes_source(), which derives them from the
    // vertex format itself. Emitting them here as well would let a hand-built key
    // that forgot an axis produce a *conflicting* redefinition of the macro.
    // They stay in the key for variant hashing and identity (and describe() still
    // shows them - that re-enumerates ERHE_SHADER_INT independently of this).
#define ERHE_X(PARAM, CLASS, VALUE_COUNT) \
    if ((Shader_int::PARAM != Shader_int::OVERDRAW_WEIGHT) || (get(Shader_int::OVERDRAW) == static_cast<uint32_t>(Overdraw_count::cost))) { \
        const bool run_time = generic && table.is_run_time(Shader_int::PARAM); \
        if constexpr ((Shader_int::PARAM != Shader_int::VERTEX_POSITION_ENCODING) && \
            (Shader_int::PARAM != Shader_int::VERTEX_TEXCOORD_ENCODING) && \
            (Shader_int::PARAM != Shader_int::VERTEX_TBN_ENCODING)      && \
            (Shader_int::PARAM != Shader_int::VERTEX_JOINT_WEIGHTS_ENCODING)) { \
            if (!run_time) { \
                defines.emplace_back(std::string{"ERHE_" #PARAM}, fmt::format("{}", get(Shader_int::PARAM))); \
            } \
        } \
        append_int_axis_forms(defines, #PARAM, table.get(Shader_int::PARAM), get(Shader_int::PARAM), run_time); \
    }

    ERHE_SHADER_INT(ERHE_X)
#undef ERHE_X

    // The alpha-tested class make_generic_key() keeps (doc/erhe/shader_variants.md "Generic key"): the modes it
    // has are the only ones ERHE_HAS_MATERIAL_BLENDING_MODE() admits.
    if (generic && table.is_run_time(Shader_int::MATERIAL_BLENDING_MODE) && blending_mode.has_value()) {
        const bool alpha_tested = (blending_mode.value() == erhe::primitive::Material_blending_mode::alpha_test);
        defines.emplace_back(std::string{"ERHE_MATERIAL_ALPHA_TESTED_CLASS"}, alpha_tested ? std::string{"1"} : std::string{"0"});
        const std::vector<std::pair<std::string, std::string>>::iterator has_form = std::find_if(
            defines.begin(),
            defines.end(),
            [](const std::pair<std::string, std::string>& define) -> bool { return define.first == "ERHE_HAS_MATERIAL_BLENDING_MODE(value)"; }
        );
        ERHE_VERIFY(has_form != defines.end());
        const uint32_t alpha_test  = static_cast<uint32_t>(erhe::primitive::Material_blending_mode::alpha_test);
        const uint32_t screen_door = static_cast<uint32_t>(erhe::primitive::Material_blending_mode::screen_door);
        has_form->second = alpha_tested
            ? fmt::format("(((value) == {}) || ((value) == {}))", alpha_test, screen_door)
            : fmt::format("(((value) != {}) && ((value) != {}))", alpha_test, screen_door);
    }

    return defines;
}

namespace {

// The named constants of one int axis (its GLSL names: the shaders compare
// against the same names); nullopt for count and size axes.
[[nodiscard]] auto make_define_constants(const Shader_int axis, std::string define) -> std::optional<erhe::graphics::Shader_define_constants>
{
    using erhe::graphics::Define_constants_kind;
    using erhe::primitive::Bxdf_model;
    using erhe::primitive::Material_blending_mode;
    using erhe::primitive::Normalmap_encoding;
    using erhe::primitive::Texgen_mode;
    using erhe::primitive::to_uint32;
    const auto u = [](const auto value) { return static_cast<uint32_t>(value); };
    const auto make = [&define](std::vector<std::pair<std::string, uint32_t>> constants, const Define_constants_kind kind = Define_constants_kind::value) {
        return erhe::graphics::Shader_define_constants{.define = std::move(define), .kind = kind, .constants = std::move(constants)};
    };
    switch (axis) {
        case Shader_int::BXDF_MODEL: {
            return make({
                {"ERHE_BXDF_MODEL_UNLIT",                    u(Bxdf_model::unlit)},
                {"ERHE_BXDF_MODEL_ISOTROPIC_BRDF",           u(Bxdf_model::isotropic_brdf)},
                {"ERHE_BXDF_MODEL_ANISOTROPIC_BRDF",         u(Bxdf_model::anisotropic_brdf)},
                {"ERHE_BXDF_MODEL_ANISOTROPIC_SLOPE",        u(Bxdf_model::anisotropic_slope)},
                {"ERHE_BXDF_MODEL_ANISOTROPIC_ENGINE_READY", u(Bxdf_model::anisotropic_engine_ready)},
                {"ERHE_BXDF_MODEL_LEAF",                     u(Bxdf_model::leaf)}
            });
        }
        case Shader_int::MATERIAL_BLENDING_MODE: {
            return make({
                {"ERHE_MATERIAL_BLENDING_MODE_OPAQUE",      u(Material_blending_mode::opaque)},
                {"ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND", u(Material_blending_mode::alpha_blend)},
                {"ERHE_MATERIAL_BLENDING_MODE_MULTIPLY",    u(Material_blending_mode::multiply)},
                {"ERHE_MATERIAL_BLENDING_MODE_ADD",         u(Material_blending_mode::add)},
                {"ERHE_MATERIAL_BLENDING_MODE_SUBTRACT",    u(Material_blending_mode::subtract)},
                {"ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR", u(Material_blending_mode::screen_door)},
                {"ERHE_MATERIAL_BLENDING_MODE_ALPHA_TEST",  u(Material_blending_mode::alpha_test)}
            });
        }
        case Shader_int::SHADER_DEBUG: {
            return make({
                {"ERHE_SHADER_DEBUG_NONE", u(Shader_debug::none)},
                {"ERHE_SHADER_DEBUG_VERTEX_NORMAL", u(Shader_debug::vertex_normal)},
                {"ERHE_SHADER_DEBUG_FRAGMENT_NORMAL", u(Shader_debug::fragment_normal)},
                {"ERHE_SHADER_DEBUG_NORMAL_TEXTURE", u(Shader_debug::normal_texture)},
                {"ERHE_SHADER_DEBUG_TANGENT", u(Shader_debug::tangent)},
                {"ERHE_SHADER_DEBUG_VERTEX_TANGENT_W", u(Shader_debug::vertex_tangent_w)},
                {"ERHE_SHADER_DEBUG_BITANGENT", u(Shader_debug::bitangent)},
                {"ERHE_SHADER_DEBUG_TEXCOORD_0", u(Shader_debug::texcoord_0)},
                {"ERHE_SHADER_DEBUG_TEXCOORD_1", u(Shader_debug::texcoord_1)},
                {"ERHE_SHADER_DEBUG_BASE_COLOR_TEXTURE", u(Shader_debug::base_color_texture)},
                {"ERHE_SHADER_DEBUG_VERTEX_COLOR_RGB", u(Shader_debug::vertex_color_rgb)},
                {"ERHE_SHADER_DEBUG_VERTEX_COLOR_ALPHA", u(Shader_debug::vertex_color_alpha)},
                {"ERHE_SHADER_DEBUG_ANISO_STRENGTH", u(Shader_debug::aniso_strength)},
                {"ERHE_SHADER_DEBUG_ANISO_TEXCOORD", u(Shader_debug::aniso_texcoord)},
                {"ERHE_SHADER_DEBUG_VDOTN", u(Shader_debug::vdotn)},
                {"ERHE_SHADER_DEBUG_LDOTN", u(Shader_debug::ldotn)},
                {"ERHE_SHADER_DEBUG_HDOTV", u(Shader_debug::hdotv)},
                {"ERHE_SHADER_DEBUG_JOINT_INDICES", u(Shader_debug::joint_indices)},
                {"ERHE_SHADER_DEBUG_JOINT_WEIGHTS", u(Shader_debug::joint_weights)},
                {"ERHE_SHADER_DEBUG_OMEGA_O", u(Shader_debug::omega_o)},
                {"ERHE_SHADER_DEBUG_OMEGA_I", u(Shader_debug::omega_i)},
                {"ERHE_SHADER_DEBUG_OMEGA_G", u(Shader_debug::omega_g)},
                {"ERHE_SHADER_DEBUG_VERTEX_VALENCY", u(Shader_debug::vertex_valency)},
                {"ERHE_SHADER_DEBUG_POLYGON_EDGE_COUNT", u(Shader_debug::polygon_edge_count)},
                {"ERHE_SHADER_DEBUG_METALLIC", u(Shader_debug::metallic)},
                {"ERHE_SHADER_DEBUG_ROUGHNESS", u(Shader_debug::roughness)},
                {"ERHE_SHADER_DEBUG_OCCLUSION", u(Shader_debug::occlusion)},
                {"ERHE_SHADER_DEBUG_EMISSIVE", u(Shader_debug::emissive)},
                {"ERHE_SHADER_DEBUG_SHADOWMAP_TEXELS", u(Shader_debug::shadowmap_texels)},
                {"ERHE_SHADER_DEBUG_MISC", u(Shader_debug::misc)},
                {"ERHE_SHADER_DEBUG_SHADOW_VISIBILITY", u(Shader_debug::shadow_visibility)},
                {"ERHE_SHADER_DEBUG_VDOTN_DIM", u(Shader_debug::vdotn_dim)},
                {"ERHE_SHADER_DEBUG_TEXCOORD_2", u(Shader_debug::texcoord_2)},
                {"ERHE_SHADER_DEBUG_DDGI_IRRADIANCE", u(Shader_debug::ddgi_irradiance)},
                {"ERHE_SHADER_DEBUG_JOINT_WEIGHT_RAMP", u(Shader_debug::joint_weight_ramp)},
                {"ERHE_SHADER_DEBUG_VDOTN_TINTED", u(Shader_debug::vdotn_tinted)},
                {"ERHE_SHADER_DEBUG_WORLD_POSITION", u(Shader_debug::world_position)},
                {"ERHE_SHADER_DEBUG_BASE_COLOR", u(Shader_debug::base_color)},
                {"ERHE_SHADER_DEBUG_DETAIL_BLEND_WEIGHT", u(Shader_debug::detail_blend_weight)},
                {"ERHE_SHADER_DEBUG_TERRAIN_CHECKER", u(Shader_debug::terrain_checker)},
                {"ERHE_SHADER_DEBUG_TERRAIN_HEIGHT_MAP", u(Shader_debug::terrain_height_map)},
                {"ERHE_SHADER_DEBUG_TERRAIN_LAYER_WEIGHTS", u(Shader_debug::terrain_layer_weights)},
                {"ERHE_SHADER_DEBUG_TERRAIN_LAYER_BLEND_WEIGHTS", u(Shader_debug::terrain_layer_blend_weights)},
                {"ERHE_SHADER_DEBUG_TERRAIN_WALKABILITY", u(Shader_debug::terrain_walkability)},
                {"ERHE_SHADER_DEBUG_NORMAL_CURVATURE", u(Shader_debug::normal_curvature)}
            });
        }
        case Shader_int::SHADOW_FILTER: {
            // PCF kernel width in texels (Forward_renderer::Render_parameters::shadow_filter).
            return make({
                {"ERHE_SHADOW_FILTER_HARD",    0u},
                {"ERHE_SHADOW_FILTER_PCF_2X2", 2u},
                {"ERHE_SHADOW_FILTER_PCF_4X4", 4u},
                {"ERHE_SHADOW_FILTER_PCF_6X6", 6u}
            });
        }
        case Shader_int::SHADOW_BIAS: {
            return make({
                {"ERHE_SHADOW_BIAS_SLOPE_SCALED",   0u},
                {"ERHE_SHADOW_BIAS_RECEIVER_PLANE", 1u},
                {"ERHE_SHADOW_BIAS_NORMAL_OFFSET",  2u}
            });
        }
        case Shader_int::SHADOW_TECHNIQUE: {
            return make({
                {"ERHE_SHADOW_TECHNIQUE_DEPTH",    0u},
                {"ERHE_SHADOW_TECHNIQUE_DISTANCE", 1u}
            });
        }
        case Shader_int::BASE_COLOR_TEXGEN_MODE:
        case Shader_int::METALLIC_ROUGHNESS_TEXGEN_MODE:
        case Shader_int::NORMAL_TEXGEN_MODE:
        case Shader_int::OCCLUSION_TEXGEN_MODE:
        case Shader_int::EMISSIVE_TEXGEN_MODE:
        case Shader_int::CIRCULAR_BRUSHED_METAL_TEXGEN_MODE:
        case Shader_int::DETAIL_BLEND_TEXGEN_MODE: {
            return make({
                {"ERHE_TEXGEN_MODE_UV0",      to_uint32(Texgen_mode::uv0)},
                {"ERHE_TEXGEN_MODE_UV1",      to_uint32(Texgen_mode::uv1)},
                {"ERHE_TEXGEN_MODE_UV2",      to_uint32(Texgen_mode::uv2)},
                {"ERHE_TEXGEN_MODE_WORLD_XY", to_uint32(Texgen_mode::world_xy)},
                {"ERHE_TEXGEN_MODE_WORLD_XZ", to_uint32(Texgen_mode::world_xz)},
                {"ERHE_TEXGEN_MODE_WORLD_YZ", to_uint32(Texgen_mode::world_yz)},
                {"ERHE_TEXGEN_MODE_NODE_XY",  to_uint32(Texgen_mode::node_xy)},
                {"ERHE_TEXGEN_MODE_NODE_XZ",  to_uint32(Texgen_mode::node_xz)},
                {"ERHE_TEXGEN_MODE_NODE_YZ",  to_uint32(Texgen_mode::node_yz)},
                {"ERHE_TEXGEN_MODE_TANGENT",  to_uint32(Texgen_mode::tangent)},
                {"ERHE_TEXGEN_MODE_TERRAIN_UV", to_uint32(Texgen_mode::terrain_uv)}
            });
        }
        case Shader_int::NORMAL_TEXTURE_ENCODING: {
            return make({
                {"ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_THREE_CHANNEL",  to_uint32(Normalmap_encoding::right_handed_three_channel)},
                {"ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_TWO_CHANNEL_GA", to_uint32(Normalmap_encoding::right_handed_two_channel_ga)},
                {"ERHE_NORMALMAP_ENCODING_LEFT_HANDED_THREE_CHANNEL",   to_uint32(Normalmap_encoding::left_handed_three_channel)},
                {"ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_GA",  to_uint32(Normalmap_encoding::left_handed_two_channel_ga)},
                {"ERHE_NORMALMAP_ENCODING_RIGHT_HANDED_TWO_CHANNEL_RG", to_uint32(Normalmap_encoding::right_handed_two_channel_rg)},
                {"ERHE_NORMALMAP_ENCODING_LEFT_HANDED_TWO_CHANNEL_RG",  to_uint32(Normalmap_encoding::left_handed_two_channel_rg)}
            });
        }
        case Shader_int::SPECULAR_ANTI_ALIASING: {
            return make({
                {"ERHE_SPECULAR_ANTI_ALIASING_OFF",               u(Specular_anti_aliasing::off)},
                {"ERHE_SPECULAR_ANTI_ALIASING_NORMAL_KERNEL",     u(Specular_anti_aliasing::normal_kernel)},
                {"ERHE_SPECULAR_ANTI_ALIASING_FINITE_DIFFERENCE", u(Specular_anti_aliasing::finite_difference)}
            });
        }
        case Shader_int::OVERDRAW: {
            return make({
                {"ERHE_OVERDRAW_OFF",        u(Overdraw_count::off)},
                {"ERHE_OVERDRAW_SHADED",     u(Overdraw_count::shaded)},
                {"ERHE_OVERDRAW_RASTERIZED", u(Overdraw_count::rasterized)},
                {"ERHE_OVERDRAW_COST",       u(Overdraw_count::cost)}
            });
        }
        case Shader_int::DETAIL_BLEND_NOISE_SPACE: {
            return make({
                {"ERHE_DETAIL_BLEND_NOISE_SPACE_WORLD", to_uint32(erhe::primitive::Detail_blend_noise_space::world)},
                {"ERHE_DETAIL_BLEND_NOISE_SPACE_NODE",  to_uint32(erhe::primitive::Detail_blend_noise_space::node)}
            });
        }
        case Shader_int::FP16_PATHS: {
            return make({
                {"ERHE_FP16_PATH_MATERIAL",    u(Fp16_path::material)},
                {"ERHE_FP16_PATH_BRDF",        u(Fp16_path::brdf)},
                {"ERHE_FP16_PATH_ACCUMULATE",  u(Fp16_path::accumulate)},
                {"ERHE_FP16_PATH_ATTENUATION", u(Fp16_path::attenuation)},
                {"ERHE_FP16_PATH_VISIBILITY",  u(Fp16_path::visibility)},
                {"ERHE_FP16_PATH_FRAME",       u(Fp16_path::frame)},
                {"ERHE_FP16_PATH_ANISOTROPIC", u(Fp16_path::anisotropic)},
                {"ERHE_FP16_PATH_VERTEX",      u(Fp16_path::vertex)}
            }, Define_constants_kind::bit_mask);
        }
        default: {
            return std::nullopt;
        }
    }
}

} // anonymous namespace

auto Shader_key::get_define_constants() const -> std::vector<erhe::graphics::Shader_define_constants>
{
    std::vector<erhe::graphics::Shader_define_constants> result;
#define ERHE_X(PARAM, CLASS, VALUE_COUNT) \
    if (std::optional<erhe::graphics::Shader_define_constants> constants = make_define_constants(Shader_int::PARAM, "ERHE_" #PARAM); constants.has_value()) { \
        result.push_back(std::move(constants.value())); \
    }

    ERHE_SHADER_INT(ERHE_X)
#undef ERHE_X

    return result;
}

[[nodiscard]] auto Shader_key::get_blending_class() const -> erhe::primitive::Blending_class
{
    // Not value_or(): its argument would construct a Material_values on
    // every call, and this runs per bucket per draw.
    const erhe::primitive::Material_blending_mode mode = blending_mode.has_value()
        ? blending_mode.value()
        : erhe::primitive::Material_values{}.blending_mode;
    return erhe::primitive::get_blending_class(mode);
}

auto Shader_key::describe() const -> std::string
{
    std::stringstream ss;
    if (blending_mode.has_value()) {
        ss << fmt::format("blending_mode = {}\n", c_str(blending_mode.value()));
    }

#define ERHE_X(PARAM, CLASS) \
    if (get(Shader_bool::PARAM)) { \
        ss << "ERHE_" #PARAM " = 1\n"; \
    } else { \
        ss << "// ERHE_" #PARAM " is not defined\n"; \
    }
    ERHE_SHADER_BOOL(ERHE_X)
#undef ERHE_X

#define ERHE_X(PARAM, CLASS, VALUE_COUNT) ss << fmt::format("ERHE_" #PARAM " = {}\n", get(Shader_int::PARAM));
    ERHE_SHADER_INT(ERHE_X)
#undef ERHE_X

    return ss.str();
}

namespace {

[[nodiscard]] auto vertex_format_has_attribute(
    const erhe::dataformat::Vertex_format&         format,
    const erhe::dataformat::Vertex_attribute_usage usage,
    const std::size_t                              usage_index
) -> bool
{
    return format.find_attribute(usage, usage_index).attribute != nullptr;
}

[[nodiscard]] auto sampler_is_bound(const erhe::primitive::Material_texture_sampler& s) -> bool
{
    // A bound texture reference (plain Texture or e.g. a Graph_texture)
    // resolves to a texture the material buffer binds, so it selects the
    // texture-using shader variant.
    return static_cast<bool>(s.texture_reference);
}

// The sampler applies no UV transform: rotation 0, scale 1, offset 0 (glTF
// without KHR_texture_transform). An unbound sampler counts as identity.
[[nodiscard]] auto sampler_has_identity_transform(const erhe::primitive::Material_texture_sampler& s) -> bool
{
    return !sampler_is_bound(s) ||
        ((s.rotation == 0.0f) && (s.scale == glm::vec2{1.0f, 1.0f}) && (s.offset == glm::vec2{0.0f, 0.0f}));
}

// The material's authored normal map encoding with the channel layout of a
// bound KTX2 normal-mode texture (two component X+Y): X in R / Y in G for a
// two-channel GPU format (BC5), X in RGB / Y in A otherwise (RGBA8, ASTC L+A);
// the authored handedness is kept (left handed = Direct3D Y flip).
[[nodiscard]] auto get_normal_texture_encoding(
    const erhe::primitive::Material_texture_sampler& normal_sampler,
    const erhe::primitive::Normalmap_encoding        authored
) -> erhe::primitive::Normalmap_encoding
{
    const erhe::graphics::Texture* normal_texture = normal_sampler.texture_reference->get_referenced_texture();
    if ((normal_texture == nullptr) || !normal_texture->is_two_component_normal()) {
        return authored;
    }
    const bool xy_in_rg = erhe::dataformat::get_component_count(normal_texture->get_pixelformat()) == 2;
    const bool left_handed =
        (authored == erhe::primitive::Normalmap_encoding::left_handed_three_channel) ||
        (authored == erhe::primitive::Normalmap_encoding::left_handed_two_channel_ga) ||
        (authored == erhe::primitive::Normalmap_encoding::left_handed_two_channel_rg);
    return xy_in_rg
        ? (left_handed ? erhe::primitive::Normalmap_encoding::left_handed_two_channel_rg
                       : erhe::primitive::Normalmap_encoding::right_handed_two_channel_rg)
        : (left_handed ? erhe::primitive::Normalmap_encoding::left_handed_two_channel_ga
                       : erhe::primitive::Normalmap_encoding::right_handed_two_channel_ga);
}

[[nodiscard]] auto any_sampler_uses_texgen(const erhe::primitive::Material_texture_samplers& s, const erhe::primitive::Texgen_mode texgen_mode) -> bool
{
    auto uses = [texgen_mode](const erhe::primitive::Material_texture_sampler& sampler) {
        return sampler_is_bound(sampler) && (sampler.texgen_mode == texgen_mode);
    };
    return uses(s.base_color)
        || uses(s.metallic_roughness)
        || uses(s.normal)
        || uses(s.occlusion)
        || uses(s.emissive);
}

} // anonymous namespace

auto Shader_key::derive(
    const erhe::primitive::Material*       material,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Vertex_space                     vertex_space,
    const Vertex_motion                    vertex_motion
) const -> Shader_key
{
    Shader_key key{};
    key.bool_mask  = bool_mask;
    key.int_values = int_values;

    // Assign unconditionally rather than only setting the non-zero case: the line
    // above copies int_values from *this, so a stale non-zero encoding on an
    // environment key would otherwise be carried through. derive(material, nullptr,
    // ...) - the material-identity hash - correspondingly pins it to passthrough,
    // which is what that hash wants.
    key.set(
        Shader_int::VERTEX_POSITION_ENCODING,
        static_cast<uint32_t>(erhe::dataformat::get_vertex_position_encoding(vertex_format))
    );
    key.set(
        Shader_int::VERTEX_TEXCOORD_ENCODING,
        static_cast<uint32_t>(erhe::dataformat::get_vertex_texcoord_encoding(vertex_format))
    );

    const erhe::dataformat::Vertex_tbn_encoding tbn_encoding = erhe::dataformat::get_vertex_tbn_encoding(vertex_format);
    key.set(Shader_int::VERTEX_TBN_ENCODING, static_cast<uint32_t>(tbn_encoding));
    key.set(
        Shader_int::VERTEX_JOINT_WEIGHTS_ENCODING,
        static_cast<uint32_t>(erhe::dataformat::get_vertex_joint_weights_encoding(vertex_format))
    );

    using usage = erhe::dataformat::Vertex_attribute_usage;
    // A quaternion-encoded format has NO normal attribute - the frame lives
    // entirely in the tangent slot - so attribute lookup alone would report the
    // optimized variant as normal-less and silently drop every tangent-space
    // and lit shader feature from it. The encoding is what says both are
    // present.
    const bool has_tbn_quaternion = (tbn_encoding == erhe::dataformat::Vertex_tbn_encoding::quaternion16);
    const bool has_normal_0      = has_tbn_quaternion || ((vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::normal,  erhe::dataformat::normal_attribute));
    const bool has_tangent       = has_tbn_quaternion || ((vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::tangent, 0));
    const bool has_texcoord_0    = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::tex_coord,     0);
    const bool has_texcoord_1    = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::tex_coord,     1);
    const bool has_texcoord_2    = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::tex_coord,     2);
    const bool has_color_0       = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::color,         0);
    const bool has_aniso_control = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::custom,        erhe::dataformat::custom_attribute_aniso_control);
    const bool has_joint_indices = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::joint_indices, 0);
    const bool has_joint_weights = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::joint_weights, 0);
    const bool has_wind_stream   =
        (vertex_format != nullptr) &&
        vertex_format_has_attribute(*vertex_format, usage::custom, erhe::dataformat::custom_attribute_wind_branch_origin) &&
        vertex_format_has_attribute(*vertex_format, usage::custom, erhe::dataformat::custom_attribute_wind_branch_axis) &&
        vertex_format_has_attribute(*vertex_format, usage::custom, erhe::dataformat::custom_attribute_wind_leaf);
    const bool has_layer_weights =
        (vertex_format != nullptr) &&
        vertex_format_has_attribute(*vertex_format, usage::custom, erhe::dataformat::custom_attribute_layer_weights_low) &&
        vertex_format_has_attribute(*vertex_format, usage::custom, erhe::dataformat::custom_attribute_layer_weights_high);
    const bool has_wireframe_stream = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::custom, erhe::dataformat::custom_attribute_wireframe);

    // Skinning: needs both joint attributes AND the mesh actually has a Skin.
    if (has_joint_indices && has_joint_weights && (vertex_space == Vertex_space::skinned)) {
        key.set(Shader_bool::USE_SKINNING, true);
    }
    if (vertex_space == Vertex_space::world) {
        key.set(Shader_bool::WORLD_SPACE_VERTICES, true);
    }
    // A world-space or skinned mesh keeps its rest pose.
    if ((vertex_motion == Vertex_motion::wind) && (vertex_space == Vertex_space::node)) {
        key.set(Shader_bool::USE_WIND, true);
        // The variant cache compiles against the first format of a key, so the stream is an axis of its own.
        if (has_wind_stream) {
            key.set(Shader_bool::USE_WIND_VERTEX_STREAM, true);
        }
    }
    // As the wind stream: a variant without layer materials still compiles against the format that has the weights.
    if (has_layer_weights) {
        key.set(Shader_bool::USE_LAYER_WEIGHT_STREAM, true);
    }
    // The solid wireframe varyings read the expanded fill format's a_custom_4.
    if (has_wireframe_stream) {
        key.set(Shader_bool::USE_WIREFRAME_STREAM, true);
    }

    // Color is always passed through if present
    if (has_color_0) {
        key.set(Shader_bool::USE_VERTEX_VARYING_COLOR, true);
    }

    // Lightmap UVs (channel 2) are not a varying of the primitive key: the
    // scene-level USE_LIGHTMAP environment axis (a lightmap atlas is bound)
    // brings them in on every format that carries them
    // (ERHE_HAS_USE_LIGHTMAP_SAMPLING, erhe_standard_variant.glsl), and the
    // per-primitive lightmap_scale_offset decides which draws sample.

    // A primitive without a material draws with the reserved default
    // material record (Material_set::default_material_slot_index), which
    // Material_buffer writes from the Material_values defaults - an opaque
    // isotropic BRDF with no textures. The variant is derived from those same
    // defaults so the shader that reads the record is the lit one the record
    // describes; leaving the material components unset would pick
    // BXDF_MODEL 0 (unlit) with no normal varying, a different material than
    // the record says.
    {
        static const erhe::primitive::Material_texture_samplers s_no_samplers{};
        // Only the fields the key is derived from are read: get_values()
        // resolves every layered material property, and this runs per
        // material per draw-list change and per prewarmed variant.
        erhe::primitive::Material_values data{};
        if (material != nullptr) {
            data.normalmap_encoding                 = material->get_normalmap_encoding();
            data.bxdf_model                         = material->get_bxdf_model();
            data.blending_mode                      = material->get_blending_mode();
            data.use_circular_brushed_metal         = material->get_use_circular_brushed_metal();
            data.circular_brushed_metal_texgen_mode = material->get_circular_brushed_metal_texgen_mode();
            data.use_aniso_control                  = material->get_use_aniso_control();
            data.detail_blend                       = material->get_detail_blend();
            data.detail_blend_noise_amount          = material->get_detail_blend_noise_amount();
            data.detail_blend_noise_space           = material->get_detail_blend_noise_space();
        }
        const erhe::primitive::Material_texture_samplers& samplers = (material != nullptr) ? material->get_data().texture_samplers : s_no_samplers;

        key.blending_mode = data.blending_mode;

        // Detail blend (doc/erhe/shader_variants.md "Detail blend"): with the
        // switch off no axis of the feature is set and the slot is ignored.
        const bool use_detail_blend_texture = data.detail_blend && sampler_is_bound(samplers.detail_blend);
        const bool use_detail_blend_noise   = data.detail_blend && (data.detail_blend_noise_amount > 0.0f);
        if (data.detail_blend) {
            key.set(Shader_bool::USE_DETAIL_BLEND, true);
        }
        if (use_detail_blend_texture) {
            key.set(Shader_bool::USE_DETAIL_BLEND_TEXTURE, true);
            key.set(Shader_int::DETAIL_BLEND_TEXGEN_MODE, to_uint32(samplers.detail_blend.texgen_mode));
        }
        if (use_detail_blend_noise) {
            key.set(Shader_bool::USE_DETAIL_BLEND_NOISE, true);
            key.set(Shader_int::DETAIL_BLEND_NOISE_SPACE, to_uint32(data.detail_blend_noise_space));
        }

        // Material booleans -- set per bound sampler.
        if (sampler_is_bound(samplers.base_color))        { key.set(Shader_bool::USE_BASE_COLOR_TEXTURE,         true); }
        // Every bound sampler reads its texture at the untransformed
        // texcoord: the shader skips the rotation / scale / offset and
        // does not read those record fields (ERHE_SAMPLE_MATERIAL_TEXTURE
        // in standard.frag). Exact, so every platform takes it.
        if (
            sampler_has_identity_transform(samplers.base_color)         &&
            sampler_has_identity_transform(samplers.metallic_roughness) &&
            sampler_has_identity_transform(samplers.normal)             &&
            sampler_has_identity_transform(samplers.occlusion)          &&
            sampler_has_identity_transform(samplers.emissive)           &&
            (!use_detail_blend_texture || sampler_has_identity_transform(samplers.detail_blend))
        ) {
            key.set(Shader_bool::IDENTITY_TEXTURE_TRANSFORM, true);
        }
        if (sampler_is_bound(samplers.metallic_roughness)){ key.set(Shader_bool::USE_METALLIC_ROUGHNESS_TEXTURE, true); }
        if (sampler_is_bound(samplers.normal))            {
            key.set(Shader_bool::USE_NORMAL_TEXTURE, true);
            // The layout of a KTX2 normal-mode texture travels on the texture, so it stays correct however it is bound.
            key.set(Shader_int::NORMAL_TEXTURE_ENCODING, to_uint32(get_normal_texture_encoding(samplers.normal, data.normalmap_encoding)));
        }
        if (sampler_is_bound(samplers.occlusion))         { key.set(Shader_bool::USE_OCCLUSION_TEXTURE,          true); }
        if (sampler_is_bound(samplers.emissive))          { key.set(Shader_bool::USE_EMISSION_TEXTURE,           true); }

        // Per-texture texcoord set selection, plumbed as compile-time
        // defines. Set only for bound samplers so unbound textures do not
        // contribute extra shader variants (the axis stays 0).
        if (sampler_is_bound(samplers.base_color))        { key.set(Shader_int::BASE_COLOR_TEXGEN_MODE,         to_uint32(samplers.base_color.texgen_mode));         }
        if (sampler_is_bound(samplers.metallic_roughness)){ key.set(Shader_int::METALLIC_ROUGHNESS_TEXGEN_MODE, to_uint32(samplers.metallic_roughness.texgen_mode)); }
        if (sampler_is_bound(samplers.normal))            { key.set(Shader_int::NORMAL_TEXGEN_MODE,             to_uint32(samplers.normal.texgen_mode));             }
        if (sampler_is_bound(samplers.occlusion))         { key.set(Shader_int::OCCLUSION_TEXGEN_MODE,          to_uint32(samplers.occlusion.texgen_mode));          }
        if (sampler_is_bound(samplers.emissive))          { key.set(Shader_int::EMISSIVE_TEXGEN_MODE,           to_uint32(samplers.emissive.texgen_mode));           }
        // A layered material's base color texgen mode is the layers' texture coordinate, bound or not.
        const bool use_layer_materials = has_layer_weights && (material != nullptr) && material->has_layer_materials();
        if (use_layer_materials) {
            key.set(Shader_int::BASE_COLOR_TEXGEN_MODE, to_uint32(samplers.base_color.texgen_mode));
        }

        if (data.use_circular_brushed_metal) {
            key.set(Shader_bool::USE_CIRCULAR_BRUSHED_METAL, true);
            key.set(Shader_int::CIRCULAR_BRUSHED_METAL_TEXGEN_MODE, to_uint32(data.circular_brushed_metal_texgen_mode));
        }
        key.set(Shader_int::BXDF_MODEL,             static_cast<uint32_t>(data.bxdf_model));
        key.set(Shader_int::MATERIAL_BLENDING_MODE, static_cast<uint32_t>(data.blending_mode));

        const bool is_unlit            = data.bxdf_model == erhe::primitive::Bxdf_model::unlit;
        const bool is_anisotropic_brdf =
            (data.bxdf_model == erhe::primitive::Bxdf_model::anisotropic_brdf) ||
            (data.bxdf_model == erhe::primitive::Bxdf_model::anisotropic_slope) ||
            (data.bxdf_model == erhe::primitive::Bxdf_model::anisotropic_engine_ready);

        if (has_normal_0 && !is_unlit) {
            key.set(Shader_bool::USE_VERTEX_VARYING_NORMAL, true);
        }

        // A texgen source is needed when any bound sampler reads it or when
        // the circular-brushed-metal block derives its tangent space from
        // it. The alpha_test / screen_door discard path samples base-color
        // alpha, which is covered by the bound-sampler check.
        auto needs_texgen = [&](const erhe::primitive::Texgen_mode texgen_mode) -> bool {
            return
                any_sampler_uses_texgen(samplers, texgen_mode) ||
                (use_detail_blend_texture && (samplers.detail_blend.texgen_mode == texgen_mode)) ||
                (use_layer_materials && (samplers.base_color.texgen_mode == texgen_mode)) ||
                (
                    data.use_circular_brushed_metal &&
                    (data.circular_brushed_metal_texgen_mode == texgen_mode)
                );
        };

        // Unlit ignores the normal map / anisotropy entirely, and NORMAL
        // above is gated on !is_unlit: an unlit material with a bound
        // normal texture (e.g. exported LOD assets) must not enable the
        // tangent frame or standard.vert's BITANGENT => TANGENT && NORMAL
        // declaration invariant breaks ('bitangent' undeclared). The tangent
        // texgen mode does not appear here: it projects positions onto its
        // own scale-only frame (v_T_scale_only / v_B_scale_only, gated by
        // ERHE_USE_TANGENT_TEXGEN in standard.vert), which is built from the
        // normal and the node scale and needs neither of these varyings.
        const bool needs_tangent_frame =
            !is_unlit &&
            (
                sampler_is_bound(samplers.normal) ||
                is_anisotropic_brdf ||
                data.use_circular_brushed_metal
            );
        if (has_tangent && has_normal_0 && needs_tangent_frame) {
            key.set(Shader_bool::USE_VERTEX_VARYING_TANGENT,   true);
            key.set(Shader_bool::USE_VERTEX_VARYING_BITANGENT, true);
        }
        // terrain_uv reads texcoord 0 scaled by the record's terrain_uv_scale.
        if (has_texcoord_0 && (needs_texgen(erhe::primitive::Texgen_mode::uv0) || needs_texgen(erhe::primitive::Texgen_mode::terrain_uv))) {
            key.set(Shader_bool::USE_VERTEX_VARYING_TEXCOORD0, true);
        }
        if (has_texcoord_1 && needs_texgen(erhe::primitive::Texgen_mode::uv1)) {
            key.set(Shader_bool::USE_VERTEX_VARYING_TEXCOORD1, true);
        }
        if (has_texcoord_2 && needs_texgen(erhe::primitive::Texgen_mode::uv2)) {
            key.set(Shader_bool::USE_VERTEX_VARYING_TEXCOORD2, true);
        }
        // node_* texgen modes read the untransformed node-space position,
        // which the vertex shader forwards as a dedicated varying (world_*
        // modes reuse v_position, which every lit variant already has).
        // The node-space surface noise reads the same varying.
        const bool node_space_noise = use_detail_blend_noise && (data.detail_blend_noise_space == erhe::primitive::Detail_blend_noise_space::node);
        if (needs_texgen(erhe::primitive::Texgen_mode::node_xy) ||
            needs_texgen(erhe::primitive::Texgen_mode::node_xz) ||
            needs_texgen(erhe::primitive::Texgen_mode::node_yz) ||
            node_space_noise)
        {
            key.set(Shader_bool::USE_VERTEX_VARYING_NODE_POSITION, true);
        }

        if (has_aniso_control && data.use_aniso_control) {
            key.set(Shader_bool::USE_VERTEX_VARYING_ANISO_CONTROL, true);
        }

        // The base color times the macro variation, with or without layers (doc/erhe/shader_variants.md "Macro variation").
        if ((material != nullptr) && (material->get_macro_variation().mode == erhe::primitive::Macro_variation_mode::on)) {
            key.set(Shader_bool::USE_MACRO_VARIATION, true);
        }

        // Layer materials mixed by the mesh's weights (doc/erhe/shader_variants.md "Layer materials").
        if (use_layer_materials) {
            key.set(Shader_bool::USE_LAYER_MATERIALS, true);
            // The layers meet by the shared height map of the layered material's own detail blend slot.
            if (material->get_layer_height_blend() && sampler_is_bound(samplers.detail_blend)) {
                key.set(Shader_bool::USE_LAYER_HEIGHT_BLEND, true);
            }
            // The vertex color alpha is the wetness (doc/erhe/shader_variants.md "Layer materials").
            if (has_color_0 && (material->get_layer_wetness().source == erhe::primitive::Layer_wetness_source::vertex_alpha)) {
                key.set(Shader_bool::USE_LAYER_WETNESS, true);
            }
        }
    }

    if (key.get(Shader_int::SHADER_DEBUG) != static_cast<uint32_t>(Shader_debug::none)) {
        apply_shader_debug_varyings(key, vertex_format);
    }

    // The environment's specular anti-aliasing mode reaches only the keys
    // whose shader calls anisotropic_brdf().
    set_specular_anti_aliasing_axis(key, get_specular_anti_aliasing(key));
    // The environment's fp16 paths reach only the lit color variants.
    set_fp16_paths_axis(key, get_fp16_paths(key));

    return key;
}

void apply_shader_debug_varyings(Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format)
{
    // Debug modes visualize raw mesh attributes (normal, tangent,
    // bitangent, texcoords, vertex color, aniso control), so the
    // varyings must reach the fragment shader even when the material
    // would not otherwise request them -- otherwise e.g. the "tangent"
    // mode shows the neutral fallback color on any mesh whose material
    // lacks a normal map / anisotropy. Each set is still gated on the
    // vertex_format carrying the underlying attribute, preserving the
    // ERHE_USE_VERTEX_VARYING_X => ERHE_ATTRIBUTE_a_X invariant. The
    // BITANGENT => TANGENT && NORMAL link-time invariant (bitangent is
    // computed from normal x tangent in standard.vert) is preserved by
    // requiring has_normal_0 for the tangent frame and setting NORMAL
    // alongside it. USE_VERTEX_VARYING_COLOR is set by derive() whenever
    // the format has a color, so vertex-color debug modes are covered.
    using usage = erhe::dataformat::Vertex_attribute_usage;
    const bool has_tbn_quaternion = (erhe::dataformat::get_vertex_tbn_encoding(vertex_format) == erhe::dataformat::Vertex_tbn_encoding::quaternion16);
    const bool has_normal_0       = has_tbn_quaternion || ((vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::normal,  erhe::dataformat::normal_attribute));
    const bool has_tangent        = has_tbn_quaternion || ((vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::tangent, 0));
    const bool has_texcoord_0     = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::tex_coord, 0);
    const bool has_texcoord_1     = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::tex_coord, 1);
    const bool has_texcoord_2     = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::tex_coord, 2);
    const bool has_aniso_control  = (vertex_format != nullptr) && vertex_format_has_attribute(*vertex_format, usage::custom,    erhe::dataformat::custom_attribute_aniso_control);
    if (has_normal_0) {
        key.set(Shader_bool::USE_VERTEX_VARYING_NORMAL, true);
    }
    if (has_tangent && has_normal_0) {
        key.set(Shader_bool::USE_VERTEX_VARYING_TANGENT,   true);
        key.set(Shader_bool::USE_VERTEX_VARYING_BITANGENT, true);
    }
    if (has_texcoord_0) {
        key.set(Shader_bool::USE_VERTEX_VARYING_TEXCOORD0, true);
    }
    if (has_texcoord_1) {
        key.set(Shader_bool::USE_VERTEX_VARYING_TEXCOORD1, true);
    }
    if (has_texcoord_2) {
        key.set(Shader_bool::USE_VERTEX_VARYING_TEXCOORD2, true);
    }
    if (has_aniso_control) {
        key.set(Shader_bool::USE_VERTEX_VARYING_ANISO_CONTROL, true);
    }
}

void apply_shader_bool_force_masks(Shader_key& key, const Shader_bool_mask force_enable, const Shader_bool_mask force_disable)
{
    key.bool_mask |=  force_enable;
    key.bool_mask &= ~force_disable;
    if (!key.get(Shader_bool::USE_WIND)) {
        key.set(Shader_bool::USE_WIND_VERTEX_STREAM, false);
    }
}

void set_fp16_paths_axis(Shader_key& key, const uint32_t mask)
{
    const bool lit_color_variant =
        (key.get(Shader_int::BXDF_MODEL) != static_cast<uint32_t>(erhe::primitive::Bxdf_model::unlit)) &&
        (key.get(Shader_int::SHADER_DEBUG) == static_cast<uint32_t>(Shader_debug::none)) &&
        !key.get(Shader_bool::VARIANT_DEPTH_ONLY) &&
        !key.get(Shader_bool::VARIANT_ID_RENDER) &&
        !key.get(Shader_bool::VARIANT_SHADOW_DISTANCE) &&
        !key.get(Shader_bool::VARIANT_SHADOW_CUBE) &&
        !key.get(Shader_bool::VARIANT_SHADOW_TINT) &&
        !key.get(Shader_bool::VARIANT_POINTS);
    key.set(Shader_int::FP16_PATHS, lit_color_variant ? (mask & fp16_paths_all) : 0u);
}

auto get_fp16_paths(const Shader_key& key) -> uint32_t
{
    return key.get(Shader_int::FP16_PATHS);
}

void set_specular_anti_aliasing_axis(Shader_key& key, const Specular_anti_aliasing mode)
{
    const uint32_t bxdf_model = key.get(Shader_int::BXDF_MODEL);
    const bool     uses_anisotropic_brdf =
        (
            (bxdf_model == static_cast<uint32_t>(erhe::primitive::Bxdf_model::anisotropic_brdf)) ||
            (bxdf_model == static_cast<uint32_t>(erhe::primitive::Bxdf_model::anisotropic_engine_ready))
        ) &&
        key.get(Shader_bool::USE_VERTEX_VARYING_TANGENT) &&
        key.get(Shader_bool::USE_VERTEX_VARYING_BITANGENT);
    const Specular_anti_aliasing value = uses_anisotropic_brdf ? mode : Specular_anti_aliasing::off;
    key.set(Shader_int::SPECULAR_ANTI_ALIASING, static_cast<uint32_t>(value));
}

auto get_specular_anti_aliasing(const Shader_key& key) -> Specular_anti_aliasing
{
    return static_cast<Specular_anti_aliasing>(key.get(Shader_int::SPECULAR_ANTI_ALIASING));
}

auto c_str(const Vertex_space vertex_space) -> const char*
{
    switch (vertex_space) {
        case Vertex_space::node:    return "node";
        case Vertex_space::skinned: return "skinned";
        case Vertex_space::world:   return "world";
        default:                    return "?";
    }
}

auto get_vertex_space(const erhe::scene::Mesh& mesh) -> Vertex_space
{
    if (mesh.skin) {
        return Vertex_space::skinned;
    }
    // A swaying mesh bends in node space; the node path is exact for an identity world_from_node.
    if (mesh.get_wind_response().has_value()) {
        return Vertex_space::node;
    }
    return ((mesh.get_flag_bits() & erhe::Item_flags::world_space) != 0) ? Vertex_space::world : Vertex_space::node;
}

auto c_str(const Vertex_motion vertex_motion) -> const char*
{
    switch (vertex_motion) {
        case Vertex_motion::rest: return "rest";
        case Vertex_motion::wind: return "wind";
        default:                  return "?";
    }
}

auto get_vertex_motion(const erhe::scene::Mesh& mesh) -> Vertex_motion
{
    return mesh.get_wind_response().has_value() ? Vertex_motion::wind : Vertex_motion::rest;
}

auto c_str(const Light_shading light_shading) -> const char*
{
    switch (light_shading) {
        case Light_shading::loops:     return "loops";
        case Light_shading::clustered: return "clustered";
        case Light_shading::automatic: return "automatic";
        default:                       return "?";
    }
}

auto light_type_index(const erhe::scene::Light_type type) -> std::size_t
{
    switch (type) {
        case erhe::scene::Light_type::directional: return 0;
        case erhe::scene::Light_type::spot:        return 1;
        case erhe::scene::Light_type::point:       return 2;
        default:                                   return 3;
    }
}

auto has_solo_light(const std::span<const std::shared_ptr<erhe::scene::Light>> lights, const Light_filter& filter) -> bool
{
    if (filter.solo_flag_bits == 0) {
        return false;
    }
    return std::any_of(
        lights.begin(),
        lights.end(),
        [&filter](const std::shared_ptr<erhe::scene::Light>& light) -> bool {
            return light && ((light->get_flag_bits() & filter.solo_flag_bits) != 0);
        }
    );
}

auto is_light_shaded(const erhe::scene::Light& light, const Light_filter& filter, const bool solo) -> bool
{
    if (!light.is_active()) {
        return false;
    }
    const uint64_t flag_bits = light.get_flag_bits();
    if (solo) {
        return (flag_bits & filter.solo_flag_bits) != 0;
    }
    return (flag_bits & filter.muted_flag_bits) == 0;
}

auto compute_light_layer_partition(
    std::span<const std::shared_ptr<erhe::scene::Light>> lights,
    const Light_count_limits&                            light_count_limits,
    const std::size_t                                    light_array_capacity
) -> Light_layer_partition
{
    ERHE_PROFILE_FUNCTION();

    // Same walk as Light_projections::apply() pass 2 (which uses the counts
    // produced here as its caps): input order, shadow slot first while the
    // light casts shadows and there is room, else an unshadowed slot while
    // there is room, else the light is not shaded.
    const Light_filter& filter = light_count_limits.filter;
    const bool          solo   = has_solo_light(lights, filter);
    Light_layer_partition partition{};
    partition.light_shading = light_count_limits.light_shading;
    if (partition.light_shading == Light_shading::automatic) {
        const std::size_t active_light_count = static_cast<std::size_t>(std::count_if(
            lights.begin(),
            lights.end(),
            [&filter, solo](const std::shared_ptr<erhe::scene::Light>& light) -> bool {
                return light && is_light_shaded(*light, filter, solo);
            }
        ));
        partition.light_shading = (active_light_count > automatic_clustered_light_count)
            ? Light_shading::clustered
            : Light_shading::loops;
    }
    const std::size_t max_shaded_count = std::min(light_count_limits.max_light_count, light_array_capacity);
    // Clustered shades every active light: the unshadowed limits do not apply.
    const bool clustered = (partition.light_shading == Light_shading::clustered);
    auto unshadowed_limit = [&](const std::size_t t) -> std::size_t {
        return clustered ? max_shaded_count : light_count_limits.per_type_unshadowed[t];
    };
    std::size_t shaded_count = 0;
    for (const std::shared_ptr<erhe::scene::Light>& light : lights) {
        if (!light) {
            continue;
        }
        if (!is_light_shaded(*light, filter, solo)) {
            // Inactive light (e.g. a zero-range point light, which reaches
            // nowhere) or one the filter silences contributes nothing, so it is counted in neither the
            // shadow nor the non-shadow bucket and the shader's per-type light
            // loops skip it entirely.
            continue;
        }
        if (shaded_count >= max_shaded_count) {
            break;
        }
        const std::size_t t = light_type_index(light->get_light_type());
        if (light->get_cast_shadow() && (partition.per_type_shadow[t] < light_count_limits.per_type_shadow[t])) {
            ++partition.per_type_shadow[t];
            ++shaded_count;
        } else if (partition.per_type_nonshadow[t] < unshadowed_limit(t)) {
            ++partition.per_type_nonshadow[t];
            ++shaded_count;
        }
    }
    return partition;
}

void set_light_partition_axes(Shader_key& key, const Light_layer_partition& partition)
{
    ERHE_VERIFY(partition.light_shading != Light_shading::automatic);
    const bool clustered = (partition.light_shading == Light_shading::clustered);
    auto count = [clustered](const std::size_t value) -> uint32_t {
        return clustered ? 0u : static_cast<uint32_t>(value);
    };
    key.set(Shader_int::LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED, count(partition.per_type_nonshadow[0]));
    key.set(Shader_int::LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED,     count(partition.per_type_shadow   [0]));
    key.set(Shader_int::LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED,        count(partition.per_type_nonshadow[1]));
    key.set(Shader_int::LIGHT_COUNT_SPOT_SHADOWMAPPED,            count(partition.per_type_shadow   [1]));
    key.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED,       count(partition.per_type_nonshadow[2]));
    key.set(Shader_int::LIGHT_COUNT_POINT_SHADOWMAPPED,           count(partition.per_type_shadow   [2]));
    key.set(Shader_bool::LIGHT_SHADING_CLUSTERED,                 clustered);
}

auto get_shadow_depth_bits_axis(const erhe::dataformat::Format depth_format) -> uint32_t
{
    switch (depth_format) {
        case erhe::dataformat::Format::format_d32_sfloat:
        case erhe::dataformat::Format::format_d32_sfloat_s8_uint: {
            return 32u;
        }
        case erhe::dataformat::Format::format_d16_unorm:
        case erhe::dataformat::Format::format_x8_d24_unorm_pack32:
        case erhe::dataformat::Format::format_d24_unorm_s8_uint: {
            const uint32_t depth_bits = static_cast<uint32_t>(erhe::dataformat::get_depth_size_bits(depth_format));
            ERHE_VERIFY((depth_bits > 0u) && (depth_bits < 32u));
            return depth_bits;
        }
        default: {
            return 0u;
        }
    }
}

auto make_environment_key(const Color_pass_environment& environment) -> Shader_key
{
    Shader_key key{};
    set_light_partition_axes(key, environment.light_partition);
    key.set(Shader_int::SHADER_DEBUG,           static_cast<uint32_t>(environment.shader_debug));
    key.set(Shader_int::OVERDRAW,               static_cast<uint32_t>(environment.overdraw));
    key.set(Shader_int::SHADOW_FILTER,          environment.shadow_filter);
    key.set(Shader_int::SHADOW_BIAS,            environment.shadow_bias);
    key.set(Shader_int::SHADOW_TECHNIQUE,       environment.shadow_technique);
    key.set(Shader_int::SHADOW_DEPTH_BITS,      environment.shadow_depth_bits);
    key.set(Shader_int::SPECULAR_ANTI_ALIASING, static_cast<uint32_t>(environment.specular_anti_aliasing));
    key.set(Shader_int::FP16_PATHS,             environment.fp16_paths);
    key.set(Shader_int::SHADER_MULTIVIEW_COUNT, environment.multiview_count);
    key.set(Shader_bool::USE_DDGI,              environment.ddgi_enabled);
    key.set(Shader_bool::USE_LIGHTMAP,          environment.lightmap_enabled);
    key.set(Shader_bool::FLAT_DRAW_COLOR,       environment.flat_draw_color);
    key.set(Shader_bool::USE_SHADOW_TINT,       environment.shadow_tint_enabled);
    return key;
}

auto make_sdf_raymarch_key(
    const Shader_key&                                       environment_key,
    const std::span<const erhe::primitive::Material* const> materials
) -> Shader_key
{
    using erhe::primitive::Material_texture_samplers;
    using erhe::primitive::Texgen_mode;
    ERHE_VERIFY(!materials.empty());
    // The SDF pass draws single-view contexts only.
    ERHE_VERIFY(environment_key.get(Shader_int::SHADER_MULTIVIEW_COUNT) == 0u);

    // BxDF model and material flags of materials[0]; no vertex format, so no vertex attribute axis.
    Shader_key key = environment_key.derive(materials.front(), nullptr, Vertex_space::node, Vertex_motion::rest);
    key.set(Shader_bool::VARIANT_SDF_RAYMARCH, true);

    // Measurement modes: an SDF draw shades lit and is not counted by the overdraw count.
    key.set(Shader_bool::FLAT_DRAW_COLOR, false);
    key.set(Shader_int::OVERDRAW, static_cast<uint32_t>(Overdraw_count::off));

    // Opaque: no material's blending mode or alpha is read.
    key.blending_mode = erhe::primitive::Material_blending_mode::opaque;
    key.set(Shader_int::MATERIAL_BLENDING_MODE, static_cast<uint32_t>(erhe::primitive::Material_blending_mode::opaque));

    // The texture axes are the union over the materials: the variant supplies
    // the coordinate and the frame, and an unbound slot samples white.
    bool use_base_color         = false;
    bool use_metallic_roughness = false;
    bool use_normal             = false;
    bool use_occlusion          = false;
    bool use_emission           = false;
    bool identity_transform     = true;
    const erhe::primitive::Material* normal_material = nullptr;
    for (const erhe::primitive::Material* material : materials) {
        if (material == nullptr) {
            continue;
        }
        const Material_texture_samplers& samplers = material->get_data().texture_samplers;
        use_base_color         = use_base_color         || sampler_is_bound(samplers.base_color);
        use_metallic_roughness = use_metallic_roughness || sampler_is_bound(samplers.metallic_roughness);
        use_occlusion          = use_occlusion          || sampler_is_bound(samplers.occlusion);
        use_emission           = use_emission           || sampler_is_bound(samplers.emissive);
        if (sampler_is_bound(samplers.normal)) {
            use_normal = true;
            if (normal_material == nullptr) {
                normal_material = material;
            }
        }
        identity_transform =
            identity_transform &&
            sampler_has_identity_transform(samplers.base_color)         &&
            sampler_has_identity_transform(samplers.metallic_roughness) &&
            sampler_has_identity_transform(samplers.normal)             &&
            sampler_has_identity_transform(samplers.occlusion)          &&
            sampler_has_identity_transform(samplers.emissive);
    }
    key.set(Shader_bool::USE_BASE_COLOR_TEXTURE,         use_base_color);
    key.set(Shader_bool::USE_METALLIC_ROUGHNESS_TEXTURE, use_metallic_roughness);
    key.set(Shader_bool::USE_NORMAL_TEXTURE,             use_normal);
    key.set(Shader_bool::USE_OCCLUSION_TEXTURE,          use_occlusion);
    key.set(Shader_bool::USE_EMISSION_TEXTURE,           use_emission);
    key.set(Shader_bool::IDENTITY_TEXTURE_TRANSFORM,     identity_transform);
    // One program decodes one normal map layout: the first material that binds a normal texture gives it.
    key.set(
        Shader_int::NORMAL_TEXTURE_ENCODING,
        (normal_material != nullptr)
            ? to_uint32(get_normal_texture_encoding(normal_material->get_data().texture_samplers.normal, normal_material->get_normalmap_encoding()))
            : 0u
    );

    // Forced off: the features with no SDF form.
    for (const Shader_bool axis : {
        Shader_bool::USE_DETAIL_BLEND,
        Shader_bool::USE_DETAIL_BLEND_TEXTURE,
        Shader_bool::USE_DETAIL_BLEND_NOISE,
        Shader_bool::USE_LAYER_MATERIALS,
        Shader_bool::USE_LAYER_HEIGHT_BLEND,
        Shader_bool::USE_LAYER_WEIGHT_STREAM,
        Shader_bool::USE_WIREFRAME_STREAM,
        Shader_bool::USE_LAYER_WETNESS,
        Shader_bool::USE_MACRO_VARIATION,
        Shader_bool::SOLID_WIREFRAME
    }) {
        key.set(axis, false);
    }
    key.set(Shader_int::DETAIL_BLEND_TEXGEN_MODE, 0u);
    key.set(Shader_int::DETAIL_BLEND_NOISE_SPACE, 0u);
    // ERHE_SELECT_TEXCOORD ignores the mode under the variant: every axis is uv0 so the programs are shared.
    for (const Shader_int axis : {
        Shader_int::BASE_COLOR_TEXGEN_MODE,
        Shader_int::METALLIC_ROUGHNESS_TEXGEN_MODE,
        Shader_int::NORMAL_TEXGEN_MODE,
        Shader_int::OCCLUSION_TEXGEN_MODE,
        Shader_int::EMISSIVE_TEXGEN_MODE,
        Shader_int::CIRCULAR_BRUSHED_METAL_TEXGEN_MODE
    }) {
        key.set(axis, to_uint32(Texgen_mode::uv0));
    }

    // The surface globals the march fills: the normal on a lit model, the
    // tangent frame where the material path reads it (as derive() decides it).
    for (const Shader_bool axis : {
        Shader_bool::USE_VERTEX_VARYING_NORMAL,
        Shader_bool::USE_VERTEX_VARYING_TANGENT,
        Shader_bool::USE_VERTEX_VARYING_BITANGENT,
        Shader_bool::USE_VERTEX_VARYING_TEXCOORD0,
        Shader_bool::USE_VERTEX_VARYING_TEXCOORD1,
        Shader_bool::USE_VERTEX_VARYING_TEXCOORD2,
        Shader_bool::USE_VERTEX_VARYING_NODE_POSITION,
        Shader_bool::USE_VERTEX_VARYING_COLOR,
        Shader_bool::USE_VERTEX_VARYING_ANISO_CONTROL
    }) {
        key.set(axis, false);
    }
    const uint32_t bxdf_model          = key.get(Shader_int::BXDF_MODEL);
    const bool     is_unlit            = (bxdf_model == static_cast<uint32_t>(erhe::primitive::Bxdf_model::unlit));
    const bool     is_anisotropic_brdf =
        (bxdf_model == static_cast<uint32_t>(erhe::primitive::Bxdf_model::anisotropic_brdf)) ||
        (bxdf_model == static_cast<uint32_t>(erhe::primitive::Bxdf_model::anisotropic_slope)) ||
        (bxdf_model == static_cast<uint32_t>(erhe::primitive::Bxdf_model::anisotropic_engine_ready));
    const bool needs_tangent_frame = !is_unlit && (use_normal || is_anisotropic_brdf || key.get(Shader_bool::USE_CIRCULAR_BRUSHED_METAL));
    key.set(Shader_bool::USE_VERTEX_VARYING_NORMAL,    !is_unlit);
    key.set(Shader_bool::USE_VERTEX_VARYING_TANGENT,   needs_tangent_frame);
    key.set(Shader_bool::USE_VERTEX_VARYING_BITANGENT, needs_tangent_frame);

    // The kernel takes screen derivatives of the normal, which a marched hit has not.
    key.set(Shader_int::SPECULAR_ANTI_ALIASING, static_cast<uint32_t>(Specular_anti_aliasing::off));
    return key;
}

auto make_sdf_raymarch_caster_key(const Shadow_extra_caster_map map) -> Shader_key
{
    // As the mesh casters' keys: no environment axis; the march reads no material.
    Shader_key key{};
    key.set(Shader_bool::VARIANT_SDF_RAYMARCH, true);
    switch (map) {
        case Shadow_extra_caster_map::map_2d:    key.set(Shader_bool::VARIANT_DEPTH_ONLY,  true); break;
        case Shadow_extra_caster_map::cube_face: key.set(Shader_bool::VARIANT_SHADOW_CUBE, true); break;
        default: ERHE_FATAL("bad Shadow_extra_caster_map"); break;
    }
    return key;
}

auto make_shadow_occluder_key(
    const erhe::dataformat::Vertex_format* vertex_format,
    const Vertex_space                     vertex_space,
    const Vertex_motion                    vertex_motion
) -> Shader_key
{
    // Derived with no material, so no material bit leaks in.
    const Shader_key full = Shader_key{}.derive(nullptr, vertex_format, vertex_space, vertex_motion);
    Shader_key key{};
    key.set(Shader_bool::USE_SKINNING,            full.get(Shader_bool::USE_SKINNING));
    key.set(Shader_bool::WORLD_SPACE_VERTICES,    full.get(Shader_bool::WORLD_SPACE_VERTICES));
    key.set(Shader_bool::USE_WIND,                full.get(Shader_bool::USE_WIND));
    key.set(Shader_bool::USE_WIND_VERTEX_STREAM,  full.get(Shader_bool::USE_WIND_VERTEX_STREAM));
    key.set(Shader_bool::USE_LAYER_WEIGHT_STREAM, full.get(Shader_bool::USE_LAYER_WEIGHT_STREAM));
    key.set(Shader_int::VERTEX_POSITION_ENCODING, full.get(Shader_int::VERTEX_POSITION_ENCODING));
    return key;
}

auto make_sdf_raymarch_id_key() -> Shader_key
{
    // As the mesh id keys: no environment axis; the fragment writes the draw's id.
    Shader_key key{};
    key.set(Shader_bool::VARIANT_SDF_RAYMARCH, true);
    key.set(Shader_bool::VARIANT_ID_RENDER,    true);
    return key;
}

void fail_shader_axis_words_overflow()
{
    ERHE_FATAL("the run-time shader axes do not fit the packed words");
}

namespace {

[[nodiscard]] auto pack_axes(const Shader_key& key, const Shader_axis_table& table, const Shader_axis_class axis_class) -> Shader_axis_words
{
    Shader_axis_words words{};
    const auto pack = [&words, axis_class](const Shader_axis_info& info, const uint32_t value) {
        if ((info.axis_class != axis_class) || (info.width == 0)) {
            return;
        }
        ERHE_VERIFY(value < info.value_count);
        words[info.word] |= value << info.shift;
    };
    for (std::size_t i = 0; i < shader_bool_axis_count; ++i) {
        pack(table.bool_axes[i], key.get(static_cast<Shader_bool>(i)) ? 1u : 0u);
    }
    for (std::size_t i = 0; i < shader_int_axis_count; ++i) {
        pack(table.int_axes[i], key.get(static_cast<Shader_int>(i)));
    }
    return words;
}

void unpack_axes(const Shader_axis_words& words, Shader_key& key, const Shader_axis_table& table, const Shader_axis_class axis_class)
{
    const auto value_of = [&words](const Shader_axis_info& info) -> uint32_t {
        return (words[info.word] >> info.shift) & ((1u << info.width) - 1u);
    };
    for (std::size_t i = 0; i < shader_bool_axis_count; ++i) {
        const Shader_axis_info& info = table.bool_axes[i];
        if ((info.axis_class == axis_class) && (info.width != 0)) {
            key.set(static_cast<Shader_bool>(i), value_of(info) != 0);
        }
    }
    for (std::size_t i = 0; i < shader_int_axis_count; ++i) {
        const Shader_axis_info& info = table.int_axes[i];
        if ((info.axis_class == axis_class) && (info.width != 0)) {
            key.set(static_cast<Shader_int>(i), value_of(info));
        }
    }
}

} // anonymous namespace

auto pack_primitive_axes(const Shader_key& key, const Shader_axis_table& table) -> Shader_axis_words
{
    return pack_axes(key, table, Shader_axis_class::primitive);
}

auto pack_environment_axes(const Shader_key& key, const Shader_axis_table& table) -> Shader_axis_words
{
    return pack_axes(key, table, Shader_axis_class::environment);
}

void unpack_primitive_axes(const Shader_axis_words& words, Shader_key& key, const Shader_axis_table& table)
{
    unpack_axes(words, key, table, Shader_axis_class::primitive);
}

void unpack_environment_axes(const Shader_axis_words& words, Shader_key& key, const Shader_axis_table& table)
{
    unpack_axes(words, key, table, Shader_axis_class::environment);
}

auto make_environment_axis_words(
    const Shader_key&        environment_key,
    const Shader_bool_mask   force_enable,
    const Shader_bool_mask   force_disable,
    const Shader_axis_table& table
) -> Environment_axis_words
{
    Shader_key effective = environment_key;
    apply_shader_bool_force_masks(effective, force_enable, force_disable);
    return Environment_axis_words{.environment = pack_environment_axes(effective, table)};
}

auto make_generic_key(
    const Shader_key&                      key,
    const erhe::dataformat::Vertex_format* vertex_format,
    const Shader_axis_table&               table
) -> Shader_key
{
    Shader_key generic = key;
    for (std::size_t i = 0; i < shader_bool_axis_count; ++i) {
        const Shader_bool axis = static_cast<Shader_bool>(i);
        if (table.is_run_time(axis)) {
            generic.set(axis, false);
        }
    }
    for (std::size_t i = 0; i < shader_int_axis_count; ++i) {
        const Shader_int axis = static_cast<Shader_int>(i);
        if (table.is_run_time(axis)) {
            generic.set(axis, 0u);
        }
    }
    generic.set(Shader_bool::GENERIC, true);

    // A run-time blending mode leaves the key its alpha-tested class: only that class's shaders discard.
    if (table.is_run_time(Shader_int::MATERIAL_BLENDING_MODE)) {
        const uint32_t mode         = key.get(Shader_int::MATERIAL_BLENDING_MODE);
        const bool     alpha_tested =
            (mode == static_cast<uint32_t>(erhe::primitive::Material_blending_mode::alpha_test)) ||
            (mode == static_cast<uint32_t>(erhe::primitive::Material_blending_mode::screen_door));
        generic.blending_mode = alpha_tested
            ? erhe::primitive::Material_blending_mode::alpha_test
            : erhe::primitive::Material_blending_mode::opaque;
    }

    // A varying whose derive() condition reads a run-time axis is on wherever the format can supply it.
    Shader_key available{};
    apply_shader_debug_varyings(available, vertex_format);
    const auto any_run_time = [&table](const std::initializer_list<Shader_bool> bools, const std::initializer_list<Shader_int> ints) -> bool {
        return
            std::any_of(bools.begin(), bools.end(), [&table](const Shader_bool axis) { return table.is_run_time(axis); }) ||
            std::any_of(ints.begin(), ints.end(), [&table](const Shader_int axis) { return table.is_run_time(axis); });
    };
    const bool debug_run_time  = table.is_run_time(Shader_int::SHADER_DEBUG);
    const bool texgen_run_time = any_run_time(
        {
            Shader_bool::USE_BASE_COLOR_TEXTURE, Shader_bool::USE_METALLIC_ROUGHNESS_TEXTURE, Shader_bool::USE_NORMAL_TEXTURE,
            Shader_bool::USE_OCCLUSION_TEXTURE, Shader_bool::USE_EMISSION_TEXTURE, Shader_bool::USE_DETAIL_BLEND_TEXTURE,
            Shader_bool::USE_LAYER_MATERIALS, Shader_bool::USE_CIRCULAR_BRUSHED_METAL
        },
        {
            Shader_int::BASE_COLOR_TEXGEN_MODE, Shader_int::METALLIC_ROUGHNESS_TEXGEN_MODE, Shader_int::NORMAL_TEXGEN_MODE,
            Shader_int::OCCLUSION_TEXGEN_MODE, Shader_int::EMISSIVE_TEXGEN_MODE, Shader_int::DETAIL_BLEND_TEXGEN_MODE,
            Shader_int::CIRCULAR_BRUSHED_METAL_TEXGEN_MODE
        }
    );
    const bool normal_run_time  = table.is_run_time(Shader_int::BXDF_MODEL);
    const bool tangent_run_time = normal_run_time || any_run_time({Shader_bool::USE_NORMAL_TEXTURE, Shader_bool::USE_CIRCULAR_BRUSHED_METAL}, {});
    const bool node_run_time    = texgen_run_time || any_run_time({Shader_bool::USE_DETAIL_BLEND_NOISE}, {Shader_int::DETAIL_BLEND_NOISE_SPACE});
    const auto turn_on = [&generic, &available, &table, debug_run_time](const Shader_bool varying, const bool run_time_input) {
        if ((run_time_input || debug_run_time) && !table.is_run_time(varying) && available.get(varying)) {
            generic.set(varying, true);
        }
    };
    // standard.vert computes the bitangent from the normal, so a turned on tangent frame brings the normal.
    turn_on(Shader_bool::USE_VERTEX_VARYING_NORMAL,        normal_run_time || (tangent_run_time && available.get(Shader_bool::USE_VERTEX_VARYING_TANGENT)));
    turn_on(Shader_bool::USE_VERTEX_VARYING_TANGENT,       tangent_run_time);
    turn_on(Shader_bool::USE_VERTEX_VARYING_BITANGENT,     tangent_run_time);
    turn_on(Shader_bool::USE_VERTEX_VARYING_TEXCOORD0,     texgen_run_time);
    turn_on(Shader_bool::USE_VERTEX_VARYING_TEXCOORD1,     texgen_run_time);
    turn_on(Shader_bool::USE_VERTEX_VARYING_TEXCOORD2,     texgen_run_time);
    turn_on(Shader_bool::USE_VERTEX_VARYING_ANISO_CONTROL, false);
    // The node position has no vertex attribute of its own.
    if (node_run_time && !table.is_run_time(Shader_bool::USE_VERTEX_VARYING_NODE_POSITION)) {
        generic.set(Shader_bool::USE_VERTEX_VARYING_NODE_POSITION, true);
    }
    return generic;
}

} // namespace erhe::scene_renderer
