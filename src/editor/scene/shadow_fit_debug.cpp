#include "scene/shadow_fit_debug.hpp"

#include "erhe_scene_renderer/light_buffer.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/light_frustum_fit.hpp"
#include "erhe_scene/projection.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>

namespace editor {

using json = nlohmann::json;

namespace {

// A hex float string, which reads back as the same bits.
[[nodiscard]] auto to_json(const float value) -> json
{
    return fmt::format("{:a}", value);
}

[[nodiscard]] auto to_json(const glm::vec3& v) -> json
{
    return json::array({to_json(v.x), to_json(v.y), to_json(v.z)});
}

[[nodiscard]] auto to_json(const glm::vec2& v) -> json
{
    return json::array({to_json(v.x), to_json(v.y)});
}

[[nodiscard]] auto to_json(const glm::vec4& v) -> json
{
    return json::array({to_json(v.x), to_json(v.y), to_json(v.z), to_json(v.w)});
}

} // anonymous namespace

auto dump_shadow_fit_debug(const erhe::scene_renderer::Light_projections& light_projections) -> json
{
    json result = json::object();

    // The view camera as the render phase's copy (no name: the copy carries
    // the view parameters only).
    const erhe::scene::Camera_snapshot* const view_camera = light_projections.parameters.view_camera;
    result["shadow_range"] = to_json((view_camera != nullptr) ? view_camera->get_shadow_range() : 0.0f);

    // The fit derives its view frustum from this camera + viewport. On the
    // headset there is no Viewport_scene_view, so the fit runs against the
    // placeholder root camera (perspective_vertical) with an empty viewport
    // (aspect_ratio() falls back to 1.0) rather than the actual stereo eye
    // frusta - surfacing these makes that mismatch visible directly in the dump.
    const erhe::scene::Projection* const projection = (view_camera != nullptr) ? &view_camera->projection() : nullptr;
    if (projection != nullptr) {
        result["view_camera_projection_type"] = erhe::scene::Projection::c_type_strings[static_cast<unsigned int>(projection->projection_type)];
        result["view_camera_fov_x_deg"]       = to_json(glm::degrees(projection->fov_x));
        result["view_camera_fov_y_deg"]       = to_json(glm::degrees(projection->fov_y));
        result["view_camera_z_near"]          = to_json(projection->get_z_near());
        result["view_camera_z_far"]           = to_json(projection->get_z_far());
    }
    const erhe::math::Viewport& view_camera_viewport = light_projections.parameters.main_camera_viewport;
    result["view_camera_viewport_width"]  = view_camera_viewport.width;
    result["view_camera_viewport_height"] = view_camera_viewport.height;
    result["view_camera_viewport_aspect"] = to_json(view_camera_viewport.aspect_ratio());

    const erhe::scene::Shadow_frustum_fit_settings* const fit_settings = light_projections.parameters.fit_settings;
    if (fit_settings != nullptr) {
        result["fit_to_view_frustum"]   = fit_settings->fit_to_view_frustum;
        result["fit_to_casters"]        = fit_settings->fit_to_casters;
        result["fit_to_receivers"]      = fit_settings->fit_to_receivers;
        result["fit_to_receivers_hull"] = fit_settings->fit_to_receivers_hull;
        result["collect_debug"]         = fit_settings->collect_debug;
    }

    const std::vector<erhe::scene::Light_projection_transforms>&   transforms     = light_projections.light_projection_transforms;
    const std::vector<erhe::scene::Shadow_frustum_fit_debug_data>& fit_debug_data = light_projections.fit_debug_data;

    json lights = json::array();
    const std::size_t count = std::min(transforms.size(), fit_debug_data.size());
    for (std::size_t i = 0; i < count; ++i) {
        const erhe::scene::Light_snapshot* const           light = transforms[i].light;
        const erhe::scene::Shadow_frustum_fit_debug_data&  fd    = fit_debug_data[i];

        json light_json = json::object();
        light_json["name"]                   = (light != nullptr) ? light->get_name() : std::string{};
        light_json["valid"]                  = fd.valid;
        light_json["view_frustum_corners_valid"] = fd.view_frustum_corners_valid;

        json view_frustum_corners = json::array();
        for (const glm::vec3& corner : fd.view_frustum_corners) {
            view_frustum_corners.push_back(to_json(corner));
        }
        light_json["view_frustum_corners"] = view_frustum_corners;

        json view_frustum_planes = json::array();
        for (const glm::vec4& plane : fd.view_frustum_planes) {
            view_frustum_planes.push_back(to_json(plane));
        }
        light_json["view_frustum_planes"] = view_frustum_planes;

        json planes = json::array();
        for (const glm::vec4& plane : fd.shadow_volume_planes) {
            planes.push_back(to_json(plane));
        }
        light_json["shadow_volume_plane_count"] = fd.shadow_volume_planes.size();
        light_json["shadow_volume_planes"]      = planes;

        json far_plane_hull = json::array();
        for (const glm::vec3& p : fd.receiver_far_plane_hull) {
            far_plane_hull.push_back(to_json(p));
        }
        light_json["receiver_far_plane_hull_count"] = fd.receiver_far_plane_hull.size();
        light_json["receiver_far_plane_hull"]       = far_plane_hull;

        // Receiver-cull diagnostics: the fit's receiver input set, the
        // intermediate point sets of the cull volume build, and the per-caster
        // cull verdicts (see Shadow_frustum_fit_debug_data).
        json receiver_boxes = json::array();
        for (const erhe::scene::Shadow_frustum_fit_debug_data::Receiver_box& box : fd.receiver_boxes) {
            json box_json = json::object();
            box_json["min"]        = to_json(box.aabb.min);
            box_json["max"]        = to_json(box.aabb.max);
            box_json["in_frustum"] = box.in_frustum;
            receiver_boxes.push_back(box_json);
        }
        light_json["receiver_box_count"] = fd.receiver_boxes.size();
        light_json["receiver_boxes"]     = receiver_boxes;

        const auto points_to_json = [](const std::vector<glm::vec3>& points) -> json {
            json result_points = json::array();
            for (const glm::vec3& p : points) {
                result_points.push_back(to_json(p));
            }
            return result_points;
        };
        light_json["receiver_hull_point_count"]         = fd.receiver_hull_points.size();
        light_json["receiver_hull_points"]              = points_to_json(fd.receiver_hull_points);
        light_json["receiver_clipped_point_count"]      = fd.receiver_clipped_points.size();
        light_json["receiver_clipped_points"]           = points_to_json(fd.receiver_clipped_points);
        light_json["receiver_clipped_hull_point_count"] = fd.receiver_clipped_hull_points.size();
        light_json["receiver_clipped_hull_points"]      = points_to_json(fd.receiver_clipped_hull_points);

        json receiver_filter_planes = json::array();
        for (const glm::vec4& plane : fd.receiver_filter_planes) {
            receiver_filter_planes.push_back(to_json(plane));
        }
        light_json["receiver_filter_plane_count"] = fd.receiver_filter_planes.size();
        light_json["receiver_filter_planes"]      = receiver_filter_planes;
        light_json["receiver_hull_path_used"]     = fd.receiver_hull_path_used;
        light_json["receiver_box_path_used"]      = fd.receiver_box_path_used;

        json caster_boxes = json::array();
        for (const erhe::scene::Shadow_frustum_fit_debug_data::Caster_box& box : fd.caster_boxes) {
            json box_json = json::object();
            box_json["min"]                       = to_json(box.aabb.min);
            box_json["max"]                       = to_json(box.aabb.max);
            box_json["culled_by_shadow_volume"]   = box.culled_by_shadow_volume;
            box_json["culled_by_receiver_volume"] = box.culled_by_receiver_volume;
            box_json["rejecting_plane"]           = box.rejecting_plane;
            caster_boxes.push_back(box_json);
        }
        light_json["caster_box_count"] = fd.caster_boxes.size();
        light_json["caster_boxes"]     = caster_boxes;

        // The fit result: the light plane hull the rotation was chosen from, the
        // rotating calipers result and the light space box after every stage.
        // Lets two builds of the fit be compared exactly.
        json light_plane_hull = json::array();
        for (const glm::vec2& p : fd.light_plane_hull) {
            light_plane_hull.push_back(to_json(p));
        }
        light_json["light_plane_hull"] = light_plane_hull;
        light_json["obb_edge_from_original"] = json::array({
            to_json(fd.obb.edge_from_original[0][0]), to_json(fd.obb.edge_from_original[0][1]),
            to_json(fd.obb.edge_from_original[1][0]), to_json(fd.obb.edge_from_original[1][1])
        });
        light_json["obb_aabb_min"] = to_json(fd.obb.aabb_min);
        light_json["obb_aabb_max"] = to_json(fd.obb.aabb_max);
        light_json["fit_point_count"] = fd.fit_points.size();
        json step_boxes = json::array();
        for (const erhe::scene::Shadow_frustum_fit_debug_data::Step_box& step_box : fd.step_boxes) {
            json step_json = json::object();
            step_json["valid"] = step_box.valid;
            step_json["min"]   = to_json(step_box.min);
            step_json["max"]   = to_json(step_box.max);
            step_boxes.push_back(step_json);
        }
        light_json["step_boxes"] = step_boxes;

        lights.push_back(light_json);
    }
    result["lights"] = lights;

    return result;
}

} // namespace editor
