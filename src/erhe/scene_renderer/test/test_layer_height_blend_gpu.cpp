// The layer height blend variant of standard.vert / standard.frag (doc/erhe/shader_variants.md "Layer materials")
// compiles and links for a layered material with a shared height map on the layer weight vertex format, with the
// layers sampled at World XZ and at the terrain UV, with and without the vertex alpha wetness (also in the position
// passes), with the shader debug modes that read the mix and with the fp16 paths where the device has them.

#include "gpu_test_fixture.hpp"
#include "scene_renderer_test_logging.hpp"

#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/texture_reference.hpp"
#include "erhe_item/item.hpp"
#include "erhe_primitive/material.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace erhe::scene_renderer::test {

using erhe::graphics::test::Gpu_test;

namespace {

// A Texture_reference that is an item but not a GPU texture: binds the shared height map slot for the key.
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

} // anonymous namespace

class Layer_height_blend_gpu_test : public Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();
        initialize_scene_renderer_test_logging();
        m_mesh_memory = std::make_unique<Mesh_memory>(m_mesh_memory_config, device());
        m_program_interface_config.shader_paths = {
            std::filesystem::path{ERHE_SCENE_RENDERER_TEST_REPO_ROOT} / "res" / "shaders"
        };
        m_program_interface    = std::make_unique<Program_interface>(device(), *m_mesh_memory, m_program_interface_config);
        m_shader_variant_cache = std::make_unique<Shader_variant_cache>(device(), *m_program_interface);
    }

    void TearDown() override
    {
        m_shader_variant_cache.reset();
        m_program_interface.reset();
        m_mesh_memory.reset();
        Gpu_test::TearDown();
    }

    Mesh_memory_config                    m_mesh_memory_config{};
    std::unique_ptr<Mesh_memory>          m_mesh_memory;
    Program_interface_config              m_program_interface_config{};
    std::unique_ptr<Program_interface>    m_program_interface;
    std::unique_ptr<Shader_variant_cache> m_shader_variant_cache;
};

TEST_F(Layer_height_blend_gpu_test, standard_variants_compile)
{
    using erhe::primitive::Material;
    const std::shared_ptr<Material> layered = std::make_shared<Material>(std::string_view{"layered"});
    erhe::primitive::Layer_materials layers{};
    layers[0] = std::make_shared<Material>(std::string_view{"sand"});
    layers[3] = std::make_shared<Material>(std::string_view{"rock"});
    layered->set_layer_materials(layers);
    layered->set_detail_blend_texture(std::make_shared<Height_map_texture>("height map"));

    std::vector<Shader_debug> debug_modes{
        Shader_debug::none, Shader_debug::terrain_checker, Shader_debug::base_color,
        Shader_debug::terrain_height_map, Shader_debug::terrain_layer_weights, Shader_debug::terrain_layer_blend_weights,
        Shader_debug::terrain_walkability, Shader_debug::normal_curvature, Shader_debug::roughness, Shader_debug::vertex_color_alpha
    };
    std::vector<uint32_t>     fp16_masks{0u};
    if (device().get_info().shader_float16) {
        fp16_masks.push_back(fp16_paths_all);
    }
    const erhe::dataformat::Vertex_format& format = m_mesh_memory->vertex_format_layer_weights;
    // The layers' texture coordinate source: the terrain's default World XZ and the terrain UV.
    const erhe::primitive::Texgen_mode texgen_modes[] = {erhe::primitive::Texgen_mode::world_xz, erhe::primitive::Texgen_mode::terrain_uv};
    for (const erhe::primitive::Texgen_mode texgen_mode : texgen_modes) {
        layered->set_slot_texgen_mode(layered->get_data().texture_samplers.base_color, texgen_mode);
        for (const bool height_blend : {false, true}) {
            layered->set_layer_height_blend(height_blend);
            for (const erhe::primitive::Layer_wetness_source wetness : {erhe::primitive::Layer_wetness_source::none, erhe::primitive::Layer_wetness_source::vertex_alpha}) {
                layered->set_layer_wetness(erhe::primitive::Layer_wetness{.source = wetness});
                const bool wet = (wetness == erhe::primitive::Layer_wetness_source::vertex_alpha);
                for (const Shader_debug debug_mode : debug_modes) {
                    for (const uint32_t fp16_mask : fp16_masks) {
                        Shader_key environment{};
                        environment.set(Shader_int::SHADER_DEBUG, static_cast<uint32_t>(debug_mode));
                        environment.set(Shader_int::FP16_PATHS,   fp16_mask);
                        const Shader_key key = environment.derive(layered.get(), &format, Vertex_space::node, Vertex_motion::rest);
                        ASSERT_TRUE(key.get(Shader_bool::USE_LAYER_MATERIALS));
                        EXPECT_EQ(key.get(Shader_bool::USE_LAYER_HEIGHT_BLEND), height_blend);
                        EXPECT_EQ(key.get(Shader_bool::USE_LAYER_WETNESS), wet);
                        EXPECT_EQ(key.get(Shader_int::BASE_COLOR_TEXGEN_MODE), erhe::primitive::to_uint32(texgen_mode));
                        const erhe::graphics::Reloadable_shader_stages* stages = m_shader_variant_cache->get(key, &format);
                        EXPECT_NE(stages, nullptr)
                            << "texgen " << erhe::primitive::c_str(texgen_mode) << " height blend " << height_blend << " wet " << wet
                            << " debug " << static_cast<uint32_t>(debug_mode) << " fp16 " << fp16_mask;
                    }
                }
                // The position passes of a wet terrain chunk: depth, ID and shadow read no wetness.
                for (const Shader_bool pass : {Shader_bool::VARIANT_DEPTH_ONLY, Shader_bool::VARIANT_ID_RENDER, Shader_bool::VARIANT_SHADOW_DISTANCE}) {
                    Shader_key key = Shader_key{}.derive(layered.get(), &format, Vertex_space::node, Vertex_motion::rest);
                    key.set(pass, true);
                    EXPECT_NE(m_shader_variant_cache->get(key, &format), nullptr)
                        << "texgen " << erhe::primitive::c_str(texgen_mode) << " height blend " << height_blend << " wet " << wet
                        << " pass " << static_cast<uint32_t>(pass);
                }
            }
        }
    }
}

// The Terrain Walkability debug mode on a terrain chunk without a palette (the layer weight formats, a plain material)
// and on a mesh without the walkability attribute (the plain formats), which draws black.
TEST_F(Layer_height_blend_gpu_test, terrain_walkability_variants_compile)
{
    using erhe::primitive::Material;
    const std::shared_ptr<Material> plain = std::make_shared<Material>(std::string_view{"plain"});
    const erhe::dataformat::Vertex_format* const formats[] = {
        &m_mesh_memory->vertex_format_layer_weights,
        &m_mesh_memory->vertex_format_layer_weights_optimized,
        &m_mesh_memory->vertex_format_not_skinned,
        &m_mesh_memory->vertex_format_not_skinned_optimized
    };
    for (std::size_t i = 0; i < std::size(formats); ++i) {
        const erhe::dataformat::Vertex_format* const format = formats[i];
        Shader_key environment{};
        environment.set(Shader_int::SHADER_DEBUG, static_cast<uint32_t>(Shader_debug::terrain_walkability));
        const Shader_key key = environment.derive(plain.get(), format, Vertex_space::node, Vertex_motion::rest);
        EXPECT_FALSE(key.get(Shader_bool::USE_LAYER_MATERIALS));
        const erhe::graphics::Reloadable_shader_stages* stages = m_shader_variant_cache->get(key, format);
        EXPECT_NE(stages, nullptr) << "format " << i;
    }
}

// The macro variation variants (doc/erhe/shader_variants.md "Macro variation") on a layered and a plain material, on the
// layer weight and the plain formats, with the debug modes that show the base color and with the fp16 paths.
TEST_F(Layer_height_blend_gpu_test, macro_variation_variants_compile)
{
    using erhe::primitive::Material;
    const std::shared_ptr<Material> layered = std::make_shared<Material>(std::string_view{"layered"});
    erhe::primitive::Layer_materials layers{};
    layers[0] = std::make_shared<Material>(std::string_view{"sand"});
    layered->set_layer_materials(layers);
    layered->set_layer_wetness(erhe::primitive::Layer_wetness{.source = erhe::primitive::Layer_wetness_source::vertex_alpha});
    const std::shared_ptr<Material> plain = std::make_shared<Material>(std::string_view{"plain"});
    std::vector<uint32_t> fp16_masks{0u};
    if (device().get_info().shader_float16) {
        fp16_masks.push_back(fp16_paths_all);
    }
    const erhe::dataformat::Vertex_format* const formats[] = {&m_mesh_memory->vertex_format_layer_weights, &m_mesh_memory->vertex_format_not_skinned};
    for (const std::shared_ptr<Material>& material : {layered, plain}) {
        material->set_macro_variation(erhe::primitive::Macro_variation{.mode = erhe::primitive::Macro_variation_mode::on, .scale_0 = 20.0f, .scale_1 = 120.0f});
        for (const erhe::dataformat::Vertex_format* const format : formats) {
            for (const Shader_debug debug_mode : {Shader_debug::none, Shader_debug::base_color, Shader_debug::terrain_checker}) {
                for (const uint32_t fp16_mask : fp16_masks) {
                    Shader_key environment{};
                    environment.set(Shader_int::SHADER_DEBUG, static_cast<uint32_t>(debug_mode));
                    environment.set(Shader_int::FP16_PATHS,   fp16_mask);
                    const Shader_key key = environment.derive(material.get(), format, Vertex_space::node, Vertex_motion::rest);
                    ASSERT_TRUE(key.get(Shader_bool::USE_MACRO_VARIATION));
                    EXPECT_NE(m_shader_variant_cache->get(key, format), nullptr)
                        << material->get_name() << " format " << (format == formats[0] ? "layer weights" : "plain")
                        << " debug " << static_cast<uint32_t>(debug_mode) << " fp16 " << fp16_mask;
                }
            }
            Shader_key depth_key = Shader_key{}.derive(material.get(), format, Vertex_space::node, Vertex_motion::rest);
            depth_key.set(Shader_bool::VARIANT_DEPTH_ONLY, true);
            EXPECT_NE(m_shader_variant_cache->get(depth_key, format), nullptr) << material->get_name() << " depth";
        }
    }
}

} // namespace erhe::scene_renderer::test
