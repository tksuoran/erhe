// Folders and instances of a scene file: Gltf_export_arguments::folders and the "arcs" and "overrides" of ERHE_node
// (doc/gltf_extensions/ERHE_node.md).

#include "gltf_test_util.hpp"

#include "erhe_item/composition_arc.hpp"
#include "erhe_item/scope.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/instance_override.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using erhe::gltf::Gltf_data;
using erhe::gltf::Gltf_export_arguments;
using erhe::gltf::Gltf_export_document;
using erhe::gltf::Gltf_export_external_asset;
using erhe::gltf::Gltf_export_instance;
using erhe::gltf::Gltf_instance_arc;

constexpr uint64_t c_content = erhe::Item_flags::content | erhe::Item_flags::show_in_ui;

template <typename T>
auto add(const std::shared_ptr<erhe::Hierarchy>& parent, const std::string_view name, const uint64_t flag_bits = c_content) -> std::shared_ptr<T>
{
    std::shared_ptr<T> item = std::make_shared<T>(name);
    item->enable_flag_bits(flag_bits);
    item->Hierarchy::set_parent(parent);
    return item;
}

[[nodiscard]] auto write(const Gltf_export_arguments& arguments) -> Gltf_export_document
{
    Gltf_export_document document = erhe::gltf::export_gltf_document(arguments, "instances.glb");
    EXPECT_TRUE(document.error.empty()) << document.error;
    return document;
}

[[nodiscard]] auto find_node_index(const Gltf_data& data, const std::string_view name) -> std::size_t
{
    for (std::size_t i = 0; i < data.prims.size(); ++i) {
        if (data.prims[i] && (data.prims[i]->get_name() == name)) {
            return i;
        }
    }
    ADD_FAILURE() << "no node " << name;
    return 0;
}

// A carrier with two arcs into one USD file and one child of its own.
class Instance_content
{
public:
    [[nodiscard]] auto make_arguments() const -> Gltf_export_arguments
    {
        return Gltf_export_arguments{
            .root_node       = *scene.get_root_node(),
            .binary          = true,
            .external_assets = {{
                carrier.get(),
                Gltf_export_instance{
                    .arcs = {
                        Gltf_export_external_asset{.path = "kit.usda", .mime_type = "model/vnd.usda", .name = "kit", .prim_path = "/World/A \"1\""},
                        Gltf_export_external_asset{.path = "box.glb", .mime_type = "model/gltf-binary", .name = "box"},
                        Gltf_export_external_asset{
                            .path               = "kit.usda",
                            .mime_type          = "model/vnd.usda",
                            .name               = "kit",
                            .prim_path          = "/World/B",
                            .kind               = erhe::Composition_arc_kind::payload,
                            .variant_selections = {{.relative_path = "Body", .set_name = "shade", .variant_name = "Red"}}
                        }
                    }
                }
            }}
        };
    }

    [[nodiscard]] auto add_target(const std::string_view name) -> std::shared_ptr<erhe::scene::Xform>
    {
        const std::shared_ptr<erhe::scene::Xform> original       = add<erhe::scene::Xform>(templates.get_root_node(), name);
        const std::shared_ptr<erhe::scene::Xform> original_child = add<erhe::scene::Xform>(original, "part");
        const std::shared_ptr<erhe::scene::Xform> clone          = add<erhe::scene::Xform>(carrier, name);
        const std::shared_ptr<erhe::scene::Xform> clone_child    = add<erhe::scene::Xform>(clone, "part");
        clone->set_reference(original);
        clone_child->set_reference(original_child);
        return clone_child;
    }

    erhe::scene::Scene                  templates{"templates", nullptr};
    erhe::scene::Scene                  scene    {"source", nullptr};
    std::shared_ptr<erhe::scene::Xform> carrier  {add<erhe::scene::Xform>(scene.get_root_node(), "Carrier")};
    std::shared_ptr<erhe::scene::Xform> own      {add<erhe::scene::Xform>(carrier, "Own")};
};

} // anonymous namespace

TEST(Gltf_instances, a_folder_is_a_node_of_the_file)
{
    erhe::scene::Scene                        scene{"source", nullptr};
    const std::shared_ptr<erhe::scene::Node>  root    = scene.get_root_node();
    const std::shared_ptr<erhe::Scope>        folder  = add<erhe::Scope>(root, "Folder", erhe::Item_flags::show_in_ui);
    const std::shared_ptr<erhe::Scope>        inner   = add<erhe::Scope>(folder, "Inner", erhe::Item_flags::show_in_ui);
    const std::shared_ptr<erhe::Scope>        library = add<erhe::Scope>(root, "Library", erhe::Item_flags::show_in_ui);
    static_cast<void>(add<erhe::scene::Xform>(inner, "Inside"));
    static_cast<void>(add<erhe::scene::Xform>(library, "Stray"));
    static_cast<void>(add<erhe::scene::Xform>(library, "Furniture", erhe::Item_flags::show_in_ui));
    add<erhe::scene::Xform>(library, "Prototype", erhe::Item_flags::show_in_ui)->set_source_path("kit.usda");
    inner->set_lock_edit(true);

    const Gltf_export_document document = write(Gltf_export_arguments{.root_node = *root, .binary = true, .folders = {folder.get(), inner.get()}});
    ASSERT_EQ(document.lost_content.size(), 2u); // what is below a folder of the library is named
    EXPECT_NE(document.lost_content[0].find("'Stray'"),     std::string::npos);
    EXPECT_NE(document.lost_content[1].find("'Prototype'"), std::string::npos);

    erhe::scene::Scene loaded_scene{"loaded", nullptr};
    const Gltf_data    data = erhe_gltf_test::parse_file(erhe_gltf_test::write_temporary_file("folders.glb", document.bytes), loaded_scene);
    ASSERT_EQ(data.prims.size(), 3u);
    const std::shared_ptr<erhe::Typed> loaded_inner = data.prims[find_node_index(data, "Inner")];
    EXPECT_NE(dynamic_cast<const erhe::Scope*>(loaded_inner.get()), nullptr);
    EXPECT_TRUE(loaded_inner->is_lock_edit());
    EXPECT_EQ(loaded_inner->get_parent().lock()->get_name(), "Folder");
    EXPECT_EQ(data.prims[find_node_index(data, "Inside")]->get_parent().lock(), loaded_inner);
}

TEST(Gltf_instances, every_arc_comes_back_in_its_order)
{
    const Instance_content     source;
    const Gltf_export_document document = write(source.make_arguments());
    EXPECT_TRUE(document.lost_content.empty());

    erhe::scene::Scene loaded_scene{"loaded", nullptr};
    const Gltf_data    data = erhe_gltf_test::parse_file(erhe_gltf_test::write_temporary_file("arcs.glb", document.bytes), loaded_scene);
    const std::size_t  node = find_node_index(data, "Carrier");
    ASSERT_EQ(data.files.size(), 2u);
    ASSERT_TRUE(data.node_external_assets[node].has_value());
    EXPECT_EQ(data.node_external_assets[node].value(), 0u); // what a reader without "arcs" shows
    ASSERT_TRUE(data.node_instance_arcs.contains(node));
    const std::vector<Gltf_instance_arc>& arcs = data.node_instance_arcs.at(node);
    ASSERT_EQ(arcs.size(), 3u);
    EXPECT_EQ(arcs[0].prim_path, "/World/A \"1\"");
    EXPECT_EQ(arcs[1].prim_path, "");
    EXPECT_EQ(arcs[1].external_asset_index, 1u);
    EXPECT_EQ(arcs[2].external_asset_index, 0u);
    EXPECT_EQ(arcs[2].prim_path, "/World/B");
    EXPECT_EQ(arcs[2].kind, erhe::Composition_arc_kind::payload);
    ASSERT_EQ(arcs[2].variant_selections.size(), 1u);
    EXPECT_EQ(arcs[2].variant_selections[0], (erhe::Composition_variant_selection{.relative_path = "Body", .set_name = "shade", .variant_name = "Red"}));
    // The carrier's own child is a node of the file.
    EXPECT_EQ(data.prims[find_node_index(data, "Own")]->get_parent().lock(), data.prims[node]);
}

TEST(Gltf_instances, one_plain_reference_has_no_arcs_member)
{
    const Instance_content source;
    Gltf_export_arguments  arguments = source.make_arguments();
    arguments.external_assets.at(source.carrier.get()).arcs = {Gltf_export_external_asset{.path = "box.glb", .mime_type = "model/gltf-binary", .name = "box"}};
    EXPECT_EQ(write(arguments).bytes.find("\"arcs\""), std::string::npos);
}

TEST(Gltf_instances, malformed_arcs_are_skipped)
{
    const Instance_content     source;
    erhe_gltf_test::Glb_chunks chunks = erhe_gltf_test::split_glb(write(source.make_arguments()).bytes);
    const std::size_t begin = chunks.json.find("\"arcs\":[");
    ASSERT_NE(begin, std::string::npos);
    chunks.json.insert(begin + 8, "7,{\"external_asset\":9},{\"prim_path\":\"/X\"},{\"external_asset\":1,\"kind\":\"dream\",\"variants\":[{\"path\":\"\"}]},");
    erhe::scene::Scene loaded_scene{"loaded", nullptr};
    const Gltf_data    data = erhe_gltf_test::parse_file(erhe_gltf_test::write_temporary_file("arcs_malformed.glb", erhe_gltf_test::make_glb(chunks.json, chunks.bin)), loaded_scene);
    const std::vector<Gltf_instance_arc>& arcs = data.node_instance_arcs.at(find_node_index(data, "Carrier"));
    ASSERT_EQ(arcs.size(), 4u);
    EXPECT_EQ(arcs[0].kind, erhe::Composition_arc_kind::reference);
    EXPECT_TRUE(arcs[0].variant_selections.empty());
}

TEST(Gltf_instances, a_bound_material_of_the_scene_is_named_by_its_index)
{
    using erhe::primitive::Material;
    Instance_content source;
    const std::shared_ptr<erhe::scene::Mesh> original = add<erhe::scene::Mesh>(source.templates.get_root_node(), "Shape");
    const std::shared_ptr<erhe::scene::Mesh> clone    = add<erhe::scene::Mesh>(source.carrier, "Shape");
    const std::shared_ptr<Material>          paint    = std::make_shared<Material>(erhe::primitive::Material_create_info{.name = "Paint"}); // in no tree, so without a path
    erhe::scene::Scene shape_scene{"shape", nullptr};
    const Gltf_data    shape = erhe_gltf_test::parse_file(erhe_gltf_test::data_path("variants.gltf"), shape_scene);
    ASSERT_FALSE(shape.meshes.empty());
    const std::shared_ptr<erhe::primitive::Primitive> primitive = shape.meshes.front()->get_primitives().at(0).primitive;
    original->add_primitive(primitive, {});
    clone->add_primitive(primitive, paint);
    clone->set_reference(original);

    erhe::scene::Scene loaded_scene{"loaded", nullptr};
    const Gltf_data    data = erhe_gltf_test::parse_file(erhe_gltf_test::write_temporary_file("override_material.glb", write(source.make_arguments()).bytes), loaded_scene);
    const std::vector<erhe::scene::Instance_override>& overrides = data.node_instance_overrides.at(find_node_index(data, "Carrier"));
    ASSERT_EQ(overrides.size(), 1u);
    ASSERT_TRUE(overrides[0].material_index.has_value());
    EXPECT_EQ(data.materials.at(overrides[0].material_index.value())->get_name(), "Paint");
}

TEST(Gltf_instances, an_override_names_the_arc_target_it_is_in)
{
    Instance_content source;
    const std::shared_ptr<erhe::scene::Xform> first  = source.add_target("Left");
    const std::shared_ptr<erhe::scene::Xform> second = source.add_target("Right");
    ASSERT_TRUE(second->set_value(erhe::Item_base::visible_property.get(), erhe::property::Property_value{false}));
    const Gltf_export_document document = write(source.make_arguments());
    EXPECT_NE(document.bytes.find("{\"path\":\"part\",\"target\":1,"), std::string::npos);
    EXPECT_EQ(document.bytes.find("Left"), std::string::npos); // the content of the arcs is not written

    erhe::scene::Scene loaded_scene{"loaded", nullptr};
    const Gltf_data    data = erhe_gltf_test::parse_file(erhe_gltf_test::write_temporary_file("override_target.glb", document.bytes), loaded_scene);
    const std::vector<erhe::scene::Instance_override>& overrides = data.node_instance_overrides.at(find_node_index(data, "Carrier"));
    ASSERT_EQ(overrides.size(), 1u);

    Instance_content target;
    const std::shared_ptr<erhe::scene::Xform> target_first  = target.add_target("Left");
    const std::shared_ptr<erhe::scene::Xform> target_second = target.add_target("Right");
    erhe::scene::apply_instance_overrides(*target.carrier, overrides);
    EXPECT_TRUE (target_first->is_visible());
    EXPECT_FALSE(target_second->is_visible());
}
