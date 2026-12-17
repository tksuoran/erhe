#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"

#include <gtest/gtest.h>

#include <bit>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using erhe::sdf::Sdf_function;
using erhe::sdf::Sdf_glsl_array_parameter;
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

// A polyline consumer: two points per vec4 slot, the point count as an int parameter.
class Test_polyline_function : public Sdf_function
{
public:
    static constexpr std::size_t slot_capacity = 32; // 64 points

    Test_polyline_function(std::vector<glm::vec2> points, Sdf_glsl_array_parameter& out_array)
        : m_points{std::move(points)}, m_out_array{out_array}
    {
    }

    void evaluate(std::span<const glm::vec3>, std::span<float>, std::span<float>, erhe::sdf::Sdf_scratch&) const override {}
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, std::span<float>, erhe::sdf::Sdf_scratch&) const override {}
    auto get_bounds() const -> erhe::math::Aabb override { return erhe::math::Aabb{}; }
    auto is_exact  () const -> bool override { return false; }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        std::vector<glm::vec4> packed((m_points.size() + 1) / 2, glm::vec4{0.0f});
        for (std::size_t i = 0, end = m_points.size(); i < end; ++i) {
            packed[i / 2][static_cast<glm::length_t>(2 * (i % 2))]     = m_points[i].x;
            packed[i / 2][static_cast<glm::length_t>(2 * (i % 2) + 1)] = m_points[i].y;
        }
        const std::string scale = emitter.add_float_parameter(2.0f);
        const std::string count = emitter.add_int_parameter(static_cast<int>(m_points.size()));
        m_out_array = emitter.add_vec4_array_parameter(packed, slot_capacity);
        emitter.set_body(
            "    float d = 1.0e9;\n"
            "    for (int i = 0; i < " + count + "; ++i) {\n"
            "        vec4 pair = " + m_out_array.get_element("i / 2") + ";\n"
            "        vec2 point = ((i % 2) == 0) ? pair.xy : pair.zw;\n"
            "        d = min(d, length(p.xy - point));\n"
            "    }\n"
            "    return vec2(d * " + scale + ", 0.0);\n"
        );
    }

private:
    std::vector<glm::vec2>    m_points;
    Sdf_glsl_array_parameter& m_out_array;
};

// A node without a GLSL form.
class Test_unsupported_function : public Sdf_function
{
public:
    void evaluate(std::span<const glm::vec3>, std::span<float>, std::span<float>, erhe::sdf::Sdf_scratch&) const override {}
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, std::span<float>, erhe::sdf::Sdf_scratch&) const override {}
    auto get_bounds() const -> erhe::math::Aabb override { return erhe::math::Aabb{}; }
    auto is_exact  () const -> bool override { return false; }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        emitter.set_unsupported("no GLSL form");
        emitter.set_body("    return vec2(1.0e10, 0.0);\n");
    }
};

// Attaches buffers; the library text stands for a grid's value type.
class Test_buffer_function : public Sdf_function
{
public:
    Test_buffer_function(
        std::vector<std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data>> data,
        std::string                                                         library_text = {}
    )
        : m_data{std::move(data)}, m_library_text{std::move(library_text)}
    {
    }

    void evaluate(std::span<const glm::vec3>, std::span<float>, std::span<float>, erhe::sdf::Sdf_scratch&) const override {}
    void get_lipschitz(std::span<const glm::vec3>, std::span<const float>, std::span<float>, erhe::sdf::Sdf_scratch&) const override {}
    auto get_bounds() const -> erhe::math::Aabb override { return erhe::math::Aabb{}; }
    auto is_exact  () const -> bool override { return false; }
    void emit_glsl(Sdf_glsl_emitter& emitter) const override
    {
        if (!m_library_text.empty()) {
            emitter.add_library_function("test_buffer_library", m_library_text);
        }
        std::string sum = "0.0";
        for (const std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data>& data : m_data) {
            sum += " + float(uint(" + emitter.add_buffer_data(data) + "))";
        }
        emitter.set_body("    return vec2(" + sum + ", 0.0);\n");
    }

    std::vector<std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data>> m_data;
    std::string                                                         m_library_text;
};

[[nodiscard]] auto make_filled_buffer_data(const std::size_t size, const std::uint32_t value) -> std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data>
{
    return erhe::sdf::make_sdf_glsl_buffer_data(std::vector<std::uint32_t>(size, value));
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
        {make("sdf3d_box", {}, {}), make("sdf3d_twist", {make("sdf3d_sphere", {}, {})}, {{"angle", float_value(30.0f)}})},
        {}
    );
    const Function_ptr after = make(
        "sdf3d_smoothboolean",
        {
            make("sdf3d_box", {}, {{"sx", float_value(0.6f)}, {"r", float_value(0.0f)}}),
            make("sdf3d_twist", {make("sdf3d_sphere", {}, {{"r", float_value(0.2f)}})}, {{"angle", float_value(-90.0f)}})
        },
        {{"k", float_value(0.0f)}}
    );

    const Sdf_glsl_program program_before = emit(*before);
    const Sdf_glsl_program program_after  = emit(*after);
    EXPECT_EQ(program_before.source,      program_after.source);
    EXPECT_EQ(program_before.source_hash, program_after.source_hash);
    EXPECT_NE(program_before.parameter_slots, program_after.parameter_slots);
}

TEST(Sdf_glsl_emit, sdf3d_color_id_is_the_parameter)
{
    const Function_ptr box     = make("sdf3d_box", {}, {});
    const Function_ptr colored = make("sdf3d_color", {box}, {{"id", enum_value(5)}});
    erhe::sdf::Sdf_scratch scratch;
    for (const glm::vec3 p : {glm::vec3{0.0f}, glm::vec3{0.9f, 0.2f, -0.3f}, glm::vec3{0.0f, 1.0f, 0.0f}}) {
        const glm::vec2 child_value   = box->evaluate_point(p, scratch);
        const glm::vec2 colored_value = colored->evaluate_point(p, scratch);
        EXPECT_FLOAT_EQ(colored_value.x, child_value.x);
        EXPECT_FLOAT_EQ(colored_value.y, 5.0f);
    }
    const erhe::math::Aabb child_bounds   = box->get_bounds();
    const erhe::math::Aabb colored_bounds = colored->get_bounds();
    EXPECT_EQ(colored_bounds.min, child_bounds.min);
    EXPECT_EQ(colored_bounds.max, child_bounds.max);
    EXPECT_EQ(colored->is_exact(), box->is_exact());
}

TEST(Sdf_glsl_emit, sdf3d_color_id_edit_keeps_source_and_hash)
{
    const Function_ptr before = make("sdf3d_color", {make("sdf3d_box", {}, {})}, {{"id", enum_value(1)}});
    const Function_ptr after  = make("sdf3d_color", {make("sdf3d_box", {}, {})}, {{"id", enum_value(6)}});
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

TEST(Sdf_glsl_emit, unsupported_reported)
{
    const Sdf_glsl_program supported = emit(*make("sdf3d_sphere", {}, {}));
    EXPECT_TRUE(supported.unsupported.empty());

    const Function_ptr     unsupported = std::make_shared<Test_unsupported_function>();
    const Sdf_glsl_program program     = emit(*make("sdf3d_translate", {unsupported}, {}));
    EXPECT_EQ(program.unsupported, "no GLSL form");
    EXPECT_EQ(count_occurrences(program.source, "vec2 sdf_map(vec3 p)"), 1u);

    // The emitter is reusable: a later supported tree is not marked.
    Sdf_glsl_emitter emitter;
    static_cast<void>(emitter.emit(*unsupported));
    EXPECT_TRUE(emitter.emit(*make("sdf3d_sphere", {}, {})).unsupported.empty());
}

TEST(Sdf_glsl_emit, array_parameter_takes_contiguous_slots)
{
    const std::vector<glm::vec2> triangle{{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}};
    const std::vector<glm::vec2> square  {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}, {0.0f, -1.0f}};

    Sdf_glsl_array_parameter array_a;
    Sdf_glsl_array_parameter array_b;
    const Function_ptr       sphere = make("sdf3d_sphere", {}, {});
    const Function_ptr       a      = make("sdf3d_boolean", {sphere, std::make_shared<Test_polyline_function>(triangle, array_a)}, {});
    const Function_ptr       b      = make("sdf3d_boolean", {sphere, std::make_shared<Test_polyline_function>(square,   array_b)}, {});
    const Sdf_glsl_program   program_a = emit(*a);
    const Sdf_glsl_program   program_b = emit(*b);

    // Slot 0: the sphere radius, the scale and the count; then the 32 array slots.
    EXPECT_EQ(array_a.first_slot, 1u);
    EXPECT_EQ(array_a.capacity, Test_polyline_function::slot_capacity);
    ASSERT_EQ(program_a.parameter_slots.size(), 1u + Test_polyline_function::slot_capacity);
    EXPECT_EQ(program_a.parameter_slots[1], glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));
    EXPECT_EQ(program_a.parameter_slots[2], glm::vec4(0.0f, 1.0f, 0.0f, 0.0f));
    for (std::size_t i = 3; i < program_a.parameter_slots.size(); ++i) {
        EXPECT_EQ(program_a.parameter_slots[i], glm::vec4{0.0f}) << "slot " << i;
    }
    EXPECT_EQ(
        array_a.get_element("i / 2"),
        std::string{erhe::sdf::c_sdf_glsl_parameter_block} + "." + erhe::sdf::c_sdf_glsl_parameter_member + "[1 + (i / 2)]"
    );
    EXPECT_EQ(count_occurrences(program_a.source, array_a.get_element("i / 2")), 1u) << program_a.source;

    // A different point count changes only the slots.
    EXPECT_EQ(program_a.source,      program_b.source);
    EXPECT_EQ(program_a.source_hash, program_b.source_hash);
    EXPECT_NE(program_a.parameter_slots, program_b.parameter_slots);
    EXPECT_EQ(program_b.parameter_slots[3], glm::vec4(0.0f, -1.0f, 0.0f, 0.0f));
}

TEST(Sdf_glsl_emit, every_descriptor_emits_sdf_map)
{
    for (const Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        const std::vector<Function_ptr> inputs = erhe::sdf::make_sdf_test_inputs(descriptor, nullptr);
        const Function_ptr     function = descriptor.make(inputs, Sdf_parameter_values{descriptor});
        const Sdf_glsl_program program  = emit(*function);
        EXPECT_EQ(count_occurrences(program.source, "vec2 sdf_map(vec3 p)"), 1u) << descriptor.name;
        EXPECT_EQ(count_occurrences(program.source, "vec2 sdf_node_"), inputs.size() + 1) << descriptor.name;
        EXPECT_FALSE(program.over_capacity) << descriptor.name;
    }
}

TEST(Sdf_glsl_emit, buffer_shared_data_gives_one_entry)
{
    const std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data> data = erhe::sdf::make_sdf_glsl_buffer_data(std::vector<std::uint32_t>(5, 7u));
    const Function_ptr a = std::make_shared<Test_buffer_function>(std::vector{data});
    const Function_ptr b = std::make_shared<Test_buffer_function>(std::vector{data});
    const Function_ptr unite = make("sdf3d_boolean", {a, b}, {});

    const Sdf_glsl_program program = emit(*unite);
    ASSERT_EQ(program.buffer_entries.size(), 1u);
    EXPECT_EQ(program.buffer_entries[0].word_offset, 0u);
    EXPECT_EQ(program.buffer_word_count, 8u);
    EXPECT_NE(program.buffer_key, 0u);
    EXPECT_FALSE(program.over_buffer_capacity);
    EXPECT_EQ(program.parameter_slots.size(), 1u); // both leaves read the byte offset 0; scalars share a slot

    // A program with no entry has key 0.
    const Sdf_glsl_program plain = emit(*make("sdf3d_sphere", {}, {}));
    EXPECT_TRUE(plain.buffer_entries.empty());
    EXPECT_EQ(plain.buffer_key, 0u);
}

TEST(Sdf_glsl_emit, buffer_two_buffers_have_aligned_offsets)
{
    const std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data> data_a = erhe::sdf::make_sdf_glsl_buffer_data(std::vector<std::uint32_t>(5, 1u));
    const std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data> data_b = erhe::sdf::make_sdf_glsl_buffer_data(std::vector<std::uint32_t>(9, 2u));
    const Function_ptr a = std::make_shared<Test_buffer_function>(std::vector{data_a});
    const Function_ptr b = std::make_shared<Test_buffer_function>(std::vector{data_b});
    const Sdf_glsl_program program = emit(*make("sdf3d_boolean", {a, b}, {}));

    ASSERT_EQ(program.buffer_entries.size(), 2u);
    EXPECT_EQ(program.buffer_entries[0].data, data_a);
    EXPECT_EQ(program.buffer_entries[0].word_offset, 0u);
    EXPECT_EQ(program.buffer_entries[1].data, data_b);
    EXPECT_EQ(program.buffer_entries[1].word_offset, 8u);
    EXPECT_EQ(program.buffer_word_count, 24u);
    // Byte offsets are int parameter slots: 0 and 32.
    ASSERT_EQ(program.parameter_slots.size(), 1u);
    EXPECT_EQ(std::bit_cast<int>(program.parameter_slots[0][0]), 0);
    EXPECT_EQ(std::bit_cast<int>(program.parameter_slots[0][1]), 32);

    // The key depends on the list: order and members.
    const Sdf_glsl_program swapped = emit(*make("sdf3d_boolean", {b, a}, {}));
    const Sdf_glsl_program only_a  = emit(*a);
    EXPECT_NE(program.buffer_key, swapped.buffer_key);
    EXPECT_NE(program.buffer_key, only_a.buffer_key);
}

TEST(Sdf_glsl_emit, buffer_hash_ignores_contents_and_offsets)
{
    const Function_ptr pad_a = std::make_shared<Test_buffer_function>(std::vector{make_filled_buffer_data(3, 1u)});
    const Function_ptr pad_b = std::make_shared<Test_buffer_function>(std::vector{make_filled_buffer_data(20, 9u)});
    const Function_ptr leaf_a = std::make_shared<Test_buffer_function>(std::vector{make_filled_buffer_data(4, 1u)});
    const Function_ptr leaf_b = std::make_shared<Test_buffer_function>(std::vector{make_filled_buffer_data(4, 2u)});

    const Sdf_glsl_program one = emit(*make("sdf3d_boolean", {pad_a, leaf_a}, {}));
    const Sdf_glsl_program two = emit(*make("sdf3d_boolean", {pad_b, leaf_b}, {}));
    EXPECT_EQ(one.source,      two.source);
    EXPECT_EQ(one.source_hash, two.source_hash);
    EXPECT_NE(one.buffer_key, two.buffer_key);
}

TEST(Sdf_glsl_emit, buffer_hash_changes_with_value_type)
{
    const std::shared_ptr<const erhe::sdf::Sdf_glsl_buffer_data> data = erhe::sdf::make_sdf_glsl_buffer_data(std::vector<std::uint32_t>(4, 1u));
    const Sdf_glsl_program float32 = emit(*std::make_shared<Test_buffer_function>(std::vector{data}, "#define ERHE_PNANOVDB_VALUE_TYPE 0"));
    const Sdf_glsl_program float16 = emit(*std::make_shared<Test_buffer_function>(std::vector{data}, "#define ERHE_PNANOVDB_VALUE_TYPE 1"));
    EXPECT_NE(float32.source_hash, float16.source_hash);
}

TEST(Sdf_glsl_emit, buffer_over_capacity_is_reported)
{
    const std::size_t words = (erhe::sdf::sdf_glsl_buffer_capacity_bytes / sizeof(std::uint32_t)) + 1;
    const Function_ptr big = std::make_shared<Test_buffer_function>(std::vector{erhe::sdf::make_sdf_glsl_buffer_data(std::vector<std::uint32_t>(words, 0u))});
    EXPECT_TRUE(emit(*big).over_buffer_capacity);
}

TEST(Sdf_glsl_emit, buffer_reserved_prefixes_not_used_by_descriptors)
{
    // The included files own globals with these prefixes (doc/erhe/sdf.md "GLSL emitter").
    for (const Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        const std::vector<Function_ptr> inputs = erhe::sdf::make_sdf_test_inputs(descriptor, nullptr);
        const Function_ptr     function = descriptor.make(inputs, Sdf_parameter_values{descriptor});
        const Sdf_glsl_program program  = emit(*function);
        for (const std::string_view prefix : {"pnanovdb_", "PNANOVDB_", "NANOVDB_", "erhe_pnanovdb_", "ERHE_PNANOVDB_", "sdf_buffer"}) {
            EXPECT_EQ(program.source.find(prefix), std::string::npos) << descriptor.name << " " << prefix;
        }
    }
}

TEST(Sdf_glsl_emit, options_default_names)
{
    const Function_ptr     sphere    = make("sdf3d_sphere", {}, {});
    const Function_ptr     translate = make("sdf3d_translate", {sphere}, {{"x", float_value(0.5f)}});
    Sdf_glsl_emitter       emitter;
    const Sdf_glsl_program defaulted = emitter.emit(*translate);
    const Sdf_glsl_program explicit_defaults = emitter.emit(*translate, erhe::sdf::Sdf_glsl_emit_options{});
    EXPECT_EQ(defaulted.source, explicit_defaults.source);
    EXPECT_EQ(
        defaulted.source,
        "vec2 sdf_node_0(vec3 p)\n{\n    return vec2(length(p) - sdf_parameters.slots[0].x, 0.0);\n}\n\n"
        "vec2 sdf_node_1(vec3 p)\n{\n    return sdf_node_0(p - sdf_parameters.slots[1].xyz);\n}\n\n"
        "vec2 sdf_map(vec3 p)\n{\n    return sdf_node_1(p);\n}\n"
    );
    EXPECT_EQ(defaulted.function_source, defaulted.source); // no library function
    EXPECT_TRUE(defaulted.library_functions.empty());
}

TEST(Sdf_glsl_emit, options_suffix_and_slot_array)
{
    const Function_ptr box   = make("sdf3d_box", {}, {});
    const Function_ptr unite = make("sdf3d_boolean", {box, make("sdf3d_translate", {make("sdf3d_sphere", {}, {})}, {})}, {});

    const Sdf_glsl_program plain = emit(*unite);
    Sdf_glsl_emitter       emitter;
    const Sdf_glsl_program named = emitter.emit(*unite, erhe::sdf::Sdf_glsl_emit_options{.name_suffix = "_a7", .slot_array = "params.slots_a7"});

    EXPECT_EQ(count_occurrences(named.source, "vec2 sdf_map_a7(vec3 p)"), 1u) << named.source;
    EXPECT_EQ(count_occurrences(named.source, "sdf_map("), 0u);
    EXPECT_EQ(count_occurrences(named.source, "vec2 sdf_node_"), 4u);
    EXPECT_EQ(count_occurrences(named.source, "vec2 sdf_node_"), count_occurrences(named.source, "_a7(vec3 p)") - 1u); // and sdf_map_a7
    EXPECT_EQ(count_occurrences(named.source, "sdf_parameters"), 0u);
    EXPECT_EQ(count_occurrences(named.source, "params.slots_a7["), count_occurrences(plain.source, "sdf_parameters.slots["));
    EXPECT_EQ(named.parameter_slots, plain.parameter_slots);

    // The library functions keep their names and text; the source is them, then function_source.
    ASSERT_EQ(named.library_functions.size(), plain.library_functions.size());
    std::string library_text;
    for (std::size_t i = 0, end = named.library_functions.size(); i < end; ++i) {
        EXPECT_EQ(named.library_functions[i].name,   plain.library_functions[i].name);
        EXPECT_EQ(named.library_functions[i].source, plain.library_functions[i].source);
        library_text += named.library_functions[i].source + "\n";
    }
    EXPECT_FALSE(named.library_functions.empty());
    EXPECT_EQ(named.source, library_text + named.function_source);
    EXPECT_EQ(named.function_source.find("float box3d("), std::string::npos);

    // The emitter does not keep the options of an earlier emission.
    EXPECT_EQ(emitter.emit(*unite).source, plain.source);
}

TEST(Sdf_glsl_emit, options_slot_array_reaches_array_parameter)
{
    const std::vector<glm::vec2> triangle{{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}};
    Sdf_glsl_array_parameter     array;
    const Function_ptr           polyline = std::make_shared<Test_polyline_function>(triangle, array);
    Sdf_glsl_emitter             emitter;
    const Sdf_glsl_program       program = emitter.emit(*polyline, erhe::sdf::Sdf_glsl_emit_options{.name_suffix = "", .slot_array = "params.s"});
    EXPECT_EQ(array.get_element("i / 2"), "params.s[1 + (i / 2)]");
    EXPECT_EQ(count_occurrences(program.source, "params.s[1 + (i / 2)]"), 1u) << program.source;
    EXPECT_EQ(count_occurrences(program.source, "sdf_parameters"), 0u);
}

TEST(Sdf_glsl_emit, options_two_functions_in_one_source)
{
    // Two functions with different suffixes define no name twice, apart from the shared library functions.
    const Function_ptr     a = make("sdf3d_boolean", {make("sdf3d_box", {}, {}), make("sdf3d_sphere", {}, {})}, {});
    const Function_ptr     b = make("sdf3d_translate", {make("sdf3d_box", {}, {})}, {});
    Sdf_glsl_emitter       emitter;
    const Sdf_glsl_program program_a = emitter.emit(*a, erhe::sdf::Sdf_glsl_emit_options{.name_suffix = "_0", .slot_array = "slots_0"});
    const Sdf_glsl_program program_b = emitter.emit(*b, erhe::sdf::Sdf_glsl_emit_options{.name_suffix = "_1", .slot_array = "slots_1"});
    const std::string      combined  = program_a.function_source + program_b.function_source;
    for (const std::string_view name : {"vec2 sdf_node_0_0(", "vec2 sdf_node_0_1(", "vec2 sdf_map_0(", "vec2 sdf_map_1("}) {
        EXPECT_EQ(count_occurrences(combined, name), 1u) << name << "\n" << combined;
    }
}
