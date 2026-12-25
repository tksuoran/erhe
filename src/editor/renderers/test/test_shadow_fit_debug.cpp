#include "scene/shadow_fit_debug.hpp"

#include "erhe_scene/light_frustum_fit.hpp"
#include "erhe_scene_renderer/light_buffer.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <limits>
#include <string>

namespace {

auto read_float(const nlohmann::json& value) -> float
{
    return std::strtof(value.get<std::string>().c_str(), nullptr);
}

} // anonymous namespace

TEST(Shadow_fit_debug, floats_are_hex_text_that_round_trips)
{
    const float third    = 1.0f / 3.0f;
    const float smallest = std::numeric_limits<float>::denorm_min();
    const float largest  = -std::numeric_limits<float>::max();

    erhe::scene_renderer::Light_projections light_projections{};
    light_projections.light_projection_transforms.resize(1);
    light_projections.fit_debug_data.resize(1);
    light_projections.fit_debug_data[0].receiver_hull_points.push_back(glm::vec3{third, smallest, largest});

    const nlohmann::json dump  = editor::dump_shadow_fit_debug(light_projections);
    const nlohmann::json point = dump.at("lights").at(0).at("receiver_hull_points").at(0);
    EXPECT_EQ(point.at(0).get<std::string>().rfind("0x", 0), 0u) << point.dump();
    EXPECT_EQ(read_float(point.at(0)), third);
    EXPECT_EQ(read_float(point.at(1)), smallest);
    EXPECT_EQ(read_float(point.at(2)), largest);
    EXPECT_EQ(read_float(dump.at("shadow_range")), 0.0f);
}
