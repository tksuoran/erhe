// Embedded groups (doc/editor/texture_graph.md "Embedded groups"): the graph JSON "groups" table,
// nested resolution in the owning table, the write back and the refusals that fail a graph load.

#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/texture_embedded_group.hpp"
#include "texture_graph/graph_time_json.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <vector>

namespace editor {
namespace {

using json = nlohmann::json;

auto descriptor_entry() -> json
{
    return json::parse(R"json({
        "name": "inline_test",
        "shader_model": {
            "name": "Inline Test", "global": "", "instance": "", "code": "",
            "inputs": [],
            "outputs": [{"rgba": "vec4($uv.x * $gain, $uv.y, 0.25, 1.0)", "type": "rgba"}],
            "parameters": [{"name": "gain", "label": "Gain", "type": "float", "default": 1.0, "min": 0.0, "max": 2.0, "step": 0.01}]
        }
    })json");
}

// An asset of one node of type_name feeding one group output.
auto asset_of(const std::string& type_name) -> json
{
    json asset = json::parse(R"json({
        "version": 1,
        "nodes": [
            {"type": "", "parameters": {}},
            {"type": "group_output", "parameters": {"name": "out", "type": "rgba", "order": 0}}
        ],
        "links": [{"source_node": 0, "source_slot": 0, "sink_node": 1, "sink_slot": 0}]
    })json");
    asset["nodes"][0]["type"] = type_name;
    return asset;
}

auto group_node(const std::string& type_name) -> json
{
    json node = json::parse(R"json({"parameters": {"interface": {"inputs": [], "outputs": [{"name": "out", "type": "rgba"}]}}})json");
    node["type"] = type_name;
    return node;
}

// outer_a (used by two nodes) nests inner_b, whose node is of the graph's descriptor inline_test.
auto shared_nested_graph() -> json
{
    json root{{"version", 1}};
    root["descriptors"] = json::array({descriptor_entry()});
    root["groups"] = json::array({
        json{{"name", "outer_a"}, {"asset", asset_of("inner_b")}},
        json{{"name", "inner_b"}, {"asset", asset_of("inline_test")}}
    });
    root["nodes"] = json::array({group_node("outer_a"), group_node("outer_a")});
    root["links"] = json::array();
    return root;
}

auto read_refusal(const json& root) -> std::string
{
    Embedded_descriptor_table descriptors;
    Embedded_group_table      groups;
    const std::string refusal = read_embedded_tables(root, nullptr, descriptors, groups);
    if (!refusal.empty()) {
        EXPECT_TRUE(groups.get_entries().empty());
    }
    return refusal;
}

auto graph_with_groups(const json& groups) -> json
{
    json root{{"version", 1}, {"nodes", json::array()}, {"links", json::array()}};
    root["groups"] = groups;
    return root;
}

TEST(Embedded_group, shared_nested_asset_resolves_and_writes_back)
{
    const json root = shared_nested_graph();
    Embedded_descriptor_table descriptors;
    Embedded_group_table      groups;
    ASSERT_EQ(read_embedded_tables(root, nullptr, descriptors, groups), "");

    // Both group nodes resolve to the one entry.
    std::vector<std::shared_ptr<const Embedded_group>> resolved;
    for (const json& node : root["nodes"]) {
        resolved.push_back(groups.find(node["type"].get<std::string>()));
    }
    ASSERT_EQ(resolved.size(), 2u);
    ASSERT_TRUE(resolved[0]);
    EXPECT_EQ(resolved[0], resolved[1]);

    const std::shared_ptr<const Embedded_group> outer = groups.find("outer_a");
    const std::shared_ptr<const Embedded_group> inner = groups.find("inner_b");
    ASSERT_TRUE(outer && inner);
    ASSERT_EQ(outer->groups.size(), 1u);
    EXPECT_EQ(outer->groups[0], inner);
    EXPECT_TRUE(outer->descriptors.empty());
    ASSERT_EQ(inner->descriptors.size(), 1u);
    EXPECT_EQ(inner->descriptors[0], descriptors.find("inline_test"));

    // The asset of outer_a resolves inner_b in the owning table, and inner_b's asset the graph's descriptor.
    Embedded_descriptor_table outer_descriptors;
    Embedded_group_table      outer_groups;
    ASSERT_EQ(read_embedded_tables(outer->asset, outer.get(), outer_descriptors, outer_groups), "");
    EXPECT_EQ(outer_groups.find("inner_b"), inner);
    Embedded_descriptor_table inner_descriptors;
    Embedded_group_table      inner_groups;
    ASSERT_EQ(read_embedded_tables(inner->asset, inner.get(), inner_descriptors, inner_groups), "");
    EXPECT_EQ(inner_descriptors.find("inline_test"), descriptors.find("inline_test"));
    EXPECT_TRUE(inner_groups.get_entries().empty());

    // The graph writes back the same entries: the closure of the nodes' entries, each once.
    std::vector<std::shared_ptr<const Embedded_group>> closure;
    for (const std::shared_ptr<const Embedded_group>& entry : resolved) {
        collect_embedded_group_closure(entry, closure);
    }
    json written = json::array();
    for (const std::shared_ptr<const Embedded_group>& entry : closure) {
        written.push_back(embedded_group_json(*entry));
    }
    EXPECT_EQ(written, root["groups"]);
}

TEST(Embedded_group, name_is_a_hash_of_the_asset_text)
{
    const std::string name = make_embedded_group_name(asset_of("uniform"));
    EXPECT_EQ(name.rfind("mm_group_", 0), 0u);
    EXPECT_EQ(name.size(), std::string{"mm_group_"}.size() + 16);
    EXPECT_EQ(name, make_embedded_group_name(json::parse(asset_of("uniform").dump())));
    EXPECT_NE(name, make_embedded_group_name(asset_of("perlin")));
}

TEST(Embedded_group, add_shares_the_same_asset_and_refuses_another)
{
    Embedded_group_table table;
    std::string refusal;
    const std::shared_ptr<const Embedded_group> first  = std::make_shared<const Embedded_group>(Embedded_group{.name = "g", .asset = asset_of("uniform"), .groups = {}, .descriptors = {}});
    const std::shared_ptr<const Embedded_group> same   = std::make_shared<const Embedded_group>(Embedded_group{.name = "g", .asset = asset_of("uniform"), .groups = {}, .descriptors = {}});
    const std::shared_ptr<const Embedded_group> other  = std::make_shared<const Embedded_group>(Embedded_group{.name = "g", .asset = asset_of("perlin"),  .groups = {}, .descriptors = {}});
    EXPECT_EQ(table.add(first, refusal), first);
    EXPECT_EQ(table.add(same, refusal), first);
    EXPECT_FALSE(table.add(other, refusal));
    EXPECT_NE(refusal.find("differs"), std::string::npos) << refusal;
    EXPECT_EQ(table.get_entries().size(), 1u);
}

TEST(Embedded_group, refused_entries_fail_the_graph_load)
{
    // Not a valid asset.
    EXPECT_NE(read_refusal(graph_with_groups(json::array({json{{"name", "g"}, {"asset", 5}}}))), "");
    EXPECT_NE(read_refusal(graph_with_groups(json::array({json{{"name", "g"}, {"asset", json{{"version", 1}}}}}))).find("nodes"), std::string::npos);
    EXPECT_NE(read_refusal(graph_with_groups(json::array({json{{"name", "g"}}}))).find("no asset"), std::string::npos);
    EXPECT_NE(read_refusal(graph_with_groups(json::array({json{{"name", "not a name"}, {"asset", asset_of("uniform")}}}))), "");
    EXPECT_NE(read_refusal(graph_with_groups(json{{"g", 1}})), "");

    // A self-nesting cycle through the table, direct and through another entry.
    const std::string self = read_refusal(graph_with_groups(json::array({json{{"name", "a"}, {"asset", asset_of("a")}}})));
    EXPECT_NE(self.find("contains itself"), std::string::npos) << self;
    const std::string cycle = read_refusal(graph_with_groups(json::array({
        json{{"name", "a"}, {"asset", asset_of("b")}},
        json{{"name", "b"}, {"asset", asset_of("a")}}
    })));
    EXPECT_NE(cycle.find("contains itself"), std::string::npos) << cycle;

    // A chain deeper than texture_group_max_depth.
    json chain = json::array();
    for (std::size_t i = 0; i <= texture_group_max_depth; ++i) {
        const std::string nested = (i == texture_group_max_depth) ? std::string{"uniform"} : ("g" + std::to_string(i + 1));
        chain.push_back(json{{"name", "g" + std::to_string(i)}, {"asset", asset_of(nested)}});
    }
    const std::string deep = read_refusal(graph_with_groups(chain));
    EXPECT_NE(deep.find("deeper"), std::string::npos) << deep;
    chain.erase(chain.begin());
    EXPECT_EQ(read_refusal(graph_with_groups(chain)), "");

    // One name, two assets.
    EXPECT_NE(read_refusal(graph_with_groups(json::array({
        json{{"name", "g"}, {"asset", asset_of("uniform")}},
        json{{"name", "g"}, {"asset", asset_of("perlin")}}
    }))).find("different"), std::string::npos);

    // A group named as a descriptor of the graph.
    json collision = shared_nested_graph();
    collision["groups"][1]["name"] = "inline_test";
    EXPECT_NE(read_refusal(collision).find("descriptor"), std::string::npos);

    // An embedded asset carries no table of its own.
    json own_groups = asset_of("uniform");
    own_groups["groups"] = json::array();
    EXPECT_NE(read_refusal(graph_with_groups(json::array({json{{"name", "g"}, {"asset", own_groups}}}))).find("groups"), std::string::npos);
}

} // namespace
} // namespace editor

namespace editor {
namespace {

// outer_a nests inner_b; other_c nests nothing (doc/editor/texture_graph.md "Embedded groups", editing in place).
auto edit_table(Embedded_descriptor_table& descriptors) -> Embedded_group_table
{
    json root = shared_nested_graph();
    root["groups"].push_back(json{{"name", "other_c"}, {"asset", asset_of("uniform")}});
    Embedded_group_table groups;
    EXPECT_EQ(read_embedded_tables(root, nullptr, descriptors, groups), "");
    return groups;
}

TEST(Embedded_group, edited_entry_is_named_by_its_content)
{
    Embedded_descriptor_table descriptors;
    const Embedded_group_table table = edit_table(descriptors);
    std::shared_ptr<const Embedded_group> entry;
    ASSERT_EQ(make_embedded_group_entry(table, asset_of("perlin"), descriptors, entry), "");
    ASSERT_TRUE(entry);
    EXPECT_EQ(entry->name, make_embedded_group_name(asset_of("perlin")));
    EXPECT_EQ(table.get_entries().size(), 3u) << "the table itself is unchanged";

    // Nested names resolve in the table, and the same asset again is the held entry.
    std::shared_ptr<const Embedded_group> nesting;
    ASSERT_EQ(make_embedded_group_entry(table, asset_of("inner_b"), descriptors, nesting), "");
    ASSERT_EQ(nesting->groups.size(), 1u);
    EXPECT_EQ(nesting->groups[0], table.find("inner_b"));
    Embedded_group_table with_entry = table;
    std::string refusal;
    ASSERT_TRUE(with_entry.add(entry, refusal));
    std::shared_ptr<const Embedded_group> again;
    ASSERT_EQ(make_embedded_group_entry(with_entry, asset_of("perlin"), descriptors, again), "");
    EXPECT_EQ(again, entry);

    // An asset holding its own table is refused.
    json own_groups = asset_of("uniform");
    own_groups["groups"] = json::array();
    std::shared_ptr<const Embedded_group> refused;
    EXPECT_NE(make_embedded_group_entry(table, own_groups, descriptors, refused), "");
    EXPECT_FALSE(refused);
}

TEST(Embedded_group, replace_renames_the_entries_that_nest_the_edited_one)
{
    Embedded_descriptor_table descriptors;
    const Embedded_group_table table = edit_table(descriptors);
    const std::shared_ptr<const Embedded_group> outer = table.find("outer_a");
    const std::shared_ptr<const Embedded_group> inner = table.find("inner_b");
    const std::shared_ptr<const Embedded_group> other = table.find("other_c");

    std::shared_ptr<const Embedded_group> edited;
    ASSERT_EQ(make_embedded_group_entry(table, asset_of("perlin"), descriptors, edited), "");
    Embedded_group_table                    replaced;
    std::vector<Embedded_group_replacement> replacements;
    ASSERT_EQ(replace_embedded_group(table, inner, edited, descriptors, replaced, replacements), "");

    // inner_b is the edited entry; outer_a takes its new name and is renamed by its new content; other_c stays.
    ASSERT_EQ(replacements.size(), 2u);
    EXPECT_FALSE(replaced.find("inner_b"));
    EXPECT_FALSE(replaced.find("outer_a"));
    EXPECT_EQ(replaced.find("other_c"), other);
    EXPECT_EQ(replaced.find(edited->name), edited);
    std::shared_ptr<const Embedded_group> new_outer;
    for (const Embedded_group_replacement& replacement : replacements) {
        if (replacement.before == outer) {
            new_outer = replacement.after;
        } else {
            EXPECT_EQ(replacement.before, inner);
            EXPECT_EQ(replacement.after, edited);
        }
    }
    ASSERT_TRUE(new_outer);
    EXPECT_EQ(new_outer->asset["nodes"][0]["type"], edited->name);
    EXPECT_EQ(new_outer->name, make_embedded_group_name(new_outer->asset));
    ASSERT_EQ(new_outer->groups.size(), 1u);
    EXPECT_EQ(new_outer->groups[0], edited);
    EXPECT_EQ(replaced.find(new_outer->name), new_outer);
    EXPECT_EQ(table.find("inner_b"), inner) << "the source table is unchanged";

    // The old entries stay as they were, for the nodes and undo records that hold them.
    EXPECT_EQ(outer->asset["nodes"][0]["type"], "inner_b");
    EXPECT_EQ(outer->groups[0], inner);
}

TEST(Embedded_group, replace_of_an_entry_the_table_no_longer_holds_is_refused)
{
    Embedded_descriptor_table descriptors;
    const Embedded_group_table table = edit_table(descriptors);
    const std::shared_ptr<const Embedded_group> dropped = std::make_shared<const Embedded_group>(
        Embedded_group{.name = "dropped_d", .asset = asset_of("uniform"), .groups = {}, .descriptors = {}}
    );
    std::shared_ptr<const Embedded_group> edited;
    ASSERT_EQ(make_embedded_group_entry(table, asset_of("perlin"), descriptors, edited), "");
    Embedded_group_table                    replaced;
    std::vector<Embedded_group_replacement> replacements;
    EXPECT_NE(replace_embedded_group(table, dropped, edited, descriptors, replaced, replacements).find("no longer in the graph's table"), std::string::npos);
    EXPECT_TRUE(replacements.empty());

    // A second save from a stale document: the first replaced inner_b (and renamed outer_a, which nests it).
    const std::shared_ptr<const Embedded_group> inner = table.find("inner_b");
    const std::shared_ptr<const Embedded_group> outer = table.find("outer_a");
    ASSERT_EQ(replace_embedded_group(table, inner, edited, descriptors, replaced, replacements), "");
    const Embedded_group_table after_first = replaced;
    std::shared_ptr<const Embedded_group> outer_edit;
    ASSERT_EQ(make_embedded_group_entry(after_first, asset_of("uniform"), descriptors, outer_edit), "");
    EXPECT_NE(replace_embedded_group(after_first, outer, outer_edit, descriptors, replaced, replacements), "");
    EXPECT_NE(replace_embedded_group(after_first, inner, outer_edit, descriptors, replaced, replacements), "");
}

TEST(Embedded_group, embedded_file_brings_its_entries_under_content_names)
{
    Embedded_descriptor_table descriptors;
    Embedded_group_table      table = edit_table(descriptors);
    // The file's inner_b is another asset than the table's.
    json file = asset_of("outer_f");
    file["groups"] = json::array({
        json{{"name", "outer_f"}, {"asset", asset_of("inner_b")}},
        json{{"name", "inner_b"}, {"asset", asset_of("perlin")}},
        json{{"name", "unused"},  {"asset", asset_of("uniform")}}
    });
    const std::shared_ptr<const Embedded_group> held_inner = table.find("inner_b");
    std::shared_ptr<const Embedded_group> entry;
    ASSERT_EQ(embed_group_asset(table, file, descriptors, entry), "");
    ASSERT_TRUE(entry);
    EXPECT_FALSE(entry->asset.contains("groups"));
    EXPECT_EQ(entry->name, make_embedded_group_name(entry->asset));
    ASSERT_EQ(entry->groups.size(), 1u);
    const std::shared_ptr<const Embedded_group> outer = entry->groups[0];
    EXPECT_EQ(entry->asset["nodes"][0]["type"], outer->name);
    ASSERT_EQ(outer->groups.size(), 1u);
    EXPECT_EQ(outer->asset["nodes"][0]["type"], outer->groups[0]->name);
    EXPECT_EQ(outer->groups[0]->name, make_embedded_group_name(asset_of("perlin")));
    EXPECT_EQ(table.get_entries().size(), 6u) << "the unused entry stays out";
    EXPECT_EQ(table.find("inner_b"), held_inner);

    // The same file again is the held entry.
    std::shared_ptr<const Embedded_group> again;
    ASSERT_EQ(embed_group_asset(table, file, descriptors, again), "");
    EXPECT_EQ(again, entry);
    EXPECT_EQ(table.get_entries().size(), 6u);
}

TEST(Embedded_group, embed_of_a_file_that_names_an_entry_it_does_not_hold_is_refused)
{
    Embedded_descriptor_table descriptors;
    Embedded_group_table      table = edit_table(descriptors);
    const std::size_t         count = table.get_entries().size();
    std::shared_ptr<const Embedded_group> entry;
    EXPECT_NE(embed_group_asset(table, asset_of("inner_b"), descriptors, entry).find("does not hold it"), std::string::npos);
    json nested = asset_of("outer_f");
    nested["groups"] = json::array({json{{"name", "outer_f"}, {"asset", asset_of("inner_b")}}});
    EXPECT_NE(embed_group_asset(table, nested, descriptors, entry).find("does not hold it"), std::string::npos);
    EXPECT_FALSE(entry);
    EXPECT_EQ(table.get_entries().size(), count);
}

// The Graph Texture's time in the graph JSON (doc/editor/texture_graph.md "Graph time").
TEST(Graph_time_json, round_trips_and_is_absent_at_zero)
{
    json root = json::object();
    write_graph_time_json(root, 0.0f);
    EXPECT_FALSE(root.contains("time"));
    EXPECT_EQ(read_graph_time_json(root), 0.0f);

    write_graph_time_json(root, 1.5f);
    ASSERT_TRUE(root.contains("time"));
    const json reread = json::parse(root.dump());
    EXPECT_EQ(read_graph_time_json(reread), 1.5f);

    EXPECT_EQ(read_graph_time_json(json{{"time", "1.5"}}), 0.0f);
    EXPECT_EQ(read_graph_time_json(json::array()), 0.0f);
}

} // namespace
} // namespace editor
