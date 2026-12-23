// A string value crosses a save and a load unchanged, whatever characters it holds.

#include "test_temporary_directory.hpp"

#include "erhe_item/item.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_usd/usd.hpp"

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <memory>
#include <string>

namespace {

[[nodiscard]] auto text_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(erhe::property::root_owner_type, "Text_owner");
    return s_id;
}

const erhe::property::Property<std::string> text_property = erhe::property::Property<std::string>::register_attached(
    "text", text_owner_type(), erhe::scene::Node::property_owner_type(), erhe::property::Property_metadata{.default_value = std::string{"unset"}, .inherits = false}
);

constexpr std::array c_texts{
    "",
    " ",
    "x",
    "plain",
    "  spaced  ",
    R"({"length":"0x1p+2","height":"0x1.8p+1","seed":1})",
    "it's",
    "\"",
    "'",
    "\"quoted\"",
    "'quoted'",
    "both \"double\" and 'single'",
    "a, b,c",
    "[1, 2] (3, 4) {5}",
    "back\\slash",
    "ends with \\",
    "\\",
    "\\\\",
    "\\\" \\' \\n \\t \\x41",
    "two\nlines",
    "\n",
    "tab\tand\rreturn",
    "@asset@",
    "ends in a newline\n",
    "a \"quote\"\nends the last line\"",
    "a 'quote'\nends the last line'",
    "\"\"\"\ntriple",
    "'''\ntriple",
    "\"\"\" and '''\ntriple\"",
    "# no comment",
    "one\ntwo\"\"",
    "one\nends with \\",
    "one\n\\\"\"\"",
    "'''\none\n\"\"\"",
    "'''\none\n\\\"\"\"\"",
    "\xC3\xA4\xE2\x82\xAC"
};

[[nodiscard]] auto temporary_path(const char* const file_name) -> std::filesystem::path
{
    const std::filesystem::path directory = erhe_usd_test::process_temporary_directory() / "erhe_usd_string_tests";
    std::error_code             error_code{};
    std::filesystem::create_directories(directory, error_code);
    return directory / file_name;
}

class Usd_strings : public testing::Test
{
protected:
    void SetUp() override
    {
        const std::shared_ptr<erhe::scene::Xform> world = std::make_shared<erhe::scene::Xform>("World");
        world->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        world->set_parent(root);
        for (std::size_t i = 0; i < c_texts.size(); ++i) {
            const std::shared_ptr<erhe::scene::Xform> node = std::make_shared<erhe::scene::Xform>("text_" + std::to_string(i));
            node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
            node->set_value(text_property, std::string{c_texts[i]});
            node->set_parent(world);
        }
    }

    std::shared_ptr<erhe::scene::Node> root = std::make_shared<erhe::scene::Xform>("save_root");
};

TEST_F(Usd_strings, a_custom_string_attribute_loads_as_it_was_saved)
{
    const std::filesystem::path path = temporary_path("strings.usda");
    const erhe::usd::Usd_save_result saved = erhe::usd::save_usda(erhe::usd::Usd_save_arguments{.path = path, .root_node = root});
    ASSERT_TRUE(saved.error.empty()) << saved.error;
    const std::shared_ptr<erhe::scene::Node> loaded_root = std::make_shared<erhe::scene::Xform>("load_root");
    const erhe::usd::Usd_load_result loaded = erhe::usd::load_usd(
        erhe::usd::Usd_load_arguments{.path = path, .root_node = loaded_root, .mesh_layer_id = 0}
    );
    ASSERT_TRUE(loaded.error.empty()) << loaded.error;
    ASSERT_EQ(loaded_root->get_children().size(), 1u);
    const erhe::Hierarchy& world = *loaded_root->get_children().front();
    ASSERT_EQ(world.get_children().size(), c_texts.size());
    for (std::size_t i = 0; i < c_texts.size(); ++i) {
        const erhe::Hierarchy& node = *world.get_children()[i];
        ASSERT_EQ(node.get_name(), "text_" + std::to_string(i));
        EXPECT_EQ(node.get_value(text_property), c_texts[i]);
    }
}

} // anonymous namespace
