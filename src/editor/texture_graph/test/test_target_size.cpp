// The resolution of buffers and iteration zones (doc/editor/texture_graph.md "Buffer node"): the JSON rule and the
// resolution over a graph. The walk that builds that graph from the nodes, across group boundaries, is checked by
// scripts/texture_graph_smoke_test.py.

#include "texture_graph/bake_key.hpp"
#include "texture_graph/nodes/texture_target_size.hpp"

#include <nlohmann/json.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <initializer_list>
#include <optional>
#include <vector>

namespace editor {

namespace {

auto inlined(const std::initializer_list<std::size_t> consumers) -> Target_size_vertex
{
    return Target_size_vertex{.role = Target_size_role::inlined, .consumers = consumers};
}

auto fixed(const int size, const std::initializer_list<std::size_t> consumers = {}) -> Target_size_vertex
{
    return Target_size_vertex{.role = Target_size_role::fixed, .size = size, .consumers = consumers};
}

auto relative(const float scale, const std::initializer_list<std::size_t> consumers, const std::optional<std::size_t> loop_begin = {}) -> Target_size_vertex
{
    return Target_size_vertex{.role = Target_size_role::relative, .scale = scale, .consumers = consumers, .loop_begin = loop_begin};
}

auto resolved(std::vector<Target_size_vertex> vertices) -> std::vector<int>
{
    resolve_relative_sizes(vertices);
    std::vector<int> sizes;
    for (const Target_size_vertex& vertex : vertices) {
        sizes.push_back(vertex.size);
    }
    return sizes;
}

} // anonymous namespace

TEST(Target_size, scale)
{
    EXPECT_EQ(scale_target_size( 256, 1.0f ),  256);
    EXPECT_EQ(scale_target_size( 256, 2.0f ),  512);
    EXPECT_EQ(scale_target_size(1024, 0.5f ),  512);
    EXPECT_EQ(scale_target_size(1024, 0.25f),  256);
    EXPECT_EQ(scale_target_size(2048, 2.0f ), 2048);
    EXPECT_EQ(scale_target_size( 256, 0.25f),  128);
}

TEST(Target_size, json_keys)
{
    const auto read = [](const Target_size_mode mode, const nlohmann::json& in) -> Target_size {
        Target_size target_size{mode};
        static_cast<void>(target_size.read(in));
        return target_size;
    };
    // "size" alone
    const Target_size size = read(Target_size_mode::relative, {{"size", 1024}});
    EXPECT_EQ(size.get_mode(), Target_size_mode::absolute);
    EXPECT_EQ(size.get_size(), 1024);
    // "size" and "size_mode"
    const Target_size both = read(Target_size_mode::absolute, {{"size", 1024}, {"size_mode", "relative"}, {"size_scale", 0.5}});
    EXPECT_EQ(both.get_mode(),  Target_size_mode::relative);
    EXPECT_EQ(both.get_scale(), 0.5f);
    EXPECT_EQ(both.get_size_index(), 3) << "the absolute choice is kept";
    // "size_mode" alone
    EXPECT_EQ(read(Target_size_mode::relative, {{"size_mode", "absolute"}}).get_size(), 512);
    EXPECT_EQ(read(Target_size_mode::absolute, {{"size_mode", "relative"}}).get_mode(), Target_size_mode::relative);
    // neither
    EXPECT_EQ(read(Target_size_mode::relative, {{"pause", true}}).get_mode(), Target_size_mode::relative);
    EXPECT_EQ(read(Target_size_mode::absolute, {{"pause", true}}).get_mode(), Target_size_mode::absolute);
    EXPECT_EQ(read(Target_size_mode::absolute, {{"size_scale", 2.0}}).get_mode(), Target_size_mode::absolute);
    // values outside the tables
    const Target_size unknown = read(Target_size_mode::relative, {{"size", 300}, {"size_mode", "half"}, {"size_scale", 0.3}});
    EXPECT_EQ(unknown.get_mode(),       Target_size_mode::relative);
    EXPECT_EQ(unknown.get_size_index(), 2);
    EXPECT_EQ(unknown.get_scale(),      1.0f);
}

TEST(Target_size, json_reports_changes)
{
    Target_size target_size{Target_size_mode::relative};
    EXPECT_FALSE(target_size.read({{"pause", true}}));
    EXPECT_FALSE(target_size.read({{"size_mode", "relative"}, {"size_scale", 1.0}}));
    EXPECT_TRUE (target_size.read({{"size", 512}})) << "the mode changes";
    EXPECT_FALSE(target_size.read({{"size", 512}}));
    EXPECT_TRUE (target_size.read({{"size_scale", 2.0}}));
}

TEST(Target_size, json_round_trip)
{
    Target_size saved{Target_size_mode::relative};
    saved.set_size_index(4);
    saved.set_scale_index(1);
    saved.set_resolved_size(256);
    nlohmann::json json = nlohmann::json::object();
    saved.write(json);
    EXPECT_EQ(json["size"], 2048) << "never the resolved size";
    Target_size loaded{Target_size_mode::absolute};
    EXPECT_TRUE(loaded.read(json));
    EXPECT_EQ(loaded.get_mode(),        Target_size_mode::relative);
    EXPECT_EQ(loaded.get_size_index(),  4);
    EXPECT_EQ(loaded.get_scale_index(), 1);
}

TEST(Target_size, resolve_consumers)
{
    EXPECT_EQ(resolved({relative(1.0f, {}), inlined({})})[0], c_unconsumed_target_size);
    EXPECT_EQ(resolved({relative(2.0f, {1}), inlined({})})[0], c_unconsumed_target_size) << "a preview is no consumer";
    EXPECT_EQ(resolved({relative(2.0f, {1}), inlined({2}), fixed(256)})[0], 512);
    EXPECT_EQ(resolved({relative(1.0f, {1, 2}), fixed(256), fixed(1024)})[0], 1024) << "the largest consumer";
    EXPECT_EQ(resolved({relative(1.0f, {1}), fixed(256, {2}), fixed(2048)})[0], 256) << "an absolute target ends the walk";
}

TEST(Target_size, resolve_chain)
{
    // The order of the vertices does not matter: each resolves after its consumers.
    EXPECT_EQ(resolved({relative(0.5f, {1}), relative(0.5f, {2}), fixed(2048)}), (std::vector<int>{512, 1024, 2048}));
    EXPECT_EQ(resolved({fixed(2048), relative(0.5f, {0}), relative(0.5f, {1})}), (std::vector<int>{2048, 1024, 512}));
}

TEST(Target_size, resolve_zone)
{
    // 0 output 512, 1 end, 2 begin, 3 a buffer in the loop: the zone follows the output, the buffer the zone.
    for (const std::optional<std::size_t> begin : {std::optional<std::size_t>{2}, std::optional<std::size_t>{}}) {
        EXPECT_EQ(resolved({fixed(512), relative(1.0f, {0}, begin), inlined({3}), relative(0.5f, {1})}), (std::vector<int>{512, 512, 0, 256}));
    }
    // 4 an output of 2048 outside the loop reads the begin's image; the buffer in the loop feeds 5, an output of 1024, too.
    const std::vector<int> outside = resolved(
        {fixed(512), relative(1.0f, {0}, 2), inlined({3, 4}), relative(0.5f, {1, 5}), fixed(2048), fixed(1024)}
    );
    EXPECT_EQ(outside[1], 2048);
    EXPECT_EQ(outside[3], 1024) << "half of the zone, not of the smaller output";
}

TEST(Target_size, resolve_nested_zones)
{
    // 0 output, 1 outer end, 2 outer begin, 3 inner end, 4 inner begin, 5 a buffer past the inner end.
    const std::vector<Target_size_vertex> vertices{
        fixed(1024), relative(1.0f, {0}, 2), inlined({3}), relative(0.5f, {1}, 4), inlined({3, 5}), relative(2.0f, {1})
    };
    // The inner zone takes half of its largest consumer, the 2048 buffer that reads its begin.
    EXPECT_EQ(resolved(vertices), (std::vector<int>{1024, 1024, 0, 1024, 0, 2048}));
}

TEST(Target_size, resolve_zones_reading_each_other)
{
    // 0 output, 1 and 2 an end and its begin, 3 and 4 another; each begin feeds the other zone's loop.
    const std::vector<int> sizes = resolved(
        {fixed(512), relative(1.0f, {0}, 2), inlined({3}), relative(1.0f, {}, 4), inlined({1})}
    );
    EXPECT_EQ(sizes[1], 512);
    EXPECT_EQ(sizes[3], 512);
}

TEST(Target_size, resolved_size_changes_the_key)
{
    Target_size target_size{Target_size_mode::relative};
    target_size.set_resolved_size(256);
    const erhe::hash::Content_hash composition = Bake_key_hasher{"composition"}.finish();
    const erhe::hash::Content_hash small_key   = make_target_key(composition, target_size.get_size(), Texture_target_options{});
    target_size.set_resolved_size(1024);
    EXPECT_NE(small_key, make_target_key(composition, target_size.get_size(), Texture_target_options{}));
    target_size.set_resolved_size(256);
    EXPECT_EQ(small_key, make_target_key(composition, target_size.get_size(), Texture_target_options{}));
}

} // namespace editor
