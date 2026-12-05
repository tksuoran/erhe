// Extra shadow casters (doc/erhe/shadows.md "Extra shadow casters") on the
// bucket path: a stub IShadow_extra_casters draws a box above the plane with
// its own depth-only program (shaders/shadow_extra_caster_box.*), and
//
//  - the plane reads 0 in the interior of the box's analytic shadow and 1
//    well outside it, for a spot light and a directional light;
//  - draw() is called once per 2D pass with the pass's light and matrix;
//  - its bounds reach the fit: under the tight directional fit (fit to
//    casters, no depth clamp) the box lies inside the fitted depth range,
//    and the control without bounds shows the fit clipping it.
//
// The kept / redrawn / pending rules of the shadow map cache are tested
// without a device (test_shadow_map_cache.cpp).

#include "shadow_gpu_test_fixture.hpp"

#include "erhe_scene_renderer/shadow_extra_casters.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/state/depth_stencil_state.hpp"
#include "erhe_graphics/state/input_assembly_state.hpp"
#include "erhe_graphics/state/rasterization_state.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace erhe::scene_renderer::test {

namespace {

// As the caster box of test_shadow_gpu.cpp: its analytic shadow on the plane
// holds |x|, |z| <= c_box_half_size, and lies within |x|, |z| <= 0.4.
constexpr float c_box_half_size   = 0.25f;
constexpr float c_box_bottom      = 0.5f;
constexpr float c_box_top         = 0.75f;
constexpr float c_interior_extent = 0.2f;
constexpr float c_exterior_extent = 0.5f;
// The head-on plane tie evidence of test_shadow_gpu.cpp: keeps the exterior lit.
constexpr float c_depth_bias_constant = -4.0f;

const glm::vec3 c_box_min{-c_box_half_size, c_box_bottom, -c_box_half_size};
const glm::vec3 c_box_max{ c_box_half_size, c_box_top,     c_box_half_size};

enum class Stub_bounds : unsigned int
{
    reported,
    withheld
};

class Recorded_pass
{
public:
    Shadow_extra_caster_map map;
    erhe::scene::Light_type light_type;
    glm::mat4               clip_from_world;
    erhe::math::Viewport    viewport;
};

class Stub_box_caster : public IShadow_extra_casters
{
public:
    Stub_box_caster(erhe::graphics::Device& graphics_device, Program_interface& program_interface, Mesh_memory& mesh_memory)
        : m_mesh_memory{mesh_memory}
        , m_pipeline{
            graphics_device,
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label    = erhe::utility::Debug_label{"shadow extra caster box"},
                .input_assembly = erhe::graphics::Input_assembly_state::triangle,
                .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
                .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_enabled_stencil_test_disabled(graphics_device.get_reverse_depth())
            }
        }
    {
        const auto vec3_string = [](const glm::vec3& v) -> std::string {
            return fmt::format("vec3({:.3f}, {:.3f}, {:.3f})", v.x, v.y, v.z);
        };
        erhe::graphics::Shader_stages_create_info create_info{
            .name            = "shadow_extra_caster_box",
            .defines         = {
                {"BOX_MIN", vec3_string(c_box_min)},
                {"BOX_MAX", vec3_string(c_box_max)}
            },
            .no_vertex_input = true
        };
        erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(
            program_interface.make_prototype(std::move(create_info))
        );
        EXPECT_TRUE(prototype.is_valid()) << "shadow_extra_caster_box shader failed to compile/link";
        if (prototype.is_valid()) {
            m_stages = std::make_unique<erhe::graphics::Shader_stages>(graphics_device, std::move(prototype));
        }
    }

    auto get_serial() const -> uint64_t override
    {
        return 1;
    }

    void get_world_bounds(std::vector<erhe::math::Aabb>& out) const override
    {
        if (bounds == Stub_bounds::reported) {
            out.push_back(erhe::math::Aabb{c_box_min, c_box_max});
        }
    }

    auto draw(const Shadow_extra_caster_pass& pass) -> Shadow_extra_caster_result override
    {
        passes.push_back(
            Recorded_pass{
                .map             = pass.map,
                .light_type      = pass.light_type,
                .clip_from_world = pass.clip_from_world,
                .viewport        = pass.viewport
            }
        );
        if (!m_stages) {
            return Shadow_extra_caster_result::pending;
        }
        const Vertex_input_entry& empty_vertex_input = m_mesh_memory.get_empty_vertex_input();
        erhe::graphics::Render_pipeline* const pipeline = m_pipeline.get_pipeline_for(
            pass.render_pass->get_descriptor(),
            pass.color_blend,
            m_stages.get(),
            empty_vertex_input.vertex_input.get(),
            &empty_vertex_input.vertex_format,
            false,
            false,
            erhe::graphics::Indirect_count_draw_support::disabled,
            pass.color_blend_attachments
        );
        if (pipeline == nullptr) {
            return Shadow_extra_caster_result::pending;
        }
        pass.encoder.set_render_pipeline(*pipeline);
        pass.encoder.set_viewport_rect(pass.viewport.x, pass.viewport.y, pass.viewport.width, pass.viewport.height);
        pass.encoder.set_scissor_rect (pass.scissor.x,  pass.scissor.y,  pass.scissor.width,  pass.scissor.height);
        pass.encoder.draw_primitives(erhe::graphics::Primitive_type::triangle, 0, 36);
        return Shadow_extra_caster_result::complete;
    }

    Stub_bounds                bounds{Stub_bounds::reported};
    std::vector<Recorded_pass> passes;

private:
    Mesh_memory&                                   m_mesh_memory;
    erhe::graphics::Base_render_pipeline           m_pipeline;
    std::unique_ptr<erhe::graphics::Shader_stages> m_stages;
};

class Region_counts
{
public:
    int checked  {0};
    int failing  {0};
    int unwritten{0};
};

enum class Region : unsigned int
{
    interior, // |x|, |z| < extent (station coordinates)
    exterior  // |x| or |z| > extent
};

[[nodiscard]] auto count_region(const Visibility_image& image, const Region region, const float extent, const float expected) -> Region_counts
{
    Region_counts counts{};
    for (int y = 0; y < image.size; ++y) {
        for (int x = 0; x < image.size; ++x) {
            const float sx        = std::abs(image.station_x(x));
            const float sz        = std::abs(image.station_z(y));
            const bool  is_inside = (sx < extent) && (sz < extent);
            if (is_inside != (region == Region::interior)) {
                continue;
            }
            const float visibility = image.at(x, y);
            ++counts.checked;
            if (visibility < 0.0f) {
                ++counts.unwritten;
            } else if (visibility != expected) {
                ++counts.failing;
            }
        }
    }
    return counts;
}

// The tight directional fit: casters bound the light frustum, the near plane included.
[[nodiscard]] auto make_tight_fit() -> erhe::scene::Shadow_frustum_fit_settings
{
    erhe::scene::Shadow_frustum_fit_settings settings{};
    settings.fit_to_casters   = true;
    settings.fit_to_receivers = false;
    settings.depth_clamp      = false;
    return settings;
}

} // anonymous namespace

class Shadow_extra_caster : public Shadow_gpu_test
{
protected:
    // Whether every corner of the box is inside the clip volume's depth range.
    [[nodiscard]] auto box_inside_depth_range(const glm::mat4& clip_from_world) -> bool
    {
        const float clip_z_min = (device().get_info().coordinate_conventions.native_depth_range == erhe::math::Depth_range::zero_to_one) ? 0.0f : -1.0f;
        for (int corner = 0; corner < 8; ++corner) {
            const glm::vec4 p{
                ((corner & 1) != 0) ? c_box_max.x : c_box_min.x,
                ((corner & 2) != 0) ? c_box_max.y : c_box_min.y,
                ((corner & 4) != 0) ? c_box_max.z : c_box_min.z,
                1.0f
            };
            const glm::vec4 clip = clip_from_world * p;
            const float     z    = clip.z / clip.w;
            if ((z < clip_z_min) || (z > 1.0f)) {
                return false;
            }
        }
        return true;
    }
};

TEST_F(Shadow_extra_caster, box_occludes_plane)
{
    Stub_box_caster caster{device(), get_program_interface(), get_mesh_memory()};
    const erhe::scene::Shadow_frustum_fit_settings tight_fit = make_tight_fit();
    const Shadow_pose& pose = get_shadow_poses().front();
    for (const Shadow_light_kind light_kind : { Shadow_light_kind::spot, Shadow_light_kind::directional }) {
        set_light(light_kind, pose);
        ASSERT_EQ(get_world_from_station(), glm::mat4{1.0f}) << "the stub's box is in world coordinates";
        const bool directional = (light_kind == Shadow_light_kind::directional);
        for (const erhe::dataformat::Format depth_format : get_shadow_depth_formats()) {
            caster.passes.clear();
            render_shadow_map(
                Shadow_map_settings{
                    .depth_format        = depth_format,
                    .technique           = Shadow_technique_case::depth,
                    .cull_mode           = Shadow_cull_mode::cull_back,
                    .depth_bias_constant = c_depth_bias_constant,
                    .fit_settings        = directional ? &tight_fit : nullptr,
                    .extra_casters       = &caster
                }
            );
            const std::string label = describe(light_kind, pose) + " " + erhe::dataformat::c_str(depth_format);
            const erhe::scene::Light_projection_transforms& transforms = get_light_projections().light_projection_transforms.front();
            ASSERT_EQ(caster.passes.size(), 1u) << label;
            const Recorded_pass& recorded = caster.passes.front();
            EXPECT_EQ(recorded.map, Shadow_extra_caster_map::map_2d) << label;
            EXPECT_EQ(recorded.light_type, directional ? erhe::scene::Light_type::directional : erhe::scene::Light_type::spot) << label;
            EXPECT_EQ(recorded.clip_from_world, transforms.clip_from_world.get_matrix()) << label;
            EXPECT_GT(recorded.viewport.width, 0) << label;
            EXPECT_TRUE(box_inside_depth_range(transforms.clip_from_world.get_matrix())) << label << ": the box is outside the light's depth range";

            for (const Shadow_filter_case& filter_case : get_shadow_filter_cases()) {
                const Visibility_image image    = render_visibility(filter_case);
                const Region_counts    interior = count_region(image, Region::interior, c_interior_extent, 0.0f);
                const Region_counts    exterior = count_region(image, Region::exterior, c_exterior_extent, 1.0f);
                const std::string      case_label = label + " " + filter_case.name;
                EXPECT_GT(interior.checked,   0) << case_label;
                EXPECT_EQ(interior.unwritten, 0) << case_label;
                EXPECT_EQ(interior.failing,   0) << case_label << ": " << interior.failing << " of " << interior.checked << " shadow interior pixels read more than 0";
                EXPECT_EQ(exterior.unwritten, 0) << case_label;
                EXPECT_EQ(exterior.failing,   0) << case_label << ": " << exterior.failing << " of " << exterior.checked << " lit exterior pixels read less than 1";
            }
        }
    }
}

// Control of the fit check above: without the box's bounds the tight fit
// leaves the box outside the directional light's depth range.
TEST_F(Shadow_extra_caster, withheld_bounds_leave_box_outside_tight_fit)
{
    set_light(Shadow_light_kind::directional, get_shadow_poses().front());
    Stub_box_caster caster{device(), get_program_interface(), get_mesh_memory()};
    caster.bounds = Stub_bounds::withheld;
    const erhe::scene::Shadow_frustum_fit_settings tight_fit = make_tight_fit();
    render_shadow_map(
        Shadow_map_settings{
            .technique     = Shadow_technique_case::depth,
            .fit_settings  = &tight_fit,
            .extra_casters = &caster
        }
    );
    const erhe::scene::Light_projection_transforms& transforms = get_light_projections().light_projection_transforms.front();
    EXPECT_FALSE(box_inside_depth_range(transforms.clip_from_world.get_matrix()));
}

// The distance technique's 2D layers draw no extra casters.
TEST_F(Shadow_extra_caster, distance_technique_draws_none)
{
    set_light(Shadow_light_kind::spot, get_shadow_poses().front());
    Stub_box_caster caster{device(), get_program_interface(), get_mesh_memory()};
    render_shadow_map(
        Shadow_map_settings{
            .technique     = Shadow_technique_case::distance,
            .extra_casters = &caster
        }
    );
    EXPECT_TRUE(caster.passes.empty());
}

} // namespace erhe::scene_renderer::test
