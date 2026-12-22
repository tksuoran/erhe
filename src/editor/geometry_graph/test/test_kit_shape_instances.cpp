#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/nodes/group_nodes.hpp"
#include "graph_editor/embedded_group.hpp"
#include "level/kit_graph_shape.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shape_fields.hpp"
#include "level/kit_shape_instances.hpp"
#include "level/kit_shape_library.hpp"
#include "level/test/kit_mesh_bits.hpp"

#include "erhe_log/log.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <thread>

namespace {

using namespace editor;
using editor::test::Group_builder;
using editor::test::get_empty_context;
using json = nlohmann::json;
using Bits = std::vector<uint32_t>;

constexpr int c_multiply = 2;

[[nodiscard]] auto get_reference() -> const Kit_shape_definition&
{
    static const Kit_shape_library s_library;
    return *s_library.find("basic.block");
}

[[nodiscard]] auto length_input(const char* const name, const char* const description, const int order) -> json
{
    return json{
        {"name", name}, {"type", "float"}, {"order", order}, {"default", 1.0}, {"description", description}, {"unit", "m"}, {"min", 0.05}, {"max", 64.0},
        {"default_scale", "modules"}, {"derive", {{"min", 0.5}, {"max", 3.0}, {"step", 0.25}}}
    };
}

[[nodiscard]] auto block_fields() -> json
{
    return json{
        {"id", "basic.block"}, {"kit", "basic"}, {"display_name", "Block"},
        {"description", "Box with its origin at the center of its base; tiles on the module grid."},
        {"tags", {"obstacle", "walkable", "tiles", "size:1x1x1"}}, {"material_slots", {"stone"}},
        {"collision", "box"}, {"mirror_planes", {"x", "z"}}, {"seam_sides", {"-x", "+x", "-y", "+y", "-z", "+z"}}
    };
}

// basic.block as a group, which other graphs can use too: it gives its mesh as a geometry.
class Block_builder
{
public:
    explicit Block_builder(const json& fields = block_fields())
    {
        width  = builder.add_node("group_input", length_input("width",  "Size along X", 0));
        height = builder.add_node("group_input", length_input("height", "Size along Y", 1));
        depth  = builder.add_node("group_input", length_input("depth",  "Size along Z", 2));
        seed   = builder.add_node(
            "group_input",
            {{"name", "seed"}, {"type", "int"}, {"order", 3}, {"default", 1}, {"min", 0}, {"max", kit_seed_max},
             {"description", "Random seed; equal seeds give equal meshes and equal derived values"}}
        );
        box    = builder.add_node("box", {{"lo", {0.0f, 0.0f, 0.0f}}});
        std::size_t slot = 1;
        for (const float factor : {-0.5f, 0.5f}) {
            for (const std::size_t axis : {std::size_t{0}, std::size_t{2}}) {
                const std::size_t scaled = builder.add_node("math", {{"operation", c_multiply}, {"b", factor}});
                builder.add_link((axis == 0) ? width : depth, scaled, 0);
                builder.add_link(scaled, box, slot + axis);
            }
            slot += 3;
        }
        builder.add_link(height, box, 5);
        output = builder.add_node("shape_output", fields);
        builder.add_link(box, output, 0);
        const std::size_t mesh = builder.add_node("part_to_geometry");
        builder.add_link(box, mesh, 0);
        builder.add_output("mesh", "geometry", mesh);
    }

    [[nodiscard]] auto refuse(const std::vector<std::shared_ptr<const Embedded_group>>& nested = {}) const -> std::string
    {
        Kit_shape_definition shape;
        return make_kit_shape_definition(get_empty_context(), builder.make("test_block", nested), 1, shape);
    }

    Group_builder builder;
    std::size_t   width {0};
    std::size_t   height{0};
    std::size_t   depth {0};
    std::size_t   seed  {0};
    std::size_t   box   {0};
    std::size_t   output{0};
};

[[nodiscard]] auto make_shape(const Block_builder& block, const std::size_t instance_count) -> Kit_shape_definition
{
    Kit_shape_definition shape;
    EXPECT_EQ(make_kit_shape_definition(get_empty_context(), block.builder.make("test_block"), instance_count, shape), "");
    return shape;
}

[[nodiscard]] auto make_values(const Kit_shape_definition& shape, const float width, const float height, const float depth) -> Kit_parameter_values
{
    Kit_parameter_values values = make_default_values(shape, 1.0f, 3.0f);
    EXPECT_TRUE(values.set_float("width",  width));
    EXPECT_TRUE(values.set_float("height", height));
    EXPECT_TRUE(values.set_float("depth",  depth));
    return values;
}

[[nodiscard]] auto generate(const Kit_parameter_values& values) -> Bits
{
    GEO::Mesh mesh{3, true};
    values.get_shape()->generator(values, mesh);
    return kit_test::get_mesh_bits(mesh);
}

const std::vector<std::array<float, 3>>& get_sizes()
{
    static const std::vector<std::array<float, 3>> s_sizes{
        {1.0f, 1.0f, 1.0f}, {1.37f, 1.0f, 1.0f}, {1.37f, 2.713f, 1.0f}, {1.37f, 2.713f, 0.619f},
        {0.05f, 0.05f, 0.05f}, {64.0f, 0.05f, 0.05f}, {64.0f, 64.0f, 0.05f}, {64.0f, 64.0f, 64.0f}, {0.05f, 64.0f, 64.0f}
    };
    return s_sizes;
}

} // anonymous namespace

TEST(Kit_graph_shape, the_block_group_makes_the_mesh_of_basic_block)
{
    const Kit_shape_definition  shape     = make_shape(Block_builder{}, 1);
    const Kit_shape_definition& reference = get_reference();
    for (const std::array<float, 3>& size : get_sizes()) {
        const Kit_parameter_values values = make_values(shape, size[0], size[1], size[2]);
        Bits expected = generate(make_values(reference, size[0], size[1], size[2]));
        EXPECT_EQ(generate(values), expected);
        EXPECT_TRUE(check_kit_shape(values).is_valid());
        EXPECT_EQ(shape.get_seam_sides(values), reference.get_seam_sides(make_values(reference, size[0], size[1], size[2])));
    }
}

TEST(Kit_graph_shape, the_definition_has_the_fields_and_parameters)
{
    const Kit_shape_definition  shape     = make_shape(Block_builder{}, 1);
    const Kit_shape_definition& reference = get_reference();
    EXPECT_EQ(shape.id,             reference.id);
    EXPECT_EQ(shape.kit,            reference.kit);
    EXPECT_EQ(shape.display_name,   reference.display_name);
    EXPECT_EQ(shape.description,    reference.description);
    EXPECT_EQ(shape.tags,           reference.tags);
    EXPECT_EQ(shape.material_slots, reference.material_slots);
    EXPECT_EQ(shape.collision,      reference.collision);
    EXPECT_EQ(shape.mirror_planes,  reference.mirror_planes);
    EXPECT_EQ(shape.triangle_budget, 12u);
    EXPECT_EQ(shape.randomness,     Kit_randomness::none);
    EXPECT_FALSE(shape.get_collision);     // nothing is linked: the constant
    EXPECT_FALSE(shape.get_ceiling_scale);
    ASSERT_EQ(shape.parameters.size(), 4u); // the library adds shading and detail to the reference
    for (std::size_t i = 0; i < shape.parameters.size(); ++i) {
        const Kit_parameter& a = shape.parameters[i];
        const Kit_parameter& b = reference.parameters[i];
        EXPECT_EQ(a.name,              b.name);
        EXPECT_EQ(a.description,       b.description);
        EXPECT_EQ(a.type,              b.type);
        EXPECT_EQ(a.unit,              b.unit);
        EXPECT_EQ(a.default_scale,     b.default_scale);
        EXPECT_EQ(a.float_default,     b.float_default);
        EXPECT_EQ(a.float_min,         b.float_min);
        EXPECT_EQ(a.float_max,         b.float_max);
        EXPECT_EQ(a.int_default,       b.int_default);
        EXPECT_EQ(a.int_min,           b.int_min);
        EXPECT_EQ(a.int_max,           b.int_max);
        EXPECT_EQ(a.derive,            b.derive);
        EXPECT_EQ(a.derive_float_min,  b.derive_float_min);
        EXPECT_EQ(a.derive_float_max,  b.derive_float_max);
        EXPECT_EQ(a.derive_float_step, b.derive_float_step);
        EXPECT_EQ(a.default_source,    b.default_source);
        EXPECT_EQ(a.text_presence,     b.text_presence);
    }
}

TEST(Kit_graph_shape, every_field_reads_back)
{
    json fields = block_fields();
    fields["normal_style"]      = "smooth";
    fields["hard_edge_angle"]   = 40.0f;
    fields["default_shading"]   = "smooth";
    fields["mesh_kind"]         = "surface";
    fields["origin_rule"]       = "bounds_contain_origin";
    fields["ceiling_scale"]     = 2.0f;
    fields["foliage_radius"]    = 0.5f;
    fields["wind"]              = {{"flexibility", 0.5f}, {"c4_share", 0.25f}, {"level1_flexibility", 0.125f}, {"level1_c4_share", 0.75f}, {"leaf_amplitude", 1.5f}, {"data", "branches"}};
    fields["detail_counts"]     = {{{"parameter", "segments"}, {"dimensions", 2}, {"step", 4}, {"least", 8}}};
    fields["property_mappings"] = {{{"property", "wall.material"}, {"target", "stone"}}};
    Kit_shape_fields read;
    ASSERT_EQ(read_kit_shape_fields(fields, read), "");
    json written = json::object();
    write_kit_shape_fields(read, written);
    EXPECT_EQ(written, fields);
}

TEST(Kit_graph_shape, the_inputs_give_the_callbacks_and_the_parameters_their_kinds)
{
    Block_builder block{[]() { json fields = block_fields(); fields["seam_sides"] = {"-y"}; return fields; }()};
    const std::size_t kind = block.builder.add_node(
        "group_input", {{"name", "body"}, {"type", "int"}, {"order", 4}, {"default", 1}, {"labels", {"hull", "mesh", "none", "box", "wrong"}}, {"derive", {{"by_default", true}}}}
    );
    const std::size_t tall = block.builder.add_node("compare", {{"operation", 2}, {"b", 2.0f}});
    block.builder.add_link(kind,         block.output, 1);
    block.builder.add_link(block.height, block.output, 2);
    block.builder.add_link(block.height, tall,         0);
    block.builder.add_link(tall,         block.output, 3); // -x
    const std::size_t draw = block.builder.add_node("random");
    block.builder.add_link(draw, block.builder.add_node("math"), 0); // of no use to the shape, and still a random shape
    const Kit_shape_definition shape = make_shape(block, 1);
    EXPECT_EQ(shape.randomness, Kit_randomness::seeded);
    const Kit_parameter& parameter = shape.parameters[4];
    EXPECT_EQ(parameter.type,           Kit_parameter_type::enum_value);
    EXPECT_EQ(parameter.enum_values,    (std::vector<std::string>{"hull", "mesh", "none", "box", "wrong"}));
    EXPECT_EQ(parameter.derive,         Kit_derive::derivable);
    EXPECT_EQ(parameter.derive_int_max, 4);
    EXPECT_EQ(parameter.default_source, Kit_value_source::seed);
    Kit_parameter_values values = make_values(shape, 1.0f, 3.0f, 1.0f);
    ASSERT_TRUE(values.set_enum("body", "none"));
    EXPECT_EQ(shape.get_collision(values),     Kit_collision::none);
    EXPECT_EQ(shape.get_ceiling_scale(values), 3.0f);
    EXPECT_EQ(shape.get_seam_sides(values),    (std::vector<Kit_side>{Kit_side::x_neg, Kit_side::y_neg}));
    ASSERT_TRUE(values.set_float("height", 1.0f));
    EXPECT_EQ(shape.get_seam_sides(values),    std::vector<Kit_side>{Kit_side::y_neg});
    ASSERT_TRUE(values.set_enum("body", "wrong"));
    EXPECT_NE(values.validate().find("collision 4 is not one of 0 to 3"), std::string::npos) << values.validate();
    EXPECT_FALSE(check_kit_shape(values).is_valid());
}

TEST(Kit_graph_shape, values_without_a_mesh_give_the_message_and_an_empty_mesh)
{
    const Kit_shape_definition shape  = make_shape(Block_builder{}, 1);
    Kit_parameter_values       values = make_values(shape, 1.0f, 1.0f, 1.0f);
    values.set_value(shape.find_parameter("height").value(), Kit_parameter_value{.float_value = 0.0f});
    EXPECT_NE(shape.check_combination(values).find("basic.block: The box has no thickness along y"), std::string::npos) << shape.check_combination(values);
    GEO::Mesh mesh{3, true};
    const Kit_mesh_report report = check_kit_shape(values, mesh);
    EXPECT_EQ(mesh.facets.nb(), 0u);
    EXPECT_FALSE(report.is_valid());
    EXPECT_EQ(generate(make_values(shape, 1.0f, 2.0f, 1.0f)), generate(make_values(get_reference(), 1.0f, 2.0f, 1.0f))); // and it recovers
}

TEST(Kit_graph_shape, too_many_parts_give_a_message)
{
    Block_builder block;
    const std::size_t repeat = block.builder.add_node("repeat_part");
    const std::size_t count  = block.builder.add_node("group_input", {{"name", "count"}, {"type", "int"}, {"order", 4}, {"default", 1}, {"min", 1}, {"max", 20000}});
    const std::size_t step   = block.builder.add_node("frame", {{"origin", {0.0f, 1.0f, 0.0f}}});
    block.builder.add_link(block.box, repeat, 0);
    block.builder.add_link(count,     repeat, 1);
    block.builder.add_link(step,      repeat, 2);
    block.builder.add_link(repeat, block.output, 0);
    const Kit_shape_definition shape  = make_shape(block, 1);
    Kit_parameter_values       values = make_default_values(shape, 1.0f, 3.0f);
    ASSERT_TRUE(values.set_int("count", static_cast<int>(c_max_kit_part_count)));
    EXPECT_NE(values.validate().find("a mesh takes at most"), std::string::npos) << values.validate();
    EXPECT_FALSE(check_kit_shape(values).is_valid());
}

TEST(Kit_graph_shape, refusals_name_the_cause)
{
    const auto expect = [](const std::string& refusal, const std::string_view cause) {
        EXPECT_NE(refusal.find(cause), std::string::npos) << refusal;
    };
    expect(Block_builder{}.refuse({}).empty() ? "none" : "refused", "none");
    for (const char* const type : {"mesh_boolean", "repair", "material", "brush", "scene_mesh", "transform_from_node", "lattice", "sdf3d_sphere", "output"}) {
        Block_builder block;
        block.builder.add_node(type);
        expect(block.refuse(), std::string{"kit shape 'test_block': the node '"} + type + "' is of type '" + type + "', which a kit shape cannot hold");
    }
    {
        Group_builder inner;
        inner.add_node("mesh_boolean");
        const std::shared_ptr<const Embedded_group> deep = inner.make("test_deep");
        Group_builder middle;
        middle.add_node("test_deep");
        Block_builder block;
        block.builder.add_node("test_middle");
        expect(block.refuse({middle.make("test_middle", {deep})}), "the node 'mesh_boolean' in the group 'test_deep' is of type");
    }
    {
        Block_builder block;
        for (int i = 4; i < 17; ++i) {
            block.builder.add_node("group_input", {{"name", "p" + std::to_string(i)}, {"type", "float"}, {"order", i}, {"min", 0}, {"max", 1}});
        }
        expect(block.refuse(), "kit shape 'basic.block': the group has 17 inputs, over the limit of 16");
    }
    {
        Block_builder block;
        block.builder.add_node("shape_output", block_fields());
        expect(block.refuse(), "more than one 'shape_output' node");
    }
    {
        Group_builder builder;
        builder.add_node("box");
        Kit_shape_definition shape;
        expect(make_kit_shape_definition(get_empty_context(), builder.make("test_none"), 1, shape), "has no 'shape_output' node");
    }
    class Input
    {
    public:
        json        parameters;
        const char* cause;
    };
    for (const Input& input : {
        Input{{{"name", "p"}, {"type", "float"}},                         "the input 'p' has no range"},
        Input{{{"name", "p"}, {"type", "vec3"}},                          "the input 'p' is a vec3"},
        Input{{{"name", "p"}, {"type", "material"}},                      "the input 'p' is a material"},
        Input{{{"name", "p"}, {"type", "int"}, {"min", 2}, {"max", 3}},   "its default values give no shape"},
    }) {
        Block_builder block;
        block.builder.add_node("group_input", input.parameters);
        expect(block.refuse(), input.cause);
    }
    class Field
    {
    public:
        const char* key;
        json        value;
        const char* cause;
    };
    for (const Field& field : {
        Field{"id",                "block",                                                                 "is not '<kit>.<shape>'"},
        Field{"material_slots",    json::array(),                                                           "no material slot"},
        Field{"normal_style",      "faceted",                                                               "the normal style"},
        Field{"collision",         "sphere",                                                                "'collision' must be one of convex_hull"},
        Field{"detail_counts",     {{{"parameter", "width"}}},                                              "the detail count 'width' is no int input"},
        Field{"property_mappings", {{{"property", "wall.material"}, {"target", "wood"}}},                   "maps onto 'wood'"},
    }) {
        json fields = block_fields();
        fields[field.key] = field.value;
        expect(Block_builder{fields}.refuse(), field.cause);
    }
}

TEST(Kit_shape_instances, a_run_serves_every_callback_and_a_change_runs_its_dependents)
{
    Block_builder block;
    block.builder.add_link(block.builder.add_node("box", {{"hi", {0.1f, 0.1f, 0.1f}}}), block.output, 0);
    const std::shared_ptr<const Embedded_group> group = block.builder.make("test_block");
    std::string         refusal;
    Kit_shape_instances instances{get_empty_context(), group, 2, refusal};
    ASSERT_EQ(refusal, "");
    const Kit_shape_definition shape = make_shape(Block_builder{}, 1);
    const std::shared_ptr<const Kit_shape_products> first = instances.evaluate(make_values(shape, 1.0f, 1.0f, 1.0f));
    EXPECT_EQ(instances.get_run_count(), 1u);
    EXPECT_EQ(instances.evaluate(make_values(shape, 1.0f, 1.0f, 1.0f)), first);
    EXPECT_EQ(instances.get_run_count(), 1u);
    const std::shared_ptr<const Kit_shape_products> second = instances.evaluate(make_values(shape, 1.0f, 2.0f, 1.0f));
    EXPECT_EQ(instances.get_run_count(), 2u);
    const Kit_part_list::Joined& old_parts = std::get<Kit_part_list::Joined>(first ->mesh->get_content());
    const Kit_part_list::Joined& new_parts = std::get<Kit_part_list::Joined>(second->mesh->get_content());
    EXPECT_NE(new_parts.first,  old_parts.first);
    EXPECT_EQ(new_parts.second, old_parts.second); // of the box no parameter reaches: it did not run
    EXPECT_TRUE(first->error.empty()); // the holder keeps what the instance dropped
}

TEST(Kit_shape_instances, two_threads_get_the_meshes_of_one_definition)
{
    constexpr std::size_t thread_count    = 2;
    constexpr std::size_t iteration_count = 400;
    // The second has fewer instances than threads: one of them waits.
    for (const std::size_t instance_count : {std::size_t{2}, std::size_t{1}}) {
        const Kit_shape_definition shape = make_shape(Block_builder{}, instance_count);
        std::vector<Bits> expected;
        for (const std::array<float, 3>& size : get_sizes()) {
            expected.push_back(generate(make_values(get_reference(), size[0], size[1], size[2])));
        }
        std::array<std::size_t, thread_count> difference_counts{};
        std::array<std::thread, thread_count> threads;
        for (std::size_t t = 0; t < thread_count; ++t) {
            threads[t] = std::thread{[&, t]() {
                for (std::size_t i = 0; i < iteration_count; ++i) {
                    const std::size_t           index  = (t + (i * (t + 1))) % get_sizes().size();
                    const std::array<float, 3>& size   = get_sizes()[index];
                    const Kit_parameter_values  values = make_values(shape, size[0], size[1], size[2]);
                    const bool is_equal = shape.check_combination(values).empty() && (shape.get_seam_sides(values).size() == 6) && (generate(values) == expected[index]);
                    difference_counts[t] += is_equal ? 0 : 1;
                }
            }};
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
        EXPECT_EQ(difference_counts, (std::array<std::size_t, thread_count>{})) << instance_count;
    }
}

// Logs only: a time is no pass condition.
TEST(Kit_shape_timing, DISABLED_one_changed_parameter)
{
    const Kit_shape_definition shape = make_shape(Block_builder{}, 1);
    const std::shared_ptr<spdlog::logger> log = erhe::log::make_logger("editor.geometry_graph.test");
    for (const Kit_shape_definition* const definition : {&shape, &get_reference()}) {
        constexpr std::size_t step_count = 200;
        std::vector<double> evaluate_times;
        std::vector<double> generate_times;
        for (std::size_t i = 0; i < step_count; ++i) {
            const Kit_parameter_values values = make_values(*definition, 1.0f + (0.001f * static_cast<float>(i)), 1.0f, 1.0f);
            const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
            if (definition->check_combination) {
                EXPECT_EQ(definition->check_combination(values), "");
            }
            const std::chrono::steady_clock::time_point checked = std::chrono::steady_clock::now();
            GEO::Mesh mesh{3, true};
            definition->generator(values, mesh);
            const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now();
            evaluate_times.push_back(std::chrono::duration<double, std::micro>{checked - begin}.count());
            generate_times.push_back(std::chrono::duration<double, std::micro>{end - checked}.count());
        }
        std::ranges::sort(evaluate_times);
        std::ranges::sort(generate_times);
        log->info("{}: run median {:.1f} us, mesh median {:.1f} us", (definition == &shape) ? "graph block" : "basic.block", evaluate_times[step_count / 2], generate_times[step_count / 2]);
    }
}
