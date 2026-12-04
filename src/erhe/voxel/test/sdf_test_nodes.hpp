#pragma once

// erhe::sdf nodes by descriptor name, for the trees over grid leaves (Sdf_grid_function.*, Sdf_grid_glsl.*).

#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::voxel::test {

using Sdf_function_ptr = std::shared_ptr<const erhe::sdf::Sdf_function>;

class Sdf_test_parameter
{
public:
    std::string                    name;
    erhe::sdf::Sdf_parameter_value value;
};

[[nodiscard]] inline auto make_sdf_node(
    const std::string_view                 name,
    const std::vector<Sdf_function_ptr>&   inputs,
    const std::vector<Sdf_test_parameter>& parameters
) -> Sdf_function_ptr
{
    const erhe::sdf::Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(name);
    EXPECT_NE(descriptor, nullptr) << name;
    if (descriptor == nullptr) {
        return {};
    }
    erhe::sdf::Sdf_parameter_values values{*descriptor};
    for (const Sdf_test_parameter& parameter : parameters) {
        values.set_value(parameter.name, parameter.value);
    }
    return descriptor->make(inputs, values);
}

[[nodiscard]] inline auto sdf_float(const float value) -> erhe::sdf::Sdf_parameter_value
{
    return erhe::sdf::Sdf_parameter_value{.float_value = value};
}

[[nodiscard]] inline auto sdf_int(const int value) -> erhe::sdf::Sdf_parameter_value
{
    return erhe::sdf::Sdf_parameter_value{.int_value = value};
}

} // namespace erhe::voxel::test
