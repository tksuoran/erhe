#include "gpu_test_sdf.hpp"

#include "erhe_log/log.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace erhe::graphics::test {

namespace {

using erhe::sdf::Sdf_function;
using erhe::sdf::Sdf_function_descriptor;
using erhe::sdf::Sdf_parameter_override;
using erhe::sdf::Sdf_parameter_values;

using Function_ptr = std::shared_ptr<const Sdf_function>;

constexpr std::size_t c_point_count = 1u << 18u;
constexpr float       c_half_extent = 1.0f;  // the point set fills [-1, 1]^3
constexpr float       c_tolerance   = 1.0e-4f * (2.0f * c_half_extent);

auto get_log() -> spdlog::logger&
{
    static const std::shared_ptr<spdlog::logger> logger = []() {
        std::shared_ptr<spdlog::logger> result = erhe::log::make_logger("erhe.sdf.gpu_test");
        result->set_level(spdlog::level::info);
        return result;
    }();
    return *logger;
}

auto get_descriptor_names() -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        names.push_back(descriptor.name);
    }
    return names;
}

class Test_function
{
public:
    std::string  label;
    Function_ptr function;
};

// The defaults, the parameters of each sample set, then each other enum value and bool value
// over the defaults, with the make_sdf_test_input() children.
auto make_test_functions(const Sdf_function_descriptor& descriptor) -> std::vector<Test_function>
{
    const std::vector<Function_ptr> inputs = erhe::sdf::make_sdf_test_inputs(descriptor, nullptr);
    std::vector<Test_function> functions;
    functions.push_back(Test_function{.label = "defaults", .function = descriptor.make(inputs, Sdf_parameter_values{descriptor})});
    for (std::size_t set_index = 0, set_end = descriptor.sample_sets.size(); set_index < set_end; ++set_index) {
        Sdf_parameter_values values{descriptor};
        for (const Sdf_parameter_override& parameter : descriptor.sample_sets[set_index].parameters) {
            values.set_value(parameter.name, parameter.value);
        }
        functions.push_back(Test_function{
            .label    = "sample set " + std::to_string(set_index),
            .function = descriptor.make(erhe::sdf::make_sdf_test_inputs(descriptor, &descriptor.sample_sets[set_index]), values)
        });
    }
    for (const erhe::sdf::Sdf_parameter_descriptor& parameter : descriptor.parameters) {
        int value_count = 0;
        if (parameter.type == erhe::sdf::Sdf_parameter_type::enum_type) {
            value_count = static_cast<int>(parameter.enum_labels.size());
        } else if (parameter.type == erhe::sdf::Sdf_parameter_type::bool_type) {
            value_count = 2;
        }
        for (int value = 0; value < value_count; ++value) {
            if (value == parameter.default_value.int_value) {
                continue;
            }
            Sdf_parameter_values values{descriptor};
            values.set_value(parameter.name, erhe::sdf::Sdf_parameter_value{.int_value = value});
            functions.push_back(Test_function{.label = parameter.name + " = " + std::to_string(value), .function = descriptor.make(inputs, values)});
        }
    }
    return functions;
}

} // anonymous namespace

class Sdf_glsl
    : public Sdf_gpu_test
    , public ::testing::WithParamInterface<std::string>
{
};

// D10 of doc/plans/geometry_graph/sdf3d.md: the emitted GLSL of each descriptor, run in a
// compute shader over a seeded point set, against the C++ evaluate().
TEST_P(Sdf_glsl, cross_check)
{
    const Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(GetParam());
    ASSERT_NE(descriptor, nullptr);

    // Seeded point set, the same for every descriptor.
    std::vector<glm::vec3> positions(c_point_count);
    {
        std::mt19937                          random{12345u};
        std::uniform_real_distribution<float> coordinate{-c_half_extent, c_half_extent};
        for (glm::vec3& position : positions) {
            position = glm::vec3{coordinate(random), coordinate(random), coordinate(random)};
        }
    }

    const std::vector<Test_function> functions = make_test_functions(*descriptor);
    for (const Test_function& test_function : functions) {
        SCOPED_TRACE(test_function.label);
        expect_sdf_map_matches(
            *test_function.function,
            positions,
            c_tolerance,
            "Sdf_glsl.cross_check " + descriptor->name + " " + test_function.label,
            get_log()
        );
    }
}

INSTANTIATE_TEST_SUITE_P(
    Descriptors,
    Sdf_glsl,
    ::testing::ValuesIn(get_descriptor_names()),
    [](const ::testing::TestParamInfo<std::string>& info) -> std::string {
        return info.param;
    }
);

} // namespace erhe::graphics::test
