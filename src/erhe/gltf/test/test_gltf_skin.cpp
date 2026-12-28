// Skins on export (doc/erhe/gltf.md "Skins on export"): every skinned mesh of a
// scene becomes a valid glTF skin, and what a file cannot hold is reported.

#include "gltf_test_util.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

constexpr uint64_t c_content = erhe::Item_flags::content | erhe::Item_flags::show_in_ui;

constexpr std::array<std::array<uint32_t, 4>, 4> c_joints{{{0, 0, 0, 0}, {0, 1, 0, 0}, {1, 0, 0, 0}, {1, 0, 0, 0}}};
constexpr std::array<std::array<float, 4>, 4>    c_weights{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.75f, 0.25f, 0.0f, 0.0f}, {0.75f, 0.25f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}}};

enum class Influences : unsigned int { none, authored };

// A quad skinned to two joints, in a scene of its own.
class Skinned_scene
{
public:
    explicit Skinned_scene(const Influences influences)
    {
        const std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("quad");
        GEO::Mesh& geo_mesh = geometry->get_mesh();
        geo_mesh.vertices.set_single_precision();
        geo_mesh.vertices.create_vertices(4);
        const std::array<GEO::vec3f, 4> positions{GEO::vec3f{-1.0f, 0.0f, 0.0f}, GEO::vec3f{1.0f, 0.0f, 0.0f}, GEO::vec3f{1.0f, 4.0f, 0.0f}, GEO::vec3f{-1.0f, 4.0f, 0.0f}};
        for (GEO::index_t vertex = 0; vertex < 4; ++vertex) {
            erhe::geometry::set_pointf(geo_mesh.vertices, vertex, positions[vertex]);
        }
        geo_mesh.facets.create_quad(0, 1, 2, 3);
        geometry->process({.flags = erhe::geometry::Geometry::process_flag_connect | erhe::geometry::Geometry::process_flag_build_edges});
        if (influences == Influences::authored) {
            for (GEO::index_t vertex = 0; vertex < 4; ++vertex) {
                geometry->get_attributes().vertex_joint_indices(0).set(vertex, GEO::vec4u{c_joints[vertex][0], c_joints[vertex][1], c_joints[vertex][2], c_joints[vertex][3]});
                geometry->get_attributes().vertex_joint_weights(0).set(vertex, GEO::vec4f{c_weights[vertex][0], c_weights[vertex][1], c_weights[vertex][2], c_weights[vertex][3]});
            }
        }

        root_joint = add_joint("Root", scene.get_root_node(), glm::vec3{0.5f, 0.0f, 0.0f});
        tip_joint  = add_joint("Tip",  root_joint,            glm::vec3{0.0f, 2.0f, 0.0f});
        skin = std::make_shared<erhe::scene::Skin>("rig");
        skin->skin_data.joints                = {root_joint, tip_joint};
        skin->skin_data.inverse_bind_matrices = {glm::mat4{1.0f}, erhe::math::create_translation<float>(glm::vec3{0.0f, -4.0f, 1.0f})};

        mesh = std::make_shared<erhe::scene::Mesh>("body");
        mesh->enable_flag_bits(c_content);
        mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(geometry), {});
        mesh->skin = skin;
        mesh->set_parent(scene.get_root_node());
    }

    [[nodiscard]] static auto add_joint(const std::string& name, const std::shared_ptr<erhe::scene::Node>& parent, const glm::vec3 position) -> std::shared_ptr<erhe::scene::Node>
    {
        const std::shared_ptr<erhe::scene::Xform> joint = std::make_shared<erhe::scene::Xform>(name);
        joint->enable_flag_bits(c_content);
        joint->set_parent(parent);
        joint->set_parent_from_node(erhe::math::create_translation<float>(position));
        return joint;
    }

    // The text form: fastgltf validates that one alone.
    [[nodiscard]] auto write(const std::filesystem::path& path) const -> erhe::gltf::Gltf_export_document
    {
        erhe::gltf::Gltf_export_document document = erhe::gltf::export_gltf_document(
            erhe::gltf::Gltf_export_arguments{.root_node = *scene.get_root_node(), .binary = false}, path
        );
        EXPECT_TRUE(document.error.empty()) << document.error;
        EXPECT_TRUE(erhe::gltf::write_gltf_document(path, document));
        return document;
    }

    erhe::scene::Scene                 scene{"source", nullptr};
    std::shared_ptr<erhe::scene::Node> root_joint;
    std::shared_ptr<erhe::scene::Node> tip_joint;
    std::shared_ptr<erhe::scene::Skin> skin;
    std::shared_ptr<erhe::scene::Mesh> mesh;
};

[[nodiscard]] auto get_body(const erhe::gltf::Gltf_data& data) -> std::shared_ptr<erhe::scene::Mesh>
{
    for (const std::shared_ptr<erhe::scene::Node>& node : data.nodes) {
        if (node && (node->get_name() == "body")) {
            return erhe::scene::get_mesh(node.get());
        }
    }
    return {};
}

[[nodiscard]] auto get_path(const char* const file_name) -> std::filesystem::path
{
    return erhe_gltf_test::process_temporary_directory() / file_name;
}

void expect_same_skin(const erhe::scene::Skin& loaded, const erhe::scene::Skin& source)
{
    ASSERT_EQ(loaded.skin_data.joints.size(), source.skin_data.joints.size());
    EXPECT_EQ(loaded.skin_data.inverse_bind_matrices, source.skin_data.inverse_bind_matrices);
    for (std::size_t i = 0; i < source.skin_data.joints.size(); ++i) {
        EXPECT_EQ(loaded.skin_data.joints[i]->get_name(),        source.skin_data.joints[i]->get_name());
        EXPECT_EQ(loaded.skin_data.joints[i]->world_from_node(), source.skin_data.joints[i]->world_from_node());
    }
}

} // anonymous namespace

TEST(Gltf_skin, geometry_influences_survive_the_round_trip)
{
    const Skinned_scene                    source{Influences::authored};
    const std::filesystem::path            path     = get_path("skinned_geometry.gltf");
    const erhe::gltf::Gltf_export_document document = source.write(path);
    EXPECT_TRUE(document.lost_content.empty());
    EXPECT_NE(document.bytes.find("JOINTS_0"),  std::string::npos);
    EXPECT_NE(document.bytes.find("WEIGHTS_0"), std::string::npos);

    erhe::scene::Scene                       scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data              data = erhe_gltf_test::parse_file(path, scene);
    const std::shared_ptr<erhe::scene::Mesh> body = get_body(data);
    ASSERT_TRUE(body);
    ASSERT_TRUE(body->skin);
    expect_same_skin(*body->skin, *source.skin);
    const std::shared_ptr<erhe::geometry::Geometry> geometry = body->get_primitives().front().primitive->render_shape->get_geometry_const();
    ASSERT_TRUE(geometry);
    for (GEO::index_t vertex = 0; vertex < 4; ++vertex) {
        const std::optional<GEO::vec4u> joints  = geometry->get_attributes().vertex_joint_indices(0).try_get(vertex);
        const std::optional<GEO::vec4f> weights = geometry->get_attributes().vertex_joint_weights(0).try_get(vertex);
        ASSERT_TRUE(joints.has_value() && weights.has_value());
        for (GEO::index_t i = 0; i < 4; ++i) {
            EXPECT_EQ(joints .value()[i], c_joints [vertex][i]);
            EXPECT_EQ(weights.value()[i], c_weights[vertex][i]);
        }
    }
}

// What a reader without ERHE_geometry sees.
TEST(Gltf_skin, geometry_influences_are_core_attributes)
{
    const Skinned_scene              source{Influences::authored};
    const std::filesystem::path      path     = get_path("skinned_core.gltf");
    erhe::gltf::Gltf_export_document document = source.write(path);
    std::string::size_type position = 0;
    while ((position = document.bytes.find("ERHE_geometry", position)) != std::string::npos) {
        document.bytes.replace(position, 4, "XXXX");
    }
    ASSERT_TRUE(erhe::gltf::write_gltf_document(path, document));

    erhe::scene::Scene                       scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data              data = erhe_gltf_test::parse_file(path, scene);
    const std::shared_ptr<erhe::scene::Mesh> body = get_body(data);
    ASSERT_TRUE(body);
    const std::shared_ptr<erhe::primitive::Primitive> primitive = body->get_primitives().front().primitive;
    ASSERT_TRUE(primitive->render_shape->has_triangle_soup());
    ASSERT_TRUE(primitive->make_geometry());
    const std::shared_ptr<erhe::geometry::Geometry> geometry = primitive->render_shape->get_geometry();
    ASSERT_EQ(geometry->get_mesh().vertices.nb(), 4u);
    for (GEO::index_t vertex = 0; vertex < 4; ++vertex) {
        const GEO::vec3f  point         = erhe::geometry::get_pointf(geometry->get_mesh().vertices, vertex);
        const std::size_t  source_vertex = (point.y == 0.0f) ? ((point.x < 0.0f) ? 0 : 1) : ((point.x > 0.0f) ? 2 : 3);
        const std::optional<GEO::vec4u> joints  = geometry->get_attributes().vertex_joint_indices(0).try_get(vertex);
        const std::optional<GEO::vec4f> weights = geometry->get_attributes().vertex_joint_weights(0).try_get(vertex);
        ASSERT_TRUE(joints.has_value() && weights.has_value());
        for (GEO::index_t i = 0; i < 4; ++i) {
            EXPECT_EQ(joints .value()[i], c_joints [source_vertex][i]);
            EXPECT_EQ(weights.value()[i], c_weights[source_vertex][i]);
        }
    }
}

// erhe draws a skinned vertex without influences at the first joint; the file says so.
TEST(Gltf_skin, a_skinned_mesh_without_influences_is_written_with_its_skin)
{
    const Skinned_scene                    source{Influences::none};
    const std::filesystem::path            path     = get_path("skinned_bare.gltf");
    const erhe::gltf::Gltf_export_document document = source.write(path);
    EXPECT_TRUE(document.lost_content.empty());

    erhe::scene::Scene                       scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data              data = erhe_gltf_test::parse_file(path, scene);
    const std::shared_ptr<erhe::scene::Mesh> body = get_body(data);
    ASSERT_TRUE(body);
    ASSERT_TRUE(body->skin);
    expect_same_skin(*body->skin, *source.skin);
}

TEST(Gltf_skin, a_skin_with_a_joint_outside_the_scene_is_reported)
{
    const Skinned_scene         source{Influences::authored};
    const std::filesystem::path path = get_path("skinned_lost.gltf");
    source.tip_joint->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    const erhe::gltf::Gltf_export_document document = source.write(path);
    ASSERT_EQ(document.lost_content.size(), 1u);
    EXPECT_NE(document.lost_content.front().find("'rig'"), std::string::npos) << document.lost_content.front();
    EXPECT_NE(document.lost_content.front().find("'Tip'"), std::string::npos) << document.lost_content.front();

    erhe::scene::Scene                       scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data              data = erhe_gltf_test::parse_file(path, scene);
    const std::shared_ptr<erhe::scene::Mesh> body = get_body(data);
    ASSERT_TRUE(body);
    EXPECT_FALSE(body->skin);
}
