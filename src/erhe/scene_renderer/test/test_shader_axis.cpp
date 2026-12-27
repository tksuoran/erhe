// The axis table, the generic key and the packing of run-time axes (doc/erhe/shader_variants.md "Axis classes").
// The lists' classification is tested as declared; the general forms are tested with classifications made here.

#include "erhe_scene_renderer/shader_key.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_primitive/material.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using erhe::dataformat::Format;
using erhe::dataformat::Vertex_attribute_usage;
using erhe::dataformat::Vertex_format;
using erhe::dataformat::Vertex_stream;
using erhe::primitive::Bxdf_model;
using erhe::primitive::Material;
using erhe::primitive::Material_blending_mode;
using erhe::scene_renderer::Environment_axis_words;
using erhe::scene_renderer::Shader_axis_class;
using erhe::scene_renderer::Shader_axis_info;
using erhe::scene_renderer::Shader_axis_table;
using erhe::scene_renderer::Shader_axis_words;
using erhe::scene_renderer::Shader_bool;
using erhe::scene_renderer::Shader_bool_axis_declarations;
using erhe::scene_renderer::Shader_debug;
using erhe::scene_renderer::Shader_int;
using erhe::scene_renderer::Shader_int_axis_declarations;
using erhe::scene_renderer::Shader_key;
using erhe::scene_renderer::Vertex_motion;
using erhe::scene_renderer::Vertex_space;
using erhe::scene_renderer::c_shader_axis_table;
using erhe::scene_renderer::c_shader_bool_axis_declarations;
using erhe::scene_renderer::c_shader_int_axis_declarations;
using erhe::scene_renderer::Shader_bool_mask;
using erhe::scene_renderer::make_environment_axis_words;
using erhe::scene_renderer::make_generic_key;
using erhe::scene_renderer::make_shader_bool_mask;
using erhe::scene_renderer::make_shader_axis_table;
using erhe::scene_renderer::pack_environment_axes;
using erhe::scene_renderer::pack_primitive_axes;
using erhe::scene_renderer::shader_axis_word_count;
using erhe::scene_renderer::shader_bool_axis_count;
using erhe::scene_renderer::shader_int_axis_count;
using erhe::scene_renderer::unpack_environment_axes;
using erhe::scene_renderer::unpack_primitive_axes;

// The lists with every axis compile_time.
[[nodiscard]] auto make_compile_time_declarations() -> std::pair<Shader_bool_axis_declarations, Shader_int_axis_declarations>
{
    std::pair<Shader_bool_axis_declarations, Shader_int_axis_declarations> declarations{c_shader_bool_axis_declarations, c_shader_int_axis_declarations};
    for (erhe::scene_renderer::Shader_axis_declaration& declaration : declarations.first) {
        declaration.axis_class = Shader_axis_class::compile_time;
    }
    for (erhe::scene_renderer::Shader_axis_declaration& declaration : declarations.second) {
        declaration.axis_class = Shader_axis_class::compile_time;
    }
    return declarations;
}

[[nodiscard]] auto make_compile_time_table() -> Shader_axis_table
{
    const std::pair<Shader_bool_axis_declarations, Shader_int_axis_declarations> declarations = make_compile_time_declarations();
    return make_shader_axis_table(declarations.first, declarations.second);
}

[[nodiscard]] auto make_test_table() -> Shader_axis_table
{
    std::pair<Shader_bool_axis_declarations, Shader_int_axis_declarations> declarations = make_compile_time_declarations();
    Shader_bool_axis_declarations& bools = declarations.first;
    Shader_int_axis_declarations&  ints  = declarations.second;
    const auto primitive_bool = [&bools](const Shader_bool axis) { bools[static_cast<std::size_t>(axis)].axis_class = Shader_axis_class::primitive; };
    const auto primitive_int  = [&ints] (const Shader_int  axis) { ints [static_cast<std::size_t>(axis)].axis_class = Shader_axis_class::primitive; };
    primitive_bool(Shader_bool::USE_BASE_COLOR_TEXTURE);
    primitive_bool(Shader_bool::USE_NORMAL_TEXTURE);
    primitive_bool(Shader_bool::USE_CIRCULAR_BRUSHED_METAL);
    primitive_int (Shader_int::BXDF_MODEL);
    primitive_int (Shader_int::MATERIAL_BLENDING_MODE);
    primitive_int (Shader_int::BASE_COLOR_TEXGEN_MODE);
    bools[static_cast<std::size_t>(Shader_bool::USE_DDGI)].axis_class                          = Shader_axis_class::environment;
    ints [static_cast<std::size_t>(Shader_int::SHADOW_FILTER)].axis_class                      = Shader_axis_class::environment;
    ints [static_cast<std::size_t>(Shader_int::LIGHT_COUNT_SPOT_SHADOWMAPPED)].axis_class      = Shader_axis_class::environment;
    return make_shader_axis_table(bools, ints);
}

[[nodiscard]] auto make_format() -> Vertex_format
{
    return Vertex_format{
        Vertex_stream{
            0,
            {
                {Format::format_32_vec3_float, Vertex_attribute_usage::position,  0},
                {Format::format_32_vec3_float, Vertex_attribute_usage::normal,    erhe::dataformat::normal_attribute},
                {Format::format_32_vec4_float, Vertex_attribute_usage::tangent,   0},
                {Format::format_32_vec2_float, Vertex_attribute_usage::tex_coord, 0}
            }
        }
    };
}

// One key per axis of each list, plus a derived material key.
[[nodiscard]] auto make_keys(const Vertex_format& format) -> std::vector<Shader_key>
{
    std::vector<Shader_key> keys;
    keys.emplace_back();
    for (std::size_t i = 0; i < shader_bool_axis_count; ++i) {
        if (static_cast<Shader_bool>(i) != Shader_bool::GENERIC) {
            Shader_key key{};
            key.set(static_cast<Shader_bool>(i), true);
            keys.push_back(key);
        }
    }
    for (std::size_t i = 0; i < shader_int_axis_count; ++i) {
        const Shader_int       axis = static_cast<Shader_int>(i);
        const Shader_axis_info info = c_shader_axis_table.get(axis);
        Shader_key key{};
        key.set(axis, (info.value_count != 0) ? (info.value_count - 1u) : 3u);
        keys.push_back(key);
    }
    std::shared_ptr<Material> material = std::make_shared<Material>(std::string_view{"axis material"});
    material->set_value(Material::bxdf_model_property, Bxdf_model::anisotropic_brdf);
    keys.push_back(Shader_key{}.derive(material.get(), &format, Vertex_space::node, Vertex_motion::rest));
    return keys;
}

[[nodiscard]] auto find_define(const std::vector<std::pair<std::string, std::string>>& defines, const std::string_view name) -> std::optional<std::string>
{
    for (const auto& [define_name, value] : defines) {
        if (define_name == name) {
            return value;
        }
    }
    return std::nullopt;
}

} // namespace

TEST(Shader_axis, table_matches_the_lists)
{
    for (std::size_t i = 0; i < shader_bool_axis_count; ++i) {
        const Shader_axis_info info = c_shader_axis_table.get(static_cast<Shader_bool>(i));
        EXPECT_EQ(info.axis_class, c_shader_bool_axis_declarations[i].axis_class);
        EXPECT_EQ(info.value_count, 2u);
    }
    for (std::size_t i = 0; i < shader_int_axis_count; ++i) {
        const Shader_axis_info info = c_shader_axis_table.get(static_cast<Shader_int>(i));
        EXPECT_EQ(info.axis_class, c_shader_int_axis_declarations[i].axis_class);
        EXPECT_EQ(info.value_count, c_shader_int_axis_declarations[i].value_count);
    }
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::LIGHT_COUNT_POINT_SHADOWMAPPED).value_count, 0u);
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::SHADER_DEBUG).value_count, static_cast<uint32_t>(Shader_debug::normal_curvature) + 1u);
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::MATERIAL_BLENDING_MODE).value_count, static_cast<uint32_t>(Material_blending_mode::alpha_test) + 1u);
}

TEST(Shader_axis, run_time_axes_get_disjoint_bits)
{
    const Shader_axis_table table = make_test_table();
    std::array<std::array<uint32_t, shader_axis_word_count>, 3> used{};
    const auto check = [&used](const Shader_axis_info& info) {
        if ((info.axis_class == Shader_axis_class::compile_time) || (info.value_count == 0)) {
            EXPECT_EQ(info.width, 0u);
            return;
        }
        EXPECT_EQ(info.width, static_cast<uint32_t>(std::bit_width(info.value_count - 1u)));
        ASSERT_LT(info.word, shader_axis_word_count);
        ASSERT_LE(info.shift + info.width, 32u);
        const uint32_t mask = ((1u << info.width) - 1u) << info.shift;
        uint32_t&      word = used[static_cast<std::size_t>(info.axis_class)][info.word];
        EXPECT_EQ(word & mask, 0u);
        word |= mask;
    };
    for (const Shader_axis_info& info : table.bool_axes) {
        check(info);
    }
    for (const Shader_axis_info& info : table.int_axes) {
        check(info);
    }
}

TEST(Shader_axis, generic_key_of_compile_time_axes_differs_in_generic_alone)
{
    const Vertex_format     format = make_format();
    const Shader_axis_table table  = make_compile_time_table();
    for (const Shader_key& key : make_keys(format)) {
        Shader_key expected = key;
        expected.set(Shader_bool::GENERIC, true);
        const Shader_key generic = make_generic_key(key, &format, table);
        EXPECT_EQ(generic, expected) << key.describe();
        EXPECT_NE(generic.get_hash(), key.get_hash());
    }
}

TEST(Shader_axis, generic_key_keeps_compile_time_and_clears_run_time_axes)
{
    const Vertex_format     format = make_format();
    const Shader_axis_table table  = make_test_table();
    for (const Shader_key& key : make_keys(format)) {
        const Shader_key generic = make_generic_key(key, &format, table);
        EXPECT_TRUE(generic.get(Shader_bool::GENERIC));
        for (std::size_t i = 0; i < shader_bool_axis_count; ++i) {
            const Shader_bool axis    = static_cast<Shader_bool>(i);
            const bool        varying =
                (axis == Shader_bool::USE_VERTEX_VARYING_NORMAL)    || (axis == Shader_bool::USE_VERTEX_VARYING_TANGENT)   ||
                (axis == Shader_bool::USE_VERTEX_VARYING_BITANGENT) || (axis == Shader_bool::USE_VERTEX_VARYING_TEXCOORD0) ||
                (axis == Shader_bool::USE_VERTEX_VARYING_NODE_POSITION);
            if (table.is_run_time(axis)) {
                EXPECT_FALSE(generic.get(axis));
            } else if (!varying && (axis != Shader_bool::GENERIC)) {
                EXPECT_EQ(generic.get(axis), key.get(axis)) << i;
            }
        }
        for (std::size_t i = 0; i < shader_int_axis_count; ++i) {
            const Shader_int axis = static_cast<Shader_int>(i);
            EXPECT_EQ(generic.get(axis), table.is_run_time(axis) ? 0u : key.get(axis)) << i;
        }
    }
}

TEST(Shader_axis, generic_key_turns_on_the_varyings_of_run_time_inputs)
{
    const Vertex_format format  = make_format();
    const Shader_key    generic = make_generic_key(Shader_key{}, &format, make_test_table());
    EXPECT_TRUE (generic.get(Shader_bool::USE_VERTEX_VARYING_NORMAL));
    EXPECT_TRUE (generic.get(Shader_bool::USE_VERTEX_VARYING_TANGENT));
    EXPECT_TRUE (generic.get(Shader_bool::USE_VERTEX_VARYING_BITANGENT));
    EXPECT_TRUE (generic.get(Shader_bool::USE_VERTEX_VARYING_TEXCOORD0));
    EXPECT_TRUE (generic.get(Shader_bool::USE_VERTEX_VARYING_NODE_POSITION));
    EXPECT_FALSE(generic.get(Shader_bool::USE_VERTEX_VARYING_TEXCOORD1)); // the format has no texcoord 1
    EXPECT_FALSE(generic.get(Shader_bool::USE_VERTEX_VARYING_ANISO_CONTROL));
}

TEST(Shader_axis, run_time_blending_mode_keeps_the_alpha_tested_class)
{
    const Vertex_format     format = make_format();
    const Shader_axis_table table  = make_test_table();
    Shader_key key{};
    key.set(Shader_int::MATERIAL_BLENDING_MODE, static_cast<uint32_t>(Material_blending_mode::screen_door));
    key.blending_mode = Material_blending_mode::screen_door;
    EXPECT_EQ(make_generic_key(key, &format, make_compile_time_table()).blending_mode, key.blending_mode); // compile-time: kept
    for (const std::optional<Shader_bool> pass : {std::optional<Shader_bool>{}, std::optional<Shader_bool>{Shader_bool::VARIANT_ID_RENDER}, std::optional<Shader_bool>{Shader_bool::VARIANT_PVS_ID}, std::optional<Shader_bool>{Shader_bool::VARIANT_DEPTH_ONLY}, std::optional<Shader_bool>{Shader_bool::VARIANT_SHADOW_TINT}}) {
        Shader_key pass_key = key;
        if (pass.has_value()) {
            pass_key.set(pass.value(), true);
        }
        EXPECT_EQ(make_generic_key(pass_key, &format, table).blending_mode, Material_blending_mode::alpha_test);
        pass_key.set(Shader_int::MATERIAL_BLENDING_MODE, static_cast<uint32_t>(Material_blending_mode::add));
        pass_key.blending_mode = Material_blending_mode::add;
        EXPECT_EQ(make_generic_key(pass_key, &format, table).blending_mode, Material_blending_mode::opaque);
    }
}

// A generic shader compiles the discard and the pass gates of the class its key keeps (erhe_standard_variant.glsl).
TEST(Shader_axis, generic_key_defines_its_alpha_tested_class)
{
    const Vertex_format     format = make_format();
    const Shader_axis_table table  = make_test_table();
    Shader_key key{};
    key.set(Shader_int::MATERIAL_BLENDING_MODE, static_cast<uint32_t>(Material_blending_mode::alpha_test));
    key.blending_mode = Material_blending_mode::alpha_test;
    const std::vector<std::pair<std::string, std::string>> defines = make_generic_key(key, &format, table).get_defines(table);
    EXPECT_EQ(find_define(defines, "ERHE_MATERIAL_ALPHA_TESTED_CLASS"),          "1");
    EXPECT_EQ(find_define(defines, "ERHE_MATERIAL_BLENDING_MODE"),               std::nullopt);
    EXPECT_EQ(find_define(defines, "ERHE_HAS_MATERIAL_BLENDING_MODE(value)"),    "(((value) == 6) || ((value) == 5))");
    Shader_key opaque_key = key;
    opaque_key.set(Shader_int::MATERIAL_BLENDING_MODE, static_cast<uint32_t>(Material_blending_mode::alpha_blend));
    opaque_key.blending_mode = Material_blending_mode::alpha_blend;
    const std::vector<std::pair<std::string, std::string>> opaque_defines = make_generic_key(opaque_key, &format, table).get_defines(table);
    EXPECT_EQ(find_define(opaque_defines, "ERHE_MATERIAL_ALPHA_TESTED_CLASS"),       "0");
    EXPECT_EQ(find_define(opaque_defines, "ERHE_HAS_MATERIAL_BLENDING_MODE(value)"), "(((value) != 6) && ((value) != 5))");
    // A specialized key names its mode.
    EXPECT_EQ(find_define(opaque_key.get_defines(table), "ERHE_MATERIAL_ALPHA_TESTED_CLASS"), std::nullopt);
}

TEST(Shader_axis, packing_the_empty_run_time_set_gives_zero_words)
{
    const Vertex_format     format = make_format();
    const Shader_axis_table table  = make_compile_time_table();
    for (const Shader_key& key : make_keys(format)) {
        EXPECT_EQ(pack_primitive_axes(key, table),   Shader_axis_words{});
        EXPECT_EQ(pack_environment_axes(key, table), Shader_axis_words{});
        Shader_key unpacked = key;
        unpack_primitive_axes(Shader_axis_words{}, unpacked, table);
        unpack_environment_axes(Shader_axis_words{}, unpacked, table);
        EXPECT_EQ(unpacked, key);
    }
}

TEST(Shader_axis, pack_and_unpack_round_trip)
{
    const Shader_axis_table table = make_test_table();
    Shader_key key{};
    key.set(Shader_bool::USE_BASE_COLOR_TEXTURE, true);
    key.set(Shader_bool::USE_CIRCULAR_BRUSHED_METAL, true);
    key.set(Shader_int::BXDF_MODEL,             5u);
    key.set(Shader_int::MATERIAL_BLENDING_MODE, 6u);
    key.set(Shader_int::BASE_COLOR_TEXGEN_MODE, 10u);
    key.set(Shader_bool::USE_DDGI, true);
    key.set(Shader_int::SHADOW_FILTER, 6u);
    key.set(Shader_int::LIGHT_COUNT_SPOT_SHADOWMAPPED, 7u); // a count: no packed bits

    Shader_key unpacked{};
    unpack_primitive_axes(pack_primitive_axes(key, table), unpacked, table);
    unpack_environment_axes(pack_environment_axes(key, table), unpacked, table);
    Shader_key expected = key;
    expected.set(Shader_int::LIGHT_COUNT_SPOT_SHADOWMAPPED, 0u);
    EXPECT_EQ(unpacked, expected);
}

TEST(Shader_axis, specialized_forms_are_literals_of_the_key)
{
    Shader_key key{};
    key.set(Shader_bool::USE_NORMAL_TEXTURE, true);
    key.set(Shader_int::BXDF_MODEL, 2u);
    key.set(Shader_int::LIGHT_COUNT_SPOT_SHADOWMAPPED, 3u);
    const std::vector<std::pair<std::string, std::string>> defines = key.get_defines();
    EXPECT_EQ(find_define(defines, "ERHE_USE_NORMAL_TEXTURE"),            "1");
    EXPECT_EQ(find_define(defines, "ERHE_HAS_USE_NORMAL_TEXTURE"),        "1");
    EXPECT_EQ(find_define(defines, "ERHE_IS_USE_NORMAL_TEXTURE"),         "true");
    EXPECT_EQ(find_define(defines, "ERHE_USE_BASE_COLOR_TEXTURE"),        std::nullopt);
    EXPECT_EQ(find_define(defines, "ERHE_HAS_USE_BASE_COLOR_TEXTURE"),    "0");
    EXPECT_EQ(find_define(defines, "ERHE_IS_USE_BASE_COLOR_TEXTURE"),     "false");
    EXPECT_EQ(find_define(defines, "ERHE_HAS_BXDF_MODEL(value)"),         "(ERHE_BXDF_MODEL == (value))");
    EXPECT_EQ(find_define(defines, "ERHE_VALUE_BXDF_MODEL"),              "2");
    EXPECT_EQ(find_define(defines, "ERHE_HAS_LIGHT_COUNT_SPOT_SHADOWMAPPED"),   "3");
    EXPECT_EQ(find_define(defines, "ERHE_VALUE_LIGHT_COUNT_SPOT_SHADOWMAPPED"), "3");
    EXPECT_EQ(find_define(defines, "ERHE_GENERIC"),                       std::nullopt);
}

TEST(Shader_axis, generic_forms_read_the_packed_words)
{
    const Vertex_format     format  = make_format();
    const Shader_axis_table table   = make_test_table();
    const Shader_key        generic = make_generic_key(Shader_key{}, &format, table);
    const std::vector<std::pair<std::string, std::string>> defines = generic.get_defines(table);
    EXPECT_EQ(find_define(defines, "ERHE_GENERIC"),                    "1");
    EXPECT_EQ(find_define(defines, "ERHE_HAS_USE_NORMAL_TEXTURE"),     "1");
    EXPECT_EQ(find_define(defines, "ERHE_IS_USE_NORMAL_TEXTURE"),      "((ERHE_PRIMITIVE_AXES_0 & 2u) != 0u)");
    EXPECT_EQ(find_define(defines, "ERHE_BXDF_MODEL"),                 std::nullopt);
    EXPECT_EQ(find_define(defines, "ERHE_HAS_BXDF_MODEL(value)"),      "1");
    EXPECT_EQ(find_define(defines, "ERHE_VALUE_BXDF_MODEL"),           "int((ERHE_PRIMITIVE_AXES_0 >> 3u) & 7u)");
    EXPECT_EQ(find_define(defines, "ERHE_IS_USE_DDGI"),                "((ERHE_ENVIRONMENT_AXES_0 & 1u) != 0u)");
    EXPECT_EQ(find_define(defines, "ERHE_VALUE_LIGHT_COUNT_SPOT_SHADOWMAPPED"), "ERHE_RUNTIME_LIGHT_COUNT_SPOT_SHADOWMAPPED");
    // A compile-time axis of the generic shader is a literal.
    EXPECT_EQ(find_define(defines, "ERHE_IS_USE_SKINNING"),            "false");
}

TEST(Shader_axis, environment_axes_are_run_time)
{
    for (const Shader_bool axis : {Shader_bool::USE_DDGI, Shader_bool::USE_LIGHTMAP, Shader_bool::USE_SHADOW_TINT}) {
        EXPECT_EQ(c_shader_axis_table.get(axis).axis_class, Shader_axis_class::environment) << static_cast<uint32_t>(axis);
        EXPECT_EQ(c_shader_axis_table.get(axis).word, 0u);
    }
    for (const Shader_int axis : {
        Shader_int::LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED, Shader_int::LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED,
        Shader_int::LIGHT_COUNT_SPOT_SHADOWMAPPED,        Shader_int::LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED,
        Shader_int::LIGHT_COUNT_POINT_SHADOWMAPPED,       Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED,
        Shader_int::SHADOW_DEPTH_BITS
    }) {
        EXPECT_EQ(c_shader_axis_table.get(axis).axis_class, Shader_axis_class::environment) << static_cast<uint32_t>(axis);
        EXPECT_EQ(c_shader_axis_table.get(axis).word, 0u);
    }
    // Kept compile_time by step 14's measurements (doc/erhe/shader_variants.md "Axis classes").
    EXPECT_EQ(c_shader_axis_table.get(Shader_bool::SOLID_WIREFRAME).axis_class,         Shader_axis_class::compile_time);
    EXPECT_EQ(c_shader_axis_table.get(Shader_bool::LIGHT_SHADING_CLUSTERED).axis_class, Shader_axis_class::compile_time);
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::SHADOW_FILTER).axis_class,            Shader_axis_class::compile_time);
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::SHADOW_BIAS).axis_class,              Shader_axis_class::compile_time);
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::SHADOW_TECHNIQUE).axis_class,         Shader_axis_class::compile_time);
    // A key of every environment value round trips through the words of the real table.
    Shader_key key{};
    key.set(Shader_bool::USE_LIGHTMAP,    true);
    key.set(Shader_bool::USE_SHADOW_TINT, true);
    key.set(Shader_int::SHADOW_DEPTH_BITS, 24u);
    key.set(Shader_int::LIGHT_COUNT_SPOT_SHADOWMAPPED, 2u); // a count: no packed bits
    Shader_key unpacked{};
    unpack_environment_axes(pack_environment_axes(key), unpacked);
    Shader_key expected = key;
    expected.set(Shader_int::LIGHT_COUNT_SPOT_SHADOWMAPPED, 0u);
    EXPECT_EQ(unpacked, expected);
    EXPECT_EQ(pack_primitive_axes(key), Shader_axis_words{});
}

TEST(Shader_axis, material_model_axes_of_step_15)
{
    // Run-time: the draw's model and blending mode, in primitive word 0 (doc/erhe/shader_variants.md "Primitive words").
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::BXDF_MODEL).axis_class,             Shader_axis_class::primitive);
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::MATERIAL_BLENDING_MODE).axis_class, Shader_axis_class::primitive);
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::BXDF_MODEL).word,             0u);
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::MATERIAL_BLENDING_MODE).word, 0u);
    // Kept compile_time by step 15's measurements (doc/erhe/shader_variants.md "Axis classes").
    EXPECT_EQ(c_shader_axis_table.get(Shader_bool::USE_CIRCULAR_BRUSHED_METAL).axis_class,        Shader_axis_class::compile_time);
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::CIRCULAR_BRUSHED_METAL_TEXGEN_MODE).axis_class, Shader_axis_class::compile_time);
    // Run-time since step 20j: a material set unlit keeps its generic key.
    EXPECT_EQ(c_shader_axis_table.get(Shader_int::SPECULAR_ANTI_ALIASING).axis_class,             Shader_axis_class::environment);
    // A key of every primitive value round trips through the words of the real table.
    Shader_key key{};
    key.set(Shader_int::BXDF_MODEL,             static_cast<uint32_t>(Bxdf_model::leaf));
    key.set(Shader_int::MATERIAL_BLENDING_MODE, static_cast<uint32_t>(Material_blending_mode::alpha_test));
    Shader_key unpacked{};
    unpack_primitive_axes(pack_primitive_axes(key), unpacked);
    EXPECT_EQ(unpacked, key);
    EXPECT_EQ(pack_environment_axes(key), Shader_axis_words{});
}

TEST(Shader_axis, generic_key_of_a_color_key_clears_the_environment)
{
    const Vertex_format format = make_format();
    Shader_key key{};
    key.set(Shader_bool::USE_DDGI, true);
    key.set(Shader_int::SHADOW_DEPTH_BITS, 16u);
    key.set(Shader_int::LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED, 1u);
    Shader_key other{};
    other.set(Shader_bool::USE_SHADOW_TINT, true);
    other.set(Shader_int::SHADOW_DEPTH_BITS, 32u);
    other.set(Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED, 3u);
    EXPECT_EQ(make_generic_key(key, &format), make_generic_key(other, &format));
    const std::vector<std::pair<std::string, std::string>> defines = make_generic_key(key, &format).get_defines();
    EXPECT_EQ(find_define(defines, "ERHE_SHADOW_DEPTH_BITS"),         std::nullopt);
    EXPECT_EQ(find_define(defines, "ERHE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED"), std::nullopt);
    EXPECT_EQ(find_define(defines, "ERHE_HAS_SHADOW_DEPTH_BITS(value)"), "1");
    EXPECT_EQ(find_define(defines, "ERHE_VALUE_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED"), "ERHE_RUNTIME_LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED");
    EXPECT_EQ(find_define(defines, "ERHE_IS_USE_DDGI"),               "((ERHE_ENVIRONMENT_AXES_0 & 1u) != 0u)");
    EXPECT_EQ(find_define(defines, "ERHE_IS_SOLID_WIREFRAME"),        "false");
}

TEST(Shader_axis, environment_words_apply_the_force_masks)
{
    Shader_key environment{};
    environment.set(Shader_bool::USE_DDGI, true);
    environment.set(Shader_int::SHADOW_DEPTH_BITS, 16u);
    const Shader_bool_mask force_enable  = make_shader_bool_mask(Shader_bool::USE_LIGHTMAP) | make_shader_bool_mask(Shader_bool::VARIANT_DEPTH_ONLY);
    const Shader_bool_mask force_disable = make_shader_bool_mask(Shader_bool::USE_DDGI);
    const Environment_axis_words words = make_environment_axis_words(environment, force_enable, force_disable);

    Shader_key expected{};
    expected.set(Shader_bool::USE_LIGHTMAP, true);
    expected.set(Shader_int::SHADOW_DEPTH_BITS, 16u);
    EXPECT_EQ(words.environment, pack_environment_axes(expected));

    // With a primitive classification the environment word holds the environment axes alone.
    const Shader_axis_table      table       = make_test_table();
    const Environment_axis_words test_words  = make_environment_axis_words(
        Shader_key{},
        make_shader_bool_mask(Shader_bool::USE_NORMAL_TEXTURE) | make_shader_bool_mask(Shader_bool::USE_DDGI),
        make_shader_bool_mask(Shader_bool::USE_BASE_COLOR_TEXTURE),
        table
    );
    EXPECT_EQ(test_words.environment[0], 1u << table.get(Shader_bool::USE_DDGI).shift);
}
