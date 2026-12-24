#include "operations/normal_commands.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/geometry_edit_mode.hpp"
#include "operations/compound_operation.hpp"
#include "operations/corner_frame_edit.hpp"
#include "operations/fork_geometry_operation.hpp"
#include "operations/normal_weld.hpp"
#include "operations/operation_stack.hpp"
#include "tools/mesh_component_selection.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace editor {

using erhe::geometry::Corner_frame;
using erhe::geometry::Corner_normal;

namespace {

constexpr double c_min_sum = 1.0e-5; // a shorter average of unit vectors names no direction

// The selected corners of one Geometry; without a fork, those of all its instances together.
class Command_target
{
public:
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::size_t                               primitive_index{0};
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    erhe::geometry::Normal_style              normal_style   {erhe::geometry::Normal_style::corner_normals};
    bool                                      is_forked      {false};
    glm::dmat3                                world_from_node{1.0}; // of the first instance
    std::vector<GEO::index_t>                 corners;              // ascending, each once
};

// The selected corners of one selection entry, with the node that shows them: what an average in the world reads.
class Command_instance
{
public:
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    erhe::geometry::Normal_style              normal_style{erhe::geometry::Normal_style::corner_normals};
    glm::dmat3                                world_from_node{1.0};
    std::vector<GEO::index_t>                 corners;
};

[[nodiscard]] auto to_dvec3(const GEO::vec3f& v) -> glm::dvec3
{
    return glm::dvec3{v.x, v.y, v.z};
}

[[nodiscard]] auto to_geo_vec3f(const glm::dvec3& v) -> GEO::vec3f
{
    return GEO::vec3f{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

[[nodiscard]] auto has_volume(const glm::dmat3& m) -> bool
{
    const double determinant = glm::determinant(m);
    return std::isfinite(determinant) && (std::abs(determinant) > 0.0);
}

[[nodiscard]] auto reads_node_transform(const Normal_command command) -> bool
{
    return
        (command == Normal_command::align)        ||
        (command == Normal_command::copy)         ||
        (command == Normal_command::paste_normal) ||
        (command == Normal_command::paste_frame);
}

[[nodiscard]] auto get_unchanged_message(const Normal_command command) -> const char*
{
    switch (command) {
        case Normal_command::reset_smooth:        return "nothing to change: the selected corners have the smooth normal of their point";
        case Normal_command::reset_flat:          return "nothing to change: every selected corner has the normal of its own face";
        case Normal_command::reset_by_angle:      return "nothing to change: the selected corners have the normals of this angle";
        case Normal_command::flatten:             return "nothing to change: the selected corners have the average normal of their faces";
        case Normal_command::align:               return "nothing to change: the selected corners have one normal";
        case Normal_command::paste_normal:        return "nothing to change: the selected corners have the copied normal";
        case Normal_command::paste_frame:         return "nothing to change: the selected corners have the copied frame";
        case Normal_command::regenerate_tangents: return "nothing to change: the selected corners have the tangents of the texture coordinates";
        default:                                  return "nothing to change";
    }
}

// The averages over every selected corner of every instance, in the world.
class World_average
{
public:
    glm::dvec3  normal {0.0};
    glm::dvec3  tangent{0.0};
    double      handedness{0.0};
    std::size_t count{0};
};

[[nodiscard]] auto get_world_average(const std::vector<Command_instance>& instances) -> World_average
{
    World_average average{};
    for (const Command_instance& instance : instances) {
        const glm::dmat3 normal_matrix = glm::transpose(glm::inverse(instance.world_from_node));
        for (const GEO::index_t corner : instance.corners) {
            const Corner_frame frame = erhe::geometry::resolve_corner_frame(*instance.geometry, corner, instance.normal_style);
            average.normal     += glm::normalize(normal_matrix * to_dvec3(frame.normal));
            average.tangent    += glm::normalize(instance.world_from_node * to_dvec3(frame.tangent));
            average.handedness += frame.handedness;
            ++average.count;
        }
    }
    if (average.count > 0) {
        average.normal  /= static_cast<double>(average.count);
        average.tangent /= static_cast<double>(average.count);
    }
    return average;
}

// Fills the edits of one target; a message when the command is refused.
[[nodiscard]] auto make_edits(
    const Command_target&                      target,
    const Normal_command                       command,
    const Normal_command_options&              options,
    const std::optional<Corner_frame>&         copied_frame,
    const std::optional<glm::dvec3>&           aligned_normal,
    std::vector<Corner_frame_edit>&            out_edits
) -> std::string
{
    out_edits.clear();
    std::vector<Corner_normal> normals;
    const auto add_normals = [&normals, &out_edits]() {
        for (const Corner_normal& entry : normals) {
            out_edits.push_back(Corner_frame_edit{.corner = entry.corner, .frame = {}, .normal = entry.normal});
        }
    };
    const auto add_frame = [&target, &out_edits](const GEO::index_t corner, const Corner_frame& frame) {
        if (!erhe::geometry::is_same_frame(frame, erhe::geometry::resolve_corner_frame(*target.geometry, corner, target.normal_style))) {
            out_edits.push_back(Corner_frame_edit{.corner = corner, .frame = frame, .normal = frame.normal});
        }
    };
    const auto set_world_normal = [&target, &normals, &add_normals](const glm::dvec3& world_normal) {
        // A normal is shown through the inverse transpose of the node's matrix.
        const GEO::vec3f local = to_geo_vec3f(glm::normalize(glm::transpose(target.world_from_node) * world_normal));
        erhe::geometry::compute_set_normals(*target.geometry, target.normal_style, target.corners, local, normals);
        add_normals();
    };

    switch (command) {
        case Normal_command::reset_smooth:
        case Normal_command::reset_flat:
        case Normal_command::reset_by_angle: {
            const erhe::geometry::Normal_reset reset =
                (command == Normal_command::reset_smooth) ? erhe::geometry::Normal_reset::smooth :
                (command == Normal_command::reset_flat)   ? erhe::geometry::Normal_reset::flat   : erhe::geometry::Normal_reset::by_angle;
            erhe::geometry::compute_reset_normals(*target.geometry, target.normal_style, reset, glm::radians(options.reset_angle_degrees), target.corners, normals);
            add_normals();
            break;
        }
        case Normal_command::flatten: {
            const std::optional<GEO::vec3f> normal = erhe::geometry::get_area_weighted_normal(*target.geometry, target.corners);
            if (!normal.has_value()) {
                return fmt::format("the faces of mesh '{}' cancel out: they have no average normal", target.mesh->get_name());
            }
            erhe::geometry::compute_set_normals(*target.geometry, target.normal_style, target.corners, normal.value(), normals);
            add_normals();
            break;
        }
        case Normal_command::align: {
            set_world_normal(aligned_normal.value());
            break;
        }
        case Normal_command::paste_normal: {
            set_world_normal(to_dvec3(copied_frame.value().normal));
            break;
        }
        case Normal_command::paste_frame: {
            const GEO::vec3f normal  = to_geo_vec3f(glm::normalize(glm::transpose(target.world_from_node) * to_dvec3(copied_frame.value().normal)));
            const GEO::vec3f tangent = to_geo_vec3f(glm::normalize(glm::inverse(target.world_from_node) * to_dvec3(copied_frame.value().tangent)));
            // The shader does not turn the handedness over on a mirrored node, so it is pasted as it is.
            const Corner_frame frame = erhe::geometry::orthonormalize(
                erhe::geometry::Raw_corner_frame{.normal = normal, .tangent = GEO::vec4f{tangent, copied_frame.value().handedness}}
            );
            for (const GEO::index_t corner : target.corners) {
                add_frame(corner, frame);
            }
            break;
        }
        case Normal_command::flip_handedness: {
            for (const GEO::index_t corner : target.corners) {
                add_frame(corner, erhe::geometry::flip_handedness(erhe::geometry::resolve_corner_frame(*target.geometry, corner, target.normal_style)));
            }
            break;
        }
        case Normal_command::regenerate_tangents: {
            std::vector<erhe::geometry::Corner_frame_value> frames;
            if (erhe::geometry::compute_regenerated_tangents(*target.geometry, target.normal_style, target.corners, frames) == 0) {
                return fmt::format("mesh '{}' has no texture coordinates at the selected corners", target.mesh->get_name());
            }
            for (const erhe::geometry::Corner_frame_value& value : frames) {
                out_edits.push_back(Corner_frame_edit{.corner = value.corner, .frame = value.frame, .normal = value.frame.normal});
            }
            break;
        }
        case Normal_command::copy: {
            break;
        }
    }
    return {};
}

} // anonymous namespace

auto c_str(const Normal_command command) -> const char*
{
    switch (command) {
        case Normal_command::reset_smooth:        return "Reset Normals Smooth";
        case Normal_command::reset_flat:          return "Reset Normals Flat";
        case Normal_command::reset_by_angle:      return "Reset Normals By Angle";
        case Normal_command::flatten:             return "Flatten Normals";
        case Normal_command::align:               return "Align Normals";
        case Normal_command::copy:                return "Copy Frame";
        case Normal_command::paste_normal:        return "Paste Normal";
        case Normal_command::paste_frame:         return "Paste Frame";
        case Normal_command::flip_handedness:     return "Flip Handedness";
        case Normal_command::regenerate_tangents: return "Regenerate Tangents";
    }
    return "?";
}

auto get_tooltip(const Normal_command command) -> const char*
{
    switch (command) {
        case Normal_command::reset_smooth:        return "Each selected corner gets the smooth normal of its point";
        case Normal_command::reset_flat:          return "Each selected corner gets the normal of its face";
        case Normal_command::reset_by_angle:      return "Faces of a point that meet at less than the angle share a normal; selected corners only";
        case Normal_command::flatten:             return "The selected corners of each mesh get the area weighted average normal of their faces";
        case Normal_command::align:               return "All selected corners get the average of their normals";
        case Normal_command::copy:                return "Remembers the frame of the selection (the average when corners differ), in world space";
        case Normal_command::paste_normal:        return "All selected corners get the copied normal";
        case Normal_command::paste_frame:         return "All selected corners get the copied frame";
        case Normal_command::flip_handedness:     return "Negates the handedness of the selected corners";
        case Normal_command::regenerate_tangents: return "Tangents of the selected corners from the texture coordinates and the normals";
    }
    return "";
}

auto make_normal_command(
    App_context&                  context,
    const Normal_command          command,
    const Normal_command_options& options,
    std::optional<Corner_frame>&  copied_frame
) -> Normal_command_result
{
    Normal_command_result result{};
    if (!can_edit_selected_normals(context)) {
        result.message = "needs a live selection in Point, Corner, Edge or Face mode, and no running component edit";
        return result;
    }
    if (context.operation_stack->refuse_during_play(c_str(command))) {
        result.message = "not available while a scene plays";
        return result;
    }
    if (((command == Normal_command::paste_normal) || (command == Normal_command::paste_frame)) && !copied_frame.has_value()) {
        result.message = "nothing copied: use Copy Frame first";
        return result;
    }
    if ((command == Normal_command::reset_by_angle) && !((options.reset_angle_degrees >= 0.0f) && (options.reset_angle_degrees <= 180.0f))) {
        result.message = "angle must be in [0, 180] degrees";
        return result;
    }

    const Mesh_component_selection& selection = *context.mesh_component_selection;
    const bool                      is_fork   = context.editor_settings->geometry_edit_mode == Geometry_edit_mode::fork;
    std::vector<Command_target>     targets;
    std::vector<Command_instance>   instances;
    std::vector<GEO::index_t>       corners;
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh>        mesh     = entry.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        selection.get_selected_corners(entry, corners);
        if (corners.empty() && geometry->has_connectivity()) {
            continue;
        }
        result.message = get_corner_frame_edit_refusal(*mesh, entry.primitive_index);
        if (!result.message.empty()) {
            return result;
        }
        const erhe::primitive::Normal_style normal_style    = mesh->get_primitives()[entry.primitive_index].primitive->render_shape->get_normal_style();
        const glm::dmat3                    world_from_node = glm::dmat3{glm::mat3{mesh->world_from_node()}};
        if (reads_node_transform(command) && !has_volume(world_from_node)) {
            result.message = fmt::format("the node of mesh '{}' is flattened to no volume: it has no world directions", mesh->get_name());
            return result;
        }
        const bool is_forked = is_fork && is_geometry_shared(context, *mesh, *geometry);
        std::vector<Command_target>::iterator i = std::find_if(targets.begin(), targets.end(), [&geometry, is_forked](const Command_target& target) {
            return !is_forked && !target.is_forked && (target.geometry == geometry);
        });
        if (i == targets.end()) {
            i = targets.insert(targets.end(), Command_target{
                .mesh            = mesh,
                .primitive_index = entry.primitive_index,
                .geometry        = geometry,
                .normal_style    = normal_style,
                .is_forked       = is_forked,
                .world_from_node = world_from_node,
                .corners         = {}
            });
        }
        i->corners.insert(i->corners.end(), corners.begin(), corners.end());
        instances.push_back(Command_instance{.geometry = geometry, .normal_style = normal_style, .world_from_node = world_from_node, .corners = corners});
    }
    for (Command_target& target : targets) {
        std::sort(target.corners.begin(), target.corners.end());
        target.corners.erase(std::unique(target.corners.begin(), target.corners.end()), target.corners.end());
    }
    if (targets.empty()) {
        result.message = "the selection names no corners";
        return result;
    }

    std::optional<glm::dvec3> aligned_normal;
    if ((command == Normal_command::align) || (command == Normal_command::copy)) {
        const World_average average = get_world_average(instances);
        if (!(glm::length(average.normal) > c_min_sum)) {
            result.message = "the normals of the selection cancel out: they have no average";
            return result;
        }
        const glm::dvec3 normal = glm::normalize(average.normal);
        if (command == Normal_command::copy) {
            copied_frame = erhe::geometry::orthonormalize(
                erhe::geometry::Raw_corner_frame{
                    .normal  = to_geo_vec3f(normal),
                    .tangent = GEO::vec4f{to_geo_vec3f(average.tangent), (average.handedness < 0.0) ? -1.0f : 1.0f}
                }
            );
            result.status = Normal_command_status::copied;
            return result;
        }
        aligned_normal = normal;
    }

    // The selection entries are not read below: a fork adds one.
    std::vector<std::shared_ptr<Operation>> operations;
    std::vector<Corner_frame_edit>          edits;
    for (const Command_target& target : targets) {
        result.message = make_edits(target, command, options, copied_frame, aligned_normal, edits);
        if (!result.message.empty()) {
            return result;
        }
        if (edits.empty()) {
            continue;
        }
        std::shared_ptr<Operation> operation = make_set_corner_frames_operation(
            context, target.mesh, target.primitive_index, edits, Shared_geometry_edit::geometry_edit_mode, c_str(command), result.message
        );
        if (!operation) {
            return result;
        }
        operations.push_back(std::move(operation));
        result.changed_corners += edits.size();
    }
    result.changed_meshes = operations.size();
    if (operations.empty()) {
        result.status  = Normal_command_status::unchanged;
        result.message = get_unchanged_message(command);
        return result;
    }
    result.status    = Normal_command_status::queued;
    result.operation = (operations.size() == 1)
        ? operations.front()
        : std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations), .description = c_str(command)});
    return result;
}

} // namespace editor
