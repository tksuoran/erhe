// Parameter expressions (doc/editor/texture_graph.md "Parameter expressions"): a group's exposed parameter as
// the source of an inner node's reference {../<name>}, its lifetime across a reload, and the Ungroup rewrite.

#include "texture_graph/texture_graph_expressions.hpp"

#include "erhe_property/dependency_object.hpp"
#include "erhe_property/dependency_property.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using json = nlohmann::json;
using erhe::property::Dependency_object;
using erhe::property::Expression_source;
using erhe::property::Owner_type;
using erhe::property::Property;
using editor::Texture_group_parameter_source;

auto group_type() -> Owner_type { static const Owner_type id = erhe::property::allocate_owner_type(erhe::property::root_owner_type, "test_group"); return id; }
auto inner_type() -> Owner_type { static const Owner_type id = erhe::property::allocate_owner_type(erhe::property::root_owner_type, "test_inner"); return id; }

// Holds its exposed parameters' sources as Texture_group_node does.
class Test_group : public Dependency_object
{
public:
    auto get_property_owner_type() const -> Owner_type override { return group_type(); }
    auto resolve_expression_source(const std::string_view name) const -> Expression_source override
    {
        for (const std::unique_ptr<Texture_group_parameter_source>& source : sources) {
            if (source->get_name() == name) {
                return Expression_source{.object = source.get(), .property = &Texture_group_parameter_source::value_property()};
            }
        }
        return Dependency_object::resolve_expression_source(name);
    }
    std::vector<std::unique_ptr<Texture_group_parameter_source>> sources;
};

// An inner node: ".." is its enclosing group, a bridged float its parameter storage.
class Test_inner : public Dependency_object
{
public:
    auto get_property_owner_type() const -> Owner_type override { return inner_type(); }
    auto resolve_expression_object(const std::string_view path) const -> Dependency_object* override
    {
        if (path == editor::texture_enclosing_group_path) {
            return group;
        }
        return Dependency_object::resolve_expression_object(path);
    }
    Test_group* group{nullptr};
    float       scale_y{0.84f};
    int         dirty_count{0};
};

const Property<float> inner_scale_y = Property<float>::register_property(
    "scale_y", inner_type(),
    erhe::property::Property_metadata{
        .bridge = erhe::property::Property_bridge{
            .get = [](const Dependency_object& o) -> erhe::property::Property_value { return static_cast<const Test_inner&>(o).scale_y; },
            .set = [](Dependency_object& o, const erhe::property::Property_value& v) {
                Test_inner& inner = static_cast<Test_inner&>(o);
                inner.scale_y = std::get<float>(v);
                ++inner.dirty_count;
            }
        }
    }
);

} // anonymous namespace

TEST(Texture_graph_expressions, group_parameter_reference_follows_edits_and_reloads)
{
    Test_group group;
    group.sources.push_back(std::make_unique<Texture_group_parameter_source>("scaleX"));
    group.sources.back()->set_number(0.2f);

    // An inner node read before the group takes the subgraph: the reference waits, the value stays.
    Test_inner inner;
    ASSERT_TRUE(inner.set_expression(inner_scale_y.get(), "2 * {../scaleX}"));
    EXPECT_FALSE(inner.get_expression_error(inner_scale_y.get()).empty());
    EXPECT_EQ(inner.scale_y, 0.84f);

    inner.group = &group;
    inner.resolve_expressions();
    EXPECT_TRUE(inner.get_expression_error(inner_scale_y.get()).empty());
    EXPECT_FLOAT_EQ(inner.scale_y, 0.4f);

    // An edit of the group parameter re-evaluates the inner value; an unchanged value does nothing.
    const int dirty_before = inner.dirty_count;
    group.sources.back()->set_number(0.3f);
    EXPECT_FLOAT_EQ(inner.scale_y, 0.6f);
    EXPECT_EQ(inner.dirty_count, dirty_before + 1);
    group.sources.back()->set_number(0.3f);
    EXPECT_EQ(inner.dirty_count, dirty_before + 1);

    // A reload rebuilds the sources: the reference is unresolved, nothing dangles, and it resolves again.
    group.sources.clear();
    EXPECT_FALSE(inner.get_expression_error(inner_scale_y.get()).empty());
    EXPECT_FLOAT_EQ(inner.scale_y, 0.6f);
    group.sources.push_back(std::make_unique<Texture_group_parameter_source>("scaleX"));
    group.sources.back()->set_number(0.5f);
    inner.resolve_expressions();
    EXPECT_FLOAT_EQ(inner.scale_y, 1.0f);

    // The expression text is what serialization and undo carry.
    EXPECT_EQ(inner.get_expression(inner_scale_y.get()).value(), "2 * {../scaleX}");
}

TEST(Texture_graph_expressions, group_parameter_number)
{
    float number = -1.0f;
    EXPECT_TRUE(editor::texture_group_parameter_number(json(0.25), number));
    EXPECT_EQ(number, 0.25f);
    EXPECT_TRUE(editor::texture_group_parameter_number(json(3), number));
    EXPECT_EQ(number, 3.0f);
    EXPECT_TRUE(editor::texture_group_parameter_number(json(true), number));
    EXPECT_EQ(number, 1.0f);
    EXPECT_FALSE(editor::texture_group_parameter_number(json::array({1.0, 0.0, 0.0, 1.0}), number));
    EXPECT_FALSE(editor::texture_group_parameter_number(json("text"), number));
}

TEST(Texture_graph_expressions, ungroup_replaces_group_references_by_values)
{
    const json values = json{{"scaleX", 0.2}, {"flag", true}, {"tint", json::array({1.0, 0.0, 0.0, 1.0})}};
    std::string text;
    ASSERT_TRUE(editor::replace_enclosing_group_references("2 * {../scaleX}", values, text));
    EXPECT_EQ(text, "2 * (0.2)");
    ASSERT_TRUE(editor::replace_enclosing_group_references("{ .. / flag } + {seed} + {other/x}", values, text));
    EXPECT_EQ(text, "(1) + {seed} + {other/x}");
    EXPECT_FALSE(editor::replace_enclosing_group_references("{../missing}", values, text));
    EXPECT_FALSE(editor::replace_enclosing_group_references("{../tint}", values, text));

    json parameters = json{
        {"scale_y", 0.4},
        {"expressions", {{"scale_y", "2 * {../scaleX}"}, {"angle", "{../tint} * 90"}, {"seed", "{seed} + 1"}}}
    };
    editor::bake_enclosing_group_references(parameters, values);
    EXPECT_EQ(parameters["expressions"]["scale_y"], "2 * (0.2)");
    EXPECT_FALSE(parameters["expressions"].contains("angle")); // no number to put in: the value stays
    EXPECT_EQ(parameters["expressions"]["seed"], "{seed} + 1");
    EXPECT_EQ(parameters["scale_y"], 0.4);

    json only_group = json{{"expressions", {{"scale_y", "{../missing}"}}}};
    editor::bake_enclosing_group_references(only_group, values);
    EXPECT_FALSE(only_group.contains("expressions"));
}
