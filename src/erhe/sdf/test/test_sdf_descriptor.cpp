#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

using erhe::sdf::Sdf_function;
using erhe::sdf::Sdf_function_descriptor;
using erhe::sdf::Sdf_parameter_override;
using erhe::sdf::Sdf_parameter_values;
using erhe::sdf::Sdf_sample_point;
using erhe::sdf::Sdf_sample_set;
using erhe::sdf::Sdf_scratch;

constexpr float sample_tolerance = 1.0e-5f;

auto get_descriptor_names() -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        names.push_back(descriptor.name);
    }
    return names;
}

// Every descriptor input gets the make_sdf_test_input() child of its index.
auto make_test_inputs(const Sdf_function_descriptor& descriptor) -> std::vector<std::shared_ptr<const Sdf_function>>
{
    std::vector<std::shared_ptr<const Sdf_function>> inputs;
    for (std::size_t i = 0, end = descriptor.inputs.size(); i < end; ++i) {
        inputs.push_back(erhe::sdf::make_sdf_test_input(i, descriptor.inputs[i].dimension));
    }
    return inputs;
}

auto make_parameter_values(const Sdf_function_descriptor& descriptor, const Sdf_sample_set* sample_set) -> Sdf_parameter_values
{
    Sdf_parameter_values values{descriptor};
    if (sample_set != nullptr) {
        for (const Sdf_parameter_override& parameter : sample_set->parameters) {
            values.set_value(parameter.name, parameter.value);
        }
    }
    return values;
}

// The defaults, then the parameters of each sample set.
auto make_test_functions(const Sdf_function_descriptor& descriptor) -> std::vector<std::shared_ptr<const Sdf_function>>
{
    const std::vector<std::shared_ptr<const Sdf_function>> inputs = make_test_inputs(descriptor);
    std::vector<std::shared_ptr<const Sdf_function>> functions;
    functions.push_back(descriptor.make(inputs, make_parameter_values(descriptor, nullptr)));
    for (const Sdf_sample_set& sample_set : descriptor.sample_sets) {
        functions.push_back(descriptor.make(inputs, make_parameter_values(descriptor, &sample_set)));
    }
    return functions;
}

auto random_points(std::mt19937& random, const glm::vec3 min_corner, const glm::vec3 max_corner, const std::size_t count) -> std::vector<glm::vec3>
{
    std::uniform_real_distribution<float> x{min_corner.x, max_corner.x};
    std::uniform_real_distribution<float> y{min_corner.y, max_corner.y};
    std::uniform_real_distribution<float> z{min_corner.z, max_corner.z};
    std::vector<glm::vec3> points(count);
    for (glm::vec3& point : points) {
        point = glm::vec3{x(random), y(random), z(random)};
    }
    return points;
}

auto random_in_ball(std::mt19937& random, const glm::vec3 center, const float radius) -> glm::vec3
{
    std::uniform_real_distribution<float> unit{-1.0f, 1.0f};
    for (;;) {
        const glm::vec3 offset{unit(random), unit(random), unit(random)};
        if (glm::dot(offset, offset) <= 1.0f) {
            return center + (radius * offset);
        }
    }
}

// The region the random point sets cover: the bounds with a margin, or a fixed cube when unbounded.
auto get_sampling_region(const Sdf_function& function) -> erhe::math::Aabb
{
    const erhe::math::Aabb bounds = function.get_bounds();
    if (erhe::sdf::is_unbounded(bounds)) {
        return erhe::math::Aabb{.min = glm::vec3{-2.0f}, .max = glm::vec3{2.0f}};
    }
    const glm::vec3 size   = bounds.max - bounds.min;
    const float     margin = 0.25f + (0.5f * std::max(size.x, std::max(size.y, size.z)));
    return erhe::sdf::bounds_grown(bounds, margin);
}

class Sdf_descriptor : public ::testing::TestWithParam<std::string>
{
protected:
    [[nodiscard]] auto get_descriptor() const -> const Sdf_function_descriptor&
    {
        const Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(GetParam());
        EXPECT_NE(descriptor, nullptr);
        return *descriptor;
    }
};

TEST(Sdf_scratch, reuses_capacity)
{
    Sdf_scratch scratch;
    const float* first_data = nullptr;
    {
        const Sdf_scratch::Float_buffer outer{scratch, 100};
        first_data = outer.get().data();
        const Sdf_scratch::Float_buffer inner{scratch, 50};
        EXPECT_NE(inner.get().data(), first_data);
    }
    {
        const Sdf_scratch::Float_buffer again{scratch, 80};
        EXPECT_EQ(again.get().data(), first_data);
        EXPECT_EQ(again.get().size(), 80u);
        again.get()[79] = 7.0f;
    }
    // Alternating sizes at one depth neither reallocate nor refill.
    const Sdf_scratch::Float_buffer larger{scratch, 100};
    EXPECT_EQ(larger.get().data(), first_data);
    EXPECT_EQ(larger.get().size(), 100u);
    EXPECT_EQ(larger.get()[79], 7.0f);
}

TEST(Sdf_parameter, bool_and_polyline_helpers)
{
    const erhe::sdf::Sdf_parameter_descriptor flag = erhe::sdf::make_bool_parameter("flag", "Flag", 1);
    EXPECT_EQ(flag.type, erhe::sdf::Sdf_parameter_type::bool_type);
    EXPECT_EQ(flag.default_value.int_value, 1);

    const std::vector<glm::vec2> square{{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
    const erhe::sdf::Sdf_parameter_descriptor polyline = erhe::sdf::make_polyline_parameter("points", "Points", square);
    EXPECT_EQ(polyline.type, erhe::sdf::Sdf_parameter_type::polyline_type);
    EXPECT_EQ(polyline.default_value.polyline_value, square);

    const Sdf_function_descriptor descriptor{.name = "test", .parameters = {flag, polyline}};
    Sdf_parameter_values values{descriptor};
    EXPECT_TRUE(values.get_bool("flag"));
    EXPECT_EQ(values.get_polyline("points").size(), square.size());
    values.set_value("points", erhe::sdf::Sdf_parameter_value{.polyline_value = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}}});
    EXPECT_EQ(values.get_polyline("points").size(), 3u);
}

// The editor clamps a loaded value to the range, so a default outside it would not round-trip.
TEST(Sdf_parameter, defaults_inside_range)
{
    using erhe::sdf::Sdf_parameter_type;
    for (const Sdf_function_descriptor& descriptor : erhe::sdf::get_sdf_function_descriptors()) {
        for (const erhe::sdf::Sdf_parameter_descriptor& parameter : descriptor.parameters) {
            const erhe::sdf::Sdf_parameter_value& value = parameter.default_value;
            if (parameter.type == Sdf_parameter_type::float_type) {
                EXPECT_TRUE((value.float_value >= parameter.min_value) && (value.float_value <= parameter.max_value))
                    << descriptor.name << "." << parameter.name;
            } else if (parameter.type == Sdf_parameter_type::vec3_type) {
                for (int i = 0; i < 3; ++i) {
                    EXPECT_TRUE((value.vec3_value[i] >= parameter.min_value) && (value.vec3_value[i] <= parameter.max_value))
                        << descriptor.name << "." << parameter.name << "[" << i << "]";
                }
            } else if (parameter.type == Sdf_parameter_type::int_type) {
                EXPECT_TRUE((value.int_value >= static_cast<int>(parameter.min_value)) && (value.int_value <= static_cast<int>(parameter.max_value)))
                    << descriptor.name << "." << parameter.name;
            }
        }
    }
}

TEST_P(Sdf_descriptor, values)
{
    const Sdf_function_descriptor& descriptor = get_descriptor();
    ASSERT_NE(descriptor.make, nullptr);

    std::size_t sample_count = 0;
    for (const Sdf_sample_set& sample_set : descriptor.sample_sets) {
        sample_count += sample_set.points.size();
    }
    EXPECT_GE(sample_count, 6u) << "a descriptor states at least 6 sample points";

    Sdf_scratch scratch;
    const std::vector<std::shared_ptr<const Sdf_function>> inputs = make_test_inputs(descriptor);
    for (std::size_t set_index = 0, set_end = descriptor.sample_sets.size(); set_index < set_end; ++set_index) {
        const Sdf_sample_set&               sample_set = descriptor.sample_sets[set_index];
        const std::shared_ptr<const Sdf_function> function = descriptor.make(inputs, make_parameter_values(descriptor, &sample_set));
        ASSERT_TRUE(function);
        for (const Sdf_sample_point& point : sample_set.points) {
            const glm::vec2 result = function->evaluate_point(point.position, scratch);
            EXPECT_NEAR(result.x, point.distance, sample_tolerance)
                << "sample set " << set_index << " at (" << point.position.x << ", " << point.position.y << ", " << point.position.z << ")";
            EXPECT_EQ(result.y, point.id)
                << "sample set " << set_index << " at (" << point.position.x << ", " << point.position.y << ", " << point.position.z << ")";
        }
    }

    // A batch equals point by point evaluation, with and without ids.
    std::mt19937 random{1234u};
    for (const std::shared_ptr<const Sdf_function>& function : make_test_functions(descriptor)) {
        ASSERT_TRUE(function);
        const erhe::math::Aabb       region    = get_sampling_region(*function);
        const std::vector<glm::vec3> positions = random_points(random, region.min, region.max, 257);
        std::vector<float> distances        (positions.size());
        std::vector<float> ids              (positions.size());
        std::vector<float> distances_no_ids (positions.size());
        function->evaluate(positions, distances, ids, scratch);
        function->evaluate(positions, distances_no_ids, std::span<float>{}, scratch);
        std::size_t mismatches = 0;
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            const glm::vec2 single = function->evaluate_point(positions[i], scratch);
            if ((std::abs(single.x - distances[i]) > 1.0e-6f) || (single.y != ids[i]) || (distances_no_ids[i] != distances[i])) {
                ++mismatches;
            }
        }
        EXPECT_EQ(mismatches, 0u);
    }
}

TEST_P(Sdf_descriptor, bounds_and_lipschitz)
{
    const Sdf_function_descriptor& descriptor = get_descriptor();
    ASSERT_NE(descriptor.make, nullptr);

    Sdf_scratch  scratch;
    std::mt19937 random{5678u};
    std::size_t  function_index = 0;
    for (const std::shared_ptr<const Sdf_function>& function : make_test_functions(descriptor)) {
        ASSERT_TRUE(function);
        SCOPED_TRACE("parameter set " + std::to_string(function_index++) + " (0 = defaults, then the sample sets)");
        const erhe::math::Aabb region = get_sampling_region(*function);
        const erhe::math::Aabb bounds = function->get_bounds();

        // Negative samples lie in get_bounds(); a profile's bounds are its xy box, z extent [0, 0].
        const bool profile = (function->get_dimension() == 2);
        if (!erhe::sdf::is_unbounded(bounds)) {
            const std::vector<glm::vec3> positions = random_points(random, region.min, region.max, 8192);
            std::vector<float> distances(positions.size());
            function->evaluate(positions, distances, std::span<float>{}, scratch);
            std::size_t outside = 0;
            for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
                if (distances[i] >= 0.0f) {
                    continue;
                }
                glm::vec3 p = positions[i];
                if (profile) {
                    p.z = 0.0f;
                }
                const bool inside =
                    glm::all(glm::greaterThanEqual(p, bounds.min - glm::vec3{sample_tolerance})) &&
                    glm::all(glm::lessThanEqual   (p, bounds.max + glm::vec3{sample_tolerance}));
                if (!inside) {
                    if (outside == 0) {
                        ADD_FAILURE() << "negative sample outside get_bounds() at (" << p.x << ", " << p.y << ", " << p.z << "), distance " << distances[i];
                    }
                    ++outside;
                }
            }
            EXPECT_EQ(outside, 0u);
        }

        // Finite differences stay under get_lipschitz() of the enclosing sphere.
        constexpr std::size_t center_count = 48;
        constexpr std::size_t pair_count   = 24;
        float worst_ratio = 0.0f;
        for (const float radius : {0.02f, 0.1f, 0.4f}) {
            const std::vector<glm::vec3> centers = random_points(random, region.min, region.max, center_count);
            const std::vector<float> radii(center_count, radius);
            std::vector<float>       lipschitz(center_count);
            function->get_lipschitz(centers, radii, lipschitz, scratch);
            std::vector<glm::vec3> pair_points(center_count * pair_count * 2);
            for (std::size_t c = 0; c < center_count; ++c) {
                for (std::size_t k = 0; k < (pair_count * 2); ++k) {
                    pair_points[(c * pair_count * 2) + k] = random_in_ball(random, centers[c], radius);
                }
            }
            std::vector<float> values(pair_points.size());
            function->evaluate(pair_points, values, std::span<float>{}, scratch);
            for (std::size_t c = 0; c < center_count; ++c) {
                for (std::size_t k = 0; k < pair_count; ++k) {
                    const std::size_t i0 = (c * pair_count * 2) + (2 * k);
                    const float       dp = glm::distance(pair_points[i0], pair_points[i0 + 1]);
                    const float       df = std::abs(values[i0] - values[i0 + 1]);
                    if (dp > 1.0e-3f) {
                        worst_ratio = std::max(worst_ratio, (df / dp) / lipschitz[c]);
                    }
                    EXPECT_LE(df, (lipschitz[c] * dp * 1.001f) + sample_tolerance)
                        << "radius " << radius << " center (" << centers[c].x << ", " << centers[c].y << ", " << centers[c].z
                        << "), bound " << lipschitz[c] << ", measured " << (df / dp);
                }
            }
        }
        EXPECT_LE(worst_ratio, 1.001f);

        // An exact function has unit gradient almost everywhere.
        if (function->is_exact()) {
            constexpr float h = 1.0e-3f;
            const std::vector<glm::vec3> positions = random_points(random, region.min, region.max, 512);
            std::size_t non_unit = 0;
            for (const glm::vec3 p : positions) {
                const glm::vec3 gradient{
                    function->evaluate_point(p + glm::vec3{h, 0.0f, 0.0f}, scratch).x - function->evaluate_point(p - glm::vec3{h, 0.0f, 0.0f}, scratch).x,
                    function->evaluate_point(p + glm::vec3{0.0f, h, 0.0f}, scratch).x - function->evaluate_point(p - glm::vec3{0.0f, h, 0.0f}, scratch).x,
                    function->evaluate_point(p + glm::vec3{0.0f, 0.0f, h}, scratch).x - function->evaluate_point(p - glm::vec3{0.0f, 0.0f, h}, scratch).x
                };
                const float length = glm::length(gradient) / (2.0f * h);
                EXPECT_LE(length, 1.01f);
                if (std::abs(length - 1.0f) > 0.01f) {
                    ++non_unit;
                }
            }
            EXPECT_LE(non_unit, positions.size() / 20) << "exact function with non-unit gradient at " << non_unit << " of " << positions.size() << " points";
        }
    }
}

INSTANTIATE_TEST_SUITE_P(
    Table,
    Sdf_descriptor,
    ::testing::ValuesIn(get_descriptor_names()),
    [](const ::testing::TestParamInfo<std::string>& info) -> std::string {
        return info.param;
    }
);

} // anonymous namespace
