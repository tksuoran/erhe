// Parameter expressions (doc/editor/texture_graph.md "Parameter expressions"): a group's exposed parameter as
// the source of an inner node's reference {../<name>}, its lifetime across a reload, and the Ungroup rewrite.

#include "texture_graph/texture_graph_expressions.hpp"

#include "erhe_property/dependency_object.hpp"
#include "erhe_property/dependency_property.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <array>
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

auto seeded_type() -> Owner_type { static const Owner_type id = erhe::property::allocate_owner_type(erhe::property::root_owner_type, "test_seeded"); return id; }

constexpr std::size_t seeded_parameter_count = 10;

enum class Bridge_dirty : int
{
    by_property_write, // Texture_descriptor_node's bridges: a changed value only, the property system notifies its readers
    funnel_always      // the bridge before: every write ran Graph_editor_node::mark_dirty(), re-evaluating every reader of the node
};

// A seeded descriptor node: bridged parameters and seed, counting each bridge write (one per evaluation).
class Test_seeded : public Dependency_object
{
public:
    auto get_property_owner_type() const -> Owner_type override { return seeded_type(); }
    void funnel() const
    {
        if (has_dependents()) {
            invalidate_dependents();
        }
    }
    // False when the write changes nothing and marks nothing.
    [[nodiscard]] auto store(float& storage, const float value) const -> bool
    {
        if ((how == Bridge_dirty::by_property_write) && (storage == value)) {
            return false;
        }
        storage = value;
        if (how == Bridge_dirty::funnel_always) {
            funnel();
        }
        return true;
    }
    Bridge_dirty                                  how{Bridge_dirty::by_property_write};
    float                                         seed{0.0f};
    std::array<float, seeded_parameter_count>     values{};
    std::array<int, seeded_parameter_count>       evaluations{};
};

const Property<float> seeded_seed = Property<float>::register_property(
    "seed", seeded_type(),
    erhe::property::Property_metadata{
        .bridge = erhe::property::Property_bridge{
            .get = [](const Dependency_object& o) -> erhe::property::Property_value { return static_cast<const Test_seeded&>(o).seed; },
            .set = [](Dependency_object& o, const erhe::property::Property_value& v) {
                Test_seeded& node = static_cast<Test_seeded&>(o);
                static_cast<void>(node.store(node.seed, std::get<float>(v)));
            }
        }
    }
);

auto register_seeded_parameter(const std::size_t index) -> Property<float>
{
    static const char* const c_names[seeded_parameter_count] = {"p0", "p1", "p2", "p3", "p4", "p5", "p6", "p7", "p8", "p9"};
    return Property<float>::register_property(
        c_names[index], seeded_type(),
        erhe::property::Property_metadata{
            .bridge = erhe::property::Property_bridge{
                .get = [index](const Dependency_object& o) -> erhe::property::Property_value { return static_cast<const Test_seeded&>(o).values[index]; },
                .set = [index](Dependency_object& o, const erhe::property::Property_value& v) {
                    Test_seeded& node = static_cast<Test_seeded&>(o);
                    ++node.evaluations[index];
                    static_cast<void>(node.store(node.values[index], std::get<float>(v)));
                }
            }
        }
    );
}

auto seeded_parameters() -> const std::vector<Property<float>>&
{
    static const std::vector<Property<float>> s_parameters = [] {
        std::vector<Property<float>> parameters;
        for (std::size_t i = 0; i < seeded_parameter_count; ++i) {
            parameters.push_back(register_seeded_parameter(i));
        }
        return parameters;
    }();
    return s_parameters;
}

// Installs "{seed} * (i + 1)" on the first count parameters and returns the total evaluations of one seed edit.
auto evaluations_of_one_seed_edit(Test_seeded& node, const std::size_t count, const float seed) -> int
{
    for (std::size_t i = 0; i < count; ++i) {
        EXPECT_TRUE(node.set_expression(seeded_parameters()[i].get(), "{seed} * " + std::to_string(i + 1)));
    }
    node.evaluations.fill(0);
    node.set_value(seeded_seed, seed);
    int total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        EXPECT_FLOAT_EQ(node.values[i], seed * static_cast<float>(i + 1));
        total += node.evaluations[i];
    }
    return total;
}

} // anonymous namespace

TEST(Texture_graph_expressions, seed_edit_evaluates_each_reader_once)
{
    Test_seeded node;
    EXPECT_EQ(evaluations_of_one_seed_edit(node, seeded_parameter_count, 0.25f), static_cast<int>(seeded_parameter_count));
    for (std::size_t i = 0; i < seeded_parameter_count; ++i) {
        EXPECT_EQ(node.evaluations[i], 1) << "p" << i;
    }

    // A storage write outside set_value (a canvas widget) announces itself through the all-properties funnel: once each.
    node.evaluations.fill(0);
    node.seed = 0.5f;
    node.funnel();
    for (std::size_t i = 0; i < seeded_parameter_count; ++i) {
        EXPECT_EQ(node.evaluations[i], 1) << "p" << i;
        EXPECT_FLOAT_EQ(node.values[i], 0.5f * static_cast<float>(i + 1));
    }

    // The count sees the fault: the old bridge re-evaluates every other reader at each write, nested (k = 6: 1956).
    Test_seeded funnel_node;
    funnel_node.how = Bridge_dirty::funnel_always;
    EXPECT_GT(evaluations_of_one_seed_edit(funnel_node, 6, 0.75f), 1000);
}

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
