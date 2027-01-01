#include "transform/mesh_edit_target.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "operations/fork_geometry_operation.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "operations/operation_stack.hpp"
#include "operations/set_geometry_attribute_operation.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_primitive/primitive.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

namespace editor {

auto Mesh_edit_target::get_render_shape() const -> std::shared_ptr<erhe::primitive::Primitive_render_shape>
{
    const std::shared_ptr<erhe::scene::Mesh> locked_mesh = mesh.lock();
    if (!locked_mesh) {
        return {};
    }
    const std::vector<erhe::scene::Mesh_primitive>& primitives = locked_mesh->get_primitives();
    if ((primitive_index >= primitives.size()) || !primitives[primitive_index].primitive) {
        return {};
    }
    return primitives[primitive_index].primitive->render_shape;
}

auto Mesh_edit_target::is_geometry_replaced() const -> bool
{
    if (mesh.expired()) {
        return false; // removed: there is no mesh to keep an edit from
    }
    const std::shared_ptr<erhe::primitive::Primitive_render_shape> render_shape = get_render_shape();
    return !render_shape || (render_shape->get_geometry_const() != geometry);
}

void Mesh_edit_target::begin_hold()
{
    const std::shared_ptr<erhe::scene::Mesh> locked_mesh = mesh.lock();
    if (locked_mesh) {
        held_primitive = locked_mesh->begin_optimized_variant_edit(primitive_index);
    }
}

void Mesh_edit_target::end_hold()
{
    if (held_primitive) {
        held_primitive->release_optimization_hold();
        held_primitive.reset();
    }
}

void Mesh_edit_target::replace_primitive(App_context& context, const erhe::scene::Mesh_primitive& mesh_primitive)
{
    const std::shared_ptr<erhe::scene::Mesh> locked_mesh = mesh.lock();
    if (!locked_mesh) {
        return;
    }
    std::vector<erhe::scene::Mesh_primitive> primitives = locked_mesh->get_primitives();
    if (primitive_index >= primitives.size()) {
        return;
    }
    primitives[primitive_index] = mesh_primitive;
    if (locked_mesh->get_item_host() != nullptr) {
        swap_mesh_primitives(locked_mesh, primitives);
    } else {
        locked_mesh->set_primitives(primitives); // removed from its scene during the edit
    }
    if (held_primitive) {
        end_hold();
        begin_hold();
    }
    if (context.mesh_component_selection_tool != nullptr) {
        context.mesh_component_selection_tool->on_edited_primitive_replaced(locked_mesh, primitive_index);
    }
}

void Mesh_edit_target::fork_if_shared(App_context& context)
{
    const std::shared_ptr<erhe::scene::Mesh>                              locked_mesh  = mesh.lock();
    const std::shared_ptr<erhe::primitive::Primitive_render_shape> render_shape = get_render_shape();
    if (
        forked || !locked_mesh || !render_shape || !geometry ||
        (context.editor_settings->geometry_edit_mode != Geometry_edit_mode::fork) ||
        !is_geometry_shared(context, *locked_mesh, *geometry)
    ) {
        return;
    }
    const std::optional<Geometry_fork> made_fork = make_geometry_fork(context, locked_mesh, primitive_index);
    if (!made_fork.has_value()) {
        refuse(context, c_primitive_build_refusal);
        return;
    }
    const Geometry_fork& fork = made_fork.value();
    fork_before = fork.before;
    fork_after  = fork.after;
    replace_primitive(context, fork_after);
    geometry = fork.geometry;
    forked   = true;
}

void Mesh_edit_target::refuse(App_context& context, const char* const reason)
{
    refused = true;
    context.operation_stack->note_refusal(fmt::format("Mesh component edit refused: {}", reason));
    context.imgui_windows->queue([&context]() { context.transform_tool->cancel_replaced_component_edit(); });
}

auto Mesh_edit_target::make_fork_operation() const -> std::shared_ptr<Operation>
{
    if (!forked) {
        return {};
    }
    return std::make_shared<Fork_geometry_operation>(
        Fork_geometry_operation::Parameters{
            .mesh            = mesh.lock(),
            .primitive_index = primitive_index,
            .before          = fork_before,
            .after           = fork_after,
            .description     = {},
            .content         = Fork_content::same_elements
        }
    );
}

void Mesh_edit_target::end_cancelled(App_context& context, const erhe::scene::Mesh_primitive* const before)
{
    const std::shared_ptr<erhe::scene::Mesh> locked_mesh = mesh.lock();
    const bool                               is_replaced = is_geometry_replaced();
    end_hold();
    if (is_replaced) {
        return;
    }
    if (locked_mesh && (before != nullptr)) {
        if (before == &fork_before) {
            carry_component_selection(context, locked_mesh, primitive_index, geometry, fork_before.primitive->render_shape->get_geometry_const());
        }
        replace_primitive(context, *before);
    }
    if (!locked_mesh) {
        return;
    }
    // The hold dropped the optimized variant and kept a finalize that ran meanwhile from its builds.
    const std::vector<Retained_mesh_primitives> shown{Retained_mesh_primitives{.mesh = locked_mesh, .primitives = locked_mesh->get_primitives()}};
    if (needs_finalize(context, shown, make_geometry_edit_build_info(context, *locked_mesh))) {
        kickoff_deferred_finalize(context, locked_mesh);
    }
}

auto is_nontrivial_delta(const glm::mat4& m) -> bool
{
    const glm::mat4 id{1.0f};
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (std::abs(m[c][r] - id[c][r]) > 1e-6f) {
                return true;
            }
        }
    }
    return false;
}

auto is_resolved_travel(const glm::mat4& world_delta, const glm::mat4& from, const glm::mat4& to) -> bool
{
    const glm::mat4 id{1.0f};
    for (int c = 0; c < 3; ++c) {
        for (int r = 0; r < 4; ++r) {
            if (std::abs(world_delta[c][r] - id[c][r]) > 1e-6f) {
                return true;
            }
        }
    }
    constexpr float c_last_places = 4.0f; // the delta is a product of two matrices at these places
    const float     place         = std::max(glm::length(glm::vec3{from[3]}), glm::length(glm::vec3{to[3]}));
    const float     resolved      = std::max(1e-6f, c_last_places * std::numeric_limits<float>::epsilon() * place);
    return glm::length(glm::vec3{world_delta[3]}) > resolved;
}

auto get_mean_scale(const glm::mat4& world_from_node) -> float
{
    return std::cbrt(std::abs(glm::determinant(glm::mat3{world_from_node})));
}

auto make_frame_rotation_normal_up(const glm::vec3 normal_ws, const glm::vec3 tangent_ws) -> glm::quat
{
    const glm::vec3 y = glm::normalize(normal_ws);
    glm::vec3       x = tangent_ws - glm::dot(tangent_ws, y) * y;
    if (glm::length(x) < 1e-6f) {
        const glm::vec3 fallback = erhe::math::min_axis<float>(y);
        x = fallback - glm::dot(fallback, y) * y;
    }
    x = glm::normalize(x);
    const glm::vec3 z = glm::cross(x, y);
    return glm::quat_cast(glm::mat3{x, y, z});
}

} // namespace editor
