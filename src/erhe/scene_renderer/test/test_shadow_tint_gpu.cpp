// Shadow tint GPU tests (doc/erhe/shadows.md "Transparent shadows").
//
// The station of the shadow sampling tests (shadow_gpu_test_fixture.hpp): a
// floor plane y = 0 under a light straight above, seen top-down by a view
// that clips everything above y = 0.2. Casters with light-transmitting
// materials sit above the plane; the forward pass with
// Shader_debug::shadow_visibility shows, per pixel, the light's visibility
// times the transmittance of the tint casters in front of the surface.

#include "shadow_gpu_test_fixture.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_primitive/enums.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

namespace erhe::scene_renderer::test {

namespace {

// Casters are centered above the origin, half size 0.5: the interior of
// their shadow holds x, z in [-0.2, 0.2] for both lights, and the plane
// beyond 0.9 is outside it.
constexpr float c_half_size       = 0.5f;
constexpr float c_interior_extent = 0.2f;
constexpr float c_exterior_extent = 0.9f;
// R11G11B10 float stores a channel to 5 or 6 mantissa bits.
constexpr float c_tolerance       = 0.02f;

// Mean and largest deviation from the mean over a region of the plane.
class Region_color
{
public:
    glm::vec3 mean     {0.0f};
    float     deviation{0.0f};
    int       count    {0};
};

enum class Region : unsigned int
{
    interior, // |x|, |z| < extent
    exterior  // |x| or |z| > extent
};

[[nodiscard]] auto measure(const Visibility_image& image, const Region region, const float extent) -> Region_color
{
    Region_color result{};
    glm::dvec3   sum{0.0};
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 0; y < image.size; ++y) {
            for (int x = 0; x < image.size; ++x) {
                const float ax       = std::abs(image.station_x(x));
                const float az       = std::abs(image.station_z(y));
                const bool  selected = (region == Region::interior) ? ((ax < extent) && (az < extent)) : ((ax > extent) || (az > extent));
                if (!selected) {
                    continue;
                }
                const glm::vec3 color = image.color_at(x, y);
                if (pass == 0) {
                    sum += glm::dvec3{color};
                    ++result.count;
                } else {
                    const glm::vec3 difference = glm::abs(color - result.mean);
                    result.deviation = std::max(result.deviation, std::max(difference.x, std::max(difference.y, difference.z)));
                }
            }
        }
        if ((pass == 0) && (result.count > 0)) {
            result.mean = glm::vec3{sum / static_cast<double>(result.count)};
        }
    }
    return result;
}

void expect_color(const Region_color& measured, const glm::vec3& expected, const std::string& label)
{
    EXPECT_GT(measured.count, 0) << label;
    EXPECT_NEAR(measured.mean.x, expected.x, c_tolerance) << label << " (red)";
    EXPECT_NEAR(measured.mean.y, expected.y, c_tolerance) << label << " (green)";
    EXPECT_NEAR(measured.mean.z, expected.z, c_tolerance) << label << " (blue)";
    EXPECT_LE(measured.deviation, c_tolerance) << label << " (uniformity)";
}

class Shadow_tint_case
{
public:
    Shadow_light_kind     light_kind;
    Shadow_technique_case technique;
};

void PrintTo(const Shadow_tint_case& tint_case, std::ostream* stream)
{
    *stream << c_str(tint_case.light_kind) << "_" << c_str(tint_case.technique);
}

} // namespace

class Shadow_tint_gpu_test
    : public Shadow_gpu_test
    , public ::testing::WithParamInterface<Shadow_tint_case>
{
protected:
    static constexpr float     c_leaf_transmission = 0.5f;
    static constexpr glm::vec3 c_leaf_color{0.2f, 0.8f, 0.4f};

    void SetUp() override
    {
        Shadow_gpu_test::SetUp();
        if (!device().get_info().independent_blend) {
            GTEST_SKIP() << "Device_info::independent_blend not available on this device";
        }
    }

    [[nodiscard]] static auto leaf_transmittance() -> glm::vec3
    {
        return c_leaf_transmission * c_leaf_color;
    }

    // A leaf material; thickness above 0 for a closed slab.
    [[nodiscard]] auto make_leaf(const float thickness) -> std::shared_ptr<erhe::primitive::Material>
    {
        erhe::primitive::Material_create_info create_info{};
        create_info.name                              = "shadow tint leaf";
        create_info.values.bxdf_model                 = erhe::primitive::Bxdf_model::leaf;
        create_info.values.double_sided               = true;
        create_info.values.diffuse_transmission       = c_leaf_transmission;
        create_info.values.diffuse_transmission_color = c_leaf_color;
        create_info.values.thickness                  = thickness;
        return make_material(create_info);
    }

    [[nodiscard]] auto make_pane(const erhe::primitive::Material_blending_mode mode, const glm::vec3& base_color, const float opacity) -> std::shared_ptr<erhe::primitive::Material>
    {
        erhe::primitive::Material_create_info create_info{};
        create_info.name                 = "shadow tint pane";
        create_info.values.blending_mode = mode;
        create_info.values.base_color    = base_color;
        create_info.values.opacity       = opacity;
        return make_material(create_info);
    }

    // A slab centered above the origin with its top face at y = top.
    void add_slab(const float top, const float thickness, const std::shared_ptr<erhe::primitive::Material>& material, const float half_size = c_half_size)
    {
        add_box(glm::vec3{-half_size, top - thickness, -half_size}, glm::vec3{half_size, top, half_size}, material);
    }

    // Renders the scene with and without the tint maps over every pose,
    // depth format and filter, and hands each visibility image to check.
    template <typename Check>
    void for_each_image(const bool tint, Check&& check)
    {
        const Shadow_tint_case tint_case = GetParam();
        for (const Shadow_pose& pose : get_shadow_poses()) {
            set_light(tint_case.light_kind, pose);
            for (const erhe::dataformat::Format depth_format : get_shadow_depth_formats()) {
                render_shadow_map(
                    Shadow_map_settings{
                        .depth_format = depth_format,
                        .technique    = tint_case.technique,
                        .cull_mode    = Shadow_cull_mode::cull_back,
                        .tint         = tint
                    }
                );
                for (const Shadow_filter_case& filter_case : get_shadow_filter_cases()) {
                    const std::string label =
                        describe(tint_case.light_kind, pose) + " " + c_str(tint_case.technique) +
                        " depth_bits=" + std::to_string(erhe::dataformat::get_depth_size_bits(depth_format)) +
                        " filter=" + filter_case.name;
                    check(render_visibility(filter_case), label);
                }
            }
        }
    }
};

// A closed leaf slab casts its transmittance, once, and leaves the plane
// outside its shadow fully lit.
TEST_P(Shadow_tint_gpu_test, leaf_slab_tints_plane)
{
    add_slab(0.6f, 0.02f, make_leaf(0.02f));
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), leaf_transmittance(), label + " interior");
            expect_color(measure(image, Region::exterior, c_exterior_extent), glm::vec3{1.0f},      label + " exterior");
        }
    );
}

// Without the tint maps the same leaf is an occluder.
TEST_P(Shadow_tint_gpu_test, leaf_slab_occludes_without_tint_maps)
{
    add_slab(0.6f, 0.02f, make_leaf(0.02f));
    for_each_image(
        false,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), glm::vec3{0.0f}, label + " interior");
        }
    );
}

// A single-layer leaf material (thickness 0) on a closed slab writes both
// of its faces: two layers.
TEST_P(Shadow_tint_gpu_test, single_layer_leaf_material_counts_every_face)
{
    add_slab(0.6f, 0.02f, make_leaf(0.0f));
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), leaf_transmittance() * leaf_transmittance(), label);
        }
    );
}

// Two leaves multiply, in either draw order.
TEST_P(Shadow_tint_gpu_test, stacked_leaves_multiply)
{
    const std::shared_ptr<erhe::primitive::Material> leaf = make_leaf(0.02f);
    add_slab(0.6f, 0.02f, leaf);
    add_slab(0.9f, 0.02f, leaf);
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), leaf_transmittance() * leaf_transmittance(), label);
        }
    );
}

TEST_P(Shadow_tint_gpu_test, stacked_leaves_multiply_in_reverse_order)
{
    const std::shared_ptr<erhe::primitive::Material> leaf = make_leaf(0.02f);
    add_slab(0.9f, 0.02f, leaf);
    add_slab(0.6f, 0.02f, leaf);
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), leaf_transmittance() * leaf_transmittance(), label);
        }
    );
}

// The leaf nearest the light is not shaded by its own tint: the view shows
// the lit face of a low leaf, fully lit.
TEST_P(Shadow_tint_gpu_test, nearest_leaf_is_fully_lit)
{
    add_slab(0.1f, 0.02f, make_leaf(0.02f));
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), glm::vec3{1.0f}, label);
        }
    );
}

// A leaf under another leaf is shaded by that leaf alone: its own
// transmittance is divided out of the tint map's product (the view shows
// the low leaf; the high one is above the view's depth range).
TEST_P(Shadow_tint_gpu_test, leaf_under_a_leaf_is_shaded_by_it_alone)
{
    const std::shared_ptr<erhe::primitive::Material> leaf = make_leaf(0.02f);
    add_slab(0.1f, 0.02f, leaf);
    add_slab(0.6f, 0.02f, leaf);
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), leaf_transmittance(), label);
        }
    );
}

// A tint caster behind an occluder is not in the tint map: the view shows
// the top of an opaque box under a high leaf and over a low one, shaded by
// the high leaf alone.
TEST_P(Shadow_tint_gpu_test, tint_caster_behind_occluder_is_rejected)
{
    const std::shared_ptr<erhe::primitive::Material> leaf = make_leaf(0.02f);
    add_slab(0.6f,  0.02f, leaf);
    add_box (glm::vec3{-c_half_size, 0.1f, -c_half_size}, glm::vec3{c_half_size, 0.15f, c_half_size});
    add_slab(0.05f, 0.02f, leaf);
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), leaf_transmittance(), label);
        }
    );
}

// alpha_blend: (1 - a) * mix(1, c, a).
TEST_P(Shadow_tint_gpu_test, alpha_blend_pane_filters_light)
{
    add_slab(0.6f, 0.02f, make_pane(erhe::primitive::Material_blending_mode::alpha_blend, glm::vec3{1.0f, 0.0f, 0.0f}, 0.5f));
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), glm::vec3{0.5f, 0.25f, 0.25f}, label + " interior");
            expect_color(measure(image, Region::exterior, c_exterior_extent), glm::vec3{1.0f},               label + " exterior");
        }
    );
}

// multiply: the base color.
TEST_P(Shadow_tint_gpu_test, multiply_pane_filters_light)
{
    add_slab(0.6f, 0.02f, make_pane(erhe::primitive::Material_blending_mode::multiply, glm::vec3{0.25f, 0.5f, 1.0f}, 1.0f));
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), glm::vec3{0.25f, 0.5f, 1.0f}, label);
        }
    );
}

// add: no shadow.
TEST_P(Shadow_tint_gpu_test, additive_pane_casts_nothing)
{
    add_slab(0.6f, 0.02f, make_pane(erhe::primitive::Material_blending_mode::add, glm::vec3{1.0f, 0.5f, 0.25f}, 1.0f));
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), glm::vec3{1.0f}, label);
        }
    );
}

// alpha_test: a full shadow where the color pass keeps the fragment, none
// where it discards (opacity against the default cutoff 0.5).
TEST_P(Shadow_tint_gpu_test, alpha_tested_pane_casts_where_kept)
{
    add_slab(0.6f, 0.02f, make_pane(erhe::primitive::Material_blending_mode::alpha_test, glm::vec3{1.0f}, 0.75f));
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), glm::vec3{0.0f}, label);
        }
    );
}

TEST_P(Shadow_tint_gpu_test, alpha_tested_pane_casts_nothing_where_discarded)
{
    add_slab(0.6f, 0.02f, make_pane(erhe::primitive::Material_blending_mode::alpha_test, glm::vec3{1.0f}, 0.25f));
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), glm::vec3{1.0f}, label);
        }
    );
}

// screen_door: the dither's mean, 1 - coverage.
TEST_P(Shadow_tint_gpu_test, screen_door_pane_casts_its_coverage)
{
    add_slab(0.6f, 0.02f, make_pane(erhe::primitive::Material_blending_mode::screen_door, glm::vec3{1.0f}, 0.25f));
    for_each_image(
        true,
        [](const Visibility_image& image, const std::string& label) {
            expect_color(measure(image, Region::interior, c_interior_extent), glm::vec3{0.75f}, label);
        }
    );
}

// A scene of occluders reads the same with and without the tint maps.
TEST_P(Shadow_tint_gpu_test, occluders_are_unchanged_by_tint_maps)
{
    add_box(glm::vec3{-c_half_size, 0.5f, -c_half_size}, glm::vec3{c_half_size, 0.6f, c_half_size});
    std::vector<Visibility_image> without_tint;
    for_each_image(
        false,
        [&without_tint](const Visibility_image& image, const std::string&) {
            without_tint.push_back(image);
        }
    );
    std::size_t index = 0;
    for_each_image(
        true,
        [&without_tint, &index](const Visibility_image& image, const std::string& label) {
            ASSERT_LT(index, without_tint.size()) << label;
            EXPECT_EQ(image.visibility, without_tint[index].visibility) << label;
            ++index;
        }
    );
}

INSTANTIATE_TEST_SUITE_P(
    Lights,
    Shadow_tint_gpu_test,
    ::testing::Values(
        Shadow_tint_case{Shadow_light_kind::spot,        Shadow_technique_case::depth},
        Shadow_tint_case{Shadow_light_kind::directional, Shadow_technique_case::depth},
        Shadow_tint_case{Shadow_light_kind::spot,        Shadow_technique_case::distance},
        Shadow_tint_case{Shadow_light_kind::directional, Shadow_technique_case::distance}
    ),
    [](const ::testing::TestParamInfo<Shadow_tint_case>& info) -> std::string {
        return std::string{c_str(info.param.light_kind)} + "_" + c_str(info.param.technique);
    }
);

} // namespace erhe::scene_renderer::test
