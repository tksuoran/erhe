#include "test_temporary_directory.hpp"

#include "erhe_item/item.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_usd/usd.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

[[nodiscard]] auto test_data_path(const char* file_name) -> std::filesystem::path
{
    return std::filesystem::path{ERHE_USD_TEST_DATA_DIR} / file_name;
}

[[nodiscard]] auto temporary_path(const char* file_name) -> std::filesystem::path
{
    const std::filesystem::path directory = erhe_usd_test::process_temporary_directory() / "erhe_usd_lens_cone_tests";
    std::error_code             error_code{};
    std::filesystem::create_directories(directory, error_code);
    return directory / file_name;
}

[[nodiscard]] auto file_holds(const std::filesystem::path& path, const std::string& text) -> bool
{
    std::ifstream stream{path};
    std::string   line;
    while (std::getline(stream, line)) {
        if (line.find(text) != std::string::npos) {
            return true;
        }
    }
    return false;
}

constexpr float c_pi = 3.14159265358979323846f;

[[nodiscard]] auto radians(const float degrees) -> float
{
    return degrees * (c_pi / 180.0f);
}

// What `attribute_samples_lens_cone.usda` keys, per channel: the keys are at
// 0 and 1 second (time codes 0 and 24 at 24 per second). The values come
// from the USD schemas: UsdLux `inputs:colorTemperature` in Kelvin,
// `inputs:shaping:cone:angle` in degrees with `inputs:shaping:cone:softness`
// the fraction the inner angle falls short by, UsdGeomCamera `focalLength` and
// the apertures in the same unit (the field of view is 2 atan(aperture / 2
// focalLength)), `clippingRange` as (near, far), `exposure` as a stop, and
// UsdPreviewSurface `inputs:emissiveColor` and `inputs:ior`.
class Lens_cone_samples : public testing::Test
{
protected:
    void SetUp() override
    {
        source_path = test_data_path("attribute_samples_lens_cone.usda");
        root        = std::make_shared<erhe::scene::Xform>("import_root");
        loaded      = load(source_path, root);
        ASSERT_EQ(loaded.data.animations.size(), 1u);
        ASSERT_TRUE(loaded.data.animations.front());
    }

    [[nodiscard]] static auto load(const std::filesystem::path& path, const std::shared_ptr<erhe::scene::Node>& root_node) -> erhe::usd::Usd_load_result
    {
        const erhe::usd::Usd_load_arguments load_arguments{
            .path          = path,
            .root_node     = root_node,
            .mesh_layer_id = 0
        };
        erhe::usd::Usd_load_result result = erhe::usd::load_usd(load_arguments);
        EXPECT_TRUE(result.error.empty()) << result.error;
        return result;
    }

    // Save what was loaded, then load that file.
    void round_trip()
    {
        const std::filesystem::path path = temporary_path("lens_cone_saved.usda");
        erhe::usd::Usd_save_arguments save_arguments{
            .path      = path,
            .root_node = root
        };
        save_arguments.time_codes_per_second = loaded.data.time_codes.time_codes_per_second;
        save_arguments.animations            = loaded.data.animations;
        const erhe::usd::Usd_save_result save_result = erhe::usd::save_usda(save_arguments);
        EXPECT_TRUE(save_result.error.empty()) << save_result.error;
        saved_path    = path;
        reloaded_root = std::make_shared<erhe::scene::Xform>("reloaded_root");
        reloaded      = load(path, reloaded_root);
        ASSERT_EQ(reloaded.data.animations.size(), 1u);
        ASSERT_TRUE(reloaded.data.animations.front());
    }

    // The keys of the channel of `property` on the item named `target`, in the
    // animation of `result`; null when there is none.
    [[nodiscard]] static auto find_sampler(
        const erhe::usd::Usd_load_result&          result,
        const erhe::property::Dependency_property* property,
        const std::string&                         target
    ) -> const erhe::scene::Animation_sampler*
    {
        const erhe::scene::Animation& animation = *result.data.animations.front();
        for (const erhe::scene::Animation_channel& channel : animation.channels) {
            if ((channel.property == property) && channel.target && (channel.target->get_name() == target)) {
                return &animation.samplers[channel.sampler_index];
            }
        }
        return nullptr;
    }

    // The channel has keys at 0 and 1 second holding `first` and `second`.
    static void expect_keys(
        const erhe::usd::Usd_load_result&          result,
        const erhe::property::Dependency_property* property,
        const std::string&                         target,
        const std::vector<float>&                  first,
        const std::vector<float>&                  second
    )
    {
        const erhe::scene::Animation_sampler* sampler = find_sampler(result, property, target);
        ASSERT_NE(sampler, nullptr) << "no channel on " << target;
        ASSERT_EQ(sampler->timestamps.size(), 2u);
        ASSERT_EQ(sampler->data.size(), first.size() + second.size());
        EXPECT_NEAR(sampler->timestamps[0], 0.0f, 1e-6f);
        EXPECT_NEAR(sampler->timestamps[1], 1.0f, 1e-6f);
        for (std::size_t i = 0; i < first.size(); ++i) {
            EXPECT_NEAR(sampler->data[i], first[i], 1e-4f * std::max(1.0f, std::abs(first[i]))) << "key 0, component " << i;
            EXPECT_NEAR(sampler->data[first.size() + i], second[i], 1e-4f * std::max(1.0f, std::abs(second[i]))) << "key 1, component " << i;
        }
    }

    // One test case per attribute: `check` runs on the imported file and on
    // the file a save of it wrote.
    template <typename Check>
    void check_both_ways(Check&& check)
    {
        check(loaded);
        round_trip();
        check(reloaded);
    }

    std::filesystem::path              source_path;
    std::filesystem::path              saved_path;
    std::shared_ptr<erhe::scene::Node> root;
    std::shared_ptr<erhe::scene::Node> reloaded_root;
    erhe::usd::Usd_load_result         loaded;
    erhe::usd::Usd_load_result         reloaded;
};

TEST_F(Lens_cone_samples, color_temperature_is_kelvin)
{
    check_both_ways([](const erhe::usd::Usd_load_result& result) {
        expect_keys(result, erhe::scene::Light::temperature_property.get_ptr(), "spot", {3000.0f}, {6500.0f});
    });
    EXPECT_TRUE(file_holds(saved_path, "float inputs:colorTemperature.timeSamples = {"));
}

TEST_F(Lens_cone_samples, cone_angle_is_the_outer_angle_in_radians)
{
    check_both_ways([](const erhe::usd::Usd_load_result& result) {
        expect_keys(result, erhe::scene::Light::outer_spot_angle_property.get_ptr(), "spot", {radians(30.0f)}, {radians(60.0f)});
    });
    EXPECT_TRUE(file_holds(saved_path, "float inputs:shaping:cone:angle.timeSamples = {"));
}

TEST_F(Lens_cone_samples, cone_softness_makes_the_inner_angle)
{
    check_both_ways([](const erhe::usd::Usd_load_result& result) {
        // Softness 0 at the first key and 0.5 at the second: inner = outer * (1 - softness).
        expect_keys(result, erhe::scene::Light::inner_spot_angle_property.get_ptr(), "spot", {radians(30.0f)}, {radians(30.0f)});
    });
    EXPECT_TRUE(file_holds(saved_path, "float inputs:shaping:cone:softness.timeSamples = {"));
}

TEST_F(Lens_cone_samples, focal_length_is_the_vertical_and_horizontal_field_of_view)
{
    const auto fov = [](const float aperture, const float focal_length) { return 2.0f * std::atan(0.5f * aperture / focal_length); };
    check_both_ways([&fov](const erhe::usd::Usd_load_result& result) {
        expect_keys(result, erhe::scene::Camera::fov_y_property.get_ptr(), "cam", {fov(15.0f, 50.0f)}, {fov(15.0f, 100.0f)});
        expect_keys(result, erhe::scene::Camera::fov_x_property.get_ptr(), "cam", {fov(20.0f, 50.0f)}, {fov(20.0f, 100.0f)});
    });
    EXPECT_TRUE(file_holds(saved_path, "float horizontalAperture.timeSamples = {"));
    EXPECT_TRUE(file_holds(saved_path, "float verticalAperture.timeSamples = {"));
}

TEST_F(Lens_cone_samples, clipping_range_is_near_and_far)
{
    check_both_ways([](const erhe::usd::Usd_load_result& result) {
        expect_keys(result, erhe::scene::Camera::perspective_z_near_property.get_ptr(), "cam", {0.5f},   {1.0f});
        expect_keys(result, erhe::scene::Camera::perspective_z_far_property.get_ptr(),  "cam", {100.0f}, {200.0f});
    });
    EXPECT_TRUE(file_holds(saved_path, "float2 clippingRange.timeSamples = {"));
}

TEST_F(Lens_cone_samples, camera_exposure_is_a_stop_and_erhe_holds_the_multiplier)
{
    check_both_ways([](const erhe::usd::Usd_load_result& result) {
        expect_keys(result, erhe::scene::Camera::exposure_property.get_ptr(), "cam", {1.0f}, {4.0f});
    });
    EXPECT_TRUE(file_holds(saved_path, "float exposure.timeSamples = {"));
    EXPECT_TRUE(file_holds(saved_path, "24: 2"));
}

TEST_F(Lens_cone_samples, emissive_color_is_a_linear_color)
{
    check_both_ways([](const erhe::usd::Usd_load_result& result) {
        expect_keys(result, erhe::primitive::Material::emissive_property.get_ptr(), "glow", {0.0f, 0.0f, 0.0f}, {1.0f, 0.5f, 0.0f});
    });
    EXPECT_TRUE(file_holds(saved_path, "color3f inputs:emissiveColor.timeSamples = {"));
}

TEST_F(Lens_cone_samples, ior_is_the_index_of_refraction)
{
    check_both_ways([](const erhe::usd::Usd_load_result& result) {
        expect_keys(result, erhe::primitive::Material::ior_property.get_ptr(), "glow", {1.25f}, {1.75f});
    });
    EXPECT_TRUE(file_holds(saved_path, "float inputs:ior.timeSamples = {"));
}

// Each of the channels of a key is one: no channel exists that the file did not sample.
TEST_F(Lens_cone_samples, one_channel_per_sampled_value)
{
    EXPECT_EQ(loaded.data.animations.front()->channels.size(), 10u);
}

// Applying the clip poses the targets with the converted values.
TEST_F(Lens_cone_samples, applying_the_clip_poses_the_converted_values)
{
    loaded.data.animations.front()->apply(1.0f);
    for (const std::shared_ptr<erhe::scene::Camera>& camera : loaded.data.cameras) {
        EXPECT_NEAR(camera->get_exposure(), 4.0f, 1e-4f);
    }
    for (const std::shared_ptr<erhe::scene::Light>& light : loaded.data.lights) {
        if (light && (light->get_name() == "spot")) {
            EXPECT_NEAR(light->get_outer_spot_angle(), radians(60.0f), 1e-5f);
            EXPECT_NEAR(light->get_inner_spot_angle(), radians(30.0f), 1e-5f);
            EXPECT_NEAR(light->get_temperature(),      6500.0f,        1e-2f);
        }
    }
}

// A channel on an erhe property USD has no attribute for is left out of a save, and the save says so.
TEST_F(Lens_cone_samples, a_channel_usd_cannot_carry_is_named_in_the_save_warning)
{
    erhe::scene::Animation& animation = *loaded.data.animations.front();
    ASSERT_FALSE(loaded.data.cameras.empty());
    animation.samplers.emplace_back();
    animation.samplers.back().set({0.0f, 1.0f}, {1.0f, 2.0f});
    animation.channels.push_back(
        erhe::scene::Animation_channel{
            .property      = erhe::scene::Camera::shadow_range_property.get_ptr(),
            .sampler_index = animation.samplers.size() - 1,
            .target        = loaded.data.cameras.front()
        }
    );
    erhe::usd::Usd_save_arguments save_arguments{
        .path      = temporary_path("lens_cone_warning.usda"),
        .root_node = root
    };
    save_arguments.time_codes_per_second = loaded.data.time_codes.time_codes_per_second;
    save_arguments.animations            = loaded.data.animations;
    const erhe::usd::Usd_save_result save_result = erhe::usd::save_usda(save_arguments);
    EXPECT_NE(save_result.warning.find("shadow_range"), std::string::npos) << save_result.warning;
    ASSERT_EQ(save_result.lost_content.size(), 1u);
    EXPECT_NE(save_result.lost_content.front().find("shadow_range"), std::string::npos) << save_result.lost_content.front();
}

// Flags the user sets come back; flags the program sets are neither written nor reported.
TEST_F(Lens_cone_samples, the_locks_of_an_item_come_back)
{
    ASSERT_FALSE(loaded.data.cameras.empty());
    erhe::scene::Camera& camera = *loaded.data.cameras.front();
    camera.set_value(erhe::Item_base::show_in_ui_property, true);
    camera.set_value(erhe::Item_base::exclude_from_prefab_property, true);
    camera.set_value(erhe::scene::Xformable::lock_scale_x_property, false);
    erhe::usd::Usd_save_arguments save_arguments{
        .path      = temporary_path("lens_cone_locks.usda"),
        .root_node = root
    };
    save_arguments.time_codes_per_second = loaded.data.time_codes.time_codes_per_second;
    save_arguments.animations            = loaded.data.animations;
    EXPECT_TRUE(erhe::usd::save_usda(save_arguments).lost_content.empty());

    camera.set_value(erhe::scene::Xformable::lock_rotation_y_property, true);
    camera.set_value(erhe::Item_base::lock_edit_property, true);
    EXPECT_TRUE(erhe::usd::save_usda(save_arguments).lost_content.empty());

    const std::shared_ptr<erhe::scene::Node> locked_root = std::make_shared<erhe::scene::Xform>("locked_root");
    const erhe::usd::Usd_load_result         locked      = erhe::usd::load_usd(
        erhe::usd::Usd_load_arguments{.path = save_arguments.path, .root_node = locked_root, .mesh_layer_id = 0}
    );
    ASSERT_FALSE(locked.data.cameras.empty());
    const erhe::scene::Camera& locked_camera = *locked.data.cameras.front();
    EXPECT_TRUE (locked_camera.is_lock_edit());
    EXPECT_TRUE (locked_camera.get_value(erhe::scene::Xformable::lock_rotation_y_property));
    EXPECT_FALSE(locked_camera.get_value(erhe::scene::Xformable::lock_scale_x_property));
    EXPECT_FALSE(locked_camera.get_value(erhe::Item_base::exclude_from_prefab_property));
}

} // namespace
