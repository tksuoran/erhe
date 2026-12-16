// Lights and cameras are animatable: an animated write reaches the light and
// camera snapshots, the authored value returns with clear_applied(), and a
// curve that overshoots a property's range is clamped by its coercion
// (doc/erhe/scene.md "Animation playback").

#include "erhe_scene/animation.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/camera_snapshot.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/light_snapshot.hpp"
#include "erhe_property/dependency_property.hpp"

#include <glm/gtc/constants.hpp>
#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <vector>

namespace {

using erhe::property::Property;

// One float channel on `property` of `target`: value `from` at t=0, `to` at t=1.
void make_channel(
    erhe::scene::Animation&                  animation,
    const std::shared_ptr<erhe::Item_base>&  target,
    const erhe::property::Dependency_property& property,
    const float                              from,
    const float                              to
)
{
    erhe::scene::Animation_sampler sampler{erhe::scene::Animation_interpolation_mode::LINEAR};
    sampler.set(std::vector<float>{0.0f, 1.0f}, std::vector<float>{from, to});
    animation.samplers.push_back(std::move(sampler));

    erhe::scene::Animation_channel channel{};
    channel.property      = &property;
    channel.sampler_index = animation.samplers.size() - 1;
    channel.target        = target;
    animation.channels.push_back(channel);
}

class Light_case
{
public:
    const Property<float>&                              property;
    float                                               authored;
    float                                               from;
    float                                               to;
    std::function<float(const erhe::scene::Light_snapshot&)> read;
};

class Camera_case
{
public:
    const Property<float>&                               property;
    float                                                authored;
    float                                                from;
    float                                                to;
    std::function<float(const erhe::scene::Camera_snapshot&)> read;
};

const std::vector<Light_case>& light_cases()
{
    using erhe::scene::Light;
    using erhe::scene::Light_snapshot;
    static const std::vector<Light_case> cases{
        {Light::range_property,            50.0f, 10.0f, 30.0f, [](const Light_snapshot& s) { return s.get_range(); }},
        {Light::inner_spot_angle_property, 0.5f,  0.2f,  0.6f,  [](const Light_snapshot& s) { return s.get_inner_spot_angle(); }},
        {Light::outer_spot_angle_property, 0.9f,  0.7f,  1.1f,  [](const Light_snapshot& s) { return s.get_outer_spot_angle(); }},
    };
    return cases;
}

const std::vector<Camera_case>& camera_cases()
{
    using erhe::scene::Camera;
    using erhe::scene::Camera_snapshot;
    static const std::vector<Camera_case> cases{
        {Camera::exposure_property,            3.0f,  1.0f,  5.0f,  [](const Camera_snapshot& s) { return s.get_exposure(); }},
        {Camera::shadow_range_property,        40.0f, 10.0f, 30.0f, [](const Camera_snapshot& s) { return s.get_shadow_range(); }},
        {Camera::fov_x_property,               0.8f,  0.4f,  1.2f,  [](const Camera_snapshot& s) { return s.projection().fov_x; }},
        {Camera::fov_y_property,               0.8f,  0.4f,  1.2f,  [](const Camera_snapshot& s) { return s.projection().fov_y; }},
        {Camera::fov_left_property,            -0.5f, -0.8f, -0.4f, [](const Camera_snapshot& s) { return s.projection().fov_left; }},
        {Camera::fov_right_property,           0.5f,  0.4f,  0.8f,  [](const Camera_snapshot& s) { return s.projection().fov_right; }},
        {Camera::fov_up_property,              0.5f,  0.4f,  0.8f,  [](const Camera_snapshot& s) { return s.projection().fov_up; }},
        {Camera::fov_down_property,            -0.5f, -0.8f, -0.4f, [](const Camera_snapshot& s) { return s.projection().fov_down; }},
        {Camera::ortho_left_property,          -1.0f, -3.0f, -1.0f, [](const Camera_snapshot& s) { return s.projection().ortho_left; }},
        {Camera::ortho_width_property,         2.0f,  2.0f,  6.0f,  [](const Camera_snapshot& s) { return s.projection().ortho_width; }},
        {Camera::ortho_bottom_property,        -1.0f, -3.0f, -1.0f, [](const Camera_snapshot& s) { return s.projection().ortho_bottom; }},
        {Camera::ortho_height_property,        2.0f,  2.0f,  6.0f,  [](const Camera_snapshot& s) { return s.projection().ortho_height; }},
        {Camera::frustum_left_property,        -1.0f, -3.0f, -1.0f, [](const Camera_snapshot& s) { return s.projection().frustum_left; }},
        {Camera::frustum_right_property,       1.0f,  1.0f,  3.0f,  [](const Camera_snapshot& s) { return s.projection().frustum_right; }},
        {Camera::frustum_bottom_property,      -1.0f, -3.0f, -1.0f, [](const Camera_snapshot& s) { return s.projection().frustum_bottom; }},
        {Camera::frustum_top_property,         1.0f,  1.0f,  3.0f,  [](const Camera_snapshot& s) { return s.projection().frustum_top; }},
        {Camera::perspective_z_near_property,  0.1f,  0.05f, 0.25f, [](const Camera_snapshot& s) { return s.projection().perspective_z_near; }},
        {Camera::perspective_z_far_property,   100.0f, 50.0f, 150.0f, [](const Camera_snapshot& s) { return s.projection().perspective_z_far; }},
        {Camera::orthographic_z_near_property, -10.0f, -20.0f, -10.0f, [](const Camera_snapshot& s) { return s.projection().orthographic_z_near; }},
        {Camera::orthographic_z_far_property,  10.0f, 10.0f, 30.0f, [](const Camera_snapshot& s) { return s.projection().orthographic_z_far; }},
    };
    return cases;
}

} // anonymous namespace

// Catches: a light property flagged animatable whose animated value the snapshot does not read.
TEST(animation_light_camera, the_light_snapshot_reads_the_animated_value_and_then_the_authored_one)
{
    for (const Light_case& test_case : light_cases()) {
        auto light = std::make_shared<erhe::scene::Light>("light");
        light->set_light_type(erhe::scene::Light_type::spot);
        light->set_value(test_case.property, test_case.authored);
        EXPECT_EQ(erhe::scene::get_animation_refusal(*light, test_case.property.get()), "") << test_case.property.get().get_name();

        erhe::scene::Animation animation{"a"};
        make_channel(animation, light, test_case.property.get(), test_case.from, test_case.to);

        animation.apply(0.5f);
        EXPECT_FLOAT_EQ(test_case.read(erhe::scene::Light_snapshot{*light}), 0.5f * (test_case.from + test_case.to)) << test_case.property.get().get_name();
        animation.clear_applied();
        EXPECT_FLOAT_EQ(test_case.read(erhe::scene::Light_snapshot{*light}), test_case.authored) << test_case.property.get().get_name();
    }
}

// Catches: a channel that does not cover the expression of its property, and an expression a stop does not give back.
TEST(animation_light_camera, a_channel_plays_over_an_expression)
{
    auto light = std::make_shared<erhe::scene::Light>("light");
    ASSERT_TRUE(light->set_expression(erhe::scene::Light::range_property.get(), "20 + 5"));
    EXPECT_FLOAT_EQ(light->get_range(), 25.0f);

    erhe::scene::Animation animation{"a"};
    make_channel(animation, light, erhe::scene::Light::range_property.get(), 10.0f, 30.0f);
    animation.apply(0.25f);
    EXPECT_FLOAT_EQ(light->get_range(), 15.0f);
    EXPECT_FLOAT_EQ(light->get_animation_base_value(erhe::scene::Light::range_property), 25.0f);
    animation.clear_applied();
    EXPECT_FLOAT_EQ(light->get_range(), 25.0f);
    EXPECT_TRUE(light->get_expression(erhe::scene::Light::range_property.get()).has_value());
}

// Catches: a projection member the authored projection reads with the pose, which a save would write.
TEST(animation_light_camera, the_authored_projection_leaves_the_pose_out)
{
    auto camera = std::make_shared<erhe::scene::Camera>("camera");
    for (const Camera_case& test_case : camera_cases()) {
        camera->set_value(test_case.property, test_case.authored);
    }
    const erhe::scene::Projection authored = *camera->projection();
    for (const Camera_case& test_case : camera_cases()) {
        ASSERT_TRUE(camera->set_animated_value(test_case.property, test_case.to + 0.01f));
    }
    EXPECT_NE(camera->projection()->fov_y, authored.fov_y);
    const erhe::scene::Projection read = camera->get_authored_projection();
    for (const auto member : {
        &erhe::scene::Projection::perspective_z_near,  &erhe::scene::Projection::perspective_z_far,
        &erhe::scene::Projection::orthographic_z_near, &erhe::scene::Projection::orthographic_z_far,
        &erhe::scene::Projection::fov_x,               &erhe::scene::Projection::fov_y,
        &erhe::scene::Projection::fov_left,            &erhe::scene::Projection::fov_right,
        &erhe::scene::Projection::fov_up,              &erhe::scene::Projection::fov_down,
        &erhe::scene::Projection::ortho_left,          &erhe::scene::Projection::ortho_width,
        &erhe::scene::Projection::ortho_bottom,        &erhe::scene::Projection::ortho_height,
        &erhe::scene::Projection::frustum_left,        &erhe::scene::Projection::frustum_right,
        &erhe::scene::Projection::frustum_bottom,      &erhe::scene::Projection::frustum_top
    }) {
        EXPECT_EQ(read.*member, authored.*member);
        EXPECT_NE(camera->projection()->*member, authored.*member);
    }
}

// Catches: the temperature channel not reaching the effective color; its registration had no explicit flags.
TEST(animation_light_camera, an_animated_temperature_reaches_the_effective_color)
{
    auto light = std::make_shared<erhe::scene::Light>("light");
    EXPECT_EQ(erhe::scene::get_animation_refusal(*light, erhe::scene::Light::temperature_property.get()), "");

    erhe::scene::Animation animation{"a"};
    make_channel(animation, light, erhe::scene::Light::temperature_property.get(), 0.0f, 6500.0f);
    const glm::vec3 authored = erhe::scene::Light_snapshot{*light}.get_effective_color();

    animation.apply(1.0f);
    const glm::vec3 animated = erhe::scene::Light_snapshot{*light}.get_effective_color();
    EXPECT_NE(animated, authored);
    EXPECT_EQ(animated, erhe::scene::Light::blackbody_color(6500.0f));

    animation.clear_applied();
    EXPECT_EQ(erhe::scene::Light_snapshot{*light}.get_effective_color(), authored);
}

// Catches: a camera property flagged animatable whose animated value the snapshot does not read.
TEST(animation_light_camera, the_camera_snapshot_reads_the_animated_value_and_then_the_authored_one)
{
    for (const Camera_case& test_case : camera_cases()) {
        auto camera = std::make_shared<erhe::scene::Camera>("camera");
        camera->set_value(test_case.property, test_case.authored);
        EXPECT_EQ(erhe::scene::get_animation_refusal(*camera, test_case.property.get()), "") << test_case.property.get().get_name();

        erhe::scene::Animation animation{"a"};
        make_channel(animation, camera, test_case.property.get(), test_case.from, test_case.to);

        animation.apply(0.5f);
        EXPECT_FLOAT_EQ(test_case.read(erhe::scene::Camera_snapshot{*camera}), 0.5f * (test_case.from + test_case.to)) << test_case.property.get().get_name();
        animation.clear_applied();
        EXPECT_FLOAT_EQ(test_case.read(erhe::scene::Camera_snapshot{*camera}), test_case.authored) << test_case.property.get().get_name();
    }
}

// Catches: a flag on a property whose write rebuilds or changes the variant (A10).
TEST(animation_light_camera, the_other_light_and_camera_properties_are_refused)
{
    const erhe::scene::Light  light{"l"};
    const erhe::scene::Camera camera{"c"};
    for (const erhe::property::Dependency_property* property : {
        erhe::scene::Light::light_type_property.get_ptr(), erhe::scene::Light::cast_shadow_property.get_ptr(),
        erhe::scene::Light::flux_property.get_ptr(), erhe::scene::Light::blackbody_property.get_ptr()
    }) {
        EXPECT_NE(erhe::scene::get_animation_refusal(light, *property), "") << property->get_name();
    }
    for (const erhe::property::Dependency_property* property : {
        erhe::scene::Camera::projection_type_property.get_ptr(), erhe::scene::Camera::infinite_z_far_property.get_ptr()
    }) {
        EXPECT_NE(erhe::scene::get_animation_refusal(camera, *property), "") << property->get_name();
    }
}

// Catches: a curve that overshoots a range reaching the projection or the cone as it is.
TEST(animation_light_camera, an_overshooting_curve_is_clamped_at_the_property)
{
    constexpr float c_pi      = glm::pi<float>();
    constexpr float c_half_pi = glm::half_pi<float>();
    constexpr float c_margin  = 0.001f;
    auto light = std::make_shared<erhe::scene::Light>("light");
    auto camera = std::make_shared<erhe::scene::Camera>("camera");

    class Clamp_case
    {
    public:
        std::shared_ptr<erhe::Item_base> item;
        const Property<float>&           property;
        float                            low_in;
        float                            low_out;
        float                            high_in;
        float                            high_out;
    };
    const std::vector<Clamp_case> cases{
        {light,  erhe::scene::Light::range_property,             -5.0f, 0.0f,          1.0e6f, 1.0e6f},
        {light,  erhe::scene::Light::inner_spot_angle_property,  -1.0f, 0.0f,          4.0f,   c_pi},
        {light,  erhe::scene::Light::outer_spot_angle_property,  -1.0f, 0.0f,          4.0f,   c_pi},
        {camera, erhe::scene::Camera::fov_x_property,            -1.0f, c_margin,      4.0f,   c_pi - c_margin},
        {camera, erhe::scene::Camera::fov_y_property,            0.0f,  c_margin,      c_pi,   c_pi - c_margin},
        {camera, erhe::scene::Camera::fov_left_property,         -4.0f, -c_half_pi + c_margin, 4.0f, c_half_pi - c_margin},
        {camera, erhe::scene::Camera::fov_right_property,        -4.0f, -c_half_pi + c_margin, 4.0f, c_half_pi - c_margin},
        {camera, erhe::scene::Camera::fov_up_property,           -4.0f, -c_half_pi + c_margin, 4.0f, c_half_pi - c_margin},
        {camera, erhe::scene::Camera::fov_down_property,         -4.0f, -c_half_pi + c_margin, 4.0f, c_half_pi - c_margin},
        {camera, erhe::scene::Camera::ortho_width_property,      -1.0f, 1.0e-4f,       5000.0f, 5000.0f},
        {camera, erhe::scene::Camera::ortho_height_property,     0.0f,  1.0e-4f,       5000.0f, 5000.0f},
        {camera, erhe::scene::Camera::perspective_z_near_property, -1.0f, 1.0e-5f,     5.0f,   5.0f},
        {camera, erhe::scene::Camera::exposure_property,         -2.0f, 0.0f,          1.0e6f, 1.0e6f},
        {camera, erhe::scene::Camera::shadow_range_property,     -2.0f, 1.0e-3f,       1.0e5f, 1.0e5f},
    };
    for (const Clamp_case& test_case : cases) {
        erhe::scene::Animation animation{"a"};
        make_channel(animation, test_case.item, test_case.property.get(), test_case.low_in, test_case.high_in);
        animation.apply(0.0f);
        EXPECT_FLOAT_EQ(std::get<float>(test_case.item->get_value(test_case.property.get())), test_case.low_out) << test_case.property.get().get_name();
        animation.apply(1.0f);
        EXPECT_FLOAT_EQ(std::get<float>(test_case.item->get_value(test_case.property.get())), test_case.high_out) << test_case.property.get().get_name();
        animation.clear_applied();
    }
}

// Catches: a coercion that changes a value the UI or a file holds today.
TEST(animation_light_camera, the_values_the_defaults_and_the_ui_hold_do_not_change)
{
    erhe::scene::Camera camera{"c"};
    for (const float fov : {0.01f, 0.5f, glm::half_pi<float>(), 3.0f}) {
        camera.set_fov_y(fov);
        EXPECT_FLOAT_EQ(camera.get_value(erhe::scene::Camera::fov_y_property), fov);
    }
    camera.set_ortho_left(-5.0f);
    camera.set_frustum_left(-5.0f);
    camera.set_orthographic_z_near(-256.0f);
    camera.set_shadow_range(1.0f);
    camera.set_exposure(800000.0f);
    EXPECT_FLOAT_EQ(camera.get_value(erhe::scene::Camera::ortho_left_property), -5.0f);
    EXPECT_FLOAT_EQ(camera.get_value(erhe::scene::Camera::frustum_left_property), -5.0f);
    EXPECT_FLOAT_EQ(camera.get_value(erhe::scene::Camera::orthographic_z_near_property), -256.0f);
    EXPECT_FLOAT_EQ(camera.get_value(erhe::scene::Camera::shadow_range_property), 1.0f);
    EXPECT_FLOAT_EQ(camera.get_value(erhe::scene::Camera::exposure_property), 800000.0f);

    erhe::scene::Light light{"l"};
    light.set_range(0.0f);
    light.set_outer_spot_angle(glm::pi<float>());
    light.set_inner_spot_angle(0.0f);
    EXPECT_FLOAT_EQ(light.get_range(), 0.0f);
    EXPECT_FLOAT_EQ(light.get_outer_spot_angle(), glm::pi<float>());
    EXPECT_FLOAT_EQ(light.get_inner_spot_angle(), 0.0f);
}

// Catches: a copied light that keeps the pose, in its properties or in the values the renderer reads.
TEST(animation_light_camera, a_copied_light_holds_the_authored_value)
{
    for (const Light_case& test_case : light_cases()) {
        auto light = std::make_shared<erhe::scene::Light>("light");
        light->set_light_type(erhe::scene::Light_type::spot);
        light->set_value(test_case.property, test_case.authored);
        ASSERT_TRUE(light->set_animated_value(test_case.property, test_case.to + 0.01f));

        const auto copy = std::dynamic_pointer_cast<erhe::scene::Light>(light->clone());
        ASSERT_TRUE(copy);
        EXPECT_FALSE(copy->has_animated_value(test_case.property.get())) << test_case.property.get().get_name();
        EXPECT_EQ(copy->get_value(test_case.property), test_case.authored) << test_case.property.get().get_name();
        EXPECT_EQ(test_case.read(erhe::scene::Light_snapshot{*copy}), test_case.authored) << test_case.property.get().get_name();
        EXPECT_EQ(light->get_value(test_case.property), test_case.to + 0.01f) << test_case.property.get().get_name();
    }
}

// Catches: a copied camera that keeps the pose, in its properties or in the projection mirror.
TEST(animation_light_camera, a_copied_camera_holds_the_authored_value)
{
    for (const Camera_case& test_case : camera_cases()) {
        auto camera = std::make_shared<erhe::scene::Camera>("camera");
        camera->set_value(test_case.property, test_case.authored);
        ASSERT_TRUE(camera->set_animated_value(test_case.property, test_case.to + 0.01f));

        const auto copy = std::dynamic_pointer_cast<erhe::scene::Camera>(camera->clone());
        ASSERT_TRUE(copy);
        EXPECT_FALSE(copy->has_animated_value(test_case.property.get())) << test_case.property.get().get_name();
        EXPECT_EQ(copy->get_value(test_case.property), test_case.authored) << test_case.property.get().get_name();
        EXPECT_EQ(test_case.read(erhe::scene::Camera_snapshot{*copy}), test_case.authored) << test_case.property.get().get_name();
        EXPECT_EQ(camera->get_value(test_case.property), test_case.to + 0.01f) << test_case.property.get().get_name();
    }
}
