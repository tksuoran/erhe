// The SPECULAR_ANTI_ALIASING variant axis (doc/erhe/shader_variants.md
// "Specular anti-aliasing"): set_specular_anti_aliasing_axis() keeps the
// environment's mode only on keys whose shader calls anisotropic_brdf().

#include "erhe_scene_renderer/shader_key.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_graphics/texture_reference.hpp"
#include "erhe_item/item.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_primitive/material.hpp"

#include "erhe_scene/mesh.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene_renderer/draw_list_key.hpp"
#include "scene_renderer_test_logging.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string_view>

namespace {

using erhe::dataformat::Format;
using erhe::dataformat::Vertex_attribute_usage;
using erhe::dataformat::Vertex_format;
using erhe::dataformat::Vertex_stream;
using erhe::primitive::Bxdf_model;
using erhe::primitive::Material;
using erhe::scene_renderer::Shader_bool;
using erhe::scene_renderer::Shader_int;
using erhe::scene_renderer::Shader_key;
using erhe::scene_renderer::Vertex_space;
using erhe::scene_renderer::Vertex_motion;
using erhe::scene_renderer::Specular_anti_aliasing;
using erhe::scene_renderer::get_specular_anti_aliasing;
using erhe::scene_renderer::set_specular_anti_aliasing_axis;

[[nodiscard]] auto make_format(const bool with_tangent) -> Vertex_format
{
    if (with_tangent) {
        return Vertex_format{
            Vertex_stream{
                0,
                {
                    {Format::format_32_vec3_float, Vertex_attribute_usage::position, 0},
                    {Format::format_32_vec3_float, Vertex_attribute_usage::normal,   erhe::dataformat::normal_attribute},
                    {Format::format_32_vec4_float, Vertex_attribute_usage::tangent,  0}
                }
            }
        };
    }
    return Vertex_format{
        Vertex_stream{
            0,
            {
                {Format::format_32_vec3_float, Vertex_attribute_usage::position, 0},
                {Format::format_32_vec3_float, Vertex_attribute_usage::normal,   erhe::dataformat::normal_attribute}
            }
        }
    };
}

[[nodiscard]] auto make_material(const Bxdf_model bxdf_model) -> std::shared_ptr<Material>
{
    std::shared_ptr<Material> material = std::make_shared<Material>(std::string_view{"test material"});
    material->set_value(Material::bxdf_model_property, bxdf_model);
    return material;
}

[[nodiscard]] auto make_environment(const Specular_anti_aliasing mode) -> Shader_key
{
    Shader_key environment{};
    environment.set(Shader_int::SPECULAR_ANTI_ALIASING, static_cast<uint32_t>(mode));
    return environment;
}

constexpr Specular_anti_aliasing c_modes[] = {
    Specular_anti_aliasing::off,
    Specular_anti_aliasing::normal_kernel,
    Specular_anti_aliasing::finite_difference
};

} // namespace

TEST(Shader_key_specular_anti_aliasing, anisotropic_with_tangents_keeps_the_mode)
{
    const Vertex_format format = make_format(true);
    for (const Bxdf_model bxdf_model : {Bxdf_model::anisotropic_brdf, Bxdf_model::anisotropic_engine_ready}) {
        const std::shared_ptr<Material> material = make_material(bxdf_model);
        for (const Specular_anti_aliasing mode : c_modes) {
            const Shader_key key = make_environment(mode).derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
            EXPECT_TRUE(key.get(Shader_bool::USE_VERTEX_VARYING_TANGENT));
            EXPECT_TRUE(key.get(Shader_bool::USE_VERTEX_VARYING_BITANGENT));
            EXPECT_EQ(get_specular_anti_aliasing(key), mode);
        }
    }
}

TEST(Shader_key_specular_anti_aliasing, anisotropic_without_tangents_is_off)
{
    const Vertex_format             format   = make_format(false);
    const std::shared_ptr<Material> material = make_material(Bxdf_model::anisotropic_brdf);
    for (const Specular_anti_aliasing mode : c_modes) {
        const Shader_key key = make_environment(mode).derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
        EXPECT_FALSE(key.get(Shader_bool::USE_VERTEX_VARYING_TANGENT));
        EXPECT_EQ(get_specular_anti_aliasing(key), Specular_anti_aliasing::off);
    }
}

TEST(Shader_key_specular_anti_aliasing, other_bxdf_models_are_off)
{
    const Vertex_format format = make_format(true);
    for (const Bxdf_model bxdf_model : {Bxdf_model::unlit, Bxdf_model::isotropic_brdf, Bxdf_model::anisotropic_slope, Bxdf_model::leaf}) {
        const std::shared_ptr<Material> material = make_material(bxdf_model);
        for (const Specular_anti_aliasing mode : c_modes) {
            const Shader_key key = make_environment(mode).derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
            EXPECT_EQ(get_specular_anti_aliasing(key), Specular_anti_aliasing::off);
        }
    }
}

// The draw path derives with the environment axes zero (prepare) and lays
// the environment over the derived key at draw time
// (apply_render_environment(), Draw_list_scene::resolve_color_stages());
// for this axis that is set_specular_anti_aliasing_axis() with the
// environment's mode, which must give the key a derive() with the full
// environment gives.
TEST(Shader_key_specular_anti_aliasing, derive_equals_prepare_then_environment)
{
    for (const bool with_tangent : {false, true}) {
        const Vertex_format format = make_format(with_tangent);
        for (const Bxdf_model bxdf_model : {Bxdf_model::isotropic_brdf, Bxdf_model::anisotropic_brdf, Bxdf_model::anisotropic_slope, Bxdf_model::anisotropic_engine_ready, Bxdf_model::leaf}) {
            const std::shared_ptr<Material> material = make_material(bxdf_model);
            for (const Specular_anti_aliasing mode : c_modes) {
                const Shader_key full     = make_environment(mode).derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
                Shader_key       prepared = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
                EXPECT_EQ(get_specular_anti_aliasing(prepared), Specular_anti_aliasing::off);
                set_specular_anti_aliasing_axis(prepared, mode);
                EXPECT_EQ(prepared, full);
            }
        }
    }
}

// The FP16_PATHS axis (doc/plans/shader_fp16.md): set_fp16_paths_axis()
// keeps the environment's mask only on lit color variants and sets 0 on
// the unlit, position-pass and debug keys, and derive() applies it the way
// a later set_fp16_paths_axis() with the environment's mask does.
namespace {

using erhe::scene_renderer::fp16_paths_all;
using erhe::scene_renderer::fp16_paths_low_end_set;
using erhe::scene_renderer::get_fp16_paths;
using erhe::scene_renderer::set_fp16_paths_axis;

[[nodiscard]] auto make_fp16_environment(const uint32_t mask) -> Shader_key
{
    Shader_key environment{};
    environment.set(Shader_int::FP16_PATHS, mask);
    return environment;
}

constexpr uint32_t c_fp16_masks[] = {0u, 1u, 2u, 3u, fp16_paths_low_end_set, fp16_paths_all};

} // namespace

TEST(Shader_key_fp16_paths, lit_variants_keep_the_mask)
{
    const Vertex_format format = make_format(true);
    for (const Bxdf_model bxdf_model : {Bxdf_model::isotropic_brdf, Bxdf_model::anisotropic_brdf, Bxdf_model::anisotropic_slope, Bxdf_model::anisotropic_engine_ready, Bxdf_model::leaf}) {
        const std::shared_ptr<Material> material = make_material(bxdf_model);
        for (const uint32_t mask : c_fp16_masks) {
            const Shader_key key = make_fp16_environment(mask).derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
            EXPECT_EQ(get_fp16_paths(key), mask);
        }
    }
}

TEST(Shader_key_fp16_paths, unlit_position_pass_and_debug_variants_are_zero)
{
    const Vertex_format format = make_format(true);
    {
        const std::shared_ptr<Material> material = make_material(Bxdf_model::unlit);
        const Shader_key key = make_fp16_environment(fp16_paths_all).derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
        EXPECT_EQ(get_fp16_paths(key), 0u);
    }
    const std::shared_ptr<Material> material = make_material(Bxdf_model::isotropic_brdf);
    for (const Shader_bool variant : {Shader_bool::VARIANT_DEPTH_ONLY, Shader_bool::VARIANT_ID_RENDER, Shader_bool::VARIANT_SHADOW_DISTANCE, Shader_bool::VARIANT_SHADOW_CUBE, Shader_bool::VARIANT_POINTS}) {
        Shader_key key = make_fp16_environment(fp16_paths_all).derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
        EXPECT_EQ(get_fp16_paths(key), fp16_paths_all);
        key.set(variant, true);
        set_fp16_paths_axis(key, fp16_paths_all);
        EXPECT_EQ(get_fp16_paths(key), 0u);
    }
    {
        Shader_key environment = make_fp16_environment(fp16_paths_all);
        environment.set(Shader_int::SHADER_DEBUG, 1u);
        const Shader_key key = environment.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
        EXPECT_EQ(get_fp16_paths(key), 0u);
    }
}

TEST(Shader_key_fp16_paths, unknown_bits_are_dropped)
{
    const Vertex_format format = make_format(false);
    Shader_key key = make_fp16_environment(0u).derive(make_material(Bxdf_model::isotropic_brdf).get(), &format, Vertex_space::node, Vertex_motion::rest);
    set_fp16_paths_axis(key, 0xffffffffu);
    EXPECT_EQ(get_fp16_paths(key), fp16_paths_all);
}

TEST(Shader_key_fp16_paths, derive_equals_prepare_then_environment)
{
    for (const bool with_tangent : {false, true}) {
        const Vertex_format format = make_format(with_tangent);
        for (const Bxdf_model bxdf_model : {Bxdf_model::unlit, Bxdf_model::isotropic_brdf, Bxdf_model::anisotropic_brdf}) {
            const std::shared_ptr<Material> material = make_material(bxdf_model);
            for (const uint32_t mask : c_fp16_masks) {
                const Shader_key full     = make_fp16_environment(mask).derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
                Shader_key       prepared = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
                EXPECT_EQ(get_fp16_paths(prepared), 0u);
                set_fp16_paths_axis(prepared, mask);
                EXPECT_EQ(prepared, full);
            }
        }
    }
}

TEST(Shader_key_vertex_space, world_sets_world_space_vertices_only)
{
    const Vertex_format             format   = make_format(true);
    const std::shared_ptr<Material> material = make_material(Bxdf_model::isotropic_brdf);
    const Shader_key node    = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    const Shader_key skinned = Shader_key{}.derive(material.get(), &format, Vertex_space::skinned, Vertex_motion::rest);
    const Shader_key world   = Shader_key{}.derive(material.get(), &format, Vertex_space::world, Vertex_motion::rest);
    EXPECT_FALSE(node.get(Shader_bool::WORLD_SPACE_VERTICES));
    // The format has no joint attributes: a skinned mesh keeps the node path.
    EXPECT_FALSE(skinned.get(Shader_bool::USE_SKINNING));
    EXPECT_FALSE(skinned.get(Shader_bool::WORLD_SPACE_VERTICES));
    EXPECT_TRUE (world.get(Shader_bool::WORLD_SPACE_VERTICES));
    EXPECT_FALSE(world.get(Shader_bool::USE_SKINNING));
    Shader_key world_cleared = world;
    world_cleared.set(Shader_bool::WORLD_SPACE_VERTICES, false);
    EXPECT_EQ(world_cleared, node);
}

// USE_WIND follows the mesh's wind response, on the node path only (doc/erhe/scene_renderer.md "Wind response").
TEST(Shader_key_vertex_motion, wind_sets_use_wind_on_the_node_path_only)
{
    const Vertex_format             format   = make_format(true);
    const std::shared_ptr<Material> material = make_material(Bxdf_model::isotropic_brdf);
    const Shader_key rest  = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    const Shader_key wind  = Shader_key{}.derive(material.get(), &format, Vertex_space::node,  Vertex_motion::wind);
    const Shader_key world = Shader_key{}.derive(material.get(), &format, Vertex_space::world, Vertex_motion::wind);
    EXPECT_FALSE(rest.get(Shader_bool::USE_WIND));
    EXPECT_TRUE (wind.get(Shader_bool::USE_WIND));
    EXPECT_FALSE(world.get(Shader_bool::USE_WIND));
    Shader_key wind_cleared = wind;
    wind_cleared.set(Shader_bool::USE_WIND, false);
    EXPECT_EQ(wind_cleared, rest);
    EXPECT_NE(wind.get_hash(), rest.get_hash());

    erhe::scene_renderer::test::initialize_deviceless_test_logging();
    const std::shared_ptr<erhe::scene::Mesh> mesh = std::make_shared<erhe::scene::Mesh>("mesh");
    EXPECT_EQ(erhe::scene_renderer::get_vertex_motion(*mesh), Vertex_motion::rest);
    mesh->set_wind_response(erhe::scene::Wind_response{.level0_length = 2.0f, .level0_flexibility = 0.5f});
    EXPECT_EQ(erhe::scene_renderer::get_vertex_motion(*mesh), Vertex_motion::wind);
    // A swaying mesh with the identity transform (Item_flags::world_space) still bends in node space.
    EXPECT_EQ(erhe::scene_renderer::get_vertex_space(*mesh), Vertex_space::node);
    mesh->set_wind_response(std::nullopt);
    EXPECT_EQ(erhe::scene_renderer::get_vertex_motion(*mesh), Vertex_motion::rest);
    EXPECT_EQ(erhe::scene_renderer::get_vertex_space(*mesh), Vertex_space::world);
}

// USE_WIND_VERTEX_STREAM needs USE_WIND and all three wind attributes (doc/erhe/shader_variants.md).
TEST(Shader_key_vertex_motion, wind_stream_axis_follows_the_format_and_the_response)
{
    const Vertex_format plain_format = make_format(true);
    Vertex_format       wind_format  = make_format(true);
    wind_format.streams.push_back(
        Vertex_stream{
            3,
            {
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_origin},
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_axis},
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_leaf}
            }
        }
    );
    const std::shared_ptr<Material> material = make_material(Bxdf_model::isotropic_brdf);
    const Shader_key wind_stream = Shader_key{}.derive(material.get(), &wind_format,  Vertex_space::node, Vertex_motion::wind);
    const Shader_key wind_rest   = Shader_key{}.derive(material.get(), &wind_format,  Vertex_space::node, Vertex_motion::rest);
    const Shader_key plain_wind  = Shader_key{}.derive(material.get(), &plain_format, Vertex_space::node, Vertex_motion::wind);
    EXPECT_TRUE (wind_stream.get(Shader_bool::USE_WIND));
    EXPECT_TRUE (wind_stream.get(Shader_bool::USE_WIND_VERTEX_STREAM));
    EXPECT_FALSE(wind_rest.get(Shader_bool::USE_WIND));
    EXPECT_FALSE(wind_rest.get(Shader_bool::USE_WIND_VERTEX_STREAM));
    EXPECT_TRUE (plain_wind.get(Shader_bool::USE_WIND));
    EXPECT_FALSE(plain_wind.get(Shader_bool::USE_WIND_VERTEX_STREAM));
    EXPECT_NE(wind_stream.get_hash(), plain_wind.get_hash());
    // A force-disabled USE_WIND takes the stream axis with it.
    Shader_key masked = wind_stream;
    erhe::scene_renderer::apply_shader_bool_force_masks(masked, 0u, erhe::scene_renderer::make_shader_bool_mask(Shader_bool::USE_WIND));
    EXPECT_FALSE(masked.get(Shader_bool::USE_WIND));
    EXPECT_FALSE(masked.get(Shader_bool::USE_WIND_VERTEX_STREAM));
}

TEST(Draw_mobility_vertex_space, follows_the_mesh_skin_and_world_space_flag)
{
    using erhe::scene_renderer::Draw_mobility;
    using erhe::scene_renderer::get_draw_mobility;
    using erhe::scene_renderer::get_vertex_space;

    // Destroying a Mesh logs through erhe::scene.
    erhe::scene_renderer::test::initialize_deviceless_test_logging();

    // A new mesh without a parent is the root of its identity path.
    const std::shared_ptr<erhe::scene::Mesh> mesh = std::make_shared<erhe::scene::Mesh>("mesh");
    EXPECT_EQ(get_vertex_space(*mesh), Vertex_space::world);
    EXPECT_EQ(get_draw_mobility(*mesh, Draw_mobility::dynamic), Draw_mobility::world_space);
    EXPECT_EQ(get_vertex_space(Draw_mobility::world_space), Vertex_space::world);

    // Off the identity: the caller's mobility, node space.
    mesh->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{1.0f, 0.0f, 0.0f}});
    EXPECT_EQ(get_vertex_space(*mesh), Vertex_space::node);
    EXPECT_EQ(get_draw_mobility(*mesh, Draw_mobility::dynamic), Draw_mobility::dynamic);
    EXPECT_EQ(get_draw_mobility(*mesh, Draw_mobility::static_), Draw_mobility::static_);
    EXPECT_EQ(get_vertex_space(Draw_mobility::dynamic), Vertex_space::node);
    EXPECT_EQ(get_vertex_space(Draw_mobility::static_), Vertex_space::node);

    // A skin wins over the identity path: the two are mutually exclusive.
    const auto skinned = std::make_shared<erhe::scene::Mesh>("skinned");
    skinned->skin = std::make_shared<erhe::scene::Skin>();
    EXPECT_EQ(get_vertex_space(*skinned), Vertex_space::skinned);
    EXPECT_EQ(get_draw_mobility(*skinned, Draw_mobility::dynamic), Draw_mobility::skinned);
    EXPECT_EQ(get_vertex_space(Draw_mobility::skinned), Vertex_space::skinned);
}

TEST(Shader_key_detail_blend, axes_follow_the_switch_and_the_noise_amount)
{
    using erhe::primitive::Detail_blend_noise_space;
    const Vertex_format             format   = make_format(false);
    const std::shared_ptr<Material> plain    = make_material(Bxdf_model::isotropic_brdf);
    const std::shared_ptr<Material> material = make_material(Bxdf_model::isotropic_brdf);

    // Switch off: noise values change nothing, the key is the plain material's (B6.2).
    material->set_detail_blend_noise_amount(0.5f);
    material->set_detail_blend_noise_space(Detail_blend_noise_space::world);
    const Shader_key off = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_EQ(off, Shader_key{}.derive(plain.get(), &format, Vertex_space::node, Vertex_motion::rest));

    // Switch on, world space noise: no node position varying.
    material->set_detail_blend(true);
    const Shader_key world = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE (world.get(Shader_bool::USE_DETAIL_BLEND));
    EXPECT_FALSE(world.get(Shader_bool::USE_DETAIL_BLEND_TEXTURE));
    EXPECT_TRUE (world.get(Shader_bool::USE_DETAIL_BLEND_NOISE));
    EXPECT_EQ   (world.get(Shader_int::DETAIL_BLEND_NOISE_SPACE), 0u);
    EXPECT_FALSE(world.get(Shader_bool::USE_VERTEX_VARYING_NODE_POSITION));

    // Node space noise reads the node position varying.
    material->set_detail_blend_noise_space(Detail_blend_noise_space::node);
    const Shader_key node = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_EQ  (node.get(Shader_int::DETAIL_BLEND_NOISE_SPACE), 1u);
    EXPECT_TRUE(node.get(Shader_bool::USE_VERTEX_VARYING_NODE_POSITION));

    // Noise amount 0: no noise axis, and the material identity (a null format) differs from amount 0.5.
    const Shader_key identity_with_noise = Shader_key{}.derive(material.get(), nullptr, Vertex_space::node, Vertex_motion::rest);
    material->set_detail_blend_noise_amount(0.0f);
    const Shader_key no_noise = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE (no_noise.get(Shader_bool::USE_DETAIL_BLEND));
    EXPECT_FALSE(no_noise.get(Shader_bool::USE_DETAIL_BLEND_NOISE));
    EXPECT_EQ   (no_noise.get(Shader_int::DETAIL_BLEND_NOISE_SPACE), 0u);
    EXPECT_FALSE(no_noise.get(Shader_bool::USE_VERTEX_VARYING_NODE_POSITION));
    EXPECT_NE(identity_with_noise.get_hash(), Shader_key{}.derive(material.get(), nullptr, Vertex_space::node, Vertex_motion::rest).get_hash());

    // A shader debug environment keeps the material axes (BD3.7).
    Shader_key debug_environment{};
    debug_environment.set(Shader_int::SHADER_DEBUG, static_cast<uint32_t>(erhe::scene_renderer::Shader_debug::detail_blend_weight));
    material->set_detail_blend_noise_amount(0.5f);
    const Shader_key debug = debug_environment.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE(debug.get(Shader_bool::USE_DETAIL_BLEND));
    EXPECT_TRUE(debug.get(Shader_bool::USE_DETAIL_BLEND_NOISE));
    EXPECT_TRUE(debug.get(Shader_bool::USE_VERTEX_VARYING_NODE_POSITION));
}

// The leaf model (doc/plans/leaf_material.md) is a lit model: its key has
// the leaf BXDF_MODEL value and reads the vertex normal.
TEST(Shader_key_leaf, leaf_is_lit_and_reads_the_normal)
{
    const Vertex_format             format   = make_format(false);
    const std::shared_ptr<Material> material = make_material(Bxdf_model::leaf);
    const Shader_key                key      = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_EQ(key.get(Shader_int::BXDF_MODEL), static_cast<uint32_t>(Bxdf_model::leaf));
    EXPECT_TRUE(key.get(Shader_bool::USE_VERTEX_VARYING_NORMAL));
}

// USE_LAYER_MATERIALS needs a material with a layer and both layer weight attributes
// (doc/erhe/shader_variants.md "Layer materials").
TEST(Shader_key_layer_materials, axis_follows_the_material_and_the_format)
{
    const Vertex_format plain_format = make_format(true);
    Vertex_format       layer_format = make_format(true);
    layer_format.streams.push_back(
        Vertex_stream{
            3,
            {
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_low},
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_high}
            }
        }
    );
    Vertex_format half_format = make_format(true);
    half_format.streams.push_back(
        Vertex_stream{3, {{Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_low}}}
    );
    const std::shared_ptr<Material> layered = make_material(Bxdf_model::isotropic_brdf);
    const std::shared_ptr<Material> plain   = make_material(Bxdf_model::isotropic_brdf);
    erhe::primitive::Layer_materials layers{};
    layers[1] = make_material(Bxdf_model::isotropic_brdf);
    layered->set_layer_materials(layers);

    EXPECT_TRUE (Shader_key{}.derive(layered.get(), &layer_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_MATERIALS));
    EXPECT_FALSE(Shader_key{}.derive(layered.get(), &plain_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_MATERIALS));
    EXPECT_FALSE(Shader_key{}.derive(layered.get(), &half_format,  Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_MATERIALS));
    EXPECT_FALSE(Shader_key{}.derive(plain.get(),   &layer_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_MATERIALS));
    EXPECT_FALSE(Shader_key{}.derive(nullptr,       &layer_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_MATERIALS));
    // An empty list turns it off again.
    layered->set_layer_materials(erhe::primitive::Layer_materials{});
    EXPECT_FALSE(Shader_key{}.derive(layered.get(), &layer_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_MATERIALS));
}

// USE_LAYER_WEIGHT_STREAM follows the format alone, so a variant without layer materials (a position pass, no
// material) is compiled against the format with the weight attributes and not shared with the plain format.
TEST(Shader_key_layer_materials, weight_stream_axis_follows_the_format)
{
    const Vertex_format plain_format = make_format(true);
    Vertex_format       layer_format = make_format(true);
    layer_format.streams.push_back(
        Vertex_stream{
            3,
            {
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_low},
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_high}
            }
        }
    );
    const Shader_key layer_key = Shader_key{}.derive(nullptr, &layer_format, Vertex_space::node, Vertex_motion::rest);
    const Shader_key plain_key = Shader_key{}.derive(nullptr, &plain_format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE (layer_key.get(Shader_bool::USE_LAYER_WEIGHT_STREAM));
    EXPECT_FALSE(layer_key.get(Shader_bool::USE_LAYER_MATERIALS));
    EXPECT_FALSE(plain_key.get(Shader_bool::USE_LAYER_WEIGHT_STREAM));
    EXPECT_NE   (layer_key.get_hash(), plain_key.get_hash());
}

// A layered material's base color texgen mode is the layers' texture coordinate (doc/erhe/shader_variants.md "Layer
// materials"): an axis of the key without a bound base color texture; terrain_uv and uv0 bring texcoord 0 in.
TEST(Shader_key_layer_materials, base_color_texgen_mode_is_the_layer_coordinate)
{
    Vertex_format layer_format = make_format(true);
    layer_format.streams.push_back(Vertex_stream{2, {{Format::format_32_vec2_float, Vertex_attribute_usage::tex_coord, 0}}});
    layer_format.streams.push_back(
        Vertex_stream{
            3,
            {
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_low},
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_high}
            }
        }
    );
    const std::shared_ptr<Material> layered = make_material(Bxdf_model::isotropic_brdf);
    erhe::primitive::Layer_materials layers{};
    layers[0] = make_material(Bxdf_model::isotropic_brdf);
    layered->set_layer_materials(layers);
    const erhe::primitive::Material_texture_sampler& slot = layered->get_data().texture_samplers.base_color;

    layered->set_slot_texgen_mode(slot, erhe::primitive::Texgen_mode::world_xz);
    const Shader_key world = Shader_key{}.derive(layered.get(), &layer_format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE (world.get(Shader_bool::USE_LAYER_MATERIALS));
    EXPECT_FALSE(world.get(Shader_bool::USE_BASE_COLOR_TEXTURE));
    EXPECT_EQ   (world.get(Shader_int::BASE_COLOR_TEXGEN_MODE), erhe::primitive::to_uint32(erhe::primitive::Texgen_mode::world_xz));
    EXPECT_FALSE(world.get(Shader_bool::USE_VERTEX_VARYING_TEXCOORD0));

    layered->set_slot_texgen_mode(slot, erhe::primitive::Texgen_mode::terrain_uv);
    const Shader_key terrain = Shader_key{}.derive(layered.get(), &layer_format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_EQ  (terrain.get(Shader_int::BASE_COLOR_TEXGEN_MODE), erhe::primitive::to_uint32(erhe::primitive::Texgen_mode::terrain_uv));
    EXPECT_TRUE(terrain.get(Shader_bool::USE_VERTEX_VARYING_TEXCOORD0));

    layered->set_slot_texgen_mode(slot, erhe::primitive::Texgen_mode::node_xz);
    EXPECT_TRUE(Shader_key{}.derive(layered.get(), &layer_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_VERTEX_VARYING_NODE_POSITION));

    // Without the layer axis the unbound slot's mode is no axis.
    const std::shared_ptr<Material> plain = make_material(Bxdf_model::isotropic_brdf);
    plain->set_slot_texgen_mode(plain->get_data().texture_samplers.base_color, erhe::primitive::Texgen_mode::terrain_uv);
    const Shader_key plain_key = Shader_key{}.derive(plain.get(), &layer_format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_EQ   (plain_key.get(Shader_int::BASE_COLOR_TEXGEN_MODE), 0u);
    EXPECT_FALSE(plain_key.get(Shader_bool::USE_VERTEX_VARYING_TEXCOORD0));
}

// A Texture_reference that is an item but not a GPU texture: binds a slot for the key.
class Height_map_texture
    : public erhe::Item<erhe::Item_base, erhe::Item_base, Height_map_texture, erhe::Item_kind::not_clonable>
    , public erhe::graphics::Texture_reference
{
public:
    explicit Height_map_texture(const std::string_view name) : Item{name} {}
    static constexpr std::string_view static_type_name{"Height_map_texture"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t { return erhe::Item_type::texture; }
    auto get_referenced_texture() const -> const erhe::graphics::Texture* override { return nullptr; }
};

// USE_LAYER_HEIGHT_BLEND is the layered material's switch with its detail blend slot (the shared height map) bound,
// under USE_LAYER_MATERIALS (doc/erhe/shader_variants.md "Layer materials"); else the key is the one without it.
TEST(Shader_key_layer_materials, height_blend_axis_follows_the_switch_and_the_height_map_under_the_layer_axis)
{
    Vertex_format layer_format = make_format(true);
    layer_format.streams.push_back(
        Vertex_stream{
            3,
            {
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_low},
                {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_high}
            }
        }
    );
    const Vertex_format             plain_format = make_format(true);
    const std::shared_ptr<Material> layered      = make_material(Bxdf_model::isotropic_brdf);
    erhe::primitive::Layer_materials layers{};
    layers[0] = make_material(Bxdf_model::isotropic_brdf);
    layered->set_layer_materials(layers);

    const Shader_key off = Shader_key{}.derive(layered.get(), &layer_format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE (off.get(Shader_bool::USE_LAYER_MATERIALS));
    EXPECT_FALSE(off.get(Shader_bool::USE_LAYER_HEIGHT_BLEND));

    layered->set_layer_height_blend(true);
    EXPECT_EQ(Shader_key{}.derive(layered.get(), &layer_format, Vertex_space::node, Vertex_motion::rest), off);
    layered->set_detail_blend_texture(std::make_shared<Height_map_texture>("height map"));
    const Shader_key on = Shader_key{}.derive(layered.get(), &layer_format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE(on.get(Shader_bool::USE_LAYER_MATERIALS));
    EXPECT_TRUE(on.get(Shader_bool::USE_LAYER_HEIGHT_BLEND));
    Shader_key on_without_axis = on;
    on_without_axis.set(Shader_bool::USE_LAYER_HEIGHT_BLEND, false);
    EXPECT_EQ(on_without_axis, off);

    // Not without the weight attributes, nor without a layer.
    EXPECT_FALSE(Shader_key{}.derive(layered.get(), &plain_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_HEIGHT_BLEND));
    layered->set_layer_materials(erhe::primitive::Layer_materials{});
    EXPECT_FALSE(Shader_key{}.derive(layered.get(), &layer_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_HEIGHT_BLEND));

    // A material without layers ignores the switch.
    const std::shared_ptr<Material> plain = make_material(Bxdf_model::isotropic_brdf);
    const Shader_key plain_off = Shader_key{}.derive(plain.get(), &layer_format, Vertex_space::node, Vertex_motion::rest);
    plain->set_layer_height_blend(true);
    EXPECT_EQ(Shader_key{}.derive(plain.get(), &layer_format, Vertex_space::node, Vertex_motion::rest), plain_off);
}

// USE_LAYER_WETNESS is the layered material's wetness source under USE_LAYER_MATERIALS and needs the vertex color
// (doc/erhe/shader_variants.md "Layer materials"); without the source the key is the one without the feature.
TEST(Shader_key_layer_materials, wetness_axis_follows_the_source_under_the_layer_axis)
{
    const Vertex_stream weight_stream{
        3,
        {
            {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_low},
            {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_high}
        }
    };
    Vertex_format colored_format{
        Vertex_stream{
            0,
            {
                {Format::format_32_vec3_float, Vertex_attribute_usage::position, 0},
                {Format::format_32_vec3_float, Vertex_attribute_usage::normal,   erhe::dataformat::normal_attribute},
                {Format::format_32_vec4_float, Vertex_attribute_usage::tangent,  0},
                {Format::format_32_vec4_float, Vertex_attribute_usage::color,    0}
            }
        }
    };
    colored_format.streams.push_back(weight_stream);
    Vertex_format uncolored_format = make_format(true);
    uncolored_format.streams.push_back(weight_stream);

    const std::shared_ptr<Material> layered = make_material(Bxdf_model::isotropic_brdf);
    erhe::primitive::Layer_materials layers{};
    layers[0] = make_material(Bxdf_model::isotropic_brdf);
    layered->set_layer_materials(layers);

    const Shader_key dry = Shader_key{}.derive(layered.get(), &colored_format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE (dry.get(Shader_bool::USE_LAYER_MATERIALS));
    EXPECT_FALSE(dry.get(Shader_bool::USE_LAYER_WETNESS));

    const uint64_t serial = layered->get_change_serial();
    layered->set_layer_wetness(erhe::primitive::Layer_wetness{.source = erhe::primitive::Layer_wetness_source::vertex_alpha, .roughness = 0.2f, .darkening = 0.5f});
    EXPECT_NE(layered->get_change_serial(), serial);
    const Shader_key wet = Shader_key{}.derive(layered.get(), &colored_format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE(wet.get(Shader_bool::USE_LAYER_WETNESS));
    Shader_key wet_without_axis = wet;
    wet_without_axis.set(Shader_bool::USE_LAYER_WETNESS, false);
    EXPECT_EQ(wet_without_axis, dry);

    // The values alone reach the record, not the key.
    layered->set_layer_wetness(erhe::primitive::Layer_wetness{.source = erhe::primitive::Layer_wetness_source::vertex_alpha, .roughness = 0.6f, .darkening = 0.1f});
    EXPECT_EQ(Shader_key{}.derive(layered.get(), &colored_format, Vertex_space::node, Vertex_motion::rest), wet);

    // Not without the vertex color, nor without a layer.
    EXPECT_FALSE(Shader_key{}.derive(layered.get(), &uncolored_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_WETNESS));
    layered->set_layer_materials(erhe::primitive::Layer_materials{});
    EXPECT_FALSE(Shader_key{}.derive(layered.get(), &colored_format, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_LAYER_WETNESS));
}

// USE_MACRO_VARIATION follows the material's macro variation mode with and without layers (doc/erhe/shader_variants.md
// "Macro variation"); with the mode off the key is the one without the feature, and the values do not reach the key.
TEST(Shader_key_macro_variation, axis_follows_the_mode)
{
    const Vertex_format             format   = make_format(true);
    const std::shared_ptr<Material> material = make_material(Bxdf_model::isotropic_brdf);
    const Shader_key off = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_FALSE(off.get(Shader_bool::USE_MACRO_VARIATION));

    const uint64_t serial = material->get_change_serial();
    material->set_macro_variation(erhe::primitive::Macro_variation{.mode = erhe::primitive::Macro_variation_mode::on, .scale_0 = 5.0f, .scale_1 = 50.0f});
    EXPECT_NE(material->get_change_serial(), serial);
    const Shader_key on = Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest);
    EXPECT_TRUE(on.get(Shader_bool::USE_MACRO_VARIATION));
    Shader_key on_without_axis = on;
    on_without_axis.set(Shader_bool::USE_MACRO_VARIATION, false);
    EXPECT_EQ(on_without_axis, off);
    material->set_macro_variation(erhe::primitive::Macro_variation{.mode = erhe::primitive::Macro_variation_mode::on, .strength = 0.0f});
    EXPECT_EQ(Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest), on);
    // The draw lists' identity sees it through derive() without a format.
    EXPECT_TRUE(Shader_key{}.derive(material.get(), nullptr, Vertex_space::node, Vertex_motion::rest).get(Shader_bool::USE_MACRO_VARIATION));
}
