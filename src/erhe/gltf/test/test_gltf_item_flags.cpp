// The user flags of a scene file (doc/gltf_extensions/flags.md "User flags").

#include "gltf_test_util.hpp"

#include "erhe_item/scope.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>

namespace {

using erhe::gltf::User_flag_export;
using erhe::scene::Animation;
using erhe::scene::Animation_sequence;

void replace_all(std::string& text, const std::string_view from, const std::string_view to)
{
    for (std::size_t i = text.find(from); i != std::string::npos; i = text.find(from, i + to.size())) {
        text.replace(i, from.size(), to);
    }
}

class Content
{
public:
    Content()
    {
        lamp->set_parent(scene.get_root_node());
        lamp->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        material->set_roughness(glm::vec2{0.25f, 0.75f});
        animation->samplers.emplace_back(erhe::scene::Animation_interpolation_mode::LINEAR).set({0.0f, 1.0f}, {0.0f, 2.0f});
        animation->channels.push_back(
            erhe::scene::Animation_channel{.property = erhe::scene::Light::intensity_property.get_ptr(), .sampler_index = 0, .target = lamp, .start_position = 0, .value_offset = 0}
        );
        animation->set_value(Animation::end_time_property, 5.0f);
        sequence->set_value(Animation_sequence::frame_rate_property, 30.0f);
        for (const std::shared_ptr<erhe::Hierarchy>& item : std::initializer_list<std::shared_ptr<erhe::Hierarchy>>{library, material, free_material, animation, sequence}) {
            item->enable_flag_bits(erhe::Item_flags::show_in_ui);
            item->set_parent((item == library) ? std::static_pointer_cast<erhe::Hierarchy>(scene.get_root_node()) : library);
        }
        for (const std::shared_ptr<erhe::Item_base>& item : std::initializer_list<std::shared_ptr<erhe::Item_base>>{material, animation, sequence}) {
            item->set_lock_edit(true);
        }
    }

    [[nodiscard]] auto write(const User_flag_export user_flags) const -> erhe::gltf::Gltf_export_document
    {
        erhe::gltf::Gltf_export_document document = erhe::gltf::export_gltf_document(
            erhe::gltf::Gltf_export_arguments{
                .root_node       = *scene.get_root_node(),
                .binary          = true,
                .animations      = {animation},
                .sequences       = {sequence},
                .user_flags      = user_flags,
                .extra_materials = {free_material, material}
            },
            "item_flags.glb"
        );
        EXPECT_TRUE(document.error.empty()) << document.error;
        return document;
    }

    erhe::scene::Scene                         scene{"source", nullptr};
    std::shared_ptr<erhe::Scope>               library      {std::make_shared<erhe::Scope>("Library")};
    std::shared_ptr<erhe::scene::Light>        lamp         {std::make_shared<erhe::scene::Light>("lamp")};
    std::shared_ptr<erhe::primitive::Material> material     {std::make_shared<erhe::primitive::Material>(erhe::primitive::Material_create_info{.name = "locked"})};
    std::shared_ptr<erhe::primitive::Material> free_material{std::make_shared<erhe::primitive::Material>(erhe::primitive::Material_create_info{.name = "free"})};
    std::shared_ptr<Animation>                 animation    {std::make_shared<Animation>("clip")};
    std::shared_ptr<Animation_sequence>        sequence     {std::make_shared<Animation_sequence>("cut")};
};

[[nodiscard]] auto find_material(const erhe::gltf::Gltf_data& data, const std::string_view name) -> std::shared_ptr<erhe::primitive::Material>
{
    const auto i = std::find_if(data.materials.begin(), data.materials.end(), [name](const auto& material) { return material->get_name() == name; });
    return (i != data.materials.end()) ? *i : std::shared_ptr<erhe::primitive::Material>{};
}

} // anonymous namespace

TEST(Gltf_item_flags, a_scene_file_seals_the_items_that_were_locked)
{
    const Content                          source;
    const erhe::gltf::Gltf_export_document document = source.write(User_flag_export::all_items);
    EXPECT_TRUE(document.lost_content.empty());

    erhe::scene::Scene          scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = erhe_gltf_test::parse_file(erhe_gltf_test::write_temporary_file("item_flags.glb", document.bytes), scene);
    const std::shared_ptr<erhe::primitive::Material> material      = find_material(data, "locked");
    const std::shared_ptr<erhe::primitive::Material> free_material = find_material(data, "free");
    ASSERT_TRUE(material && free_material);
    ASSERT_EQ(data.animations.size(), 1u);
    ASSERT_EQ(data.sequences.size(), 1u);
    EXPECT_TRUE (material->is_sealed() && material->is_lock_edit());
    EXPECT_FALSE(free_material->is_sealed());
    EXPECT_TRUE (data.animations[0]->is_sealed());
    EXPECT_TRUE (data.sequences[0].sequence->is_sealed());
    // The values of a locked item are all there, and the item takes no other.
    EXPECT_EQ(material->get_roughness(), (glm::vec2{0.25f, 0.75f}));
    EXPECT_EQ(data.animations[0]->get_value(Animation::end_time_property), 5.0f);
    EXPECT_EQ(data.sequences[0].sequence->get_value(Animation_sequence::frame_rate_property), 30.0f);
    EXPECT_FALSE(material->set_value(erhe::Item_base::visible_property.get(), erhe::property::Property_value{false}));
}

TEST(Gltf_item_flags, a_plain_export_has_no_flags_of_library_items)
{
    const Content                          source;
    const erhe::gltf::Gltf_export_document document = source.write(User_flag_export::nodes);
    EXPECT_TRUE(document.lost_content.empty());
    EXPECT_EQ(document.bytes.find("ERHE_item_flags"), std::string::npos);
    EXPECT_EQ(document.bytes.find("user_flags"),      std::string::npos);
}

TEST(Gltf_item_flags, a_flag_without_a_place_is_reported)
{
    Content source;
    source.library->set_lock_edit(true); // its owner did not say that it writes the flags
    const erhe::gltf::Gltf_export_document document = source.write(User_flag_export::all_items);
    ASSERT_EQ(document.lost_content.size(), 1u);
    EXPECT_NE(document.lost_content[0].find("'Library'"), std::string::npos);
    EXPECT_NE(document.lost_content[0].find("lock_edit"), std::string::npos);
}

TEST(Gltf_item_flags, a_malformed_entry_leaves_the_rest_of_the_file)
{
    const Content              source;
    erhe_gltf_test::Glb_chunks chunks = erhe_gltf_test::split_glb(source.write(User_flag_export::all_items).bytes);
    ASSERT_NE(chunks.json.find("{\"material\":1,\"user_flags\":[\"lock_edit\"]}"), std::string::npos);
    replace_all(chunks.json, "{\"material\":1,\"user_flags\":[\"lock_edit\"]}",  "{\"material\":9,\"user_flags\":[\"lock_edit\"]},{\"material\":0},{\"material\":0,\"user_flags\":[\"content\",\"no_such_flag\",7]}");
    erhe::scene::Scene          scene{"loaded", nullptr};
    const erhe::gltf::Gltf_data data = erhe_gltf_test::parse_file(erhe_gltf_test::write_temporary_file("item_flags_malformed.glb", erhe_gltf_test::make_glb(chunks.json, chunks.bin)), scene);
    ASSERT_EQ(data.materials.size(), 2u);
    for (const std::shared_ptr<erhe::primitive::Material>& material : data.materials) {
        EXPECT_FALSE(material->is_sealed());
        EXPECT_EQ(material->get_flag_bits() & erhe::Item_flags::content, 0u);
    }
    ASSERT_EQ(data.animations.size(), 1u);
    EXPECT_TRUE(data.animations[0]->is_sealed());
}
