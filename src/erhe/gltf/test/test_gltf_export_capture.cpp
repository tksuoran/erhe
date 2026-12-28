// Gltf_export (doc/erhe/gltf.md "Exporting on a worker thread"): the document
// holds the scene as it was when the object was made.

#include "gltf_test_util.hpp"

#include "erhe_primitive/lod.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr uint64_t c_content = erhe::Item_flags::content | erhe::Item_flags::show_in_ui;

template <typename T>
[[nodiscard]] auto add_child(const std::shared_ptr<erhe::scene::Node>& parent, const std::string& name) -> std::shared_ptr<T>
{
    std::shared_ptr<T> child = std::make_shared<T>(name);
    child->enable_flag_bits(c_content);
    child->set_parent(parent);
    return child;
}

} // anonymous namespace

TEST(Gltf_export_capture, document_holds_the_scene_as_it_was)
{
    erhe::scene::Scene                          scene{"test", nullptr};
    const erhe::gltf::Gltf_data                 source = erhe_gltf_test::parse_file(erhe_gltf_test::data_path("variants.gltf"), scene);
    const std::shared_ptr<erhe::scene::Node>    root   = scene.get_root_node();
    const std::shared_ptr<erhe::scene::Xform>   group  = add_child<erhe::scene::Xform>(root, "Group");
    std::vector<std::shared_ptr<erhe::scene::Xform>> children;
    for (int i = 0; i < 8; ++i) {
        children.push_back(add_child<erhe::scene::Xform>(group, "Child_" + std::to_string(i)));
    }
    const std::shared_ptr<erhe::scene::Camera> camera = add_child<erhe::scene::Camera>(root, "Eye");
    const std::shared_ptr<erhe::scene::Light>  light  = add_child<erhe::scene::Light>(root, "Lamp");
    children[2]->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{1.0f, 2.0f, 3.0f}});
    ASSERT_FALSE(source.materials.empty());
    const std::shared_ptr<erhe::primitive::Material> material = source.materials.front();

    const erhe::gltf::Gltf_export_arguments arguments{.root_node = *root, .binary = true, .extra_materials = source.materials};
    const std::filesystem::path             path{"capture.glb"};
    const std::string expected = erhe::gltf::export_gltf_document(arguments, path).bytes;
    ASSERT_FALSE(expected.empty());

    erhe::gltf::Gltf_export gltf_export{arguments, path};

    // Everything another part of the program can do to the scene while the file is written.
    children[0]->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    children[1]->set_name("Renamed");
    children[2]->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{9.0f, 9.0f, 9.0f}});
    children[3]->hide();
    children[4]->disable_flag_bits(erhe::Item_flags::content);
    children[5]->set_parent(root);
    static_cast<void>(add_child<erhe::scene::Xform>(group, "Late"));
    children.clear();
    camera->set_name("Other_eye");
    light->set_name("Other_lamp");
    material->set_name("Other_material");
    for (const std::shared_ptr<erhe::scene::Node>& node : source.nodes) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(node);
        if (mesh) {
            mesh->set_primitives({});
        }
    }

    erhe::gltf::Gltf_export_document document;
    std::thread worker{[&gltf_export, &document]() { document = gltf_export.write_document(); }};
    worker.join();
    EXPECT_TRUE(document.error.empty()) << document.error;
    EXPECT_EQ(document.bytes, expected);
}

TEST(Gltf_export_capture, a_second_write_is_refused)
{
    erhe::scene::Scene                      scene{"test", nullptr};
    const erhe::gltf::Gltf_export_arguments arguments{.root_node = *scene.get_root_node(), .binary = true};
    const std::filesystem::path             path{"write_once.glb"};
    erhe::gltf::Gltf_export                 gltf_export{arguments, path};
    EXPECT_TRUE(gltf_export.write_document().error.empty());
    const erhe::gltf::Gltf_export_document second = gltf_export.write_document();
    EXPECT_FALSE(second.error.empty());
    EXPECT_TRUE(second.bytes.empty());
}

// The content of an external asset instance is not written; a chain one of its meshes asks for is prepared for the
// written mesh with the same soup.
TEST(Gltf_export_capture, lod_request_of_an_unwritten_mesh_reaches_the_shared_soup)
{
    erhe::scene::Scene                                scene{"test", nullptr};
    const erhe::gltf::Gltf_data                       source  = erhe_gltf_test::parse_file(erhe_gltf_test::data_path("lod_grids.gltf"), scene);
    const std::shared_ptr<erhe::scene::Node>          root    = scene.get_root_node();
    const std::shared_ptr<erhe::scene::Xform>         carrier = add_child<erhe::scene::Xform>(root, "Instance");
    const std::shared_ptr<erhe::scene::Mesh>          inside  = add_child<erhe::scene::Mesh>(carrier, "Inside");
    ASSERT_FALSE(source.meshes.empty());
    ASSERT_FALSE(source.meshes.front()->get_primitives().empty());
    const std::shared_ptr<erhe::primitive::Primitive> written = source.meshes.front()->get_primitives().front().primitive;
    inside->set_reference(source.meshes.front()); // as the content of an instance has
    const std::shared_ptr<erhe::primitive::Primitive> request = std::make_shared<erhe::primitive::Primitive>(*written);
    inside->add_primitive(request, {});

    erhe::gltf::Gltf_export_arguments arguments{
        .root_node          = *root,
        .binary             = true,
        .prepared_mesh_data = erhe::gltf::Prepared_mesh_data::write
    };
    arguments.external_assets[carrier.get()] = erhe::gltf::Gltf_export_instance{.arcs = {{.path = "other.glb", .mime_type = "model/gltf-binary", .name = "other"}}};
    const std::string plain = erhe::gltf::export_gltf(arguments);
    ASSERT_FALSE(plain.empty());
    EXPECT_EQ(plain.find("\"levels\""), std::string::npos);
    EXPECT_EQ(plain.find("Inside"),       std::string::npos);

    request->lod_settings = erhe::primitive::Lod_settings{.level_count = 3};
    const std::string chained = erhe::gltf::export_gltf(arguments);
    EXPECT_NE(chained.find("\"levels\""), std::string::npos);
    EXPECT_EQ(chained.find("Inside"),       std::string::npos);
}
