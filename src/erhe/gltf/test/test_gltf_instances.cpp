// Folders of a scene file: Gltf_export_arguments::folders.

#include "gltf_test_util.hpp"

#include "erhe_item/scope.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>

namespace {

using erhe::gltf::Gltf_data;
using erhe::gltf::Gltf_export_arguments;
using erhe::gltf::Gltf_export_document;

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
