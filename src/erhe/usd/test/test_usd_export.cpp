#include "test_temporary_directory.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_item/item.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_property/property_metadata.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_usd/usd.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

// M6 value types: no shipped item property is a double or a mat4 yet (M8
// adds the first), so the custom-attribute leg of both is exercised with
// two properties registered on the node owner type here.
const erhe::property::Property<double> c_usd_test_double =
    erhe::property::Property<double>::register_property("usd_test_double", erhe::scene::Node::property_owner_type());
const erhe::property::Property<glm::mat4> c_usd_test_matrix =
    erhe::property::Property<glm::mat4>::register_property("usd_test_matrix", erhe::scene::Node::property_owner_type());
const erhe::property::Property<erhe::property::Asset_path> c_usd_test_asset =
    erhe::property::Property<erhe::property::Asset_path>::register_property("usd_test_asset", erhe::scene::Node::property_owner_type());
const erhe::property::Property<std::vector<float>> c_usd_test_floats =
    erhe::property::Property<std::vector<float>>::register_property("usd_test_floats", erhe::scene::Node::property_owner_type());
const erhe::property::Property<std::vector<int>> c_usd_test_ints =
    erhe::property::Property<std::vector<int>>::register_property("usd_test_ints", erhe::scene::Node::property_owner_type());

[[nodiscard]] auto test_data_path(const char* file_name) -> std::filesystem::path
{
    return std::filesystem::path{ERHE_USD_TEST_DATA_DIR} / file_name;
}

[[nodiscard]] auto temporary_path(const char* file_name) -> std::filesystem::path
{
    const std::filesystem::path directory = erhe_usd_test::process_temporary_directory() / "erhe_usd_export_tests";
    std::error_code             error_code{};
    std::filesystem::create_directories(directory, error_code);
    return directory / file_name;
}

[[nodiscard]] auto find_node(const erhe::usd::Usd_data& data, const std::string& name) -> std::shared_ptr<erhe::scene::Node>
{
    for (const std::shared_ptr<erhe::scene::Node>& node : data.nodes) {
        if (node && (node->get_name() == name)) {
            return node;
        }
    }
    return {};
}

[[nodiscard]] auto find_material(const erhe::usd::Usd_data& data, const std::string& name) -> std::shared_ptr<erhe::primitive::Material>
{
    for (const std::shared_ptr<erhe::primitive::Material>& material : data.materials) {
        if (material && (material->get_name() == name)) {
            return material;
        }
    }
    return {};
}

// Load a USD file, write it back out with save_usda, and load the result.
// Everything the writer is asked to preserve has to survive that pair.
class Round_trip
{
public:
    explicit Round_trip(const char* source_file_name)
    {
        source_root = std::make_shared<erhe::scene::Xform>("import_root");
        const erhe::usd::Usd_load_arguments load_arguments{
            .path          = test_data_path(source_file_name),
            .root_node     = source_root,
            .mesh_layer_id = 0
        };
        source = erhe::usd::load_usd(load_arguments);
    }

    void save_and_reload(const char* written_file_name)
    {
        written_path = temporary_path(written_file_name);
        const erhe::usd::Usd_save_arguments save_arguments{
            .path        = written_path,
            .root_node   = source_root,
            .materials   = source.data.materials,
            .dome_lights = source.data.dome_lights
        };
        save = erhe::usd::save_usda(save_arguments);

        reloaded_root = std::make_shared<erhe::scene::Xform>("reload_root");
        const erhe::usd::Usd_load_arguments reload_arguments{
            .path          = written_path,
            .root_node     = reloaded_root,
            .mesh_layer_id = 0
        };
        reloaded = erhe::usd::load_usd(reload_arguments);
    }

    std::shared_ptr<erhe::scene::Node> source_root;
    std::shared_ptr<erhe::scene::Node> reloaded_root;
    std::filesystem::path              written_path;
    erhe::usd::Usd_load_result         source;
    erhe::usd::Usd_save_result         save;
    erhe::usd::Usd_load_result         reloaded;
};

// The exposure write is the import's inverse: a stop in the file, the linear
// multiplier it stands for in erhe, and the same stop in the file again.
TEST(Camera_exposure_round_trip, multiplier_is_written_back_as_the_same_stop)
{
    Round_trip trip{"camera_exposure.usda"};
    ASSERT_TRUE(trip.source.error.empty()) << trip.source.error;
    trip.save_and_reload("camera_exposure.usda");
    ASSERT_TRUE(trip.save.error.empty()) << trip.save.error;
    ASSERT_TRUE(trip.reloaded.error.empty()) << trip.reloaded.error;
    ASSERT_EQ(trip.reloaded.data.cameras.size(), 2u);
    for (const std::shared_ptr<erhe::scene::Camera>& camera : trip.reloaded.data.cameras) {
        ASSERT_TRUE(camera.operator bool());
        if (camera->get_name() == "dim") {
            EXPECT_FLOAT_EQ(camera->get_exposure(), 0.5f);
        } else if (camera->get_name() == "bright") {
            EXPECT_FLOAT_EQ(camera->get_exposure(), 4.0f);
        }
    }
}

class Cube_round_trip : public testing::Test
{
protected:
    void SetUp() override
    {
        trip = std::make_unique<Round_trip>("cube.usda");
        ASSERT_TRUE(trip->source.error.empty()) << trip->source.error;
        trip->save_and_reload("cube.usda");
        ASSERT_TRUE(trip->save.error.empty()) << trip->save.error;
        ASSERT_TRUE(trip->reloaded.error.empty()) << trip->reloaded.error;
    }

    std::unique_ptr<Round_trip> trip;
};

TEST_F(Cube_round_trip, file_is_written)
{
    EXPECT_TRUE(std::filesystem::exists(trip->written_path));
    EXPECT_EQ(trip->reloaded.data.up_axis, "Y");
    EXPECT_DOUBLE_EQ(trip->reloaded.data.meters_per_unit, 1.0);
}

TEST_F(Cube_round_trip, node_names_survive)
{
    EXPECT_TRUE(find_node(trip->reloaded.data, "root").operator bool());
    EXPECT_TRUE(find_node(trip->reloaded.data, "cube").operator bool());
    EXPECT_TRUE(find_node(trip->reloaded.data, "cam").operator bool());
    EXPECT_TRUE(find_node(trip->reloaded.data, "sun").operator bool());
    // The materials scope is a Scope prim and the materials below it are
    // material prims: the four prims above are the whole node list.
    EXPECT_EQ(trip->reloaded.data.nodes.size(), 4u);
}

TEST_F(Cube_round_trip, mesh_topology_survives)
{
    const std::shared_ptr<erhe::scene::Node> node = find_node(trip->reloaded.data, "cube");
    ASSERT_TRUE(node.operator bool());
    const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
    ASSERT_TRUE(mesh.operator bool());

    // One primitive per materialBind GeomSubset, the way the source file's
    // subset plus its remainder came in.
    ASSERT_EQ(mesh->get_primitives().size(), 2u);
    std::size_t facet_count  = 0;
    std::size_t vertex_count = 0;
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
        ASSERT_TRUE(mesh_primitive.primitive.operator bool());
        ASSERT_TRUE(mesh_primitive.primitive->render_shape.operator bool());
        const std::shared_ptr<erhe::geometry::Geometry>& geometry = mesh_primitive.primitive->render_shape->get_geometry_const();
        ASSERT_TRUE(geometry.operator bool());
        facet_count  += geometry->get_mesh().facets.nb();
        vertex_count += geometry->get_mesh().vertices.nb();
    }
    EXPECT_EQ(facet_count, 6u);
    // Four vertices for the one-facet subset, eight for the five-facet rest.
    EXPECT_EQ(vertex_count, 12u);
}

TEST_F(Cube_round_trip, subset_material_bindings_survive)
{
    const std::shared_ptr<erhe::scene::Node> node = find_node(trip->reloaded.data, "cube");
    ASSERT_TRUE(node.operator bool());
    const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
    ASSERT_TRUE(mesh.operator bool());

    std::set<std::string> bound_material_names;
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
        ASSERT_TRUE(mesh_primitive.material.operator bool());
        bound_material_names.insert(mesh_primitive.material->get_name());
    }
    EXPECT_EQ(bound_material_names, (std::set<std::string>{"Blue", "Red"}));
}

TEST_F(Cube_round_trip, material_local_sets_survive)
{
    using erhe::primitive::Material;
    const std::shared_ptr<Material> red = find_material(trip->reloaded.data, "Red");
    ASSERT_TRUE(red.operator bool());
    EXPECT_EQ(red->get_value_source(Material::base_color_property.get()), erhe::property::Value_source::local);
    EXPECT_NEAR(red->get_value(Material::base_color_property).x, 0.8f, 1e-5f);
    EXPECT_NEAR(red->get_value(Material::base_color_property).y, 0.1f, 1e-5f);
    EXPECT_NEAR(red->get_value(Material::base_color_property).z, 0.1f, 1e-5f);
    EXPECT_NEAR(red->get_value(Material::roughness_property).x, 0.4f, 1e-5f);

    const std::shared_ptr<Material> blue = find_material(trip->reloaded.data, "Blue");
    ASSERT_TRUE(blue.operator bool());
    EXPECT_NEAR(blue->get_value(Material::metallic_property), 1.0f, 1e-5f);
    EXPECT_NEAR(blue->get_value(Material::base_color_property).z, 0.9f, 1e-5f);
    // Nothing the source file left unauthored became a local value.
    EXPECT_NE(blue->get_value_source(Material::ior_property.get()), erhe::property::Value_source::local);
}

// A `Camera` prim and a UsdLux prim of the stage are erhe Camera / Light
// prims with their own xformOps (doc/erhe/usd_compatibility_design.md C5).
TEST_F(Cube_round_trip, camera_and_light_prims_round_trip_with_their_own_xform_ops)
{
    const std::shared_ptr<erhe::scene::Node> cam = find_node(trip->reloaded.data, "cam");
    ASSERT_TRUE(cam.operator bool());
    EXPECT_TRUE(erhe::is<erhe::scene::Camera>(cam.get()));
    EXPECT_EQ(cam->get_class_type_name(), "Camera");
    const glm::vec3 cam_translation = cam->parent_from_node_transform().get_translation();
    EXPECT_NEAR(cam_translation.x, 0.0f, 1e-5f);
    EXPECT_NEAR(cam_translation.y, 1.0f, 1e-5f);
    EXPECT_NEAR(cam_translation.z, 7.0f, 1e-5f);

    const std::shared_ptr<erhe::scene::Node> sun = find_node(trip->reloaded.data, "sun");
    ASSERT_TRUE(sun.operator bool());
    EXPECT_TRUE(erhe::is<erhe::scene::Light>(sun.get()));
    EXPECT_EQ(sun->get_class_type_name(), "Light");
    const glm::vec3 sun_translation = sun->parent_from_node_transform().get_translation();
    EXPECT_NEAR(sun_translation.x, 3.0f, 1e-5f);
    EXPECT_NEAR(sun_translation.y, 4.0f, 1e-5f);
    EXPECT_NEAR(sun_translation.z, 5.0f, 1e-5f);
}

TEST_F(Cube_round_trip, camera_values_survive)
{
    using erhe::scene::Camera;
    const std::shared_ptr<erhe::scene::Node> node = find_node(trip->reloaded.data, "cam");
    ASSERT_TRUE(node.operator bool());
    const std::shared_ptr<Camera> camera = erhe::scene::get_camera(node.get());
    ASSERT_TRUE(camera.operator bool());

    EXPECT_NEAR(camera->get_value(Camera::perspective_z_near_property), 0.1f, 1e-4f);
    EXPECT_NEAR(camera->get_value(Camera::perspective_z_far_property), 1000.0f, 1e-2f);
    EXPECT_EQ(camera->get_value(Camera::projection_type_property), erhe::scene::Projection::Type::perspective_vertical);
    // The source file's 50 mm lens with a 36 x 24 aperture.
    EXPECT_NEAR(camera->get_value(Camera::fov_y_property), 2.0f * std::atan(12.0f / 50.0f), 1e-4f);
    EXPECT_NEAR(camera->get_value(Camera::fov_x_property), 2.0f * std::atan(18.0f / 50.0f), 1e-4f);
}

TEST_F(Cube_round_trip, light_values_survive)
{
    using erhe::scene::Light;
    const std::shared_ptr<erhe::scene::Node> node = find_node(trip->reloaded.data, "sun");
    ASSERT_TRUE(node.operator bool());
    const std::shared_ptr<Light> light = erhe::scene::get_light(node.get());
    ASSERT_TRUE(light.operator bool());

    EXPECT_EQ(light->get_value(Light::light_type_property), erhe::scene::Light_type::directional);
    EXPECT_NEAR(light->get_value(Light::color_property).x, 1.0f, 1e-5f);
    EXPECT_NEAR(light->get_value(Light::color_property).y, 0.9f, 1e-5f);
    EXPECT_NEAR(light->get_value(Light::color_property).z, 0.8f, 1e-5f);
    EXPECT_NEAR(light->get_value(Light::intensity_property), 3.0f, 1e-5f);
}

class Authored_round_trip : public testing::Test
{
protected:
    void SetUp() override
    {
        trip = std::make_unique<Round_trip>("authored.usda");
        ASSERT_TRUE(trip->source.error.empty()) << trip->source.error;

        // An erhe-only property with no USD attribute of its own: it can only
        // come back through the `erhe:Owner:name` custom attribute form.
        const std::shared_ptr<erhe::scene::Node> lamp_node = find_node(trip->source.data, "lamp");
        ASSERT_TRUE(lamp_node.operator bool());
        const std::shared_ptr<erhe::scene::Light> lamp = erhe::scene::get_light(lamp_node.get());
        ASSERT_TRUE(lamp.operator bool());
        lamp->set_value(erhe::scene::Light::range_property, 12.5f);

        // A double and a mat4 local value on a node, to be carried by the
        // `double` and `matrix4d` custom attributes.
        const std::shared_ptr<erhe::scene::Node> shown = find_node(trip->source.data, "shown");
        ASSERT_TRUE(shown.operator bool());
        shown->set_value(c_usd_test_double, 0.1 + 1.0e-12);
        glm::mat4 matrix{1.0f};
        matrix[0] = glm::vec4{0.5f,  0.25f, 0.0f,  0.0f};
        matrix[3] = glm::vec4{1.5f, -2.25f, 3.75f, 1.0f};
        shown->set_value(c_usd_test_matrix, matrix);

        // An asset path and the two array types, to be carried by the
        // `asset`, `float[]` and `int[]` custom attributes (M6).
        shown->set_value(c_usd_test_asset, erhe::property::Asset_path{"./textures/wood_base_color.png"});
        shown->set_value(c_usd_test_floats, std::vector<float>{0.5f, -1.25f, 2.0f});
        shown->set_value(c_usd_test_ints, std::vector<int>{-1, 0, 7});

        trip->save_and_reload("authored.usda");
        ASSERT_TRUE(trip->save.error.empty()) << trip->save.error;
        ASSERT_TRUE(trip->reloaded.error.empty()) << trip->reloaded.error;
    }

    std::unique_ptr<Round_trip> trip;
};

TEST_F(Authored_round_trip, visibility_survives)
{
    const std::shared_ptr<erhe::scene::Node> hidden = find_node(trip->reloaded.data, "hidden");
    ASSERT_TRUE(hidden.operator bool());
    EXPECT_EQ(hidden->get_value_source(erhe::Item_base::visible_property.get()), erhe::property::Value_source::local);
    EXPECT_FALSE(hidden->get_value(erhe::Item_base::visible_property));

    const std::shared_ptr<erhe::scene::Node> shown = find_node(trip->reloaded.data, "shown");
    ASSERT_TRUE(shown.operator bool());
    EXPECT_TRUE(shown->get_value(erhe::Item_base::visible_property));
}

TEST_F(Authored_round_trip, purpose_survives)
{
    const std::shared_ptr<erhe::scene::Node> helper = find_node(trip->reloaded.data, "helper");
    ASSERT_TRUE(helper.operator bool());
    EXPECT_EQ(helper->get_value_source(erhe::Item_base::purpose_property.get()), erhe::property::Value_source::local);
    EXPECT_EQ(helper->get_value(erhe::Item_base::purpose_property), erhe::Purpose::guide);
}

TEST_F(Authored_round_trip, light_temperature_survives)
{
    using erhe::scene::Light;
    const std::shared_ptr<erhe::scene::Node> node = find_node(trip->reloaded.data, "lamp");
    ASSERT_TRUE(node.operator bool());
    const std::shared_ptr<Light> light = erhe::scene::get_light(node.get());
    ASSERT_TRUE(light.operator bool());

    // The source file authors the temperature as `erhe:Light:temperature`;
    // the writer carries it in the UsdLux attribute pair the mapping names
    // (`inputs:colorTemperature` + `inputs:enableColorTemperature`), which is
    // what the importer reads back.
    EXPECT_EQ(light->get_value_source(Light::temperature_property.get()), erhe::property::Value_source::local);
    EXPECT_NEAR(light->get_value(Light::temperature_property), 5000.0f, 1e-3f);
}

TEST_F(Authored_round_trip, erhe_only_property_survives_as_custom_attribute)
{
    using erhe::scene::Light;
    const std::shared_ptr<erhe::scene::Node> node = find_node(trip->reloaded.data, "lamp");
    ASSERT_TRUE(node.operator bool());
    const std::shared_ptr<Light> light = erhe::scene::get_light(node.get());
    ASSERT_TRUE(light.operator bool());

    EXPECT_EQ(light->get_value_source(Light::range_property.get()), erhe::property::Value_source::local);
    EXPECT_NEAR(light->get_value(Light::range_property), 12.5f, 1e-4f);
}

TEST_F(Authored_round_trip, mesh_shadow_cast_survives_as_custom_attribute)
{
    const std::shared_ptr<erhe::scene::Node> node = find_node(trip->reloaded.data, "shown");
    ASSERT_TRUE(node.operator bool());
    const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
    ASSERT_TRUE(mesh.operator bool());
    EXPECT_TRUE(mesh->get_value(erhe::scene::Mesh::shadow_cast_property));
}

TEST_F(Authored_round_trip, unauthored_material_inputs_stay_unauthored)
{
    using erhe::primitive::Material;
    const std::shared_ptr<Material> material = find_material(trip->reloaded.data, "OnlyDiffuse");
    ASSERT_TRUE(material.operator bool());
    EXPECT_EQ(material->get_value_source(Material::base_color_property.get()), erhe::property::Value_source::local);
    EXPECT_NEAR(material->get_value(Material::base_color_property).x, 0.2f, 1e-5f);
    EXPECT_NEAR(material->get_value(Material::base_color_property).y, 0.4f, 1e-5f);
    EXPECT_NEAR(material->get_value(Material::base_color_property).z, 0.6f, 1e-5f);
    EXPECT_NE(material->get_value_source(Material::metallic_property.get()), erhe::property::Value_source::local);
    EXPECT_NE(material->get_value_source(Material::roughness_property.get()), erhe::property::Value_source::local);
}

TEST(Usd_identifier, sanitizing)
{
    EXPECT_EQ(erhe::usd::sanitize_usd_identifier("Cube.001"), "Cube_001");
    EXPECT_EQ(erhe::usd::sanitize_usd_identifier("1st"), "_1st");
    EXPECT_EQ(erhe::usd::sanitize_usd_identifier("a b-c"), "a_b_c");
    EXPECT_EQ(erhe::usd::sanitize_usd_identifier(""), "_");
    EXPECT_EQ(erhe::usd::sanitize_usd_identifier("already_valid_9"), "already_valid_9");
}

// Two erhe names that sanitize onto one spelling still yield two prims: the
// writer's name scope applies the M2 suffix rule after sanitizing.
TEST(Usd_identifier, colliding_names_are_suffixed)
{
    const std::shared_ptr<erhe::scene::Node> root = std::make_shared<erhe::scene::Xform>("root");
    const std::shared_ptr<erhe::scene::Node> a    = std::make_shared<erhe::scene::Xform>("a.b");
    const std::shared_ptr<erhe::scene::Node> b    = std::make_shared<erhe::scene::Xform>("a b");
    a->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    b->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    a->Hierarchy::set_parent(root);
    b->Hierarchy::set_parent(root);

    const std::filesystem::path        path = temporary_path("collision.usda");
    const erhe::usd::Usd_save_arguments save_arguments{.path = path, .root_node = root};
    const erhe::usd::Usd_save_result    save = erhe::usd::save_usda(save_arguments);
    ASSERT_TRUE(save.error.empty()) << save.error;

    const std::shared_ptr<erhe::scene::Node> reload_root = std::make_shared<erhe::scene::Xform>("reload_root");
    const erhe::usd::Usd_load_arguments      load_arguments{.path = path, .root_node = reload_root, .mesh_layer_id = 0};
    const erhe::usd::Usd_load_result         loaded = erhe::usd::load_usd(load_arguments);
    ASSERT_TRUE(loaded.error.empty()) << loaded.error;

    // Both prims live under the World wrapper the writer adds when a scene
    // has more than one top-level prim.
    EXPECT_TRUE(find_node(loaded.data, "a_b").operator bool());
    EXPECT_TRUE(find_node(loaded.data, "a_b_1").operator bool());
    EXPECT_TRUE(find_node(loaded.data, "World").operator bool());
}

// A caller that names a prim in what it writes into the file plans the paths
// first; the plan is what the write then lands, the `World` wrapper, the
// identifier spelling and the sibling-unique suffix included.
TEST(Usd_prim_plan, planned_paths_are_the_paths_the_write_lands)
{
    const std::shared_ptr<erhe::scene::Node> root  = std::make_shared<erhe::scene::Xform>("root");
    const std::shared_ptr<erhe::scene::Node> a     = std::make_shared<erhe::scene::Xform>("a.b");
    const std::shared_ptr<erhe::scene::Node> b     = std::make_shared<erhe::scene::Xform>("a b");
    const std::shared_ptr<erhe::scene::Node> child = std::make_shared<erhe::scene::Xform>("deep child");
    for (const std::shared_ptr<erhe::scene::Node>& node : {a, b, child}) {
        node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    }
    a->Hierarchy::set_parent(root);
    b->Hierarchy::set_parent(root);
    child->Hierarchy::set_parent(a);

    const std::filesystem::path         path = temporary_path("planned_paths.usda");
    const erhe::usd::Usd_save_arguments save_arguments{.path = path, .root_node = root};

    const std::map<const erhe::Item_base*, std::string> planned = erhe::usd::plan_usd_prim_paths(save_arguments);
    ASSERT_EQ(planned.count(a.get()),     1u);
    ASSERT_EQ(planned.count(b.get()),     1u);
    ASSERT_EQ(planned.count(child.get()), 1u);
    EXPECT_EQ(planned.at(a.get()),     "/World/a_b");
    EXPECT_EQ(planned.at(b.get()),     "/World/a_b_1");
    EXPECT_EQ(planned.at(child.get()), "/World/a_b/deep_child");

    const erhe::usd::Usd_save_result save = erhe::usd::save_usda(save_arguments);
    ASSERT_TRUE(save.error.empty()) << save.error;

    const std::shared_ptr<erhe::scene::Node> reload_root = std::make_shared<erhe::scene::Xform>("reload_root");
    const erhe::usd::Usd_load_arguments      load_arguments{.path = path, .root_node = reload_root, .mesh_layer_id = 0};
    const erhe::usd::Usd_load_result         loaded = erhe::usd::load_usd(load_arguments);
    ASSERT_TRUE(loaded.error.empty()) << loaded.error;

    // The reloaded tree carries the planned names, so a path the plan gave is
    // the path the reloaded item has.
    EXPECT_TRUE(find_node(loaded.data, "a_b").operator bool());
    EXPECT_TRUE(find_node(loaded.data, "a_b_1").operator bool());
    EXPECT_TRUE(find_node(loaded.data, "deep_child").operator bool());
}

} // anonymous namespace

TEST_F(Authored_round_trip, double_and_matrix_survive_as_custom_attributes)
{
    const std::shared_ptr<erhe::scene::Node> shown = find_node(trip->reloaded.data, "shown");
    ASSERT_TRUE(shown.operator bool());

    EXPECT_EQ(shown->get_value_source(c_usd_test_double.get()), erhe::property::Value_source::local);
    EXPECT_DOUBLE_EQ(shown->get_value(c_usd_test_double), 0.1 + 1.0e-12);

    EXPECT_EQ(shown->get_value_source(c_usd_test_matrix.get()), erhe::property::Value_source::local);
    const glm::mat4 matrix = shown->get_value(c_usd_test_matrix);
    EXPECT_FLOAT_EQ(matrix[0][0],  0.5f);
    EXPECT_FLOAT_EQ(matrix[0][1],  0.25f);
    EXPECT_FLOAT_EQ(matrix[3][0],  1.5f);
    EXPECT_FLOAT_EQ(matrix[3][1], -2.25f);
    EXPECT_FLOAT_EQ(matrix[3][2],  3.75f);
    EXPECT_FLOAT_EQ(matrix[3][3],  1.0f);
}

TEST_F(Authored_round_trip, asset_path_and_arrays_survive_as_custom_attributes)
{
    const std::shared_ptr<erhe::scene::Node> shown = find_node(trip->reloaded.data, "shown");
    ASSERT_TRUE(shown.operator bool());

    EXPECT_EQ(shown->get_value_source(c_usd_test_asset.get()), erhe::property::Value_source::local);
    EXPECT_EQ(shown->get_value(c_usd_test_asset).path, "./textures/wood_base_color.png");

    EXPECT_EQ(shown->get_value_source(c_usd_test_floats.get()), erhe::property::Value_source::local);
    const std::vector<float> floats = shown->get_value(c_usd_test_floats);
    ASSERT_EQ(floats.size(), 3u);
    EXPECT_FLOAT_EQ(floats[0],  0.5f);
    EXPECT_FLOAT_EQ(floats[1], -1.25f);
    EXPECT_FLOAT_EQ(floats[2],  2.0f);

    EXPECT_EQ(shown->get_value_source(c_usd_test_ints.get()), erhe::property::Value_source::local);
    EXPECT_EQ(shown->get_value(c_usd_test_ints), (std::vector<int>{-1, 0, 7}));
}

// A DomeLight is erhe's ambient light on the way in and the prim it was on
// the way out: nothing of the scene tree carries it, so the writer takes the
// records the load produced (doc/erhe/usd_compatibility_design.md S1).
class Dome_round_trip : public testing::Test
{
protected:
    void SetUp() override
    {
        trip = std::make_unique<Round_trip>("dome.usda");
        ASSERT_TRUE(trip->source.error.empty()) << trip->source.error;
        trip->save_and_reload("dome.usda");
        ASSERT_TRUE(trip->save.error.empty()) << trip->save.error;
        ASSERT_TRUE(trip->reloaded.error.empty()) << trip->reloaded.error;
    }

    std::unique_ptr<Round_trip> trip;
};

TEST_F(Dome_round_trip, dome_prim_survives)
{
    ASSERT_EQ(trip->reloaded.data.dome_lights.size(), 1u);
    const erhe::usd::Usd_dome_light& dome = trip->reloaded.data.dome_lights.front();
    EXPECT_EQ(dome.name, "sky");
    EXPECT_FLOAT_EQ(dome.color.x, 0.5f);
    EXPECT_FLOAT_EQ(dome.color.y, 0.25f);
    EXPECT_FLOAT_EQ(dome.color.z, 0.125f);
    EXPECT_FLOAT_EQ(dome.intensity, 2.0f);
    EXPECT_FLOAT_EQ(dome.exposure, 1.0f);
    EXPECT_EQ(dome.texture_file, "sky.hdr");
}

TEST_F(Dome_round_trip, ambient_light_survives)
{
    EXPECT_FLOAT_EQ(trip->reloaded.data.ambient_light.x, 2.0f);
    EXPECT_FLOAT_EQ(trip->reloaded.data.ambient_light.y, 1.0f);
    EXPECT_FLOAT_EQ(trip->reloaded.data.ambient_light.z, 0.5f);
}

TEST_F(Dome_round_trip, dome_is_no_scene_light)
{
    for (const std::shared_ptr<erhe::scene::Light>& light : trip->reloaded.data.lights) {
        EXPECT_TRUE(light == nullptr);
    }
    EXPECT_TRUE(find_node(trip->reloaded.data, "sky") == nullptr);
}

[[nodiscard]] auto read_text(const std::filesystem::path& path) -> std::string
{
    std::ifstream     stream{path, std::ios::binary};
    std::stringstream text;
    text << stream.rdbuf();
    return text.str();
}

// The names of the prims of one type, in file order.
[[nodiscard]] auto find_defined(const std::string& text, const std::string& type) -> std::vector<std::string>
{
    std::vector<std::string> names;
    const std::string        prefix = "def " + type + " \"";
    for (std::size_t at = text.find(prefix); at != std::string::npos; at = text.find(prefix, at + 1)) {
        const std::size_t begin = at + prefix.size();
        names.push_back(text.substr(begin, text.find('"', begin) - begin));
    }
    return names;
}

// One triangle that does not read back once it is released.
class Unreadable_soup_source : public erhe::primitive::Triangle_soup_source
{
public:
    auto load    () const -> std::shared_ptr<erhe::primitive::Triangle_soup> override { return {}; }
    auto describe() const -> std::string                                     override { return "moved_away.glb"; }
};

[[nodiscard]] auto make_triangle_soup() -> std::shared_ptr<erhe::primitive::Triangle_soup>
{
    std::shared_ptr<erhe::primitive::Triangle_soup> soup = std::make_shared<erhe::primitive::Triangle_soup>();
    soup->vertex_format = erhe::dataformat::Vertex_format{
        {0, {{erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::position}}}
    };
    const float positions[9] = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    soup->vertex_data.resize(sizeof(positions));
    std::memcpy(soup->vertex_data.data(), &positions[0], sizeof(positions));
    soup->index_data = {0, 1, 2};
    return soup;
}

// Usd_save (doc/erhe/usd.md, "Saving on a worker thread").
TEST(Usd_save, file_holds_the_scene_as_it_was)
{
    Round_trip trip{"cube.usda"};
    ASSERT_TRUE(trip.source.error.empty()) << trip.source.error;
    std::vector<std::shared_ptr<erhe::scene::Xform>> children;
    for (int i = 0; i < 6; ++i) {
        const std::shared_ptr<erhe::scene::Xform> child = std::make_shared<erhe::scene::Xform>("Child_" + std::to_string(i));
        child->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        child->set_parent(trip.source_root);
        children.push_back(child);
    }
    const std::filesystem::path expected_path = temporary_path("capture_expected.usda");
    const std::filesystem::path path          = temporary_path("capture.usda");
    erhe::usd::Usd_save_arguments arguments{.path = expected_path, .root_node = trip.source_root, .materials = trip.source.data.materials};
    ASSERT_TRUE(erhe::usd::save_usda(arguments).error.empty());
    arguments.path = path;
    erhe::usd::Usd_save usd_save{arguments};

    children[0]->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    children[1]->set_name("Renamed");
    children[2]->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{9.0f, 9.0f, 9.0f}});
    children[3]->disable_flag_bits(erhe::Item_flags::visible | erhe::Item_flags::content);
    children[4]->set_parent(children[5]);
    children.clear();
    for (const std::shared_ptr<erhe::primitive::Material>& material : trip.source.data.materials) {
        if (material) {
            material->set_name("Other_material");
        }
    }
    for (const std::shared_ptr<erhe::scene::Node>& node : trip.source.data.nodes) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(node);
        if (mesh) {
            mesh->set_primitives({});
        }
    }

    erhe::usd::Usd_save_result result;
    std::thread worker{[&usd_save, &result]() { result = usd_save.write(); }};
    worker.join();
    EXPECT_TRUE(result.error.empty()) << result.error;
    const std::string expected = read_text(expected_path);
    EXPECT_NE(expected.find("Child_0"), std::string::npos);
    EXPECT_EQ(read_text(path), expected);
}

TEST(Usd_save, unreadable_triangle_data_fails_the_save_and_keeps_the_file)
{
    const std::shared_ptr<erhe::scene::Xform> root = std::make_shared<erhe::scene::Xform>("root");
    const std::shared_ptr<erhe::scene::Mesh>  mesh = std::make_shared<erhe::scene::Mesh>("Lost_mesh");
    mesh->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    const std::shared_ptr<erhe::primitive::Primitive> primitive = std::make_shared<erhe::primitive::Primitive>(make_triangle_soup());
    primitive->render_shape->set_triangle_soup_source(std::make_shared<Unreadable_soup_source>());
    mesh->add_primitive(primitive, {});
    mesh->set_parent(root);

    const std::filesystem::path         path = temporary_path("unreadable.usda");
    const erhe::usd::Usd_save_arguments arguments{.path = path, .root_node = root};
    ASSERT_TRUE(erhe::usd::save_usda(arguments).error.empty());
    const std::string before = read_text(path);
    EXPECT_NE(before.find("Lost_mesh"), std::string::npos);

    ASSERT_TRUE(primitive->release_triangle_soup());
    const erhe::usd::Usd_save_result result = erhe::usd::save_usda(arguments);
    EXPECT_NE(result.error.find("Lost_mesh"),      std::string::npos) << result.error;
    EXPECT_NE(result.error.find("moved_away.glb"), std::string::npos) << result.error;
    EXPECT_EQ(read_text(path), before);
}

TEST(Usd_save, a_second_write_is_refused)
{
    const std::shared_ptr<erhe::scene::Xform> root = std::make_shared<erhe::scene::Xform>("root");
    const std::filesystem::path         path = temporary_path("write_once.usda");
    const erhe::usd::Usd_save_arguments arguments{.path = path, .root_node = root};
    erhe::usd::Usd_save usd_save{arguments};
    EXPECT_TRUE(usd_save.write().error.empty());
    const std::string written = read_text(path);
    EXPECT_FALSE(usd_save.write().error.empty());
    EXPECT_EQ(read_text(path), written);
}

// The subsets of a mesh with more than one primitive are children of its prim, beside the prims of its child nodes.
TEST(Usd_save, a_child_named_as_a_subset_keeps_its_own_prim)
{
    const std::shared_ptr<erhe::scene::Xform> root = std::make_shared<erhe::scene::Xform>("root");
    const std::shared_ptr<erhe::scene::Mesh>  mesh = std::make_shared<erhe::scene::Mesh>("Two_part");
    mesh->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(make_triangle_soup()), {});
    mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(make_triangle_soup()), {});
    mesh->set_parent(root);
    const std::filesystem::path         path = temporary_path("subset_names.usda");
    const erhe::usd::Usd_save_arguments arguments{.path = path, .root_node = root};
    ASSERT_TRUE(erhe::usd::save_usda(arguments).error.empty());
    const std::vector<std::string> subsets = find_defined(read_text(path), "GeomSubset");
    ASSERT_EQ(subsets.size(), 2u);

    const std::shared_ptr<erhe::scene::Xform> child = std::make_shared<erhe::scene::Xform>(subsets.front());
    child->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    child->set_parent(mesh);
    const erhe::usd::Usd_save_result result = erhe::usd::save_usda(arguments);
    EXPECT_TRUE(result.error.empty()) << result.error;
    const std::string text = read_text(path);
    EXPECT_EQ(find_defined(text, "GeomSubset"), subsets);
    // The child has the next free number.
    EXPECT_EQ(find_defined(text, "Xform"), std::vector<std::string>{"Two_part_2"}) << text;
}

// A primitive whose soup gives no facets leaves no empty subset; the others keep theirs.
TEST(Usd_save, a_primitive_without_positions_leaves_no_subset)
{
    const std::shared_ptr<erhe::primitive::Triangle_soup> bare = make_triangle_soup();
    bare->vertex_format = erhe::dataformat::Vertex_format{
        {0, {{erhe::dataformat::Format::format_32_vec3_float, erhe::dataformat::Vertex_attribute_usage::normal}}}
    };
    const std::shared_ptr<erhe::scene::Xform> root = std::make_shared<erhe::scene::Xform>("root");
    const std::shared_ptr<erhe::scene::Mesh>  mesh = std::make_shared<erhe::scene::Mesh>("Three_part");
    mesh->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(make_triangle_soup()), {});
    mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(bare), {});
    mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(make_triangle_soup()), {});
    mesh->set_parent(root);
    const std::filesystem::path         path = temporary_path("bare_subset.usda");
    const erhe::usd::Usd_save_arguments arguments{.path = path, .root_node = root};
    const erhe::usd::Usd_save_result    result = erhe::usd::save_usda(arguments);
    EXPECT_TRUE(result.error.empty()) << result.error;
    const std::string text = read_text(path);
    EXPECT_EQ(find_defined(text, "GeomSubset").size(), 2u) << text;
}
