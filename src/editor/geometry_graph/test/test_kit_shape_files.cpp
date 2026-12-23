#include "geometry_graph/geometry_group_file.hpp"
#include "geometry_graph/test/group_instance.hpp"

#include "level/kit_connector.hpp"
#include "level/kit_graph_shape.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shape_files.hpp"
#include "level/kit_shape_instances.hpp"
#include "level/kit_shape_library.hpp"
#include "level/test/kit_shape_compare.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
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
        : m_path{std::filesystem::path{testing::TempDir()} / (std::string{"kit_shape_files_"} + testing::UnitTest::GetInstance()->current_test_info()->name() + "_" + std::to_string(std::random_device{}()))} // tests of two trees can run at once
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
    load_kit_shape_files(get_empty_context(), directory, instance_count, library);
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

TEST(Kit_shape_files, a_file_states_the_id_of_its_name_and_a_known_kit)
{
    Kit_shape_library     library;
    const std::size_t     shape_count = library.get_shapes().size();
    const Shape_directory directory;
    directory.write("basic.other.json", make_asset("basic.block").dump());
    json unknown_kit = make_asset("no_kit.block");
    get_shape_output_parameters(unknown_kit)["kit"] = "no_kit";
    directory.write("no_kit.block.json", unknown_kit.dump());
    directory.write("nothing.json", "");
    directory.write("readme.txt", "no shape");
    std::filesystem::create_directory(std::filesystem::path{directory.get_path()} / "groups.json"); // a directory
    load(directory.get_path(), library);
    const std::vector<Kit_failed_shape>& failed = library.get_failed_shapes();
    ASSERT_EQ(failed.size(), 3u);
    EXPECT_EQ(failed[0].id,      "basic.other");
    EXPECT_EQ(failed[0].failure, "it states the id 'basic.block', which is not the name of the file");
    EXPECT_EQ(failed[1].id,      "no_kit.block");
    EXPECT_EQ(failed[1].failure, "there is no kit 'no_kit'");
    EXPECT_EQ(failed[2].id,      "nothing");
    EXPECT_EQ(failed[2].failure, "the file cannot be read, or is empty");
    EXPECT_EQ(library.get_shapes().size(), shape_count);
    EXPECT_TRUE(library.find("basic.block")->file.empty());
}

TEST(Kit_shape_files, a_directory_that_is_not_there_gives_nothing)
{
    Kit_shape_library library;
    const std::size_t shape_count = library.get_shapes().size();
    load(std::string{c_fixtures} + "/none", library);
    EXPECT_EQ(library.get_shapes().size(), shape_count);
    EXPECT_TRUE(library.get_failed_shapes().empty());
}

// Each value of the file replaced by one of another type or range, or left out: a message or a shape, never an abort. A
// field of a node that is misspelt or of another type: always a message.
TEST(Kit_shape_files, a_file_with_a_wrong_value_ends_in_a_message)
{
    const json            asset = make_asset("basic.block");
    const json            flat  = asset.flatten(); // items() refers to it
    std::set<std::string> pointers;
    for (const auto& [pointer_text, value] : flat.items()) {
        for (json::json_pointer pointer{pointer_text}; !pointer.empty(); pointer = pointer.parent_pointer()) {
            pointers.insert(pointer.to_string());
        }
    }
    const json            replacements = json::array({nullptr, -1, 1.0e30, "text", json::array(), json::object(), true});
    const Shape_directory directory;
    const std::string     path = directory.get_path() + "/basic.block.json";
    Kit_shape_library     library;
    std::size_t           failed_count = 0;
    const auto load_changed = [&](const json& changed) -> std::string {
        directory.write("basic.block.json", changed.dump());
        std::string refusal = load_kit_shape_file(get_empty_context(), path, 1, library);
        failed_count += refusal.empty() ? 0 : 1;
        return refusal;
    };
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
    for (const std::string& pointer_text : pointers) {
        const json::json_pointer pointer{pointer_text};
        for (const json& replacement : replacements) {
            json changed = asset;
            changed[pointer] = replacement;
            static_cast<void>(load_changed(changed));
        }
        json  without = asset;
        json& parent  = without.at(pointer.parent_pointer());
        if (parent.is_object()) {
            parent.erase(pointer.back());
        } else {
            parent.erase(std::stoul(pointer.back()));
        }
        static_cast<void>(load_changed(without));
    }
    EXPECT_GT(failed_count, pointers.size());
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
    ASSERT_EQ(library.add_graph_shape(std::move(shape)), "");
    EXPECT_EQ(get_kit_mesh_revision(*library.find("basic.fixture_block")), 3u);
    library.find_instances("basic.fixture_block")->set_mesh_revision(4);
    EXPECT_EQ(get_kit_mesh_revision(*library.find("basic.fixture_block")), 4u);
    EXPECT_EQ(library.find_instances("basic.arch"), nullptr);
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

TEST(Kit_shape_files, every_file_registers)
{
    Kit_shape_library library;
    load(ERHE_KIT_SHAPE_DIR, library);
    for (const Kit_failed_shape& failed : library.get_failed_shapes()) {
        ADD_FAILURE() << failed.file << ": " << failed.failure;
    }
    for (const Kit_shape_definition& shape : library.get_shapes()) {
        if (!shape.file.empty()) {
            const Kit_parameter_values values = make_default_values(shape, 1.0f, 3.0f);
            const Kit_mesh_report      report = check_kit_shape(values);
            EXPECT_TRUE(report.is_valid()) << shape.id << ": " << (report.problems.empty() ? std::string{} : report.problems.front());
            EXPECT_LE(shape.triangle_budget, library.get_triangle_ceiling(values)) << shape.id;
        }
    }
}

// What "matches" means: doc/plans/level_kit_graph_shapes.md D8.
TEST(Kit_shape_files, every_file_matches_the_code_shape_of_its_id)
{
    Kit_shape_library library;
    load(ERHE_KIT_SHAPE_DIR, library);
    std::size_t compared_count = 0;
    for (const Kit_shape_definition& shape : library.get_shapes()) {
        const Kit_shape_definition* const reference = library.get_reference_shape(shape.id);
        if (reference != nullptr) {
            EXPECT_EQ(kit_test::compare_kit_shapes_over_sweep(*reference, shape), "") << shape.file;
            ++compared_count;
        }
    }
    EXPECT_GT(compared_count, 0u);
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

// Logs only. Each block has its own size, so a pool with one remembered value set per instance runs for each.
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
