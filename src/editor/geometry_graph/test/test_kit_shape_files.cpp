#include "geometry_graph/geometry_group_file.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/test/group_instance.hpp"
#include "graph_editor/json_number.hpp"

#include "level/kit_field_reader.hpp"
#include "level/kit_connector.hpp"
#include "level/kit_graph_shape.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shape_files.hpp"
#include "level/kit_shape_instances.hpp"
#include "level/kit_shape_library.hpp"
#include "level/test/kit_mesh_bits.hpp"
#include "level/test/kit_shape_compare.hpp"

#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using namespace editor;
using editor::test::get_empty_context;
using editor::test::get_log;
using json = nlohmann::json;

constexpr const char* c_fixtures = ERHE_KIT_SHAPE_FIXTURES_DIR;

[[nodiscard]] auto read_text(const std::filesystem::path& path) -> std::string
{
    std::ifstream     stream{path, std::ios::binary};
    std::stringstream text;
    text << stream.rdbuf();
    return text.str();
}

[[nodiscard]] auto read_fixture() -> json
{
    return json::parse(read_text(std::filesystem::path{c_fixtures} / "basic.fixture_block.json"));
}

[[nodiscard]] auto get_shape_output_parameters(json& asset) -> json&
{
    return std::ranges::find_if(asset["nodes"], [](const json& node) { return node["type"] == "shape_output"; }).value()["parameters"];
}

// The fixture with another id.
[[nodiscard]] auto make_asset(const std::string& id) -> json
{
    json asset = read_fixture();
    get_shape_output_parameters(asset)["id"] = id;
    return asset;
}

// The fixture as basic.block itself.
[[nodiscard]] auto make_converted_block(const Kit_shape_definition& reference) -> json
{
    json asset = make_asset("basic.block");
    get_shape_output_parameters(asset).update(json{
        {"display_name", reference.display_name}, {"description", reference.description}, {"tags", reference.tags}
    });
    return asset;
}

class Shape_directory
{
public:
    Shape_directory()
        : m_path{std::filesystem::path{testing::TempDir()} / ("kit_shape_files_" + std::to_string(std::random_device{}()))} // tests of two trees can run at once
    {
        std::filesystem::remove_all(m_path);
        std::filesystem::create_directories(m_path);
    }
    ~Shape_directory() noexcept
    {
        std::error_code error;
        std::filesystem::remove_all(m_path, error);
    }
    Shape_directory(const Shape_directory&) = delete;
    void operator=(const Shape_directory&) = delete;

    void write(const std::string& name, const std::string& text) const
    {
        std::ofstream stream{m_path / name, std::ios::binary};
        stream << text;
    }
    [[nodiscard]] auto get_path() const -> std::string { return m_path.generic_string(); }

private:
    std::filesystem::path m_path;
};

void load(const std::string& directory, Kit_shape_library& library, const std::size_t instance_count = 1)
{
    load_kit_shape_files(get_empty_context(), Kit_shape_home::shipped, directory, instance_count, library);
}

[[nodiscard]] auto get_addresses(const Kit_shape_library& library) -> std::vector<const Kit_shape_definition*>
{
    std::vector<const Kit_shape_definition*> addresses;
    for (const Kit_shape_definition& shape : library.get_shapes()) {
        addresses.push_back(&shape);
    }
    return addresses;
}

} // anonymous namespace

TEST(Kit_shape_files, the_fixtures_give_a_shape_and_three_failed_ones)
{
    Kit_shape_library library;
    const std::size_t code_shape_count = library.get_shapes().size();
    load(c_fixtures, library);
    ASSERT_EQ(library.get_shapes().size(), code_shape_count + 1);
    const Kit_shape_definition* const shape = library.find("basic.fixture_block");
    ASSERT_EQ(shape, &library.get_shapes()[code_shape_count]);
    EXPECT_TRUE(shape->file.ends_with("/basic.fixture_block.json")) << shape->file;
    EXPECT_TRUE(check_kit_shape(make_default_values(*shape, 1.0f, 3.0f)).is_valid());
    EXPECT_EQ(library.get_reference_shape("basic.fixture_block"), nullptr); // no C++ shape has the id

    const std::vector<Kit_failed_shape>& failed = library.get_failed_shapes();
    ASSERT_EQ(failed.size(), 3u);
    EXPECT_EQ(failed[0].id, "basic.fixture_newer");
    EXPECT_NE(failed[0].failure.find("is not a version 1 geometry graph"), std::string::npos) << failed[0].failure;
    EXPECT_EQ(failed[1].id, "basic.fixture_refused");
    EXPECT_NE(failed[1].failure.find("is of type 'material', which a kit shape cannot hold"), std::string::npos) << failed[1].failure;
    EXPECT_EQ(failed[2].id, "basic.fixture_truncated");
    EXPECT_NE(failed[2].failure.find("is not valid JSON"), std::string::npos) << failed[2].failure;
}

TEST(Kit_shape_files, a_record_of_a_failed_shape_reads_with_the_reason)
{
    Kit_shape_library library;
    load(c_fixtures, library);
    EXPECT_EQ(library.find("basic.fixture_newer"), nullptr);
    Kit_parameter_values values;
    const std::string problem = read_kit_piece_record(library, "basic.fixture_newer", "width=2", values);
    EXPECT_TRUE(problem.starts_with("the file of the shape 'basic.fixture_newer' gives no shape: ")) << problem;
    EXPECT_EQ(values.get_shape(), nullptr);
    EXPECT_EQ(read_kit_piece_record(library, "basic.none", "", values), "the kits have no shape 'basic.none'");
}

// Values, thumbnails and undo entries hold pointers.
TEST(Kit_shape_files, added_shapes_move_no_definition)
{
    Kit_shape_library                              library;
    const std::vector<const Kit_shape_definition*> before = get_addresses(library);
    const Kit_parameter_values                     values = make_default_values(*library.find("architecture.wall"), 1.0f, 3.0f);
    const Shape_directory                          directory;
    for (int i = 0; i < 40; ++i) {
        const std::string id = "basic.added_" + std::to_string(i);
        directory.write(id + ".json", make_asset(id).dump());
    }
    load(directory.get_path(), library);
    const std::vector<const Kit_shape_definition*> after = get_addresses(library);
    ASSERT_EQ(after.size(), before.size() + 40);
    EXPECT_TRUE(std::equal(before.begin(), before.end(), after.begin()));
    EXPECT_EQ(values.get_shape(), library.find("architecture.wall"));
    // By name, not as the file system lists them.
    EXPECT_EQ(after[before.size()]->id,     "basic.added_0");
    EXPECT_EQ(after[before.size() + 1]->id, "basic.added_1");
    EXPECT_EQ(after[before.size() + 2]->id, "basic.added_10");
}

TEST(Kit_shape_files, a_file_takes_the_place_of_the_code_shape_of_its_id)
{
    Kit_shape_library                              library;
    const std::vector<const Kit_shape_definition*> before = get_addresses(library);
    const Kit_shape_definition* const              code   = library.find("basic.block");
    EXPECT_EQ(library.get_reference_shape("basic.block"), nullptr);
    const Shape_directory directory;
    directory.write("basic.block.json", make_converted_block(*code).dump());
    load(directory.get_path(), library);
    EXPECT_TRUE(library.get_failed_shapes().empty());

    const Kit_shape_definition* const converted = library.find("basic.block");
    ASSERT_NE(converted, nullptr);
    EXPECT_NE(converted, code);
    EXPECT_EQ(library.get_reference_shape("basic.block"), code);
    const std::vector<const Kit_shape_definition*> after = get_addresses(library);
    ASSERT_EQ(after.size(), before.size());
    for (std::size_t i = 0; i < after.size(); ++i) {
        EXPECT_EQ(after[i], (before[i] == code) ? converted : before[i]);
    }
    EXPECT_EQ(kit_test::compare_kit_shapes_over_sweep(*code, *converted), "");
}

TEST(Kit_shape_files, a_failed_file_does_not_fall_back_and_works_when_it_is_fixed)
{
    Kit_shape_library                 library;
    const std::size_t                 shape_count = library.get_shapes().size();
    const Kit_shape_definition* const code        = library.find("basic.block");
    const Shape_directory             directory;
    directory.write("basic.block.json", "{");
    load(directory.get_path(), library);
    EXPECT_EQ(library.find("basic.block"), nullptr);
    EXPECT_EQ(library.get_reference_shape("basic.block"), code);
    EXPECT_EQ(library.get_shapes().size(), shape_count - 1);
    ASSERT_EQ(library.get_failed_shapes().size(), 1u);

    directory.write("basic.block.json", make_converted_block(*code).dump());
    load(directory.get_path(), library);
    EXPECT_TRUE(library.get_failed_shapes().empty());
    ASSERT_NE(library.find("basic.block"), nullptr);
    EXPECT_FALSE(library.find("basic.block")->file.empty());
    EXPECT_EQ(library.get_shapes().size(), shape_count);
}

TEST(Kit_shape_files, a_file_states_the_id_of_its_name_and_a_kit)
{
    Kit_shape_library     library;
    const std::size_t     shape_count = library.get_shapes().size();
    const Shape_directory directory;
    directory.write("basic.other.json", make_asset("basic.block").dump());
    json no_kit_name = make_asset("Town.block");
    get_shape_output_parameters(no_kit_name)["kit"] = "Town";
    directory.write("Town.block.json", no_kit_name.dump());
    directory.write("nothing.json", "");
    directory.write("readme.txt", "no shape");
    std::filesystem::create_directory(std::filesystem::path{directory.get_path()} / "groups.json"); // a directory
    load(directory.get_path(), library);
    const std::vector<Kit_failed_shape>& failed = library.get_failed_shapes();
    ASSERT_EQ(failed.size(), 3u);
    EXPECT_EQ(failed[0].id,      "Town.block");
    EXPECT_EQ(failed[0].failure, "kit shape 'Town.block': the kit 'Town' is not a name of lower case letters, digits and '_', or is 'user'");
    EXPECT_EQ(failed[1].id,      "basic.other");
    EXPECT_EQ(failed[1].failure, "it states the id 'basic.block', which is not the name of the file");
    EXPECT_EQ(failed[2].id,      "nothing");
    EXPECT_EQ(failed[2].failure, "the file cannot be read, or is empty");
    EXPECT_EQ(library.get_shapes().size(), shape_count);
    EXPECT_TRUE(library.find("basic.block")->file.empty());
}

namespace {

[[nodiscard]] auto make_user_asset(const std::string& id, const std::string& kit) -> json
{
    json asset = make_asset(id);
    get_shape_output_parameters(asset)["kit"] = kit;
    return asset;
}

[[nodiscard]] auto get_kit_names(const Kit_shape_library& library) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const Kit_definition& kit : library.get_kits()) {
        names.push_back(kit.name);
    }
    return names;
}

} // anonymous namespace

TEST(Kit_shape_files, a_kit_is_there_as_long_as_a_shape_states_it)
{
    Kit_shape_library              library;
    const std::vector<std::string> code_kits = get_kit_names(library);
    const Shape_directory          directory;
    directory.write("user.gate.json",  make_user_asset("user.gate",  "town_houses").dump());
    directory.write("user.tower.json", make_user_asset("user.tower", "castle").dump());
    directory.write("user.block.json", make_user_asset("user.block", "basic").dump());
    load_kit_shape_files(get_empty_context(), Kit_shape_home::user, directory.get_path(), 1, library);
    EXPECT_TRUE(library.get_failed_shapes().empty());
    EXPECT_TRUE(library.get_refused_files().empty());
    std::vector<std::string> kits = code_kits;
    kits.insert(kits.end(), {"castle", "town_houses"});
    EXPECT_EQ(get_kit_names(library), kits);
    EXPECT_EQ(library.find_kit("town_houses")->display_name, "Town Houses");
    EXPECT_GT(library.get_triangle_ceiling(make_default_values(*library.find("user.gate"), 1.0f, 3.0f)), 0u);

    library.remove_shape("user.gate");
    EXPECT_EQ(library.find("user.gate"), nullptr);
    EXPECT_EQ(library.find_instances("user.gate"), nullptr);
    EXPECT_EQ(library.find_kit("town_houses"), nullptr);
    library.add_failed_shape(Kit_failed_shape{.id = "user.tower", .file = "a", .failure = "b"});
    EXPECT_EQ(get_kit_names(library), code_kits);
}

TEST(Kit_shape_files, a_file_whose_id_is_not_of_its_directory_takes_no_place)
{
    Kit_shape_library     library;
    const Shape_directory shipped;
    const Shape_directory user;
    shipped.write("basic.block.json", make_asset("basic.block").dump());
    shipped.write("user.mine.json",   make_user_asset("user.mine", "basic").dump());
    user.write("basic.block.json",    make_asset("basic.block").dump());
    user.write("basic.arch_2.json",   make_asset("basic.arch_2").dump());
    user.write("architecture.wall.json", "{");
    load(shipped.get_path(), library);
    const Kit_shape_definition* const block = library.find("basic.block");
    const Kit_shape_definition* const wall  = library.find("architecture.wall");
    load_kit_shape_files(get_empty_context(), Kit_shape_home::user, user.get_path(), 1, library);
    EXPECT_EQ(library.find("basic.block"),       block);
    EXPECT_EQ(library.find("architecture.wall"), wall);
    EXPECT_EQ(library.find("user.mine"),         nullptr);
    EXPECT_EQ(library.find("basic.arch_2"),      nullptr);
    EXPECT_TRUE(library.get_failed_shapes().empty());
    const std::vector<Kit_failed_shape>& refused = library.get_refused_files();
    ASSERT_EQ(refused.size(), 4u);
    EXPECT_EQ(refused[0].file, shipped.get_path() + "/user.mine.json");
    EXPECT_NE(refused[1].failure.find("made by code"), std::string::npos) << refused[1].failure;
    EXPECT_NE(refused[2].failure.find("'user.arch_2'"), std::string::npos) << refused[2].failure;
    EXPECT_EQ(refused[3].file, user.get_path() + "/basic.block.json"); // both files are named
    EXPECT_NE(refused[3].failure.find("'" + shipped.get_path() + "/basic.block.json'"), std::string::npos) << refused[3].failure;
}

TEST(Kit_shape_files, no_shipped_shape_has_the_id_of_a_user_shape)
{
    Kit_shape_library library;
    load(ERHE_KIT_SHAPE_DIR, library);
    EXPECT_TRUE(library.get_refused_files().empty());
    for (const Kit_shape_definition& shape : library.get_shapes()) {
        EXPECT_EQ(get_kit_shape_home(shape.id), Kit_shape_home::shipped) << shape.id;
        EXPECT_NE(shape.kit, "user") << shape.id;
    }
}

TEST(Kit_shape_files, a_name_gives_an_id_and_a_kit)
{
    EXPECT_EQ(make_user_kit_shape_id("Round Tower"),    "user.round_tower");
    EXPECT_EQ(make_user_kit_shape_id("  2nd -- Gate! "), "user.nd_gate");
    EXPECT_EQ(make_user_kit_shape_id("../x"),           "user.x");
    EXPECT_EQ(make_user_kit_shape_id("42 !"),           "");
    EXPECT_EQ(make_kit_display_name("town_houses_2"),   "Town Houses 2");
    EXPECT_TRUE (is_kit_name("town_2"));
    EXPECT_FALSE(is_kit_name("Town"));
    EXPECT_FALSE(is_kit_name("2town"));
    EXPECT_FALSE(is_kit_name(""));
    const std::set<std::string> taken{"user.a", "user.a_2"};
    const auto is_taken = [&taken](const std::string& id) { return taken.contains(id); };
    EXPECT_EQ(find_free_kit_shape_id("user.a", is_taken), "user.a_3");
    EXPECT_EQ(find_free_kit_shape_id("user.b", is_taken), "user.b");
}

TEST(Kit_shape_files, a_path_gives_the_shape_of_its_directory)
{
    const Kit_shape_homes homes{"config/editor/kit_shapes/"};
    EXPECT_EQ(homes.get_user_directory(), "config/editor/kit_shapes");
    for (const std::string id : {"basic.block", "user.tower"}) {
        EXPECT_EQ(homes.find_id(homes.get_file(id)), id);
        EXPECT_EQ(homes.find_id(std::filesystem::absolute(homes.get_file(id)).generic_string()), id);
    }
    EXPECT_EQ(homes.find_id("config/editor/kit_shapes/basic.block.json"), "");
    EXPECT_TRUE(homes.is_in("config/editor/kit_shapes/basic.block.json", Kit_shape_home::user));
    EXPECT_EQ(homes.find_id("res/editor/kit_shapes/user.tower.json"), "");
    EXPECT_EQ(homes.find_id("res/editor/graphs/basic.block.json"), "");
    EXPECT_EQ(homes.find_id("res/editor/kit_shapes/basic.block"), "");
    EXPECT_EQ(Kit_shape_homes{}.get_file("user.tower"), "");
}

TEST(Kit_shape_files, a_new_shape_is_whole_and_a_copy_has_its_own_name)
{
    Kit_shape_library     library;
    const Shape_directory directory;
    json                  asset;
    ASSERT_EQ(make_kit_shape_copy(get_empty_context(), ERHE_NEW_KIT_SHAPE_FILE, "user.box", "Box", "crates", asset), "");
    directory.write("user.box.json", asset.dump());
    load_kit_shape_files(get_empty_context(), Kit_shape_home::user, directory.get_path(), 1, library);
    const Kit_shape_definition* const box = library.find("user.box");
    ASSERT_NE(box, nullptr) << (library.get_failed_shapes().empty() ? std::string{} : library.get_failed_shapes().front().failure);
    EXPECT_EQ(box->display_name, "Box");
    EXPECT_EQ(box->kit, "crates");
    EXPECT_EQ(box->handles.size(), 5u);
    const Kit_parameter_values values = make_default_values(*box, 1.0f, 3.0f);
    EXPECT_TRUE(check_kit_shape(values).is_valid());
    std::vector<Kit_connector> connectors;
    get_shape_connectors(values, connectors);
    ASSERT_EQ(connectors.size(), 2u);
    EXPECT_STREQ(connectors[0].name, "base");
    EXPECT_STREQ(connectors[1].name, "top");

    EXPECT_NE(make_kit_shape_copy(get_empty_context(), directory.get_path() + "/none.json", "user.x", "X", "basic", asset), "");
}

TEST(Kit_shape_files, a_directory_that_is_not_there_gives_nothing)
{
    Kit_shape_library library;
    const std::size_t shape_count = library.get_shapes().size();
    load(std::string{c_fixtures} + "/none", library);
    EXPECT_EQ(library.get_shapes().size(), shape_count);
    EXPECT_TRUE(library.get_failed_shapes().empty());
}

// Loads one changed version of the file of basic.block after another.
class Changed_block_file
{
public:
    [[nodiscard]] auto load(const json& changed) -> std::string
    {
        m_directory.write("basic.block.json", changed.dump());
        return load_kit_shape_file(get_empty_context(), m_directory.get_path() + "/basic.block.json", 1, m_library);
    }

private:
    Shape_directory   m_directory;
    Kit_shape_library m_library;
};

// A field of a node that is misspelt or of another type: always a message.
TEST(Kit_shape_files, a_file_with_a_wrong_field_ends_in_a_message)
{
    const json         asset = make_asset("basic.block");
    Changed_block_file file;
    const auto load_changed = [&file](const json& changed) { return file.load(changed); };
    ASSERT_EQ(load_changed(asset), "");
    for (std::size_t i = 0, end = asset["nodes"].size(); i < end; ++i) {
        for (const auto& [key, value] : asset["nodes"][i]["parameters"].items()) {
            json misspelt = asset;
            json& parameters = misspelt["nodes"][i]["parameters"];
            parameters[key + "x"] = value;
            EXPECT_NE(load_changed(misspelt), "") << i << " " << key << "x";
            parameters.erase(key);
            EXPECT_NE(load_changed(misspelt), "") << i << " " << key << "x, without " << key;
            json retyped = asset;
            retyped["nodes"][i]["parameters"][key] = json{{"text", 1}};
            EXPECT_NE(load_changed(retyped), "") << i << " " << key;
        }
    }
    for (const auto& [key, value] : {
        std::pair<std::string, json>{"map_mode", "alng"}, {"map_mode", 1}, {"map_axis", "w"}, {"slot", -1}, {"slot", 16}, {"quarter_turns", 4}, {"longest_ratio", 0.5}
    }) {
        json changed = asset;
        std::ranges::find_if(changed["nodes"], [](const json& node) { return node["type"] == "box"; }).value()["parameters"][key] = value;
        const std::string refusal = load_changed(changed);
        EXPECT_NE(refusal.find(key), std::string::npos) << key << " " << value.dump() << ": " << refusal;
    }
}

// The values of the file, each c_wrong_value_part_count-th of them.
constexpr std::size_t c_wrong_value_part_count = 4;

class Kit_shape_file_values : public ::testing::TestWithParam<std::size_t>
{
};

// Each value of the file replaced by one of another type or range, or left out: a message or a shape, never an abort.
TEST_P(Kit_shape_file_values, a_wrong_one_ends_in_a_message_or_a_shape)
{
    const json            asset = make_asset("basic.block");
    const json            flat  = asset.flatten(); // items() refers to it
    std::set<std::string> pointers;
    for (const auto& [pointer_text, value] : flat.items()) {
        for (json::json_pointer pointer{pointer_text}; !pointer.empty(); pointer = pointer.parent_pointer()) {
            pointers.insert(pointer.to_string());
        }
    }
    const json         replacements = json::array({nullptr, -1, 1.0e30, "text", json::array(), json::object(), true});
    Changed_block_file file;
    std::size_t        value_count  = 0;
    std::size_t        failed_count = 0;
    const auto load_changed = [&](const json& changed) {
        failed_count += file.load(changed).empty() ? 0 : 1;
    };
    ASSERT_EQ(file.load(asset), "");
    for (std::size_t i = 0; const std::string& pointer_text : pointers) {
        if ((i++ % c_wrong_value_part_count) != GetParam()) {
            continue;
        }
        ++value_count;
        const json::json_pointer pointer{pointer_text};
        for (const json& replacement : replacements) {
            json changed = asset;
            changed[pointer] = replacement;
            load_changed(changed);
        }
        json  without = asset;
        json& parent  = without.at(pointer.parent_pointer());
        if (parent.is_object()) {
            parent.erase(pointer.back());
        } else {
            parent.erase(std::stoul(pointer.back()));
        }
        load_changed(without);
    }
    EXPECT_GT(failed_count, value_count);
}

INSTANTIATE_TEST_SUITE_P(parts, Kit_shape_file_values, ::testing::Range(std::size_t{0}, c_wrong_value_part_count));

// A number that the type it is read as does not hold: the message has it.
TEST(Kit_shape_files, a_file_with_a_number_out_of_range_names_it)
{
    const json            asset = make_asset("basic.block");
    const std::size_t     box   = static_cast<std::size_t>(std::ranges::find_if(asset["nodes"], [](const json& node) { return node["type"] == "box"; }) - asset["nodes"].begin());
    const std::string     node  = "/nodes/" + std::to_string(box);
    const Shape_directory directory;
    Kit_shape_library     library;
    for (const auto& [pointer, value] : {
        std::pair<std::string, json>{"/links/0/source_node", -1},   {"/links/0/source_node", 1.0e30}, {"/links/0/sink_node", 4294967296},
        {"/links/0/source_slot", -1},                               {"/links/0/sink_slot", 1.0e30},   {node + "/width", 1.0e39},
        {node + "/parameters/slot", 4294967296},                    {node + "/parameters/slot", 1.0e30}, {node + "/parameters/longest_ratio", 1.0e39},
        {node + "/parameters/lo", {0.0, -1.0e39, 0.0}}
    }) {
        json changed = asset;
        changed[json::json_pointer{pointer}] = value;
        directory.write("basic.block.json", changed.dump());
        const std::string refusal = load_kit_shape_file(get_empty_context(), directory.get_path() + "/basic.block.json", 1, library);
        EXPECT_NE(refusal.find(value.is_array() ? value[1].dump() : value.dump()), std::string::npos) << pointer << " " << value.dump() << ": " << refusal;
    }
}

TEST(Kit_shape_files, a_file_with_values_deep_inside_each_other_is_refused)
{
    const std::string     asset = make_asset("basic.block").dump();
    const Shape_directory directory;
    Kit_shape_library     library;
    for (const std::size_t depth : {std::size_t{10}, std::size_t{300}}) {
        const std::string nested = "{\"unused\":" + std::string(depth, '[') + std::string(depth, ']') + ",";
        directory.write("basic.block.json", nested + asset.substr(1));
        const std::string refusal = load_kit_shape_file(get_empty_context(), directory.get_path() + "/basic.block.json", 1, library);
        EXPECT_EQ(refusal.find("not valid JSON") != std::string::npos, depth > 256) << depth << ": " << refusal;
    }
}

TEST(Json_number, a_number_is_read_where_its_type_holds_it)
{
    constexpr double two_31 = 2147483648.0;
    constexpr double two_64 = 18446744073709551616.0;
    for (const json& held : {json(0), json(-1), json(2147483647), json(-2147483648LL), json(two_31 - 0.5), json(-two_31 - 0.5), json(1.75)}) {
        EXPECT_TRUE(is_json_number<int>(held)) << held;
        EXPECT_EQ(get_json_number<int>(held), held.get<int>()) << held;
    }
    for (const json& other : {json(2147483648LL), json(-2147483649LL), json(18446744073709551615ULL), json(two_31), json(-two_31 - 1.0), json(1.0e30)}) {
        EXPECT_FALSE(is_json_number<int>(other)) << other;
        EXPECT_THROW(static_cast<void>(get_json_number<int>(other)), json::out_of_range) << other;
        EXPECT_THROW(static_cast<void>(read_json_number(json{{"a", other}}, "a", 1)), json::out_of_range) << other;
    }
    EXPECT_TRUE (is_json_number<std::size_t>(json(18446744073709551615ULL)));
    EXPECT_TRUE (is_json_number<std::size_t>(json(-0.5)));
    EXPECT_FALSE(is_json_number<std::size_t>(json(-1)));
    EXPECT_FALSE(is_json_number<std::size_t>(json(-1.0)));
    EXPECT_FALSE(is_json_number<std::size_t>(json(two_64)));
    EXPECT_TRUE (is_json_number<float>(json(static_cast<double>(std::numeric_limits<float>::max()))));
    EXPECT_FALSE(is_json_number<float>(json(-1.0e39)));
    // The evaluation snapshot passes the values of a live node through json; text gives neither.
    EXPECT_TRUE (std::isnan(get_json_number<float>(json(std::numeric_limits<float>::quiet_NaN()))));
    EXPECT_EQ   (get_json_number<float>(json(-std::numeric_limits<float>::infinity())), -std::numeric_limits<float>::infinity());
    EXPECT_FALSE(is_json_number<int>(json(std::numeric_limits<double>::quiet_NaN())));
    EXPECT_FALSE(is_json_number<int>(json(std::numeric_limits<double>::infinity())));
    EXPECT_THROW(static_cast<void>(json::parse("1e999")), json::out_of_range);
    EXPECT_THROW(static_cast<void>(json::parse("NaN")),   json::parse_error);
    for (const json& other : {json("1"), json(nullptr), json(true), json::array({1})}) {
        EXPECT_FALSE(is_json_number<int>(other)) << other;
    }
    EXPECT_EQ(read_json_number(json{{"b", 2}}, "a", 1), 1);
    EXPECT_THROW(static_cast<void>(read_json_number(json{{"a", "text"}}, "a", 1)), json::type_error);
    EXPECT_THROW(static_cast<void>(read_json_number(json::array(), "a", 1)), json::type_error);
}

TEST(Kit_field_reader, a_number_that_is_not_finite_is_refused)
{
    for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()}) {
        const json in{{"number", bad}, {"two", {1.0f, bad}}, {"three", {1.0f, bad, 2.0f}}};
        const auto refuses = [&in](const auto& read) {
            Kit_field_reader reader{in};
            read(reader);
            return reader.finish().find("' must be ") != std::string::npos;
        };
        float     number = 7.0f;
        glm::vec2 two   {7.0f};
        glm::vec3 three {7.0f};
        EXPECT_TRUE(refuses([&](Kit_field_reader& reader) { reader.read_float("number", number); }));
        EXPECT_TRUE(refuses([&](Kit_field_reader& reader) { reader.read_vec2 ("two",    two); }));
        EXPECT_TRUE(refuses([&](Kit_field_reader& reader) { reader.read_vec3 ("three",  three); }));
        EXPECT_EQ(number, 7.0f);
        EXPECT_EQ(two,    glm::vec2{7.0f});
        EXPECT_EQ(three,  glm::vec3{7.0f});
    }
}

// An edit of the mesh alone keeps the definition the pieces' values point at; one of what they are values of does not.
TEST(Kit_shape_files, a_declaration_differs_with_its_fields_not_with_its_mesh)
{
    const Shape_directory directory;
    const std::string     path  = directory.get_path() + "/basic.fixture_block.json";
    const auto            read  = [&](const json& asset, Kit_graph_shape& out_shape) {
        directory.write("basic.fixture_block.json", asset.dump());
        ASSERT_EQ(read_kit_shape_file(get_empty_context(), path, 1, out_shape), "");
    };
    const auto find_node = [](json& asset, const std::string& type) -> json& {
        return std::ranges::find_if(asset["nodes"], [&type](const json& node) { return node["type"] == type; }).value()["parameters"];
    };
    Kit_graph_shape shape;
    read(read_fixture(), shape);

    json moved = read_fixture();
    find_node(moved, "math")["b"] = -0.75;
    Kit_graph_shape other_mesh;
    read(moved, other_mesh);
    EXPECT_TRUE(is_same_kit_shape_declaration(shape.definition, other_mesh.definition));

    other_mesh.definition.triangle_budget = shape.definition.triangle_budget + 12;
    EXPECT_TRUE(is_same_kit_shape_declaration(shape.definition, other_mesh.definition));

    for (const auto& [type, key, value] : {
        std::tuple<std::string, std::string, json>{"group_input",  "description", "Another text"},
        std::tuple<std::string, std::string, json>{"group_input",  "max",         32.0},
        std::tuple<std::string, std::string, json>{"shape_output", "description", "Another text"},
        std::tuple<std::string, std::string, json>{"shape_output", "collision",   "triangle_mesh"}
    }) {
        json changed = read_fixture();
        ASSERT_NE(find_node(changed, type)[key], value);
        find_node(changed, type)[key] = value;
        Kit_graph_shape other;
        read(changed, other);
        EXPECT_FALSE(is_same_kit_shape_declaration(shape.definition, other.definition)) << type << " " << key;
    }

    // The definition gives the revision of its holder, before and after it is moved into a library.
    EXPECT_EQ(get_kit_mesh_revision(shape.definition), 0u);
    shape.instances->set_mesh_revision(3);
    Kit_shape_library library;
    library.add_graph_shape(std::move(shape));
    EXPECT_EQ(get_kit_mesh_revision(*library.find("basic.fixture_block")), 3u);
    library.find_instances("basic.fixture_block")->set_mesh_revision(4);
    EXPECT_EQ(get_kit_mesh_revision(*library.find("basic.fixture_block")), 4u);
    EXPECT_EQ(library.find_instances("basic.arch"), nullptr);
    const Kit_shape_definition* const definition = library.find("basic.fixture_block");
    library.set_triangle_budget(*definition, 24);
    EXPECT_EQ(library.find("basic.fixture_block"), definition);
    EXPECT_EQ(definition->triangle_budget, 24u);
}

// The slots of a file are those of the pins at its save; a pin added before others moves them, its name does not.
TEST(Kit_shape_files, a_link_follows_the_name_of_its_pin)
{
    const std::string       old_text = make_asset("basic.block").dump();
    Geometry_group_file     file;
    ASSERT_EQ(parse_geometry_group_file(get_empty_context(), "old", old_text, file), ""); // it names no pins
    EXPECT_EQ(file.root, json::parse(old_text));
    json named = json::parse(make_geometry_group_file_text(get_empty_context(), file.root));
    for (json& link : named["links"]) {
        ASSERT_TRUE(link.contains("source_pin") && link.contains("sink_pin")) << link.dump();
        link["source_slot"] = 99;
        link["sink_slot"]   = 99;
    }
    Geometry_group_file moved;
    ASSERT_EQ(parse_geometry_group_file(get_empty_context(), "moved", named.dump(), moved), "");
    EXPECT_EQ(moved.root, file.root);

    const Shape_directory directory;
    json&                 link = named["links"][0];
    link["sink_pin"] = "low w";
    directory.write("basic.block.json", named.dump());
    Kit_shape_library library;
    load(directory.get_path(), library);
    ASSERT_EQ(library.get_failed_shapes().size(), 1u);
    const std::string&  failure = library.get_failed_shapes().front().failure;
    EXPECT_NE(failure.find("a link names the input pin \"low w\" of the node " + link["sink_node"].dump()), std::string::npos) << failure;
}

[[nodiscard]] auto get_converted_shape_ids() -> std::vector<std::string>
{
    const Kit_shape_library  code_shapes;
    std::vector<std::string> ids;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{ERHE_KIT_SHAPE_DIR}) {
        const std::string id = entry.path().stem().string();
        if ((entry.path().extension() == ".json") && (code_shapes.find(id) != nullptr)) {
            ids.push_back(id);
        }
    }
    std::ranges::sort(ids);
    return ids;
}

// By the code shapes, which are there without a load of every file.
[[nodiscard]] auto get_seeded_shape_ids() -> std::vector<std::string>
{
    const Kit_shape_library  code_shapes;
    std::vector<std::string> ids = get_converted_shape_ids();
    std::erase_if(ids, [&code_shapes](const std::string& id) { return code_shapes.find(id)->randomness != Kit_randomness::seeded; });
    return ids;
}

TEST(Kit_shape_files, every_file_registers)
{
    Kit_shape_library library;
    load(ERHE_KIT_SHAPE_DIR, library);
    for (const Kit_failed_shape& failed : library.get_failed_shapes()) {
        ADD_FAILURE() << failed.file << ": " << failed.failure;
    }
    std::vector<std::string> seeded_ids;
    for (const Kit_shape_definition& shape : library.get_shapes()) {
        if (!shape.file.empty()) {
            if (shape.randomness == Kit_randomness::seeded) {
                seeded_ids.push_back(shape.id);
            }
            const Kit_parameter_values values = make_default_values(shape, 1.0f, 3.0f);
            const Kit_mesh_report      report = check_kit_shape(values);
            EXPECT_TRUE(report.is_valid()) << shape.id << ": " << (report.problems.empty() ? std::string{} : report.problems.front());
            EXPECT_LE(shape.triangle_budget, library.get_triangle_ceiling(values)) << shape.id;
        }
    }
    std::ranges::sort(seeded_ids);
    EXPECT_EQ(seeded_ids, get_seeded_shape_ids()); // the cases of Kit_shape_seeds
}

// In another graph, by the shape_output alone: the mesh of a piece with the same values.
TEST(Kit_shape_files, every_file_gives_its_mesh_to_other_graphs)
{
    Kit_shape_library library;
    load(ERHE_KIT_SHAPE_DIR, library);
    std::vector<std::filesystem::path> paths{std::filesystem::path{ERHE_KIT_SHAPE_DIR}.parent_path() / "kit_shape_templates" / "box.json"};
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{ERHE_KIT_SHAPE_DIR}) {
        if (entry.path().extension() == ".json") {
            paths.push_back(entry.path());
        }
    }
    for (const std::filesystem::path& path : paths) {
        const json asset = json::parse(read_text(path));
        EXPECT_TRUE(std::ranges::none_of(asset["nodes"], [](const json& node) { return node["type"] == "group_output"; })) << path;
        const std::shared_ptr<Group_node> group = std::make_shared<Group_node>(get_empty_context());
        group->read_parameters({{"path", path.generic_string()}});
        ASSERT_EQ(group->get_definition_error(), "") << path;
        ASSERT_EQ(group->get_output_pins().size(), 1u) << path;
        EXPECT_EQ(group->get_output_pins()[0].get_name(), "mesh") << path;
        const Kit_shape_definition* const shape = library.find(path.stem().string()); // none of the template
        GEO::Mesh                         piece{3, true};
        if (shape != nullptr) {
            const Kit_parameter_values values       = make_default_values(*shape, 1.0f, 3.0f);
            json                       group_values = json::object();
            for (std::size_t i = 0, end = group->get_group_pins().inputs.size(); i < end; ++i) { // the parameters begin with the inputs
                const Geometry_group_pin&  pin   = group->get_group_pins().inputs[i];
                const Kit_parameter_value& value = values.get_values()[i];
                group_values[pin.name] = (pin.key == Geometry_pin_key::float_value) ? json(value.float_value) : json(value.int_value);
            }
            group->read_parameters({{"values", group_values}});
            shape->generator(values, piece);
        }
        Geometry_graph run; // the scope the node reads
        group->evaluate(run);
        const std::shared_ptr<erhe::geometry::Geometry> mesh = group->get_output(0).get_geometry();
        ASSERT_NE(mesh, nullptr) << path;
        if (shape != nullptr) {
            EXPECT_EQ(mesh->get_mesh().vertices.nb(), piece.vertices.nb()) << path;
            EXPECT_EQ(mesh->get_mesh().facets.nb(),   piece.facets.nb())   << path;
        }
    }
}

// One case for each part of the sweep of each shape file that has a code shape of its id.
class Kit_shape_match_case
{
public:
    std::string              id;
    kit_test::Kit_sweep_part part;
};

void PrintTo(const Kit_shape_match_case& match_case, std::ostream* const stream)
{
    *stream << match_case.id << " " << match_case.part.name;
}

class Kit_shape_match : public ::testing::TestWithParam<Kit_shape_match_case>
{
};

[[nodiscard]] auto get_match_cases() -> std::vector<Kit_shape_match_case>
{
    const Kit_shape_library           code_shapes;
    std::vector<Kit_shape_match_case> cases;
    for (const std::string& id : get_converted_shape_ids()) {
        for (const kit_test::Kit_sweep_part& part : kit_test::get_kit_sweep_parts(*code_shapes.find(id))) {
            cases.push_back({.id = id, .part = part});
        }
    }
    return cases;
}

[[nodiscard]] auto get_shape_test_name(const ::testing::TestParamInfo<std::string>& info) -> std::string
{
    std::string name = info.param;
    std::ranges::replace(name, '.', '_');
    return name;
}

// One case for each seeded shape file.
class Kit_shape_seeds : public ::testing::TestWithParam<std::string>
{
};

// With every derivable value from the seed too, so that counts and forms change with it.
TEST_P(Kit_shape_seeds, every_seed_gives_a_shape_of_its_own)
{
    const std::string     name = GetParam() + ".json";
    const Shape_directory directory;
    std::filesystem::copy_file(std::filesystem::path{ERHE_KIT_SHAPE_DIR} / name, std::filesystem::path{directory.get_path()} / name);
    Kit_shape_library library;
    load(directory.get_path(), library);
    ASSERT_TRUE(library.get_failed_shapes().empty()) << library.get_failed_shapes().front().failure;
    const Kit_shape_definition* const reference = library.get_reference_shape(GetParam());
    const Kit_shape_definition* const shape     = library.find(GetParam());
    ASSERT_TRUE((reference != nullptr) && (shape != nullptr) && !shape->file.empty());
    std::unique_ptr<GEO::Mesh> before;
    for (int seed = 0; seed < 100; ++seed) {
        SCOPED_TRACE(seed);
        Kit_parameter_values values = make_default_values(*shape, 1.0f, 3.0f);
        for (std::size_t i = 0, end = shape->parameters.size(); i < end; ++i) {
            values.set_value_source(i, Kit_value_source::explicit_value);
        }
        ASSERT_TRUE(values.set_int("seed", seed));
        std::unique_ptr<GEO::Mesh> mesh = std::make_unique<GEO::Mesh>(3, true);
        shape->generator(values, *mesh);
        EXPECT_TRUE(!before || !kit_meshes_equal(*before, *mesh)); // by the draws alone
        before = std::move(mesh);

        for (std::size_t i = 0, end = shape->parameters.size(); i < end; ++i) {
            if (shape->parameters[i].derive == Kit_derive::derivable) {
                values.set_value_source(i, Kit_value_source::seed);
            }
        }
        values.resolve_derived(1.0f, 3.0f);
        const Kit_mesh_report report = check_kit_shape(values);
        EXPECT_TRUE(report.is_valid()) << (report.problems.empty() ? std::string{} : report.problems.front());
        EXPECT_LE(report.triangle_count, library.get_triangle_ceiling(values));
        Kit_parameter_values reference_values;
        ASSERT_EQ(parse_canonical_text(*reference, values.to_canonical_text(), reference_values), "");
        EXPECT_EQ(kit_test::compare_kit_shapes(*reference, *shape, reference_values), "");
    }
}

INSTANTIATE_TEST_SUITE_P(files, Kit_shape_seeds, ::testing::ValuesIn(get_seeded_shape_ids()), get_shape_test_name);

// What "matches" means: doc/plans/level_kit_graph_shapes.md D8.
TEST_P(Kit_shape_match, the_file_matches_the_code_shape)
{
    const std::string     name = GetParam().id + ".json";
    const Shape_directory directory;
    std::filesystem::copy_file(std::filesystem::path{ERHE_KIT_SHAPE_DIR} / name, std::filesystem::path{directory.get_path()} / name);
    Kit_shape_library library;
    load(directory.get_path(), library);
    ASSERT_TRUE(library.get_failed_shapes().empty()) << library.get_failed_shapes().front().failure;
    const Kit_shape_definition* const reference = library.get_reference_shape(GetParam().id);
    const Kit_shape_definition* const shape     = library.find(GetParam().id);
    ASSERT_TRUE((reference != nullptr) && (shape != nullptr) && !shape->file.empty());
    EXPECT_EQ(kit_test::compare_kit_shapes_over_sweep_part(*reference, *shape, GetParam().part), "");
}

// The shaft's top is a flat face at a height of 22 m and a radius of 7 cm, where the last bit of a height once decided its texture map.
TEST(Kit_shape_files, a_thin_tall_column_matches_the_code_shape)
{
    const std::string     name = "architecture.column.json";
    const Shape_directory directory;
    std::filesystem::copy_file(std::filesystem::path{ERHE_KIT_SHAPE_DIR} / name, std::filesystem::path{directory.get_path()} / name);
    Kit_shape_library library;
    load(directory.get_path(), library);
    const Kit_shape_definition* const reference = library.get_reference_shape("architecture.column");
    const Kit_shape_definition* const shape     = library.find("architecture.column");
    ASSERT_TRUE((reference != nullptr) && (shape != nullptr) && !shape->file.empty());
    for (const char* const taper : {"0x1.328208p-4", "0x0p+0"}) {
        Kit_parameter_values values{*reference};
        const std::string    text = fmt::format(R"({{"order":"ionic","height":"0x1.5e9294p+4","width":"0x1.3cfp-3","flutes":9,"taper":"{}","seed":3,"segments":12,"detail":"0x1p+0"}})", taper);
        ASSERT_EQ(parse_canonical_text(*reference, text, values), "");
        EXPECT_EQ(kit_test::compare_kit_shapes(*reference, *shape, values), "") << taper;
    }
}

INSTANTIATE_TEST_SUITE_P(files, Kit_shape_match, ::testing::ValuesIn(get_match_cases()), [](const ::testing::TestParamInfo<Kit_shape_match_case>& info) {
    std::string name = info.param.id + "_" + info.param.part.name;
    std::ranges::replace_if(name, [](const char c) { return !std::isalnum(static_cast<unsigned char>(c)); }, '_');
    return name;
});

// The gear runs a nested group for each tooth and each spoke, the lighthouse one for each post.
TEST(Kit_shape_instances, several_threads_run_the_nested_groups_of_the_files)
{
    constexpr std::size_t thread_count    = 6;
    constexpr std::size_t iteration_count = 60;
    // The second has fewer instances than threads: the others wait.
    for (const std::size_t instance_count : {thread_count, std::size_t{2}}) {
        Kit_shape_library library;
        load(ERHE_KIT_SHAPE_DIR, library, instance_count);
        std::vector<Kit_parameter_values> values;
        for (const int teeth : {9, 16, 31}) {
            for (const int body : {1, 2}) {
                Kit_parameter_values& gear = values.emplace_back(make_default_values(*library.find("machine.gear"), 1.0f, 3.0f));
                ASSERT_FALSE(gear.get_shape()->file.empty());
                ASSERT_TRUE(gear.set_int("teeth", teeth) && gear.set_enum("body", (body == 1) ? "web" : "spokes") && gear.set_int("spokes", 3 + body));
            }
        }
        for (const int segments : {8, 13}) {
            Kit_parameter_values& lighthouse = values.emplace_back(make_default_values(*library.find("harbour.lighthouse"), 1.0f, 3.0f));
            ASSERT_TRUE(lighthouse.set_int("segments", segments));
        }
        const auto make_bits = [](const Kit_parameter_values& of) {
            GEO::Mesh mesh{3, true};
            of.get_shape()->generator(of, mesh);
            return kit_test::get_mesh_bits(mesh);
        };
        std::vector<decltype(make_bits(values.front()))> expected;
        for (const Kit_parameter_values& of : values) {
            expected.push_back(make_bits(of));
        }
        std::array<std::size_t, thread_count> difference_counts{};
        std::array<std::thread, thread_count> threads;
        for (std::size_t t = 0; t < thread_count; ++t) {
            threads[t] = std::thread{[&, t]() {
                for (std::size_t i = 0; i < iteration_count; ++i) {
                    const std::size_t index = (t + (i * (t + 1))) % values.size();
                    difference_counts[t] += (make_bits(values[index]) == expected[index]) ? 0 : 1;
                }
            }};
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
        EXPECT_EQ(difference_counts, (std::array<std::size_t, thread_count>{})) << instance_count;
    }
}

// Logs only.
TEST(Kit_shape_timing, DISABLED_files)
{
    for (const std::size_t file_count : {std::size_t{1}, std::size_t{5}, std::size_t{60}}) {
        const Shape_directory directory;
        for (std::size_t i = 0; i < file_count; ++i) {
            const std::string id = "basic.added_" + std::to_string(i);
            directory.write(id + ".json", make_asset(id).dump());
        }
        for (const std::size_t instance_count : {std::size_t{1}, std::size_t{2}, std::size_t{4}, std::size_t{8}, std::size_t{24}}) {
            std::vector<double> times;
            for (int i = 0; i < 7; ++i) {
                Kit_shape_library library;
                const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
                load(directory.get_path(), library, instance_count);
                times.push_back(std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - begin}.count());
            }
            std::ranges::sort(times);
            get_log().info("{} shape files, {} instances: median {:.2f} ms", file_count, instance_count, times[times.size() / 2]);
        }
    }
}

// Logs only. A handle drag: one length changes, the mesh is made and the declarations are read.
TEST(Kit_shape_timing, DISABLED_drag_step)
{
    constexpr int step_count = 200;
    Kit_shape_library library;
    load(ERHE_KIT_SHAPE_DIR, library, c_kit_shape_instance_limit);
    for (const auto& [id, name, first] : std::initializer_list<std::tuple<const char*, const char*, float>>{
        {"machine.gear", "face_width", 0.1f}, {"harbour.lighthouse", "height", 12.0f}, {"harbour.quay_wall", "height", 1.0f},
        {"prop.crate", "width", 0.5f}, {"prop.pot", "height", 0.5f}, {"prop.table", "width", 0.5f}, {"prop.market_stall", "width", 1.5f},
        {"prop.cart", "length", 1.5f}, {"prop.well", "radius", 0.5f}, {"architecture.timber_bay", "length", 1.5f},
        {"industrial.tank", "radius", 0.5f}, {"industrial.container", "door_angle", 10.0f}, {"machine.rack", "face_width", 0.1f},
        {"machine.piston", "diameter", 0.3f}, {"machine.connecting_rod", "length", 0.5f}, {"machine.follower", "stem", 0.3f},
        {"machine.pulley", "diameter", 0.5f}, {"machine.cylinder", "height", 0.5f}, {"machine.pillow_block", "width", 0.4f},
        {"machine.bearing", "diameter", 0.3f}, {"light.lantern", "size", 0.3f}, {"light.lamp_post", "height", 3.0f},
        {"traversal.trestle", "height", 1.0f}, {"traversal.scaffold", "width", 2.0f}, {"industrial.truss", "length", 4.0f},
        {"industrial.vent", "width", 1.0f}, {"architecture.buttress", "height", 1.0f}, {"machine.crankshaft", "stroke", 0.15f},
        {"harbour.crane", "height", 3.0f}, {"industrial.pipe", "length", 1.5f}, {"machine.washer", "diameter", 0.06f},
        {"machine.nut", "diameter", 0.06f}, {"machine.cam", "radius", 0.15f},
        {"machine.camshaft", "length", 1.0f}, {"machine.spring", "length", 0.3f}, {"machine.worm", "module", 0.03f}, {"machine.bevel_gear", "face_width", 0.08f}, {"prop.barrel", "height", 0.9f},
        {"architecture.door_wall", "length", 4.0f}, {"architecture.stone_lantern", "height", 1.5f}, {"architecture.column", "height", 3.0f}, {"nature.rock", "size", 0.5f}, {"nature.tree", "canopy_size", 2.0f},
        {"nature.bush", "size", 1.0f}, {"nature.boulder_cluster", "radius", 1.0f}, {"nature.stepping_stone", "diameter", 0.6f}, {"nature.rock_arch", "span", 3.0f},
        {"nature.rock_spire", "height", 3.0f}, {"nature.basalt_columns", "height", 2.0f}, {"nature.cliff", "height", 4.0f},
        {"nature.shore", "length", 4.0f}, {"nature.water", "width", 8.0f}, {"nature.hill", "height", 1.0f}, {"nature.land_mass", "height", 1.0f}, {"nature.dune", "height", 0.7f},
        {"nature.ground_patch", "size", 3.0f}, {"nature.log", "length", 2.0f}, {"nature.shell", "size", 0.3f}, {"nature.blocky_tree", "canopy_size", 2.0f},
        {"nature.grass_tuft", "height", 0.6f}, {"nature.succulent", "size", 1.0f}, {"nature.palm_shrub", "size", 1.2f}, {"nature.leaf_plant", "height", 1.8f},
        {"nature.bamboo", "height", 4.0f}, {"nature.palm", "height", 6.0f}, {"nature.palm_clump", "height", 3.0f}
    }) {
        for (const Kit_shape_definition* const shape : {library.get_reference_shape(id), library.find(id)}) {
            std::vector<double>  connector_times;
            std::vector<double>  mesh_times;
            Kit_parameter_values values = make_default_values(*shape, 1.0f, 3.0f);
            std::vector<Kit_connector> connectors;
            for (int i = 0; i < step_count; ++i) {
                ASSERT_TRUE(values.set_float(name, first + (0.001f * static_cast<float>(i))));
                const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
                get_shape_connectors(values, connectors); // of a file: the run
                const std::chrono::steady_clock::time_point middle = std::chrono::steady_clock::now();
                GEO::Mesh mesh{3, true};
                shape->generator(values, mesh);
                connector_times.push_back(std::chrono::duration<double, std::milli>{middle - begin}.count());
                mesh_times.push_back(std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - middle}.count());
            }
            std::ranges::sort(connector_times);
            std::ranges::sort(mesh_times);
            get_log().info("{} {}: median {:.3f} ms to the connectors, {:.3f} ms to the mesh", id, shape->file.empty() ? "code" : "file", connector_times[step_count / 2], mesh_times[step_count / 2]);
        }
    }
}

// Logs only. Each block has its own size, so the first round runs for each.
TEST(Kit_shape_timing, DISABLED_connection_round)
{
    constexpr std::size_t piece_count = 200;
    constexpr std::size_t round_count = 50;
    Kit_shape_library library;
    const Kit_shape_definition& code = *library.find("basic.block");
    load(c_fixtures, library, c_kit_shape_instance_limit);
    for (const Kit_shape_definition* const shape : {library.find("basic.fixture_block"), &code}) {
        std::vector<Kit_parameter_values> pieces;
        for (std::size_t i = 0; i < piece_count; ++i) {
            Kit_parameter_values& values = pieces.emplace_back(make_default_values(*shape, 1.0f, 3.0f));
            ASSERT_TRUE(values.set_float("width", 1.0f + (0.01f * static_cast<float>(i))));
        }
        std::vector<double>        times;
        std::vector<Kit_connector> connectors;
        for (std::size_t round = 0; round < round_count; ++round) {
            const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
            for (const Kit_parameter_values& values : pieces) {
                get_shape_connectors(values, connectors);
            }
            times.push_back(std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - begin}.count());
        }
        std::ranges::sort(times);
        get_log().info("{}: the connectors of {} pieces, median {:.3f} ms", shape->id, piece_count, times[round_count / 2]);
    }
}
