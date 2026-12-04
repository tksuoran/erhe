#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using erhe::sdf::Sdf_function;
using erhe::sdf::Sdf_function_descriptor;
using erhe::sdf::Sdf_glsl_emitter;
using erhe::sdf::Sdf_glsl_program;
using erhe::sdf::Sdf_parameter_value;
using erhe::sdf::Sdf_parameter_values;

using Function_ptr = std::shared_ptr<const Sdf_function>;

auto get_descriptor(const std::string_view name) -> const Sdf_function_descriptor&
{
    const Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(name);
    EXPECT_NE(descriptor, nullptr) << name;
    return *descriptor;
}

class Parameter
{
public:
    std::string_view    name;
    Sdf_parameter_value value;
};

auto make(const std::string_view name, const std::vector<Function_ptr>& inputs, const std::vector<Parameter>& parameters) -> Function_ptr
{
    const Sdf_function_descriptor& descriptor = get_descriptor(name);
    Sdf_parameter_values values{descriptor};
    for (const Parameter& parameter : parameters) {
        values.set_value(parameter.name, parameter.value);
    }
    return descriptor.make(inputs, values);
}

auto count_occurrences(const std::string& text, const std::string_view pattern) -> std::size_t
{
    std::size_t count    = 0;
    std::size_t position = text.find(pattern);
    while (position != std::string::npos) {
        ++count;
        position = text.find(pattern, position + pattern.size());
    }
    return count;
}

auto emit(const Sdf_function& function) -> Sdf_glsl_program
{
    Sdf_glsl_emitter emitter;
    return emitter.emit(function);
}

auto float_value(const float value) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.float_value = value};
}

auto enum_value(const int index) -> Sdf_parameter_value
{
    return Sdf_parameter_value{.int_value = index};
}

} // anonymous namespace

TEST(Sdf_glsl_emit, shared_subtree_emitted_once)
{
    const Function_ptr sphere    = make("sdf3d_sphere", {}, {});
    const Function_ptr translate = make("sdf3d_translate", {sphere}, {{"x", float_value(0.5f)}});
    const Function_ptr unite     = make("sdf3d_boolean", {sphere, translate}, {});

    const Sdf_glsl_program program = emit(*unite);
    EXPECT_EQ(count_occurrences(program.source, "vec2 sdf_node_"), 3u) << program.source; // sphere, translate, boolean
    EXPECT_EQ(count_occurrences(program.source, "vec2 sdf_map(vec3 p)"), 1u);
    EXPECT_EQ(program.parameter_slots.size(), 2u); // sphere radius once, the translation
    EXPECT_FALSE(program.over_capacity);
}

TEST(Sdf_glsl_emit, library_function_emitted_once)
{
    const Function_ptr box_a = make("sdf3d_box", {}, {});
    const Function_ptr box_b = make("sdf3d_box", {}, {{"sx", float_value(0.1f)}});
    const Function_ptr unite = make("sdf3d_boolean", {box_a, make("sdf3d_translate", {box_b}, {})}, {});

    const Sdf_glsl_program program = emit(*unite);
    EXPECT_EQ(count_occurrences(program.source, "float box3d("), 1u) << program.source;
    EXPECT_EQ(count_occurrences(program.source, "vec2 sdf3dc_union("), 1u);
    EXPECT_EQ(count_occurrences(program.source, "vec2 sdf_node_"), 4u);
}

TEST(Sdf_glsl_emit, parameter_edit_keeps_source_and_hash)
{
    const Function_ptr before = make(
        "sdf3d_smoothboolean",
        {make("sdf3d_box", {}, {}), make("twist", {make("sdf3d_sphere", {}, {})}, {{"angle", float_value(30.0f)}})},
        {}
    );
    const Function_ptr after = make(
        "sdf3d_smoothboolean",
        {
            make("sdf3d_box", {}, {{"sx", float_value(0.6f)}, {"r", float_value(0.0f)}}),
            make("twist", {make("sdf3d_sphere", {}, {{"r", float_value(0.2f)}})}, {{"angle", float_value(-90.0f)}})
        },
        {{"k", float_value(0.0f)}}
    );

    const Sdf_glsl_program program_before = emit(*before);
    const Sdf_glsl_program program_after  = emit(*after);
    EXPECT_EQ(program_before.source,      program_after.source);
    EXPECT_EQ(program_before.source_hash, program_after.source_hash);
    EXPECT_NE(program_before.parameter_slots, program_after.parameter_slots);
}

TEST(Sdf_glsl_emit, enum_and_topology_edit_change_hash)
{
    const Function_ptr box    = make("sdf3d_box", {}, {});
    const Function_ptr sphere = make("sdf3d_sphere", {}, {});

    const Sdf_glsl_program unite     = emit(*make("sdf3d_boolean", {box, sphere}, {}));
    const Sdf_glsl_program subtract  = emit(*make("sdf3d_boolean", {box, sphere}, {{"op", enum_value(1)}}));
    const Sdf_glsl_program swapped   = emit(*make("sdf3d_boolean", {sphere, box}, {}));
    const Sdf_glsl_program torus_x   = emit(*make("sdf3d_torus", {}, {{"axis", enum_value(0)}}));
    const Sdf_glsl_program torus_y   = emit(*make("sdf3d_torus", {}, {{"axis", enum_value(1)}}));
    const Sdf_glsl_program translate = emit(*make("sdf3d_translate", {sphere}, {}));
    const Sdf_glsl_program scale     = emit(*make("sdf3d_scale", {sphere}, {}));

    EXPECT_NE(unite.source_hash,     subtract.source_hash);
    EXPECT_NE(unite.source_hash,     swapped.source_hash);
    EXPECT_NE(torus_x.source_hash,   torus_y.source_hash);
    EXPECT_NE(translate.source_hash, scale.source_hash);
    EXPECT_EQ(unite.source_hash,     erhe::sdf::sdf_glsl_hash(unite.source));
}

TEST(Sdf_glsl_emit, over_capacity_reported)
{
    // Each translate takes one vec3 slot, the sphere radius one scalar slot.
    Function_ptr fits = make("sdf3d_sphere", {}, {});
    for (std::size_t i = 1; i < erhe::sdf::sdf_glsl_parameter_capacity; ++i) {
        fits = make("sdf3d_translate", {fits}, {});
    }
    const Sdf_glsl_program at_capacity = emit(*fits);
    EXPECT_EQ(at_capacity.parameter_slots.size(), erhe::sdf::sdf_glsl_parameter_capacity);
    EXPECT_FALSE(at_capacity.over_capacity);

    const Sdf_glsl_program over = emit(*make("sdf3d_translate", {fits}, {}));
    EXPECT_EQ(over.parameter_slots.size(), erhe::sdf::sdf_glsl_parameter_capacity + 1);
    EXPECT_TRUE(over.over_capacity);
}

TEST(Sdf_glsl_emit, every_descriptor_emits_sdf_map)
{
    for (const Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        std::vector<Function_ptr> inputs;
        for (std::size_t i = 0, end = descriptor.inputs.size(); i < end; ++i) {
            inputs.push_back(erhe::sdf::make_sdf_test_input(i, descriptor.inputs[i].dimension));
        }
        const Function_ptr     function = descriptor.make(inputs, Sdf_parameter_values{descriptor});
        const Sdf_glsl_program program  = emit(*function);
        EXPECT_EQ(count_occurrences(program.source, "vec2 sdf_map(vec3 p)"), 1u) << descriptor.name;
        EXPECT_EQ(count_occurrences(program.source, "vec2 sdf_node_"), inputs.size() + 1) << descriptor.name;
        EXPECT_FALSE(program.over_capacity) << descriptor.name;
    }
}
