// What parse_gltf() does with a document whose references, ranges or values cannot be used (doc/erhe/gltf.md
// "Checking a file"). Each case changes one value of a valid document that is built here.

#include "gltf_test_util.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <taskflow/taskflow.hpp>

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

// Everything the glTF loader logs while it lives.
class Log_capture
{
public:
    Log_capture()
        : m_logger{spdlog::get("erhe.gltf.log")}
        , m_sink  {std::make_shared<spdlog::sinks::ostream_sink_mt>(m_stream)}
        , m_level {m_logger->level()}
    {
        m_logger->sinks().push_back(m_sink);
        m_logger->set_level(spdlog::level::warn);
    }
    ~Log_capture() noexcept
    {
        m_logger->set_level(m_level);
        std::erase(m_logger->sinks(), m_sink);
    }

    [[nodiscard]] auto text() const -> std::string { return m_stream.str(); }

private:
    std::ostringstream              m_stream;
    std::shared_ptr<spdlog::logger> m_logger;
    spdlog::sink_ptr                m_sink;
    spdlog::level::level_enum       m_level;
};

constexpr float c_nan      = std::numeric_limits<float>::quiet_NaN();
constexpr float c_infinity = std::numeric_limits<float>::infinity();

// The bytes of the document's one buffer, in the order of its bufferViews.
class Binary
{
public:
    std::array<float, 9>    positions   {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}; // view 0, offset 0
    std::array<uint32_t, 3> indices     {0, 1, 2};                                             // view 1, offset 36
    std::array<float, 32>   matrices    {};                                                    // view 2, offset 48
    std::array<float, 2>    times       {0.0f, 1.0f};                                          // view 3, offset 176
    std::array<float, 6>    translations{0.0f, 0.0f, 0.0f, 1.0f, 2.0f, 3.0f};                  // view 4, offset 184
    std::array<uint32_t, 2> geometry    {3, 0};                                                // view 5, offset 208

    [[nodiscard]] auto to_string() const -> std::string
    {
        std::string bytes;
        const auto append = [&bytes](const auto& values) {
            bytes.append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(values[0]));
        };
        append(positions);
        append(indices);
        append(matrices);
        append(times);
        append(translations);
        append(geometry);
        return bytes;
    }
};

constexpr std::string_view c_document = R"({
"asset":{"version":"2.0"},
"extensionsUsed":["KHR_materials_variants","KHR_lights_punctual","KHR_implicit_shapes","KHR_physics_rigid_bodies","EXT_mesh_gpu_instancing"],
"extensions":{
 "KHR_materials_variants":{"variants":[{"name":"red"}]},
 "KHR_lights_punctual":{"lights":[{"type":"point"}]},
 "KHR_implicit_shapes":{"shapes":[{"type":"sphere","sphere":{"radius":1.0}}]},
 "KHR_physics_rigid_bodies":{"physicsMaterials":[{"staticFriction":0.5}],"collisionFilters":[{"collisionSystems":["a"]}],"physicsJoints":[{"limits":[{"linearAxes":[0],"min":0.0,"max":0.0}]}]}
},
"scene":0,
"scenes":[{"nodes":[0,5]}],
"nodes":[
 {"name":"root","children":[1,2]},
 {"name":"body","mesh":0,"skin":0},
 {"name":"joint_a","children":[3]},
 {"name":"joint_b"},
 {"name":"loose"},
 {"name":"props","children":[6,7,8,9]},
 {"name":"camera","camera":0},
 {"name":"light","extensions":{"KHR_lights_punctual":{"light":0}}},
 {"name":"copies","mesh":0,"extensions":{"EXT_mesh_gpu_instancing":{"attributes":{"TRANSLATION":4}}}},
 {"name":"ball","extensions":{"KHR_physics_rigid_bodies":{"motion":{},"collider":{"geometry":{"shape":0},"physicsMaterial":0,"collisionFilter":0},"joint":{"connectedNode":0,"joint":0}}}}
],
"cameras":[{"type":"perspective","perspective":{"yfov":1.0,"znear":0.1}}],
"meshes":[{"name":"triangle","primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0,"extensions":{"KHR_materials_variants":{"mappings":[{"material":0,"variants":[0]}]}}}]}],
"materials":[{"name":"paint","normalTexture":{"index":0},"occlusionTexture":{"index":0},"emissiveTexture":{"index":0},"pbrMetallicRoughness":{"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":0}}}],
"textures":[{"sampler":0,"source":0}],
"samplers":[{}],
"images":[{"name":"picture","bufferView":0,"mimeType":"image/png"}],
"skins":[{"name":"rig","joints":[2,3],"skeleton":2,"inverseBindMatrices":2}],
"animations":[{"name":"walk","samplers":[{"input":3,"output":4},{"input":3,"output":4}],"channels":[{"sampler":0,"target":{"node":2,"path":"translation"}},{"sampler":1,"target":{"node":3,"path":"translation"}}]}],
"accessors":[
 {"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
 {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"},
 {"bufferView":2,"componentType":5126,"count":2,"type":"MAT4"},
 {"bufferView":3,"componentType":5126,"count":2,"type":"SCALAR"},
 {"bufferView":4,"componentType":5126,"count":2,"type":"VEC3"}
],
"bufferViews":[
 {"buffer":0,"byteOffset":0,"byteLength":36},
 {"buffer":0,"byteOffset":36,"byteLength":12},
 {"buffer":0,"byteOffset":48,"byteLength":128},
 {"buffer":0,"byteOffset":176,"byteLength":8},
 {"buffer":0,"byteOffset":184,"byteLength":24},
 {"buffer":0,"byteOffset":208,"byteLength":8}
],
"buffers":[{"byteLength":216}]
})";

[[nodiscard]] auto replace(const std::string_view document, const std::string_view from, const std::string_view to) -> std::string
{
    std::string text{document};
    const std::size_t at = text.find(from);
    EXPECT_NE(at, std::string::npos) << from;
    EXPECT_EQ(text.find(from, at + 1), std::string::npos) << from << " is there twice";
    if (at != std::string::npos) {
        text.replace(at, from.size(), to);
    }
    return text;
}

[[nodiscard]] auto count_primitives(const erhe::scene::Mesh* const mesh) -> std::size_t
{
    return (mesh != nullptr) ? mesh->get_primitives().size() : 0;
}

class Loaded
{
public:
    Loaded(const std::string_view json, const Binary& binary)
    {
        const std::filesystem::path path = erhe_gltf_test::write_temporary_file("check.glb", erhe_gltf_test::make_glb(json, binary.to_string()));
        const Log_capture capture;
        data = erhe_gltf_test::parse_file(path, scene);
        scan = erhe::gltf::scan_gltf(path);
        log  = capture.text();
    }

    // The parts a case can lose, as one line.
    [[nodiscard]] auto summary() const -> std::string
    {
        std::size_t node_count = 0;
        for (const std::shared_ptr<erhe::scene::Node>& node : data.nodes) {
            node_count += node ? 1 : 0;
        }
        const erhe::scene::Mesh* const body = (data.nodes.size() > 1) ? erhe::scene::get_mesh(data.nodes[1].get()).get() : nullptr;
        std::size_t copy_count = 0;
        if ((data.nodes.size() > 8) && data.nodes[8]) {
            copy_count = data.nodes[8]->get_children().size();
        }
        const std::size_t image_count = std::count_if(
            data.image_sources.begin(), data.image_sources.end(),
            [](const std::shared_ptr<erhe::gltf::Gltf_image_source>& source) -> bool { return static_cast<bool>(source); }
        );
        const std::size_t binding_count = data.material_variants.empty() ? 0 : data.material_variants.front().bindings.size();
        return fmt::format(
            "nodes {} primitives {} material {} skin {} copies {} channels {} images {} variants {}",
            node_count,
            count_primitives(body),
            ((count_primitives(body) > 0) && body->get_primitives().front().material) ? 1 : 0,
            ((body != nullptr) && body->skin) ? 1 : 0,
            copy_count,
            data.animations.empty() ? 0 : data.animations.front()->channels.size(),
            image_count,
            binding_count
        );
    }

    erhe::scene::Scene    scene{"test", nullptr};
    erhe::gltf::Gltf_data data;
    erhe::gltf::Gltf_scan scan;
    std::string           log;
};

constexpr std::string_view c_complete = "nodes 9 primitives 1 material 1 skin 1 copies 2 channels 2 images 1 variants 3";

class Damage
{
public:
    const char*      name;
    std::string_view from;
    std::string_view to;
    std::string_view summary;
    std::string_view message; // part of a logged line
};

class Gltf_check_damage : public testing::TestWithParam<Damage>
{
};

} // anonymous namespace

TEST(Gltf_check, the_document_is_valid)
{
    const Loaded loaded{c_document, Binary{}};
    EXPECT_TRUE(loaded.data.errors.empty());
    EXPECT_TRUE(loaded.scan.errors.empty());
    EXPECT_EQ(loaded.summary(), c_complete);
    EXPECT_EQ(loaded.log, "");
    ASSERT_EQ(loaded.data.physics.node_physics.size(), 1u);
    EXPECT_TRUE(loaded.data.physics.node_physics.front().joint.has_value());
}

TEST_P(Gltf_check_damage, the_element_is_left_out_and_named)
{
    const Damage& damage = GetParam();
    const Loaded  loaded{replace(c_document, damage.from, damage.to), Binary{}};
    EXPECT_TRUE(loaded.data.errors.empty());
    EXPECT_TRUE(loaded.scan.errors.empty());
    EXPECT_EQ(loaded.summary(), damage.summary);
    EXPECT_NE(loaded.log.find(damage.message), std::string::npos) << loaded.log;
}

constexpr std::string_view c_no_mesh = "nodes 9 primitives 0 material 0 skin 1 copies 2 channels 2 images 1 variants 0";
constexpr std::string_view c_no_skin = "nodes 9 primitives 1 material 1 skin 0 copies 2 channels 2 images 1 variants 3";
constexpr std::string_view c_no_copies = "nodes 9 primitives 1 material 1 skin 1 copies 0 channels 2 images 1 variants 2";
constexpr std::string_view c_no_image = "nodes 9 primitives 1 material 1 skin 1 copies 2 channels 2 images 0 variants 3";
constexpr std::string_view c_no_channel = "nodes 9 primitives 1 material 1 skin 1 copies 2 channels 0 images 1 variants 3";
constexpr std::string_view c_one_channel = "nodes 9 primitives 1 material 1 skin 1 copies 2 channels 1 images 1 variants 3";

INSTANTIATE_TEST_SUITE_P(
    Nodes, Gltf_check_damage,
    testing::Values(
        Damage{"child_index",       R"("joint_a","children":[3])", R"("joint_a","children":[3,99])", c_complete, "node 2 'joint_a' names child node 99, the file has 10"},
        Damage{"scene_index",       R"("nodes":[0,5])",            R"("nodes":[0,5,99])",            c_complete, "scene 0 names node 99, the file has 10"},
        Damage{"child_of_itself",   R"("joint_a","children":[3])", R"("joint_a","children":[3,2])",  c_complete, "node 2 'joint_a' names node 2 'joint_a' as its child"},
        Damage{"loop",              R"({"name":"joint_b"})",       R"({"name":"joint_b","children":[0]})", c_complete, "as its child, which is placed already"},
        Damage{"shared_child",      R"("children":[6,7,8,9])",     R"("children":[6,7,8,9,3])",      c_complete, "node 5 'props' names node 3 'joint_b' as its child"},
        Damage{"child_in_scene",    R"("nodes":[0,5])",            R"("nodes":[3,0,5])",             c_complete, "scene 0 names node 3 'joint_b', which is placed already"},
        Damage{"camera_index",      R"("camera":0})",              R"("camera":7})",                 c_complete, "node 6 'camera' names camera 7, the file has 1"},
        Damage{"light_index",       R"({"light":0})",              R"({"light":7})",                 c_complete, "node 7 'light' names light 7, the file has 1"},
        Damage{"mesh_index",        R"("mesh":0,"skin":0)",        R"("mesh":7,"skin":0)",
               "nodes 9 primitives 0 material 0 skin 0 copies 2 channels 2 images 1 variants 2", "node 1 'body' names mesh 7, the file has 1"},
        Damage{"skin_index",        R"("mesh":0,"skin":0)",        R"("mesh":0,"skin":7)",           c_no_skin,  "node 1 'body' names skin 7, the file has 1"},
        Damage{"instancing_index",  R"("TRANSLATION":4)",          R"("TRANSLATION":99)",            c_no_copies, "node 8 'copies': instancing TRANSLATION: accessor 99"},
        Damage{"instancing_type",   R"("TRANSLATION":4)",          R"("TRANSLATION":3)",             c_no_copies, "accessor 3 is SCALAR, not VEC3"},
        Damage{"shape_index",       R"("shape":0})",               R"("shape":7})",                  c_complete, "node 9 'ball' names physics shape 7, the file has 1"},
        Damage{"physics_material",  R"("physicsMaterial":0)",      R"("physicsMaterial":7)",         c_complete, "node 9 'ball' names physics material 7, the file has 1"},
        Damage{"collision_filter",  R"("collisionFilter":0)",      R"("collisionFilter":7)",         c_complete, "node 9 'ball' names collision filter 7, the file has 1"},
        Damage{"physics_joint",     R"("joint":0})",               R"("joint":7})",                  c_complete, "node 9 'ball' names physics joint 7, the file has 1"}
    ),
    [](const testing::TestParamInfo<Damage>& info) -> std::string { return info.param.name; }
);

INSTANTIATE_TEST_SUITE_P(
    Meshes, Gltf_check_damage,
    testing::Values(
        Damage{"index_accessor",      R"("indices":1)",         R"("indices":99)",       c_no_mesh, "mesh 0 'triangle' primitive 0: accessor 99"},
        Damage{"index_type",          R"("indices":1)",         R"("indices":4)",        c_no_mesh, "accessor 4 is VEC3, not SCALAR"},
        Damage{"index_component",     R"("indices":1)",         R"("indices":3)",        c_no_mesh, "accessor 3 holds no unsigned integers"},
        Damage{"position_accessor",   R"({"POSITION":0})",      R"({"POSITION":99})",    c_no_mesh, "POSITION: accessor 99"},
        Damage{"position_type",       R"({"POSITION":0})",      R"({"POSITION":3})",     c_no_mesh, "accessor 3 is SCALAR, not VEC3"},
        Damage{"no_position",         R"({"POSITION":0})",      R"({"NORMAL":0})",       c_no_mesh, "mesh 0 'triangle' primitive 0: it has no POSITION"},
        Damage{"attribute_accessor",  R"({"POSITION":0})",      R"({"POSITION":0,"NORMAL":99})", c_no_mesh, "NORMAL: accessor 99"},
        Damage{"count_above_view",    R"("count":3,"type":"VEC3")",   R"("count":4,"type":"VEC3")",   c_no_mesh, "accessor 0 has 4 elements of 12 bytes at 0, bufferView 0 has 36 bytes"},
        Damage{"count_largest",       R"("count":3,"type":"VEC3")",   R"("count":9223372036854775807,"type":"VEC3")", c_no_mesh, "accessor 0 has 9223372036854775807 elements"},
        Damage{"accessor_offset",     R"("count":3,"type":"VEC3")",   R"("byteOffset":4,"count":3,"type":"VEC3")", c_no_mesh, "elements of 12 bytes at 4, bufferView 0"},
        Damage{"no_index",            R"("count":3,"type":"SCALAR")", R"("count":0,"type":"SCALAR")", c_no_mesh, "it has no index"},
        Damage{"accessor_view",       R"({"bufferView":1,)",    R"({"bufferView":99,)",  c_no_mesh, "accessor 1 names bufferView 99, the file has 6"},
        Damage{"elements_without_bytes", R"({"bufferView":1,"componentType":5125,"count":3,)", R"({"componentType":5125,"count":4000000000,)", c_no_mesh, "4000000000 elements and no bufferView"},
        Damage{"view_buffer",         R"({"buffer":0,"byteOffset":36,)", R"({"buffer":9,"byteOffset":36,)", c_no_mesh, "bufferView 1 names buffer 9, the file has 1"},
        Damage{"view_length",         R"("byteOffset":36,"byteLength":12)", R"("byteOffset":36,"byteLength":4000)", c_no_mesh, "bufferView 1 has 4000 bytes at 36, buffer 0 has 216"},
        Damage{"view_stride",         R"("byteOffset":0,"byteLength":36)", R"("byteOffset":0,"byteLength":36,"byteStride":4)", c_no_mesh, "bufferView 0 has a stride of 4"},
        Damage{"sparse_view",         R"("count":3,"type":"SCALAR")",
               R"("count":3,"sparse":{"count":1,"indices":{"bufferView":99,"componentType":5125},"values":{"bufferView":1}},"type":"SCALAR")",
               c_no_mesh, "sparse data names bufferView 99"},
        Damage{"sparse_count",        R"("count":3,"type":"SCALAR")",
               R"("count":3,"sparse":{"count":9,"indices":{"bufferView":1,"componentType":5125},"values":{"bufferView":1}},"type":"SCALAR")",
               c_no_mesh, "accessor 1 has 3 elements and 9 sparse ones"},
        Damage{"material_index",      R"("indices":1,"material":0)", R"("indices":1,"material":7)",
               "nodes 9 primitives 1 material 0 skin 1 copies 2 channels 2 images 1 variants 3", "mesh 0 'triangle' primitive 0 names material 7, the file has 1"},
        Damage{"variant_material",    R"({"material":0,"variants":[0]})", R"({"material":7,"variants":[0]})",
               "nodes 9 primitives 1 material 1 skin 1 copies 2 channels 2 images 1 variants 0", "maps material 7 of 1"},
        Damage{"variant_index",       R"({"material":0,"variants":[0]})", R"({"material":0,"variants":[4000000000]})",
               "nodes 9 primitives 1 material 1 skin 1 copies 2 channels 2 images 1 variants 0", "for variant 4000000000 of 1"}
    ),
    [](const testing::TestParamInfo<Damage>& info) -> std::string { return info.param.name; }
);

INSTANTIATE_TEST_SUITE_P(
    Others, Gltf_check_damage,
    testing::Values(
        Damage{"normal_texture",      R"("normalTexture":{"index":0})",      R"("normalTexture":{"index":7})",      c_complete, "material 0 'paint' names texture 7, the file has 1"},
        Damage{"base_color_texture",  R"("baseColorTexture":{"index":0})",   R"("baseColorTexture":{"index":7})",   c_complete, "material 0 'paint' names texture 7, the file has 1"},
        Damage{"texture_image",       R"("source":0)",                       R"("source":7)",                       c_complete, "texture 0 names image 7, the file has 1"},
        Damage{"texture_sampler",     R"("sampler":0,"source")",             R"("sampler":7,"source")",             c_complete, "texture 0 names sampler 7, the file has 1"},
        Damage{"image_view",          R"("picture","bufferView":0)",         R"("picture","bufferView":99)",        c_no_image, "image 0 'picture': names bufferView 99, the file has 6"},
        Damage{"skin_joint",          R"("joints":[2,3])",                   R"("joints":[2,99])",                  c_no_skin,  "skin 0 'rig': joint node 99"},
        Damage{"skin_loose_joint",    R"("joints":[2,3])",                   R"("joints":[2,4])",                   c_no_skin,  "glTF skin 'rig': joint node 4 is not in the scene"},
        Damage{"skin_skeleton",       R"("skeleton":2)",                     R"("skeleton":99)",                    c_complete, "skin 0 'rig' names node 99"},
        Damage{"skin_matrix_type",    R"("inverseBindMatrices":2)",          R"("inverseBindMatrices":0)",          c_no_skin,  "accessor 0 is VEC3, not MAT4"},
        Damage{"skin_few_matrices",   R"("count":2,"type":"MAT4")",          R"("count":1,"type":"MAT4")",          c_no_skin,  "it has 2 joints and 1 matrices"},
        Damage{"skin_more_matrices",  R"("joints":[2,3])",                   R"("joints":[2])",                     c_complete, ""},
        Damage{"sampler_input",       R"([{"input":3,"output":4},{)",        R"([{"input":99,"output":4},{)",       c_one_channel, "animation 0 'walk' sampler 0: accessor 99"},
        Damage{"sampler_input_type",  R"([{"input":3,"output":4},{)",        R"([{"input":4,"output":4},{)",        c_one_channel, "accessor 4 is VEC3, not SCALAR"},
        Damage{"sampler_output",      R"([{"input":3,"output":4},{)",        R"([{"input":3,"output":99},{)",       c_one_channel, "animation 0 'walk' sampler 0: accessor 99"},
        Damage{"channel_sampler",     R"({"sampler":0,"target")",            R"({"sampler":7,"target")",            c_one_channel, "animation 0 'walk' has a channel of sampler 7, it has 2"},
        Damage{"channel_node",        R"({"node":2,"path")",                 R"({"node":99,"path")",                c_one_channel, "animation 0 'walk' has a channel of node 99, the file has 10"},
        Damage{"key_count",           R"("count":2,"type":"SCALAR")",        R"("count":3,"type":"SCALAR")",        c_no_channel,  "accessor 3 has 3 elements"}
    ),
    [](const testing::TestParamInfo<Damage>& info) -> std::string { return info.param.name; }
);

TEST(Gltf_check, a_position_that_is_not_finite_leaves_the_primitive_out)
{
    for (const float value : {c_nan, c_infinity}) {
        Binary binary{};
        binary.positions[4] = value;
        const Loaded loaded{c_document, binary};
        EXPECT_TRUE(loaded.data.errors.empty());
        EXPECT_EQ(loaded.summary(), c_no_mesh);
        EXPECT_NE(loaded.log.find("position that is not a finite number"), std::string::npos) << loaded.log;
    }
}

TEST(Gltf_check, a_key_time_that_is_not_finite_leaves_the_channels_out)
{
    for (const float value : {c_nan, -c_infinity}) {
        Binary binary{};
        binary.times[0] = value;
        const Loaded loaded{c_document, binary};
        EXPECT_EQ(loaded.summary(), c_no_channel);
        EXPECT_NE(loaded.log.find("key time that is not a finite number"), std::string::npos) << loaded.log;
    }
}

TEST(Gltf_check, a_file_shorter_than_its_buffer_loses_what_is_not_there)
{
    // The BIN chunk ends before the translations.
    const std::string bytes = Binary{}.to_string();
    const std::filesystem::path path = erhe_gltf_test::write_temporary_file("short.glb", erhe_gltf_test::make_glb(c_document, std::string_view{bytes}.substr(0, 184)));
    erhe::scene::Scene scene{"test", nullptr};
    const Log_capture  capture;
    const erhe::gltf::Gltf_data data = erhe_gltf_test::parse_file(path, scene);
    EXPECT_TRUE(data.errors.empty());
    ASSERT_EQ(data.animations.size(), 1u);
    EXPECT_TRUE(data.animations.front()->channels.empty());
    EXPECT_EQ(data.meshes.front()->get_primitives().size(), 1u);
    EXPECT_NE(capture.text().find("bufferView 4 has 24 bytes at 184, buffer 0 has 184"), std::string::npos) << capture.text();
}

namespace {

// `depth` nodes, each the child of the one before.
[[nodiscard]] auto make_chain(const std::size_t depth) -> std::string
{
    std::string json = R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[)";
    for (std::size_t i = 0; i < depth; ++i) {
        json += ((i + 1) < depth) ? fmt::format(R"({{"children":[{}]}},)", i + 1) : std::string{"{}"};
    }
    return json + "]}";
}

} // anonymous namespace

TEST(Gltf_check, a_deep_node_tree_is_refused_by_parse_and_scan)
{
    // A thread of its own, as in the editor: its stack is smaller than that of the test program.
    std::thread thread{
        []() {
            const Loaded deepest{make_chain(256), Binary{}};
            EXPECT_TRUE(deepest.data.errors.empty());
            EXPECT_EQ(deepest.data.nodes.size(), 256u);
            EXPECT_TRUE(deepest.scan.errors.empty());
        }
    };
    thread.join();

    const Loaded too_deep{make_chain(257), Binary{}};
    ASSERT_EQ(too_deep.data.errors.size(), 1u);
    EXPECT_NE(too_deep.data.errors.front().find("node 256 is nested more than 256 nodes deep"), std::string::npos) << too_deep.data.errors.front();
    ASSERT_EQ(too_deep.scan.errors.size(), 1u);
    EXPECT_EQ(too_deep.scan.errors.front(), too_deep.data.errors.front());
}

TEST(Gltf_check, a_file_without_scenes_shows_every_node_once)
{
    // Nodes 1 and 2 are each other's child, node 3 is a child of two.
    const Loaded loaded{
        R"({"asset":{"version":"2.0"},"nodes":[{"children":[3,99]},{"children":[2]},{"children":[1,3]},{}]})",
        Binary{}
    };
    EXPECT_TRUE(loaded.data.errors.empty());
    ASSERT_EQ(loaded.data.nodes.size(), 4u);
    for (const std::shared_ptr<erhe::scene::Node>& node : loaded.data.nodes) {
        EXPECT_TRUE(node);
    }
    EXPECT_EQ(loaded.data.nodes[3]->get_parent_node(), loaded.data.nodes[0]);
    EXPECT_EQ(loaded.data.nodes[2]->get_parent_node(), loaded.data.nodes[1]);
}

TEST(Gltf_check, scenes_may_share_a_root_node)
{
    const Loaded loaded{
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0,1]},{"nodes":[1,2]}],"nodes":[{},{"children":[3]},{},{}]})",
        Binary{}
    };
    EXPECT_TRUE(loaded.data.errors.empty());
    EXPECT_EQ(loaded.log, "");
    EXPECT_EQ(std::count(loaded.data.nodes.begin(), loaded.data.nodes.end(), nullptr), 1);
}

namespace {

// One facet, without edges; its corners are the accessor `corners`.
[[nodiscard]] auto with_geometry(const std::string_view corners, const std::string_view attributes = "") -> std::string
{
    std::string json = replace(
        c_document,
        R"("extensions":{"KHR_materials_variants":{"mappings":[{"material":0,"variants":[0]}]}})",
        fmt::format(
            R"("extensions":{{"ERHE_geometry":{{"vertex_count":3,"facet_count":1,"corner_count":3,"edge_count":0,"facet_vertex_counts":5,"facet_vertex_indices":{},"attributes":[{}]}}}})",
            corners, attributes
        )
    );
    json = replace(json, R"("count":2,"type":"VEC3"})", R"("count":2,"type":"VEC3"},{"bufferView":5,"componentType":5125,"count":1,"type":"SCALAR"})");
    return replace(json, R"("extensionsUsed":[)", R"("extensionsUsed":["ERHE_geometry",)");
}

[[nodiscard]] auto count_facets(const Loaded& loaded, const std::size_t index = 0) -> std::size_t
{
    const std::vector<erhe::scene::Mesh_primitive>& primitives = loaded.data.meshes.front()->get_primitives();
    if ((index >= primitives.size()) || !primitives[index].primitive || !primitives[index].primitive->render_shape) {
        return 0;
    }
    const std::shared_ptr<erhe::geometry::Geometry>& geometry = primitives[index].primitive->render_shape->get_geometry_const();
    return geometry ? geometry->get_mesh().facets.nb() : 0;
}

} // anonymous namespace

TEST(Gltf_check, a_stored_geometry_is_read)
{
    const Loaded loaded{with_geometry("1"), Binary{}};
    EXPECT_EQ(count_facets(loaded), 1u);
    EXPECT_EQ(loaded.log, "");
}

TEST(Gltf_check, a_stored_geometry_shares_an_accessor_with_plain_triangles)
{
    // The first primitive reads accessor 1 as its triangles, the geometry of the second as its corners.
    const std::string json = replace(
        with_geometry("1"),
        R"({"attributes":{"POSITION":0},"indices":1,"material":0,)",
        R"({"attributes":{"POSITION":0},"indices":1},{"attributes":{"POSITION":0},"material":0,)"
    );
    const Loaded loaded{json, Binary{}};
    EXPECT_TRUE(loaded.data.errors.empty());
    EXPECT_EQ(loaded.data.meshes.front()->get_primitives().size(), 2u);
    EXPECT_EQ(count_facets(loaded, 1), 1u);
}

TEST(Gltf_check, a_stored_geometry_that_cannot_be_read_gives_its_triangles)
{
    class Case
    {
    public:
        std::string_view corners;
        std::string_view attributes;
        std::string_view message;
    };
    for (const Case& test_case : {
        Case{"99", "", "ERHE_geometry of mesh 0 primitive 0: facet_vertex_indices: accessor 99"},
        Case{"0",  "", "facet_vertex_indices: accessor 0 is VEC3, not SCALAR"},
        Case{"1",  R"({"name":"x","element":"vertex","element_type":"float","element_size":4,"dimension":1,"item_count":3,"buffer_view":99})", "names bufferView 99"},
        Case{"1",  R"({"name":"normal","element":"vertex","element_type":"vec4f","element_size":16,"dimension":1,"item_count":3,"buffer_view":0})", "falling back to triangles"}
    }) {
        const Loaded loaded{with_geometry(test_case.corners, test_case.attributes), Binary{}};
        EXPECT_TRUE(loaded.data.errors.empty());
        EXPECT_EQ(count_facets(loaded), 0u);
        EXPECT_EQ(loaded.data.meshes.front()->get_primitives().size(), 1u);
        EXPECT_NE(loaded.log.find(test_case.message), std::string::npos) << loaded.log;
    }
}

TEST(Gltf_check, an_offset_outside_the_view_is_named_also_for_no_elements)
{
    constexpr std::string_view c_no_primitive = "nodes 9 primitives 0 material 0 skin 1 copies 2 channels 2 images 1 variants 0";
    class Case
    {
    public:
        std::string_view from;
        std::string_view to;
        std::string_view summary;
        std::string_view message;
    };
    for (const Case& test_case : {
        Case{R"({"bufferView":1,"componentType":5125,"count":3)", R"({"bufferView":1,"byteOffset":4000,"componentType":5125,"count":0)", c_no_primitive, "accessor 1 starts at 4000, bufferView 1 has 12 bytes"},
        Case{R"({"bufferView":3,"componentType":5126,"count":2)", R"({"bufferView":3,"byteOffset":4000,"componentType":5126,"count":0)", c_no_channel,   "accessor 3 starts at 4000, bufferView 3 has 8 bytes"}
    }) {
        const Loaded loaded{replace(c_document, test_case.from, test_case.to), Binary{}};
        EXPECT_TRUE(loaded.data.errors.empty());
        EXPECT_EQ(loaded.summary(), test_case.summary);
        EXPECT_NE(loaded.log.find(test_case.message), std::string::npos) << loaded.log;
    }
    // The output of the animation, which the instances of node 8 read too.
    const Loaded output{replace(c_document, R"({"bufferView":4,"componentType":5126,"count":2)", R"({"bufferView":4,"byteOffset":4000,"componentType":5126,"count":0)"), Binary{}};
    EXPECT_NE(output.log.find("animation 0 'walk' sampler 0: accessor 4 starts at 4000, bufferView 4 has 24 bytes"), std::string::npos) << output.log;

    const std::string json = replace(
        with_geometry("5"),
        R"({"bufferView":5,"componentType":5125,"count":1,)",
        R"({"bufferView":5,"byteOffset":4000,"componentType":5125,"count":0,)"
    );
    const Loaded stored{json, Binary{}};
    EXPECT_EQ(count_facets(stored), 0u);
    EXPECT_NE(stored.log.find("facet_vertex_counts: accessor 5 starts at 4000"), std::string::npos) << stored.log;
}

TEST(Gltf_check, a_stride_of_zero_is_no_stride)
{
    const Loaded loaded{replace(c_document, R"("byteOffset":0,"byteLength":36)", R"("byteOffset":0,"byteLength":36,"byteStride":0)"), Binary{}};
    EXPECT_EQ(loaded.summary(), c_complete);
    EXPECT_EQ(loaded.log, "");
    const std::shared_ptr<erhe::primitive::Primitive>& primitive = loaded.data.meshes.front()->get_primitives().front().primitive;
    ASSERT_TRUE(primitive && primitive->render_shape);
    const std::shared_ptr<erhe::geometry::Geometry>& geometry = primitive->render_shape->get_geometry();
    ASSERT_TRUE(geometry);
    EXPECT_EQ(geometry->get_mesh().vertices.nb(), 3u); // three different positions
    EXPECT_EQ(geometry->get_mesh().facets.nb(),   1u);
}

TEST(Gltf_check, a_document_in_memory_whose_buffer_is_elsewhere_is_refused)
{
    const std::string  json = replace(c_document, R"({"byteLength":216})", R"({"byteLength":216,"uri":"missing.bin"})");
    const std::string  glb  = erhe_gltf_test::make_glb(json, "");
    erhe::scene::Scene scene{"test", nullptr};
    tf::Executor       executor{1};
    const std::shared_ptr<erhe::scene::Node> root_node = scene.get_root_node();
    const erhe::gltf::Gltf_data data = erhe::gltf::parse_gltf(
        erhe::gltf::Gltf_parse_arguments{
            .executor  = executor,
            .root_node = root_node,
            .path      = erhe_gltf_test::process_temporary_directory() / "memory.glb",
            .parallel  = false,
            .glb_data  = std::as_bytes(std::span<const char>{glb.data(), glb.size()})
        }
    );
    EXPECT_EQ(data.errors.size(), 1u);
}
