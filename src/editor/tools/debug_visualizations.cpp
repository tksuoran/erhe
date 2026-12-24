#include "tools/debug_visualizations.hpp"
#include "tools/curve_tool.hpp"
#include "editor_item_bits.hpp"

#include "config/generated/debug_visualizations_settings.hpp"
#include "config/generated/debug_visualizations_style.hpp"
#include "config/generated/editor_settings_config.hpp"

#include "animation/scene_animation.hpp"
#include "app_context.hpp"
#include "operations/operation_stack.hpp"
#include "operations/scene_settings_operation.hpp"
#include "app_message_bus.hpp"
#include "app_rendering.hpp"
#include "app_settings.hpp"
#include "editor_log.hpp"
#include "game/character_input.hpp"
#include "game/scene_characters.hpp"
#include "scene/shadow_fit_debug.hpp"
#include "renderers/lightmap_baker.hpp"
#include "renderers/render_context.hpp"
#include "renderers/render_settings.hpp"
#include "renderers/programs.hpp"
#include "rendergraph/shadow_render_node.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/node_raytrace.hpp"
#include "scene/rig_properties.hpp"
#include "scene/scene_root.hpp"
#include "schematic/schematic_handle_tool.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "tools/bone_visualization.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/selection_tool.hpp"
#include "level/kit_connector_indicators.hpp"
#include "level/kit_layout_outline.hpp"
#include "level/kit_connector_snap.hpp"
#include "level/kit_piece_handle_tool.hpp"
#include "level/level_kits.hpp"
#include "transform/transform_tool.hpp"
#include "windows/pvs_window.hpp"

#include "erhe_utility/bit_helpers.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_scene/pvs_database.hpp"
#include "erhe_graphics/texture_heap.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_log/log_glm.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_raytrace/iinstance.hpp"
#include "erhe_renderer/debug_renderer.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/curve.hpp"
#include "erhe_scene/layout.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/mesh_raytrace.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene_renderer/texel_renderer.hpp"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include "erhe_physics/idebug_draw.hpp"
#include "erhe_physics/iworld.hpp"

#include <geogram/mesh/mesh_geometry.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

using erhe::geometry::Mesh_attributes;
using erhe::geometry::get_pointf;
using erhe::geometry::to_glm_vec3;
using erhe::geometry::mesh_facet_normalf;

namespace editor {

using glm::mat4;
using glm::vec3;
using glm::vec4;
using Trs_transform = erhe::scene::Trs_transform;

namespace {

[[nodiscard]] auto sign(const float x) -> float { return x < 0.0f ? -1.0f : 1.0f; }

constexpr vec3 clip_min_corner{-1.0f, -1.0f, 0.0f};
constexpr vec3 clip_max_corner{ 1.0f,  1.0f, 1.0f};
constexpr vec3 O              { 0.0f };
constexpr vec3 axis_x         { 1.0f,  0.0f, 0.0f};
constexpr vec3 axis_y         { 0.0f,  1.0f, 0.0f};
constexpr vec3 axis_z         { 0.0f,  0.0f, 1.0f};

[[nodiscard]] auto should_visualize(const Visualization_mode mode, const bool is_selected, const bool is_hovered)
{
    if (mode == Visualization_mode::all) {
        return true;
    }
    if (is_selected && (mode == Visualization_mode::selected)) {
        return true;
    }
    if (is_hovered && (mode == Visualization_mode::hovered)) {
        return true;
    }
    return false;
}

[[nodiscard]] auto should_visualize(const Visualization_mode mode, const std::shared_ptr<erhe::Item_base>& item)
{
    return should_visualize(mode, item->is_selected(), editor::is_hovered(*item));
}

[[nodiscard]] auto should_visualize(const Visualization_mode mode, const erhe::Item_base* const item)
{
    return should_visualize(mode, item->is_selected(), editor::is_hovered(*item));
}

// Whether the line of sight from eye through point passes through the finite
// cone (apex, unit axis, cosine of the half angle, length range): the point
// is then seen inside the cone.
[[nodiscard]] auto sight_line_hits_cone(
    const glm::vec3& eye,
    const glm::vec3& point,
    const glm::vec3& apex,
    const glm::vec3& axis,
    const float      cos_half,
    const float      range
) -> bool
{
    const glm::vec3 v  = point - eye;
    const glm::vec3 w  = eye - apex;
    const float     c2 = cos_half * cos_half;
    const auto axial_in_range = [&](const float t) -> bool {
        const float axial = glm::dot(w + (t * v), axis);
        return (axial >= 0.0f) && (axial <= range);
    };
    const float w_axial = glm::dot(w, axis);
    if ((w_axial >= 0.0f) && (w_axial <= range) && ((w_axial * w_axial) >= (c2 * glm::dot(w, w)))) {
        return true; // the eye is inside the cone
    }
    // (axial)^2 = c2 |x|^2 along x(t) = w + t v: a quadratic in t.
    const float v_axial = glm::dot(v, axis);
    const float qa = (v_axial * v_axial) - (c2 * glm::dot(v, v));
    const float qb = 2.0f * ((w_axial * v_axial) - (c2 * glm::dot(w, v)));
    const float qc = (w_axial * w_axial) - (c2 * glm::dot(w, w));
    if (std::abs(qa) < 1.0e-12f) {
        if (std::abs(qb) < 1.0e-12f) {
            return false;
        }
        const float t = -qc / qb;
        return (t > 0.0f) && axial_in_range(t);
    }
    const float discriminant = (qb * qb) - (4.0f * qa * qc);
    if (discriminant < 0.0f) {
        return false;
    }
    const float root = std::sqrt(discriminant);
    for (const float t : { (-qb - root) / (2.0f * qa), (-qb + root) / (2.0f * qa) }) {
        if ((t > 0.0f) && axial_in_range(t)) {
            return true;
        }
    }
    return false;
}

}

auto Debug_visualizations::skins_shown(const Debug_visualizations_settings& settings, Scene_root& scene_root) -> bool
{
    if (settings.skins == Visualization_mode::off) {
        return false;
    }
    if (settings.skins == Visualization_mode::all) {
        return true;
    }
    // selected / hovered: a skin qualifies when its mesh or any of its joints
    // carries the flag - the same skin-level aggregation the skeleton line
    // drawing uses (in bone selection mode the flags land on joint nodes).
    for (erhe::scene::Mesh_layer* layer : scene_root.layers().mesh_layers()) {
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : layer->meshes) {
            if (!mesh->skin) {
                continue;
            }
            bool selected = mesh->is_selected();
            bool hovered  = editor::is_hovered(*mesh);
            for (const std::shared_ptr<erhe::scene::Node>& joint : mesh->skin->skin_data.joints) {
                if (joint) {
                    selected = selected || joint->is_selected();
                    hovered  = hovered  || editor::is_hovered(*joint);
                }
            }
            if (should_visualize(settings.skins, selected, hovered)) {
                return true;
            }
        }
    }
    return false;
}

void Debug_visualizations::read_config(const Debug_visualizations_settings& settings)
{
    m_settings = settings;
}

void Debug_visualizations::write_config(Debug_visualizations_settings& settings) const
{
    settings = m_settings;
}
auto Debug_visualizations::get_selected_camera(const Render_context& render_context) -> std::shared_ptr<erhe::scene::Camera>
{
    const auto* scene     = render_context.get_scene();
    const auto& selection = render_context.app_context.selection->get_selected_items();

    for (const auto& item : selection) {
        const auto& node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (node) {
            if (node->get_scene() != scene) {
                continue;
            }
            // A Camera is a prim (doc/erhe/usd_compatibility_design.md C5): the
            // selected item itself, or a camera child of it.
            const std::shared_ptr<erhe::scene::Camera> camera = erhe::scene::get_camera(node.get());
            if (camera) {
                return camera;
            }
        }
    }

    return {};
}

void Debug_visualizations::mesh_visualization(const Render_context& render_context, erhe::scene::Mesh* mesh)
{
    const Debug_visualizations_style& style = render_context.app_context.editor_settings->debug_visualizations_style;
    if (mesh == nullptr) {
        return;
    }
    erhe::renderer::Primitive_renderer line_renderer = render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});

    const erhe::scene::Node* const node = mesh;

    const auto* camera_node = render_context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }

    std::shared_ptr<erhe::scene::Camera> selected_camera  = get_selected_camera(render_context);
    std::shared_ptr<erhe::scene::Camera> context_camera   = render_context.scene_view.get_camera();
    std::shared_ptr<erhe::scene::Camera> used_camera      = selected_camera ? selected_camera : context_camera;
    erhe::scene::Node*                   used_camera_node = used_camera ? used_camera.get() : nullptr;

    Trs_transform camera_world_from_node_transform = (used_camera_node != nullptr)
        ? used_camera_node->world_from_node_transform()
        : Trs_transform{};

    // A skinned mesh is posed entirely by its joints and glTF requires its own
    // node transform to be ignored, so the per-primitive rest-pose volumes drawn
    // below - in node space, under world_from_node() - bound nothing that is on
    // screen. Draw the posed world box for the whole mesh instead. There is no
    // posed equivalent of the bounding sphere, so the box is always used here.
    // Falls through to the legacy path when the primitives carry no per-joint
    // rest bounds and no posed box can be derived.
    if (mesh->skin) {
        const erhe::math::Aabb skinned_aabb = mesh->get_skinned_aabb_world();
        if (skinned_aabb.is_valid_3d()) {
            const glm::vec3 gap{m_settings.gap};
            m_selection_bounding_volume.add_box(glm::mat4{1.0f}, skinned_aabb.min, skinned_aabb.max);
            if (m_settings.selection_parts) {
                line_renderer.set_thickness(style.selection_major_width);
                line_renderer.add_cube(
                    glm::mat4{1.0f},
                    style.selection_major_color,
                    skinned_aabb.min - gap,
                    skinned_aabb.max + gap
                );
            }
            return;
        }
    }

    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
        const erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
        if (!primitive.render_shape) {
            continue;
        }
        const erhe::primitive::Buffer_mesh& buffer_mesh = primitive.render_shape->get_renderable_mesh();

        const float box_volume    = buffer_mesh.bounding_box.volume();
        const float sphere_volume = buffer_mesh.bounding_sphere.volume();
        //const bool  smallest_visualization = !m_viewport_config->selection_bounding_box && !m_viewport_config->selection_bounding_sphere;
        const bool  box_smaller   = box_volume < sphere_volume;

        if (box_smaller) {
            m_selection_bounding_volume.add_box(
                node->world_from_node(),
                buffer_mesh.bounding_box.min,
                buffer_mesh.bounding_box.max
            );
        } else {
            m_selection_bounding_volume.add_sphere(
                node->world_from_node(),
                buffer_mesh.bounding_sphere.center,
                buffer_mesh.bounding_sphere.radius
            );
        }

        if (m_settings.selection_parts) {
            if (m_settings.selection_box || (box_smaller && !m_settings.selection_sphere)) {
                line_renderer.set_thickness(style.selection_major_width);
                line_renderer.add_cube(
                    node->world_from_node(),
                    style.selection_major_color,
                    buffer_mesh.bounding_box.min - glm::vec3{m_settings.gap, m_settings.gap, m_settings.gap},
                    buffer_mesh.bounding_box.max + glm::vec3{m_settings.gap, m_settings.gap, m_settings.gap}
                );
            }
            if (m_settings.selection_sphere || (!box_smaller && !m_settings.selection_box)) {
                if (used_camera) {
                    line_renderer.add_sphere(
                        node->world_from_node_transform(),
                        style.selection_major_color,
                        style.selection_minor_color,
                        style.selection_major_width,
                        style.selection_minor_width,
                        buffer_mesh.bounding_sphere.center,
                        buffer_mesh.bounding_sphere.radius + m_settings.gap,
                        &camera_world_from_node_transform,
                        style.sphere_step_count
                    );
                }
            }
        }
    }
}

void Debug_visualizations::skin_visualization(const Render_context& render_context, erhe::scene::Skin& skin)
{
    ERHE_PROFILE_FUNCTION();

    const Debug_visualizations_style& style = render_context.app_context.editor_settings->debug_visualizations_style;

    // Bones typically sit inside the skinned mesh, so without x-ray the whole
    // visualization renders with the dim hidden-line blend. The x-ray bucket
    // draws occluded parts at full strength; the bone colors' alpha remains
    // the user-facing visibility control.
    erhe::renderer::Primitive_renderer line_renderer = render_context.get(
        erhe::renderer::Debug_renderer_config{
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = true,
            .draw_hidden       = true,
            .xray              = style.skin_bone_xray
        }
    );

    const auto* camera_node = render_context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }

    std::shared_ptr<erhe::scene::Camera> selected_camera  = get_selected_camera(render_context);
    std::shared_ptr<erhe::scene::Camera> context_camera   = render_context.scene_view.get_camera();
    std::shared_ptr<erhe::scene::Camera> used_camera      = selected_camera ? selected_camera : context_camera;
    erhe::scene::Node*                   used_camera_node = used_camera ? used_camera.get() : nullptr;

    Trs_transform camera_world_from_node_transform = (used_camera_node != nullptr)
        ? used_camera_node->world_from_node_transform()
        : Trs_transform{};

    line_renderer.set_thickness(style.skin_bone_width);

    for (std::size_t i = 0, end_i = skin.skin_data.joints.size(); i < end_i; ++i) {
        const auto& joint = skin.skin_data.joints[i];
        if (!joint) {
            continue;
        }
        const mat4 world_from_joint = joint->world_from_node();

        // A hovered / selected bone reads in its own color in the line style
        // too, so bone selection is legible without switching to solid bones.
        // Hover wins over selection, as it does for content meshes; else the
        // bone's own Rig.display_color (skeleton_editing.md R17), else the
        // style's colors alternating with depth.
        const std::optional<vec3> display_color = get_bone_display_color(*joint);
        line_renderer.set_line_color(
            editor::is_hovered(*joint)          ? style.bone_hover_color            :
            joint->is_selected()         ? style.bone_selected_color         :
            display_color.has_value()    ? glm::vec4{display_color.value(), 1.0f} :
            (((joint->get_depth() % 2) == 0) ? style.skin_bone_color_a : style.skin_bone_color_b)
        );
        // Head at the joint origin, tail at the bone's Rig.tail
        // (doc/plans/rigging/skeleton_editing.md R3) - the shape the bone
        // proxies were last built from, so the two styles agree.
        const vec3 a = vec3{joint->position_in_world()};
        const vec3 tail_local = (render_context.app_context.bone_visualization != nullptr)
            ? render_context.app_context.bone_visualization->get_bone_tail(*joint)
            : vec3{0.0f, 1.0f, 0.0f};
        const vec3 b = vec3{world_from_joint * glm::vec4{tail_local, 1.0f}};

        // For linear blend skinning, matrices to be used on the shader would be:
        //const mat4  joint_from_bind  = skin->skin_data.inverse_bind_matrices[i];
        //const mat4  world_from_bind  = world_from_joint * joint_from_bind;
        // The bone's Rig.display_shape (R17): a stick is the head-tail line,
        // a box the prism around it, octahedral the octahedron below.
        const Bone_display_shape shape = joint->get_value(Rig::display_shape_property());
        if (shape == Bone_display_shape::stick) {
            line_renderer.add_lines( {{ a, b }} );
            continue;
        }
        float side_length = 0.1f * glm::distance(a, b);
        vec3 joint_local_axis_x = joint->transform_direction_from_local_to_world(axis_x);
        vec3 joint_local_axis_z = joint->transform_direction_from_local_to_world(axis_z);
        if (shape == Bone_display_shape::box) {
            const vec3 dx = side_length * joint_local_axis_x;
            const vec3 dz = side_length * joint_local_axis_z;
            const std::array<vec3, 4> head_ring{a + dx + dz, a - dx + dz, a - dx - dz, a + dx - dz};
            const std::array<vec3, 4> tail_ring{b + dx + dz, b - dx + dz, b - dx - dz, b + dx - dz};
            for (std::size_t k = 0; k < 4; ++k) {
                const std::size_t next = (k + 1) % 4;
                line_renderer.add_lines( {{ head_ring[k], head_ring[next] }} );
                line_renderer.add_lines( {{ tail_ring[k], tail_ring[next] }} );
                line_renderer.add_lines( {{ head_ring[k], tail_ring[k]    }} );
            }
            continue;
        }
        vec3 mid_point = glm::mix(a, b, 0.1f);
        vec3 m1 = mid_point + side_length * joint_local_axis_x;
        vec3 m2 = mid_point + side_length * joint_local_axis_z;
        vec3 m3 = mid_point - side_length * joint_local_axis_x;
        vec3 m4 = mid_point - side_length * joint_local_axis_z;
        line_renderer.add_lines( {{ a,  m1 }} );
        line_renderer.add_lines( {{ a,  m2 }} );
        line_renderer.add_lines( {{ a,  m3 }} );
        line_renderer.add_lines( {{ a,  m4 }} );
        line_renderer.add_lines( {{ b,  m1 }} );
        line_renderer.add_lines( {{ b,  m2 }} );
        line_renderer.add_lines( {{ b,  m3 }} );
        line_renderer.add_lines( {{ b,  m4 }} );
        line_renderer.add_lines( {{ m1, m2 }} );
        line_renderer.add_lines( {{ m2, m3 }} );
        line_renderer.add_lines( {{ m3, m4 }} );
        line_renderer.add_lines( {{ m4, m1 }} );
    }
}

void Debug_visualizations::mesh_primitive_boxes_visualization(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    const Debug_visualizations_style& style = context.app_context.editor_settings->debug_visualizations_style;
    const std::shared_ptr<Scene_root>& scene_root = context.scene_view.get_scene_root();
    if (!scene_root) {
        return;
    }

    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    line_renderer.set_thickness(style.mesh_primitive_box_width);

    for (erhe::scene::Mesh_layer* layer : scene_root->layers().mesh_layers()) {
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : layer->meshes) {
            if (!mesh) {
                continue;
            }
            const erhe::scene::Node* node = mesh.get();
            if (node == nullptr) {
                continue;
            }
            for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                const erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
                if (!primitive.render_shape) {
                    continue;
                }
                // A skinned mesh is posed entirely by its joints (glTF ignores the
                // mesh node's transform), so the rest-pose box drawn below would
                // sit frozen in the bind pose while animation plays. Draw the
                // posed per-primitive box instead - the same bounds the shadow
                // caster culling sees through Mesh::get_aabb_world(). Falls
                // through to the rest-pose box when the primitive carries no
                // joint bounds.
                if (mesh->skin) {
                    const erhe::math::Aabb posed_box = mesh->get_skinned_primitive_aabb_world(primitive);
                    if (posed_box.is_valid_3d()) {
                        line_renderer.add_cube(glm::mat4{1.0f}, style.mesh_primitive_box_color, posed_box.min, posed_box.max);
                        continue;
                    }
                }

                const erhe::math::Aabb& box = primitive.render_shape->get_renderable_mesh().bounding_box;
                if (!box.is_valid_3d()) {
                    continue;
                }
                line_renderer.add_cube(node->world_from_node(), style.mesh_primitive_box_color, box.min, box.max);
            }
        }
    }
}

void Debug_visualizations::bone_boxes_visualization(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    const Debug_visualizations_style& style = context.app_context.editor_settings->debug_visualizations_style;
    const std::shared_ptr<Scene_root>& scene_root = context.scene_view.get_scene_root();
    if (!scene_root) {
        return;
    }

    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    line_renderer.set_thickness(style.bone_box_width);

    // Per-joint rest-pose bounds posed by the joints' current world transforms -
    // the same boxes get_skinned_aabb_world() bounds a GPU-skinned mesh with.
    for (erhe::scene::Mesh_layer* layer : scene_root->layers().mesh_layers()) {
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : layer->meshes) {
            if (!mesh || !mesh->skin) {
                continue;
            }
            const erhe::scene::Skin_data& skin_data = mesh->skin->skin_data;
            for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                const erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
                if (!primitive.render_shape) {
                    continue;
                }
                const std::vector<erhe::math::Aabb>& joint_boxes = primitive.render_shape->get_renderable_mesh().joint_bounding_boxes;
                const std::size_t end = std::min(joint_boxes.size(), skin_data.joints.size());
                for (std::size_t i = 0; i < end; ++i) {
                    const erhe::math::Aabb& joint_box = joint_boxes[i];
                    if (!joint_box.is_valid_3d()) {
                        continue; // joint influences no vertex of this primitive
                    }
                    // Same matrix the renderer poses vertices with (Joint_buffer).
                    const std::optional<glm::mat4> world_from_bind = skin_data.get_world_from_bind(i);
                    if (!world_from_bind.has_value()) {
                        continue;
                    }
                    line_renderer.add_cube(world_from_bind.value(), style.bone_box_color, joint_box.min, joint_box.max);
                }
            }
        }
    }
}

void Debug_visualizations::light_visualization(
    const Render_context&                render_context,
    std::shared_ptr<erhe::scene::Camera> selected_camera,
    const erhe::scene::Light*            light
)
{
    ERHE_PROFILE_FUNCTION();

    const Light_visualization_context light_context{
        .render_context   = render_context,
        .selected_camera  = selected_camera,
        .light            = light,
        .light_color      = glm::vec4{light->get_color(), 1.0f}
    };

    const Debug_visualizations_style& style = render_context.app_context.editor_settings->debug_visualizations_style;
    const bool spot_cone  = has_spot_cone(*light);
    const bool point_like =
        (light->get_light_type() == erhe::scene::Light_type::point) ||
        ((light->get_light_type() == erhe::scene::Light_type::spot) && !spot_cone);
    if (!spot_cone || style.spot_light_ring) {
        light_ray_ring(light_context);
    }
    if (spot_cone && style.spot_light_cone) {
        spot_light_cone(light_context);
    }
    if (spot_cone && style.spot_light_cylinder) {
        spot_light_cylinder(light_context);
    }
    if (point_like && style.point_light_range_sphere && (light->get_range() > 0.0f)) {
        point_light_range_sphere(light_context);
    }
    if ((light->get_light_type() == erhe::scene::Light_type::directional) && (m_settings.frustum_box || m_settings.frustum_planes)) {
        directional_light_visualization(light_context);
    }
}

void Debug_visualizations::directional_light_visualization(const Light_visualization_context& context)
{
    const Debug_visualizations_style& style = context.render_context.app_context.editor_settings->debug_visualizations_style;
    const auto shadow_render_node = context.render_context.app_context.app_rendering->get_shadow_node_for_view(context.render_context.scene_view);
    if (!shadow_render_node) {
        return;
    }

    // The light projections of the last rendered frame (the viewports record
    // their tools in M2, before this frame's render phase), or of this frame
    // for the headset, which records its tools in the render phase after its
    // shadow node executed.
    const Shadow_frame_result* const shadow_result = shadow_render_node->get_frame_result(context.render_context.app_context.get_results_frame_index());
    if (shadow_result == nullptr) {
        return;
    }

    auto&                              render_context = context.render_context;
    erhe::renderer::Primitive_renderer line_renderer  = render_context.get({erhe::graphics::Primitive_type::line, 3, true, true});
    const erhe::scene_renderer::Light_projections& light_projections = shadow_result->light_projections;
    const auto* light                       = context.light;
    const auto  light_projection_transforms = light_projections.get_light_projection_transforms_for_light_id(light->get_id());

    if (light_projection_transforms == nullptr) {
        return;
    }

    const glm::mat4 world_from_light_clip   = light_projection_transforms->clip_from_world.get_inverse_matrix();

    line_renderer.set_thickness(style.light_line_width);

    if (m_settings.frustum_box) {
        line_renderer.add_cube(
            world_from_light_clip,
            context.light_color,
            clip_min_corner,
            clip_max_corner
        );
    }

    if (m_settings.frustum_planes) {
        const glm::mat4 clip_from_world = light_projection_transforms->clip_from_world.get_matrix();
        std::array<glm::vec4, 6> planes = erhe::math::extract_frustum_planes(clip_from_world, 0.0f, 1.0f);
        for (const glm::vec4& plane : planes) {
            line_renderer.add_plane(context.light_color, plane);
        }
    }
}

void Debug_visualizations::shadow_frustum_fit_visualization(const Render_context& context)
{
    const Debug_visualizations_style& style = context.app_context.editor_settings->debug_visualizations_style;
    ERHE_PROFILE_FUNCTION();

    // Tight shadow frustum fit intermediates; collected per light only when
    // the Shadow Frustum Fit setting "Collect Debug Data" is enabled. Each
    // element has its own toggle in the Shadow Fit group of this window.
    // Gated only by m_settings.shadow_fit_debug - independent of the lights
    // visualization mode (which gates light_visualization()) and of
    // m_settings.shadow_debug (which gates the shadow texel visualization).
    const auto shadow_render_node = context.app_context.app_rendering->get_shadow_node_for_view(context.scene_view);
    if (!shadow_render_node) {
        // Diagnostics: on the headset this means no Shadow_render_node
        // is registered for the headset Scene_view, so the fit viz cannot run.
        if (m_dbg_last_node_found) {
            m_dbg_last_node_found = false;
            log_debug_visualization->info("Shadow fit viz: no shadow render node for this view - skipping");
        }
        return;
    }

    // The fit of the last rendered frame, or of this frame in the render
    // phase (see directional_light_visualization).
    const Shadow_frame_result* const shadow_result = shadow_render_node->get_frame_result(context.app_context.get_results_frame_index());
    if (shadow_result == nullptr) {
        return;
    }

    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 3, true, true});
    const erhe::scene_renderer::Light_projections& light_projections = shadow_result->light_projections;

    // One-shot dump of the whole fit debug geometry (all lights) to the log,
    // triggered by the imgui() button. Consumed here so it fires once.
    if (m_shadow_fit_dump_requested) {
        m_shadow_fit_dump_requested = false;
        log_debug_visualization->info("Shadow fit debug dump:\n{}", dump_shadow_fit_debug(light_projections).dump(2));
    }

    const std::vector<erhe::scene::Light_projection_transforms>&    transforms     = light_projections.light_projection_transforms;
    const std::vector<erhe::scene::Shadow_frustum_fit_debug_data>&  fit_debug_data = light_projections.fit_debug_data;

    // The fit - and the per-caster affecting / culled classification - is per
    // light, so visualize the single light selected in imgui(). Fall back to
    // the first light with valid fit debug data when nothing is selected (or
    // the selection has no valid fit this frame).
    const std::shared_ptr<erhe::scene::Light> selected_light = m_shadow_fit_light.lock();
    const erhe::scene::Shadow_frustum_fit_debug_data* fit_debug_ptr = nullptr;
    const erhe::scene::Light_snapshot*                resolved_light = nullptr;
    const std::size_t light_count = (transforms.size() < fit_debug_data.size()) ? transforms.size() : fit_debug_data.size();
    for (std::size_t i = 0; i < light_count; ++i) {
        if (!fit_debug_data[i].valid) {
            continue;
        }
        if (selected_light && (transforms[i].light != nullptr) && (transforms[i].light->get_id() == selected_light->get_id())) {
            fit_debug_ptr  = &fit_debug_data[i];
            resolved_light = transforms[i].light;
            break;
        }
        if (fit_debug_ptr == nullptr) {
            fit_debug_ptr  = &fit_debug_data[i]; // first valid entry, used unless the selected light is found
            resolved_light = transforms[i].light;
        }
    }

    // Diagnostics: a one line gating summary, logged only when the boolean
    // state changes. Reveals whether the fit produced valid debug data at all
    // and the sizes the per element toggles draw from (a valid fit but empty
    // shadow_volume_planes / caster_boxes means fit_to_casters did not run).
    {
        const bool        fit_valid        = (fit_debug_ptr != nullptr) && fit_debug_ptr->valid;
        const bool        corners_valid    = (fit_debug_ptr != nullptr) && fit_debug_ptr->view_frustum_corners_valid;
        const std::size_t volume_plane_n   = (fit_debug_ptr != nullptr) ? fit_debug_ptr->shadow_volume_planes.size() : 0;
        const std::size_t caster_box_n     = (fit_debug_ptr != nullptr) ? fit_debug_ptr->caster_boxes.size()         : 0;
        // Throttle on the boolean state only (node present, fit valid, corners
        // valid). The plane / caster counts oscillate every frame as the head
        // moves, so keying on them would log every frame; they are still
        // reported in the message for the transition that does fire.
        if (
            (m_dbg_last_node_found    != true)        ||
            (m_dbg_last_fit_valid     != fit_valid)   ||
            (m_dbg_last_corners_valid != corners_valid)
        ) {
            m_dbg_last_node_found      = true;
            m_dbg_last_fit_valid       = fit_valid;
            m_dbg_last_corners_valid   = corners_valid;
            log_debug_visualization->info(
                "Shadow fit viz: transforms={} fit_debug_data={} resolved_fit_valid={} corners_valid={} volume_planes={} caster_boxes={} light='{}'",
                transforms.size(),
                fit_debug_data.size(),
                fit_valid,
                corners_valid,
                volume_plane_n,
                caster_box_n,
                (resolved_light != nullptr) ? resolved_light->get_name() : std::string{"<none>"}
            );
        }
    }

    if (fit_debug_ptr == nullptr) {
        return;
    }
    {
        const erhe::scene::Shadow_frustum_fit_debug_data& fit_debug = *fit_debug_ptr;

        // Casters: classify every visible shadow caster against the selected
        // light's shadow caster volume F_shadow (the same test the fit applies
        // to its gathered casters - erhe::math::aabb_in_convex_volume), tag the
        // mesh with editor::Editor_item_flags::affects_shadow, and draw it in the affecting or
        // culled color. shadow_volume_planes is empty when fit_to_casters did
        // not run, in which case there is nothing to classify against.
        if (m_settings.shadow_fit_casters && !fit_debug.shadow_volume_planes.empty()) {
            const std::shared_ptr<Scene_root> scene_root = context.scene_view.get_scene_root();
            if (scene_root) {
                line_renderer.set_thickness(style.shadow_fit_casters_width);
                // Matches Shadow_renderer's shadow_filter (visible + shadow_cast).
                const uint64_t require_bits = erhe::Item_flags::visible | erhe::Item_flags::active | erhe::Item_flags::shadow_cast;
                for (erhe::scene::Mesh_layer* layer : scene_root->layers().mesh_layers()) {
                    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : layer->meshes) {
                        if (!mesh || ((mesh->get_flag_bits() & require_bits) != require_bits)) {
                            continue;
                        }
                        const erhe::math::Aabb aabb = mesh->get_aabb_world();
                        if (!aabb.is_valid_3d()) {
                            continue;
                        }
                        const bool affects = erhe::math::aabb_in_convex_volume(fit_debug.shadow_volume_planes, aabb);
                        mesh->set_flag_bits(editor::Editor_item_flags::affects_shadow, affects);
                        line_renderer.add_cube(
                            glm::mat4{1.0f},
                            affects ? style.shadow_fit_casters_color : style.shadow_fit_casters_culled_color,
                            aabb.min,
                            aabb.max
                        );
                    }
                }
            }
        }

        // Draws a convex hull as its unique triangle edges (each undirected
        // edge appears twice in the triangle list; the index-order tests keep
        // one of the two).
        const auto draw_hull_edges = [&line_renderer](const erhe::math::Convex_hull& hull, const glm::vec4& color, const float width) {
            for (const std::array<std::size_t, 3>& triangle : hull.triangle_indices) {
                const std::size_t i0 = triangle[0];
                const std::size_t i1 = triangle[1];
                const std::size_t i2 = triangle[2];
                if (i0 < i1) {
                    line_renderer.add_line(color, width, hull.points[i0], color, width, hull.points[i1]);
                }
                if (i1 < i2) {
                    line_renderer.add_line(color, width, hull.points[i1], color, width, hull.points[i2]);
                }
                if (i2 < i0) {
                    line_renderer.add_line(color, width, hull.points[i2], color, width, hull.points[i0]);
                }
            }
        };

        // Convex hull around the caster bounds, before clipping to F_shadow
        if (m_settings.shadow_fit_caster_hull) {
            draw_hull_edges(fit_debug.caster_hull, style.shadow_fit_caster_hull_color, style.shadow_fit_caster_hull_width);
        }

        // Step 1: view frustum (F_main, truncated to the shadow range) - the
        // region shadow receivers are filtered against.
        if (m_settings.shadow_fit_view_frustum && fit_debug.view_frustum_corners_valid) {
            const glm::vec4 color = style.shadow_fit_view_frustum_color;
            const float     width = style.shadow_fit_view_frustum_width;
            const std::array<glm::vec3, 8>& c = fit_debug.view_frustum_corners;
            // Corner order from erhe::math::extract_frustum_corners()
            constexpr std::array<std::array<std::size_t, 2>, 12> edges{{
                {0, 1}, {1, 3}, {3, 2}, {2, 0}, // near rectangle
                {4, 5}, {5, 7}, {7, 6}, {6, 4}, // far rectangle
                {0, 4}, {1, 5}, {2, 6}, {3, 7}  // connecting edges
            }};
            for (const std::array<std::size_t, 2>& edge : edges) {
                line_renderer.add_line(color, width, c[edge[0]], color, width, c[edge[1]]);
            }
        }

        // Step 2: shadow receivers - every visible content-mesh world AABB,
        // colored by whether it passes the view frustum filter (and so
        // contributes to the receiver-aware caster cull, fit_to_receivers) or
        // fails it. This is the same erhe::math::aabb_in_frustum filter
        // build_receiver_cull_planes applies, evaluated here independent of
        // whether fit_to_receivers is enabled.
        if (m_settings.shadow_fit_receivers && fit_debug.view_frustum_corners_valid) {
            const std::shared_ptr<Scene_root> scene_root = context.scene_view.get_scene_root();
            if (scene_root) {
                erhe::scene::Mesh_layer* const content_layer = scene_root->layers().content();
                if (content_layer != nullptr) {
                    line_renderer.set_thickness(style.shadow_fit_receivers_width);
                    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : content_layer->meshes) {
                        if (!mesh || !mesh->is_visible() || !mesh->is_active()) {
                            continue;
                        }
                        const erhe::math::Aabb aabb = mesh->get_aabb_world();
                        if (!aabb.is_valid_3d()) {
                            continue;
                        }
                        const bool passes = erhe::math::aabb_in_frustum(
                            fit_debug.view_frustum_planes, fit_debug.view_frustum_corners, aabb
                        );
                        line_renderer.add_cube(
                            glm::mat4{1.0f},
                            passes ? style.shadow_fit_receivers_color : style.shadow_fit_receivers_culled_color,
                            aabb.min,
                            aabb.max
                        );
                    }
                }
            }
        }

        // Receiver hull: convex hull of the receivers that intersect the view
        // frustum - the body extruded toward the light into the caster cull
        // volume (the receiver analogue of the caster hull). Drawn unclipped
        // (the raw receiver cluster hull) and/or clipped to the view frustum
        // (mirroring build_receiver_cull_planes: receivers only matter where
        // they are actually visible). Built from the same passing receivers as
        // the receiver boxes above, independent of whether fit_to_receivers is
        // enabled.
        if ((m_settings.shadow_fit_receiver_hull || m_settings.shadow_fit_receiver_hull_unclipped) && fit_debug.view_frustum_corners_valid) {
            const std::shared_ptr<Scene_root> scene_root = context.scene_view.get_scene_root();
            if (scene_root) {
                erhe::scene::Mesh_layer* const content_layer = scene_root->layers().content();
                if (content_layer != nullptr) {
                    std::vector<glm::vec3> receiver_points;
                    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : content_layer->meshes) {
                        if (!mesh || !mesh->is_visible() || !mesh->is_active()) {
                            continue;
                        }
                        const erhe::math::Aabb aabb = mesh->get_aabb_world();
                        if (!aabb.is_valid_3d() ||
                            !erhe::math::aabb_in_frustum(fit_debug.view_frustum_planes, fit_debug.view_frustum_corners, aabb)) {
                            continue;
                        }
                        const glm::vec3& a = aabb.min;
                        const glm::vec3& b = aabb.max;
                        receiver_points.push_back(glm::vec3{a.x, a.y, a.z});
                        receiver_points.push_back(glm::vec3{a.x, a.y, b.z});
                        receiver_points.push_back(glm::vec3{a.x, b.y, a.z});
                        receiver_points.push_back(glm::vec3{a.x, b.y, b.z});
                        receiver_points.push_back(glm::vec3{b.x, a.y, a.z});
                        receiver_points.push_back(glm::vec3{b.x, a.y, b.z});
                        receiver_points.push_back(glm::vec3{b.x, b.y, a.z});
                        receiver_points.push_back(glm::vec3{b.x, b.y, b.z});
                    }
                    if (receiver_points.size() >= 4) {
                        const erhe::math::Convex_hull hull = erhe::math::calculate_bounding_convex_hull(receiver_points);
                        if (m_settings.shadow_fit_receiver_hull_unclipped) {
                            draw_hull_edges(hull, style.shadow_fit_receiver_hull_unclipped_color, style.shadow_fit_receiver_hull_unclipped_width);
                        }
                        if (m_settings.shadow_fit_receiver_hull) {
                            // Clip the receiver hull to the view frustum.
                            // clip_convex_hull_points_to_frustum computes the
                            // complete convex intersection, then the clipped
                            // point set is re-hulled.
                            std::vector<glm::vec3> clipped = erhe::math::clip_convex_hull_points_to_frustum(hull, fit_debug.view_frustum_planes, fit_debug.view_frustum_corners);
                            if (clipped.size() >= 4) {
                                const erhe::math::Convex_hull clipped_hull = erhe::math::calculate_bounding_convex_hull(clipped);
                                draw_hull_edges(clipped_hull, style.shadow_fit_receiver_hull_color, style.shadow_fit_receiver_hull_width);
                            }
                        }
                    }
                }
            }
        }

        // Caster-cull volume planes: the convex polyhedron those half-spaces
        // bound. The volume is open toward the light (its light-facing cap is
        // the one missing plane), so a synthetic cap one shadow range beyond
        // the frustum toward the light is added only to bound it for display;
        // the cap's own orientation indicator is not drawn. Drawn as the
        // polyhedron's intersection edges and vertices, plus an add_plane()
        // orientation indicator at the center of each real plane's face.
        if (m_settings.shadow_fit_volume_planes &&
            !fit_debug.shadow_volume_planes.empty() &&
            fit_debug.view_frustum_corners_valid &&
            (resolved_light != nullptr))
        {
            const glm::vec4 color = style.shadow_fit_volume_planes_color;
            const float     width = style.shadow_fit_volume_planes_width;

            const glm::vec3 light_direction = resolved_light->get_light_frame().direction;
            const float     shadow_range    = light_projections.parameters.view_camera->get_shadow_range();
            float s_max = glm::dot(fit_debug.view_frustum_corners[0], light_direction);
            for (const glm::vec3& corner : fit_debug.view_frustum_corners) {
                const float s = glm::dot(corner, light_direction);
                if (s > s_max) {
                    s_max = s;
                }
            }

            const std::size_t      real_plane_count = fit_debug.shadow_volume_planes.size();
            std::vector<glm::vec4> capped_planes    = fit_debug.shadow_volume_planes;
            capped_planes.push_back(glm::vec4{-light_direction, s_max + shadow_range}); // synthetic cap

            const erhe::math::Convex_polyhedron polyhedron = erhe::math::convex_polyhedron_from_planes(capped_planes);

            line_renderer.set_thickness(width);
            for (const std::array<std::size_t, 2>& edge : polyhedron.edges) {
                line_renderer.add_line(color, width, polyhedron.vertices[edge[0]], color, width, polyhedron.vertices[edge[1]]);
            }

            const float marker = 0.05f * shadow_range;
            for (const glm::vec3& v : polyhedron.vertices) {
                line_renderer.add_line(color, width, v - marker * axis_x, color, width, v + marker * axis_x);
                line_renderer.add_line(color, width, v - marker * axis_y, color, width, v + marker * axis_y);
                line_renderer.add_line(color, width, v - marker * axis_z, color, width, v + marker * axis_z);
            }

            // Orientation indicator at each real plane's face center (skip the
            // synthetic cap, the last plane).
            for (std::size_t p = 0; (p < real_plane_count) && (p < polyhedron.face_vertices.size()); ++p) {
                const std::vector<std::size_t>& face = polyhedron.face_vertices[p];
                if (face.size() < 3) {
                    continue;
                }
                glm::vec3 centroid{0.0f};
                for (const std::size_t vi : face) {
                    centroid += polyhedron.vertices[vi];
                }
                centroid /= static_cast<float>(face.size());
                line_renderer.add_plane_indicator(color, centroid, glm::vec3{fit_debug.shadow_volume_planes[p]});
            }
        }

        // Far plane hull: the receiver silhouette (the 2D hull of the clipped
        // receiver hull projected along the light onto the flat far cap, lifted
        // back to 3D) the receiver caster-cull volume side planes are swept from.
        // Drawn directly from the stored polygon (not via
        // convex_polyhedron_from_planes), so it shows the silhouette the fit
        // actually built, independent of the volume reconstruction.
        if (m_settings.shadow_fit_far_plane_hull && (fit_debug.receiver_far_plane_hull.size() >= 2)) {
            const glm::vec4   color = style.shadow_fit_far_plane_hull_color;
            const float       width = style.shadow_fit_far_plane_hull_width;
            const std::size_t count = fit_debug.receiver_far_plane_hull.size();
            for (std::size_t i = 0; i < count; ++i) {
                line_renderer.add_line(
                    color, width, fit_debug.receiver_far_plane_hull[i],
                    color, width, fit_debug.receiver_far_plane_hull[(i + 1) % count]
                );
            }
        }

        // Fit point set (clipped caster hull points or view frustum corners)
        if (m_settings.shadow_fit_points) {
            const glm::vec4 color = style.shadow_fit_points_color;
            const float     width = style.shadow_fit_points_width;
            const float marker_radius = 0.05f;
            for (const glm::vec3& p : fit_debug.fit_points) {
                line_renderer.add_line(color, width, p - marker_radius * axis_x, color, width, p + marker_radius * axis_x);
                line_renderer.add_line(color, width, p - marker_radius * axis_y, color, width, p + marker_radius * axis_y);
                line_renderer.add_line(color, width, p - marker_radius * axis_z, color, width, p + marker_radius * axis_z);
            }
        }

        // Light plane hull, minimum area OBB and its supporting edge
        // (present when Optimize Rotation is enabled)
        if (m_settings.shadow_fit_light_plane_hull) {
            const glm::mat4& world_from_light_plane = fit_debug.world_from_light_plane;
            auto to_world = [&world_from_light_plane](const glm::vec2 p) -> glm::vec3 {
                return glm::vec3{world_from_light_plane * glm::vec4{p.x, p.y, 0.0f, 1.0f}};
            };
            const glm::vec4 hull_color = style.shadow_fit_light_plane_hull_color;
            const float     hull_width = style.shadow_fit_light_plane_hull_width;
            for (std::size_t i = 0, count = fit_debug.light_plane_hull.size(); i < count; ++i) {
                line_renderer.add_line(
                    hull_color, hull_width, to_world(fit_debug.light_plane_hull[i]),
                    hull_color, hull_width, to_world(fit_debug.light_plane_hull[(i + 1) % count])
                );
            }
            if (!fit_debug.light_plane_hull.empty()) {
                const erhe::math::Min_area_obb_2d& obb = fit_debug.obb;
                const glm::mat2 original_from_edge = glm::transpose(obb.edge_from_original);
                const std::array<glm::vec3, 4> obb_corners{
                    to_world(original_from_edge * glm::vec2{obb.aabb_min.x, obb.aabb_min.y}),
                    to_world(original_from_edge * glm::vec2{obb.aabb_max.x, obb.aabb_min.y}),
                    to_world(original_from_edge * glm::vec2{obb.aabb_max.x, obb.aabb_max.y}),
                    to_world(original_from_edge * glm::vec2{obb.aabb_min.x, obb.aabb_max.y})
                };
                const glm::vec4 obb_color = style.shadow_fit_obb_color;
                const float     obb_width = style.shadow_fit_obb_width;
                for (std::size_t i = 0, count = obb_corners.size(); i < count; ++i) {
                    line_renderer.add_line(obb_color, obb_width, obb_corners[i], obb_color, obb_width, obb_corners[(i + 1) % count]);
                }
                line_renderer.add_line(
                    style.shadow_fit_obb_edge_color, style.shadow_fit_obb_edge_width, to_world(obb.edge_a),
                    style.shadow_fit_obb_edge_color, style.shadow_fit_obb_edge_width, to_world(obb.edge_b)
                );
            }
        }

        // Light space box after each pipeline step, in the fit frame
        {
            using erhe::scene::Shadow_fit_step;
            class Step_visualization
            {
            public:
                Shadow_fit_step step;
                bool            enabled;
                glm::vec4       color;
            };
            const std::array<Step_visualization, 4> step_visualizations{{
                { Shadow_fit_step::fit_points,         m_settings.shadow_fit_box_fit,     style.shadow_fit_box_fit_color     },
                { Shadow_fit_step::frustum_constraint, m_settings.shadow_fit_box_frustum, style.shadow_fit_box_frustum_color },
                { Shadow_fit_step::shadow_range_cap,   m_settings.shadow_fit_box_cap,     style.shadow_fit_box_cap_color     },
                { Shadow_fit_step::stabilized,         m_settings.shadow_fit_box_final,   style.shadow_fit_box_final_color   }
            }};
            line_renderer.set_thickness(style.shadow_fit_box_width);
            for (const Step_visualization& v : step_visualizations) {
                const auto& box = fit_debug.step_boxes[static_cast<std::size_t>(v.step)];
                if (!v.enabled || !box.valid) {
                    continue;
                }
                line_renderer.add_cube(fit_debug.world_from_fit_frame, v.color, box.min, box.max);
            }
        }
    }
}

void Debug_visualizations::spot_light_cone(const Light_visualization_context& context)
{
    const Debug_visualizations_style& style = context.render_context.app_context.editor_settings->debug_visualizations_style;
    const erhe::scene::Node* const camera_node = context.render_context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }
    const erhe::scene::Light* const light = context.light;
    const float range  = light->get_range();
    // The outer spot angle is the full cone angle (the shader takes cos(angle / 2)).
    const float radius = range * std::tan(0.5f * light->get_outer_spot_angle());
    // add_cone() builds along +Y; the spot light shines down its -Z.
    const glm::mat4 light_from_cone = glm::rotate(glm::mat4{1.0f}, -glm::half_pi<float>(), glm::vec3{1.0f, 0.0f, 0.0f});
    const erhe::scene::Trs_transform world_from_cone{light->world_from_node() * light_from_cone};

    erhe::renderer::Primitive_renderer line_renderer = context.render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    const glm::vec4 minor_color{glm::vec3{context.light_color}, 0.5f};
    line_renderer.add_cone(
        world_from_cone, context.light_color, minor_color,
        -style.light_ray_width, -0.5f * style.light_ray_width, // negative: pixels
        glm::vec3{0.0f}, range, 0.0f, radius,
        glm::vec3{camera_node->position_in_world()}, 32,
        erhe::renderer::Primitive_renderer::Cone_lines::edges
    );
}

void Debug_visualizations::spot_light_cylinder(const Light_visualization_context& context)
{
    // Behind the cone tip, along the light's +Z: the ring's outer radius in
    // pixels mapped to world units at the light, half of it long.
    const Debug_visualizations_style& style = context.render_context.app_context.editor_settings->debug_visualizations_style;
    const erhe::scene::Node* const camera_node = context.render_context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }
    const erhe::scene::Light* const light    = context.light;
    const glm::vec3                 position = glm::vec3{light->position_in_world()};
    const glm::vec3                 camera_position = glm::vec3{camera_node->position_in_world()};
    const std::optional<glm::vec2>  radii    = get_light_ring_radii(style, context.render_context.scene_view, camera_position, position);
    if (!radii.has_value()) {
        return;
    }
    const float radius = radii->y;

    // The light's position and orientation without its scale; add_cone()
    // builds along +Y, turned to the light's +Z.
    erhe::scene::Trs_transform world_from_light;
    world_from_light.set_translation_and_rotation(position, light->world_from_node_transform().get_rotation());
    const glm::mat4 light_from_cylinder = glm::rotate(glm::mat4{1.0f}, glm::half_pi<float>(), glm::vec3{1.0f, 0.0f, 0.0f});
    const erhe::scene::Trs_transform world_from_cylinder{world_from_light.get_matrix() * light_from_cylinder};

    erhe::renderer::Primitive_renderer line_renderer = context.render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    const glm::vec4 minor_color{glm::vec3{context.light_color}, 0.5f};
    line_renderer.add_cone(
        world_from_cylinder, context.light_color, minor_color,
        -style.light_ray_width, -0.5f * style.light_ray_width, // negative: pixels
        glm::vec3{0.0f}, 0.5f * radius, radius, radius,
        camera_position, 32,
        erhe::renderer::Primitive_renderer::Cone_lines::edges
    );
}

void Debug_visualizations::point_light_range_sphere(const Light_visualization_context& context)
{
    const Debug_visualizations_style& style = context.render_context.app_context.editor_settings->debug_visualizations_style;
    const erhe::scene::Node* const camera_node = context.render_context.get_camera_node();
    if (camera_node == nullptr) {
        return;
    }
    erhe::scene::Trs_transform world_from_light;
    world_from_light.set_translation(glm::vec3{context.light->position_in_world()});
    erhe::renderer::Primitive_renderer line_renderer = context.render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    const glm::vec4 minor_color{glm::vec3{context.light_color}, 0.5f};
    line_renderer.add_sphere(
        world_from_light, context.light_color, minor_color,
        -style.light_ray_width, -0.5f * style.light_ray_width, // negative: pixels
        glm::vec3{0.0f}, context.light->get_range(),
        &camera_node->world_from_node_transform(), style.sphere_step_count,
        erhe::renderer::Primitive_renderer::Sphere_lines::silhouette
    );
}

auto Debug_visualizations::is_light_visualized(const Debug_visualizations_settings& settings, const erhe::scene::Light& light) -> bool
{
    return
        erhe::utility::test_bit_set(light.get_flag_bits(), editor::Editor_item_flags::show_debug_visualizations) &&
        should_visualize(settings.lights, &light);
}

auto Debug_visualizations::get_light_visual_position(const erhe::scene::Light& light, const erhe::scene::Camera& camera) -> std::optional<glm::vec3>
{
    if (light.get_light_type() != erhe::scene::Light_type::directional) {
        return glm::vec3{light.position_in_world()};
    }
    const erhe::scene::Projection* const projection = camera.projection();
    if ((projection == nullptr) || projection->is_orthographic()) {
        return {};
    }
    // The light shines down its -Z; its source direction is +Z.
    const glm::vec3 source_direction = glm::normalize(glm::vec3{light.direction_in_world()});
    const glm::vec3 view_forward     = glm::normalize(glm::vec3{camera.world_from_node() * glm::vec4{0.0f, 0.0f, -1.0f, 0.0f}});
    const float     cos_to_forward   = glm::dot(source_direction, view_forward);
    if (cos_to_forward <= 0.0f) {
        return {};
    }
    // Every camera + t * source_direction (t > 0) projects to the direction's
    // window-space vanishing point; view depth just inside the far plane keeps
    // the depth test against the scene without far plane clipping.
    const float t = (0.99f * projection->get_z_far()) / cos_to_forward;
    return glm::vec3{camera.position_in_world()} + (t * source_direction);
}

auto Debug_visualizations::has_spot_cone(const erhe::scene::Light& light) -> bool
{
    return
        (light.get_light_type() == erhe::scene::Light_type::spot) &&
        (light.get_range() > 0.0f) &&
        (light.get_outer_spot_angle() > 0.0f);
}

auto Debug_visualizations::get_light_ring_radii(
    const Debug_visualizations_style& style,
    Scene_view&                       scene_view,
    const glm::vec3&                  camera_position,
    const glm::vec3&                  light_position
) -> std::optional<glm::vec2>
{
    // Viewport_scene_view::get_projection_scale() is 500 x world units per pixel.
    const float world_per_pixel = scene_view.get_projection_scale(glm::distance(camera_position, light_position)) / 500.0f;
    if (!std::isfinite(world_per_pixel) || !(world_per_pixel > 0.0f)) {
        return {};
    }
    const float inner = style.light_ray_inner_radius * world_per_pixel;
    return glm::vec2{inner, inner + (style.light_ray_length * world_per_pixel)};
}

void Debug_visualizations::light_ray_ring(const Light_visualization_context& context)
{
    // A ring of short rays around the light, facing the camera, sized in
    // pixels; a spot light with a cone keeps only the rays seen inside it.
    const Debug_visualizations_style& style = context.render_context.app_context.editor_settings->debug_visualizations_style;
    const erhe::scene::Node* const camera_node = context.render_context.get_camera_node();
    if ((camera_node == nullptr) || (style.light_ray_count <= 0)) {
        return;
    }
    const std::shared_ptr<erhe::scene::Camera> camera = context.render_context.scene_view.get_camera();
    if (!camera) {
        return;
    }
    const erhe::scene::Light* const light = context.light;
    const std::optional<glm::vec3> visual_position = get_light_visual_position(*light, *camera);
    if (!visual_position.has_value()) {
        return;
    }
    const glm::vec3 position          = visual_position.value();
    const glm::mat4 world_from_camera = camera_node->world_from_node();
    const glm::vec3 camera_position   = glm::vec3{world_from_camera[3]};
    const glm::vec3 right             = glm::normalize(glm::vec3{world_from_camera[0]});
    const glm::vec3 up                = glm::normalize(glm::vec3{world_from_camera[1]});
    const std::optional<glm::vec2> radii = get_light_ring_radii(style, context.render_context.scene_view, camera_position, position);
    if (!radii.has_value()) {
        return;
    }
    const float inner = radii->x;
    const float outer = radii->y;

    const bool      is_spot   = has_spot_cone(*light);
    const glm::vec3 spot_axis = glm::normalize(glm::vec3{light->world_from_node() * glm::vec4{0.0f, 0.0f, -1.0f, 0.0f}});
    // The outer spot angle is the full cone angle (the shader takes cos(angle / 2)).
    const float     cos_half  = std::cos(0.5f * light->get_outer_spot_angle());

    erhe::renderer::Primitive_renderer line_renderer = context.render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    line_renderer.set_thickness(-style.light_ray_width); // negative: pixels
    const int ray_count = style.light_ray_count;
    for (int i = 0; i < ray_count; ++i) {
        const float     theta     = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(ray_count);
        const glm::vec3 direction = (std::cos(theta) * right) + (std::sin(theta) * up);
        const glm::vec3 p0        = position + inner * direction;
        const glm::vec3 p1        = position + outer * direction;
        if (is_spot && !sight_line_hits_cone(camera_position, 0.5f * (p0 + p1), position, spot_axis, cos_half, light->get_range())) {
            continue;
        }
        line_renderer.add_lines(context.light_color, {{p0, p1}});
    }
}

void Debug_visualizations::camera_visualization(const Render_context& render_context, const erhe::scene::Camera* camera)
{
    const Debug_visualizations_style& style = render_context.app_context.editor_settings->debug_visualizations_style;
    ERHE_PROFILE_FUNCTION();

    if (camera == render_context.camera) {
        return;
    }

    using namespace erhe::utility;
    if (!test_bit_set(camera->get_flag_bits(), editor::Editor_item_flags::show_debug_visualizations)) {
        return;
    }

    const erhe::scene::Node* const camera_node = camera;

    const auto& view_camera = render_context.scene_view.get_camera();
    if (!view_camera) {
        return;
    }
    const auto* view_camera_node = view_camera.get();
    if (view_camera_node == nullptr) {
        return;
    }
    const erhe::math::Depth_range            depth_range = render_context.scene_view.get_depth_range();
    const erhe::math::Coordinate_conventions conventions = render_context.scene_view.get_conventions();
    const bool  reverse_depth        = render_context.scene_view.get_reverse_depth();
    const float aspect_ratio         = render_context.viewport.aspect_ratio();
    const mat4  view_clip_from_node  = view_camera->projection()->get_projection_matrix(aspect_ratio, reverse_depth, depth_range, conventions);
    const mat4  view_clip_from_world = view_clip_from_node * view_camera_node->node_from_world();
    const mat4  clip_from_node       = camera->projection()->get_projection_matrix(
        1.0f,
        reverse_depth,
        depth_range,
        conventions
    );
    const mat4 clip_from_world = clip_from_node * camera_node->node_from_world();
    const mat4 node_from_clip  = inverse(clip_from_node);
    const mat4 world_from_clip = camera_node->world_from_node() * node_from_clip;

    erhe::renderer::Primitive_renderer line_renderer = render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    line_renderer.set_thickness(style.camera_line_width);

    std::array<glm::vec4, 6> planes  = erhe::math::extract_frustum_planes (clip_from_world, 0.0f, 1.0f);
    std::array<glm::vec3, 8> corners = erhe::math::extract_frustum_corners(world_from_clip, 0.0f, 1.0f);
    {
        const std::array<glm::vec3, 8>& p = corners;
        line_renderer.add_lines(
            glm::mat4{1.0f}, //erhe::scene::Transform{},
            glm::vec4{1.0f, 0.0, 0.0f, 1.0f},
            {
                // See extract_frustum_corners() for clip space corner numbering scheme
                // near plane
                { p[0], p[1] },
                { p[1], p[3] },
                { p[3], p[2] },
                { p[2], p[0] },

                // far plane
                { p[4], p[5] },
                { p[5], p[7] },
                { p[7], p[6] },
                { p[6], p[4] },

                // near to far
                { p[0], p[4] },
                { p[1], p[5] },
                { p[2], p[6] },
                { p[3], p[7] }
            }
        );
    }
    for (size_t i = 0, end = corners.size(); i < end; ++i) {
        const glm::vec3 p          = corners[i];
        const auto      p_window   = render_context.viewport.project_to_screen_space(view_clip_from_world, p, 0.0f, 1.0f, render_context.scene_view.get_conventions());
        const uint32_t  text_color = 0xffffccaau;
        const glm::vec3 point_in_window_z_negated{p_window.x, p_window.y, -p_window.z};
        render_context.app_context.text_renderer->print(point_in_window_z_negated, text_color, fmt::format("{}", i));
    }

    if (m_settings.frustum_box) {
        line_renderer.add_cube(
            world_from_clip,
            style.camera_line_color,
            clip_min_corner,
            clip_max_corner,
            true
        );
    }

    if (m_settings.frustum_planes) {
        line_renderer.add_plane(glm::vec4{1.0f, 0.0f, 0.0f, 1.0f}, planes[0]); // R Left
        line_renderer.add_plane(glm::vec4{0.0f, 1.0f, 0.0f, 1.0f}, planes[1]); // G Right
        line_renderer.add_plane(glm::vec4{0.0f, 0.0f, 1.0f, 1.0f}, planes[2]); // B Bottom
        line_renderer.add_plane(glm::vec4{0.0f, 1.0f, 1.0f, 1.0f}, planes[3]); // C Top
        line_renderer.add_plane(glm::vec4{1.0f, 1.0f, 0.0f, 1.0f}, planes[4]); // Y Near
        line_renderer.add_plane(glm::vec4{1.0f, 0.0f, 1.0f, 1.0f}, planes[5]); // M Far
    }

    if (m_settings.camera_cull_test) {
        const auto scene_root = render_context.scene_view.get_scene_root();
        if (!scene_root) {
            return;
        }

        const glm::vec4 red       {1.0f, 0.0f, 0.0f, 1.0f};
        const glm::vec4 half_red  {0.5f, 0.0f, 0.0f, 0.5f};
        const glm::vec4 green     {0.0f, 1.0f, 0.0f, 1.0f};
        const glm::vec4 half_green{0.0f, 0.5f, 0.0f, 0.5f};

        line_renderer.set_thickness(4.0f);
        for (erhe::scene::Mesh_layer* layer : scene_root->layers().mesh_layers()) {
            for (const auto& mesh : layer->meshes) {
                using namespace erhe::utility;
                if (!test_bit_set(mesh->get_flag_bits(), erhe::Item_flags::content)) {
                    continue;
                }

                for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                    const erhe::primitive::Primitive& primitive                 = *mesh_primitive.primitive.get();
                    erhe::scene::Node*                node                      = mesh.get();
                    const erhe::scene::Trs_transform& world_from_node_transform = node->world_from_node_transform();
                    const glm::mat4                   world_from_node           = world_from_node_transform.get_matrix();
                    const erhe::math::Aabb            node_local_aabb           = primitive.render_shape->get_renderable_mesh().bounding_box;
                    const erhe::math::Sphere          node_local_sphere         = primitive.render_shape->get_renderable_mesh().bounding_sphere;
                    const erhe::math::Aabb            aabb_in_world             = node_local_aabb  .transformed_by(world_from_node);
                    const erhe::math::Sphere          sphere_in_world           = node_local_sphere.transformed_by(world_from_node);
                    const bool aabb_visible   = aabb_in_frustum  (planes, corners, aabb_in_world);
                    const bool sphere_visible = sphere_in_frustum(planes, sphere_in_world);
                    line_renderer.add_cube(glm::mat4{1.0f}, aabb_visible ? green : red, aabb_in_world.min, aabb_in_world.max);
                    line_renderer.add_sphere(
                        erhe::scene::Transform{},
                        sphere_visible ? green      : red,
                        sphere_visible ? half_green : half_red,
                        4.0f,
                        3.0f,
                        sphere_in_world.center,
                        sphere_in_world.radius,
                        &(render_context.get_camera_node()->world_from_node_transform()),
                        style.sphere_step_count
                    );
                }
            }
        }
    }
}

void Debug_visualizations::layout_visualization(const Render_context& render_context, const erhe::scene::Node& node, const erhe::scene::Layout_data& layout)
{
    const Debug_visualizations_style& style = render_context.app_context.editor_settings->debug_visualizations_style;
    ERHE_PROFILE_FUNCTION();

    erhe::renderer::Primitive_renderer line_renderer = render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    line_renderer.set_thickness(style.layout_line_width);
    line_renderer.add_cube(
        node.world_from_node(),
        style.layout_line_color,
        layout.volume.min,
        layout.volume.max
    );
}

void Debug_visualizations::selection_visualization(const Render_context& context)
{
    const Debug_visualizations_style& style = context.app_context.editor_settings->debug_visualizations_style;
    ERHE_PROFILE_FUNCTION();

    const auto* scene = context.get_scene();
    if ((scene == nullptr) || (context.camera == nullptr)) {
        return;
    }

    const auto& viewport_config = context.viewport_scene_view->get_config();
    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    const auto& selection = context.app_context.selection->get_selected_items();

    m_selection_bounding_volume.reset();
    for (const auto& item : selection) {
        const auto& node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (node) {
            if (node->get_scene() != scene) {
                continue;
            }
            if (m_settings.node_axises == Visualization_mode::selected) {
                const glm::vec4 red  {1.0f, 0.0f, 0.0f, 1.0f};
                const glm::vec4 green{0.0f, 1.0f, 0.0f, 1.0f};
                const glm::vec4 blue {0.0f, 0.0f, 1.0f, 1.0f};
                const mat4 m{node->world_from_node()};
                line_renderer.set_thickness(m_selection_node_axis_width);
                line_renderer.add_lines( m, red,   {{ O, axis_x }} );
                line_renderer.add_lines( m, green, {{ O, axis_y }} );
                line_renderer.add_lines( m, blue,  {{ O, axis_z }} );
            }
            {
                const auto mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(node);
                if (mesh) {
                    mesh_visualization(context, mesh.get());
                }
            }
            {
                const auto camera = std::dynamic_pointer_cast<erhe::scene::Camera>(node);
                if (
                    camera &&
                    (viewport_config.debug_visualizations.camera == erhe::renderer::Visualization_mode::selected)
                ) {
                    camera_visualization(context, camera.get());
                }
            }
        }
    }

    if ((m_selection_bounding_volume.get_element_count() > 1) || !m_settings.selection_parts) {
        if (m_settings.selection_bounding_points) {
            const erhe::scene::Camera* camera = context.camera;
            const auto projection_transforms = camera->projection_transforms(
                context.viewport,
                context.scene_view.get_reverse_depth(),
                context.scene_view.get_depth_range(),
                context.scene_view.get_conventions()
            );
            const glm::mat4 clip_from_world = projection_transforms.clip_from_world.get_matrix();

            for (std::size_t i = 0, i_end = m_selection_bounding_volume.get_element_count(); i < i_end; ++i) {
                for (std::size_t j = 0, j_end = m_selection_bounding_volume.get_element_point_count(i); j < j_end; ++j) {
                    const auto point = m_selection_bounding_volume.get_point(i, j);
                    if (!point.has_value()) {
                        continue;
                    }

                    const auto point_in_window = context.viewport.project_to_screen_space(
                        clip_from_world,
                        point.value(),
                        0.0f,
                        1.0f,
                        context.scene_view.get_conventions()
                    );
                    const uint32_t  text_color = 0xff88ff88u;
                    const glm::vec3 point_in_window_z_negated{
                         point_in_window.x,
                         point_in_window.y,
                        -point_in_window.z
                    };
                    context.app_context.text_renderer->print(
                        point_in_window_z_negated,
                        text_color,
                        fmt::format("{}.{}", i, j)
                    );
                }
            }
        }

        erhe::math::Aabb   selection_bounding_box;
        erhe::math::Sphere selection_bounding_sphere;
        erhe::math::calculate_bounding_volume(m_selection_bounding_volume, selection_bounding_box, selection_bounding_sphere);
        const float box_volume    = selection_bounding_box.volume();
        const float sphere_volume = selection_bounding_sphere.volume();
        if (
            m_settings.selection_box ||
            (
                m_settings.selection_parts &&
                (
                    !m_settings.selection_sphere &&
                    (box_volume > 0.0f) &&
                    (box_volume < sphere_volume)
                )
            )
        ) {
            line_renderer.set_thickness(style.selection_major_width);
            line_renderer.add_cube(
                glm::mat4{1.0f},
                style.group_selection_major_color,
                selection_bounding_box.min - glm::vec3{m_settings.gap, m_settings.gap, m_settings.gap},
                selection_bounding_box.max + glm::vec3{m_settings.gap, m_settings.gap, m_settings.gap}
            );
        }
        if (
            m_settings.selection_sphere ||
            (
                m_settings.selection_parts &&
                (
                    !m_settings.selection_box &&
                    (sphere_volume > 0.0f) &&
                    (sphere_volume < box_volume)
                )
            )
        ) {
            const auto* camera_node = context.get_camera_node();
            if (camera_node != nullptr) {
                line_renderer.add_sphere(
                    erhe::scene::Transform{},
                    style.group_selection_major_color,
                    style.group_selection_minor_color,
                    style.selection_major_width,
                    style.selection_minor_width,
                    selection_bounding_sphere.center,
                    selection_bounding_sphere.radius + m_settings.gap,
                    &(camera_node->world_from_node_transform()),
                    style.sphere_step_count
                );
            }
        }
    }

    if (m_settings.selection_convex_hull || m_settings.selection_convex_hull_projected) {
        erhe::math::Convex_hull selection_convex_hull = erhe::math::calculate_bounding_convex_hull(m_selection_bounding_volume);
        if (m_settings.selection_convex_hull) {
            for (const std::array<std::size_t, 3>& triangle : selection_convex_hull.triangle_indices) {
                const std::size_t i0 = triangle[0];
                const std::size_t i1 = triangle[1];
                const std::size_t i2 = triangle[2];
                const glm::vec3   p0 = selection_convex_hull.points[i0];
                const glm::vec3   p1 = selection_convex_hull.points[i1];
                const glm::vec3   p2 = selection_convex_hull.points[i2];
                if (i0 < i1) {
                    line_renderer.add_line(
                        style.group_selection_major_color,
                        style.selection_major_width,
                        p0,
                        style.group_selection_major_color,
                        style.selection_major_width,
                        p1
                    );
                }
                if (i1 < i2) {
                    line_renderer.add_line(
                        style.group_selection_major_color,
                        style.selection_major_width,
                        p1,
                        style.group_selection_major_color,
                        style.selection_major_width,
                        p2
                    );
                }
                if (i2 < i0) {
                    line_renderer.add_line(
                        style.group_selection_major_color,
                        style.selection_major_width,
                        p2,
                        style.group_selection_major_color,
                        style.selection_major_width,
                        p0
                    );
                }
            }
        }
        std::shared_ptr<erhe::scene::Camera> selected_camera = get_selected_camera(context);
        if (m_settings.selection_convex_hull_projected && selected_camera) {
            erhe::scene::Node* camera_node     = selected_camera.get();
            const mat4         clip_from_node  = selected_camera->projection()->get_projection_matrix(
                1.0f,
                context.scene_view.get_reverse_depth(),
                context.scene_view.get_depth_range(),
                context.scene_view.get_conventions()
            );
            const mat4         clip_from_world = clip_from_node * camera_node->node_from_world();
            const mat4         node_from_clip  = inverse(clip_from_node);
            const mat4         world_from_clip = camera_node->world_from_node() * node_from_clip;

            std::vector<glm::vec2>& ndc_points = m_ndc_points;
            ndc_points.clear();
            for (const glm::vec3& p : selection_convex_hull.points) {
                glm::vec4 p_in_clip = clip_from_world * glm::vec4(p, 1.0f);
                glm::vec2 p_in_ndc  = glm::vec2{glm::vec3{p_in_clip} / p_in_clip.w};
                ndc_points.push_back(p_in_ndc);
            }

            auto unproject_nearplane_to_world = [&](glm::vec2 p_in_ndc, float depth = 1.0f) -> vec3
            {
                glm::vec4 p_in_ndc_near = glm::vec4(p_in_ndc.x, p_in_ndc.y, depth, 1.0f);
                glm::vec4 world_pos_h   = world_from_clip * p_in_ndc_near;
                glm::vec3 world_pos     = glm::vec3{world_pos_h} / world_pos_h.w;
                return world_pos;
            };

            {
                std::vector<glm::vec3>& projected_convex_hull_points = m_projected_convex_hull_points;
                std::vector<glm::vec2>& ndc_convex_hull              = m_ndc_convex_hull;
                projected_convex_hull_points.clear();
                erhe::math::calculate_bounding_convex_hull(std::span<const glm::vec2>{ndc_points}, ndc_convex_hull);
                for (const glm::vec2& p_in_ndc : ndc_convex_hull) {
                    glm::vec3 world_pos = unproject_nearplane_to_world(p_in_ndc);
                    projected_convex_hull_points.push_back(world_pos);
                }

                const glm::vec4 magenta{1.0f, 0.0f, 1.0f, 0.7f};
                for (std::size_t i = 0, count = projected_convex_hull_points.size(); i < count; ++i) {
                    line_renderer.add_line(
                        magenta, 2.0f, projected_convex_hull_points[i              ],
                        magenta, 2.0f, projected_convex_hull_points[(i + 1) % count]
                    );
                }

                const erhe::math::Min_area_obb_2d obb = erhe::math::calculate_min_area_obb_2d(
                    ndc_convex_hull,
                    m_settings.debug_convex_hull ? m_settings.convex_hull_edge : -1
                );
                const glm::vec2 edge_aabb_min      = obb.aabb_min;
                const glm::vec2 edge_aabb_max      = obb.aabb_max;
                const glm::vec2 edge_a             = obb.edge_a;
                const glm::vec2 edge_b             = obb.edge_b;
                const glm::mat2 original_from_edge = glm::transpose(obb.edge_from_original);

                std::array<glm::vec3, 4> aabb_in_world{
                    unproject_nearplane_to_world(original_from_edge * glm::vec2{edge_aabb_min.x, edge_aabb_min.y}, 1.01f),
                    unproject_nearplane_to_world(original_from_edge * glm::vec2{edge_aabb_max.x, edge_aabb_min.y}, 1.01f),
                    unproject_nearplane_to_world(original_from_edge * glm::vec2{edge_aabb_max.x, edge_aabb_max.y}, 1.01f),
                    unproject_nearplane_to_world(original_from_edge * glm::vec2{edge_aabb_min.x, edge_aabb_max.y}, 1.01f)
                };
                const glm::vec4 pink{1.0f, 0.3f, 0.6f, 1.0f};
                for (std::size_t i = 0, count = aabb_in_world.size(); i < count; ++i) {
                    line_renderer.add_line(
                        pink, 1.0f, aabb_in_world[i              ],
                        pink, 1.0f, aabb_in_world[(i + 1) % count]
                    );
                }
                const glm::vec4 lime{0.4f, 1.0f, 0.1f, 1.0f};
                line_renderer.add_line(
                    lime, 3.0f, unproject_nearplane_to_world(edge_a, 1.02f),
                    lime, 3.0f, unproject_nearplane_to_world(edge_b, 1.02f)
                );
            }

        }
    }
}

namespace {

// Physics debug draw (IWorld::debug_draw) into the line renderer of the view
class Physics_debug_draw : public erhe::physics::IDebug_draw
{
public:
    explicit Physics_debug_draw(erhe::renderer::Primitive_renderer& line_renderer)
        : m_line_renderer{line_renderer}
    {
    }

    void draw_line(const glm::vec3 from, const glm::vec3 to, const glm::vec4 color) override
    {
        m_line_renderer.add_line(color, 1.0f, from, color, 1.0f, to);
    }

private:
    erhe::renderer::Primitive_renderer& m_line_renderer;
};

} // anonymous namespace

// The curves of the view's scene from the scene's curve list (doc/editor/curves.md "Drawing"):
// the cached draw points, and for a selected curve its control points and handles.
void Debug_visualizations::curves_visualization(const Render_context& context, const Scene_root& scene_root)
{
    ERHE_PROFILE_FUNCTION();

    scene_root.get_curves(m_curves);
    if (m_curves.empty()) {
        return;
    }
    const Debug_visualizations_style& style = context.app_context.editor_settings->debug_visualizations_style;

    const erhe::scene::Node* const camera_node = context.get_camera_node();
    const glm::vec3 camera_position = (camera_node != nullptr) ? glm::vec3{camera_node->world_from_node()[3]} : glm::vec3{0.0f};

    erhe::renderer::Primitive_renderer visible_renderer = context.get(
        {
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = true,
            .draw_hidden       = false
        }
    );
    // The x-ray hidden pass draws at full strength, so the alpha carries the hidden strength.
    erhe::renderer::Primitive_renderer hidden_renderer = context.get(
        {
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = false,
            .draw_hidden       = true,
            .xray              = true
        }
    );
    const float hidden_strength = std::clamp(style.curve_hidden_strength, 0.0f, 1.0f);
    const auto add_line = [&](const glm::vec4& color, const float width, const glm::vec3& a, const glm::vec3& b) {
        visible_renderer.add_line(color, width, a, color, width, b);
        if (hidden_strength > 0.0f) {
            const glm::vec4 hidden_color{color.r, color.g, color.b, hidden_strength * color.a};
            hidden_renderer.add_line(hidden_color, width, a, hidden_color, width, b);
        }
    };
    const float marker_width = style.curve_marker_width;
    const auto add_marker = [&](const glm::vec3& p, const glm::vec4& color) {
        const float h = style.curve_marker_size * std::max(glm::distance(camera_position, p), 0.1f);
        add_line(color, marker_width, p - glm::vec3{h, 0.0f, 0.0f}, p + glm::vec3{h, 0.0f, 0.0f});
        add_line(color, marker_width, p - glm::vec3{0.0f, h, 0.0f}, p + glm::vec3{0.0f, h, 0.0f});
        add_line(color, marker_width, p - glm::vec3{0.0f, 0.0f, h}, p + glm::vec3{0.0f, 0.0f, h});
    };
    for (const std::shared_ptr<erhe::scene::Curve>& curve : m_curves) {
        if (!should_visualize(m_settings.curves, static_cast<const erhe::Item_base*>(curve.get()))) {
            continue;
        }
        const bool      selected        = curve->is_selected() || editor::is_hovered(*curve);
        const glm::mat4 world_from_node = curve->world_from_node();
        const glm::vec4 line_color      = selected ? style.curve_selected_color : style.curve_unselected_color;
        const float     line_width      = selected ? style.curve_selected_width : style.curve_unselected_width;
        const std::span<const glm::vec3> draw_points = curve->get_draw_points();
        for (std::size_t i = 1, end = draw_points.size(); i < end; ++i) {
            const glm::vec3 a{world_from_node * glm::vec4{draw_points[i - 1], 1.0f}};
            const glm::vec3 b{world_from_node * glm::vec4{draw_points[i], 1.0f}};
            add_line(line_color, line_width, a, b);
        }
        if (!selected) {
            continue;
        }
        // The curve tool draws a gizmo on every point of its target; the markers are for the other curves.
        const bool markers = (context.app_context.curve_tool == nullptr) || (context.app_context.curve_tool->get_target_curve() != curve);
        for (const erhe::math::Curve_point& point : curve->get_path().points) {
            const glm::vec3 p{world_from_node * glm::vec4{point.position, 1.0f}};
            if (markers) {
                add_marker(p, (point.kind == erhe::math::Curve_point_kind::corner) ? style.curve_corner_marker_color : style.curve_point_marker_color);
            }
            if (point.kind == erhe::math::Curve_point_kind::corner) {
                continue;
            }
            for (const glm::vec3& handle : {point.in_handle, point.out_handle}) {
                const glm::vec3 h{world_from_node * glm::vec4{point.position + handle, 1.0f}};
                add_line(style.curve_handle_line_color, style.curve_handle_line_width, p, h);
                if (markers) {
                    add_marker(h, style.curve_handle_marker_color);
                }
            }
        }
    }
    m_curves.clear();
}

void Debug_visualizations::navigation_seeds_visualization(const Render_context& context, const Scene_root& scene_root)
{
    ERHE_PROFILE_FUNCTION();

    scene_root.get_navigation_seed_nodes(m_navigation_seed_nodes);
    if (m_navigation_seed_nodes.empty()) {
        return;
    }
    // A post standing on the seed point and a diamond around its foot, in world units.
    constexpr glm::vec4 color      {1.0f, 0.55f, 0.0f, 1.0f};
    constexpr float     post_height{1.0f};
    constexpr float     radius     {0.25f};
    const float         width = m_selection_node_axis_width;
    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    for (const std::shared_ptr<erhe::scene::Node>& node : m_navigation_seed_nodes) {
        const glm::vec3 p{node->position_in_world()};
        const glm::vec3 x{radius, 0.0f, 0.0f};
        const glm::vec3 z{0.0f, 0.0f, radius};
        line_renderer.add_line(color, width, p, color, width, p + glm::vec3{0.0f, post_height, 0.0f});
        line_renderer.add_line(color, width, p + x, color, width, p + z);
        line_renderer.add_line(color, width, p + z, color, width, p - x);
        line_renderer.add_line(color, width, p - x, color, width, p - z);
        line_renderer.add_line(color, width, p - z, color, width, p + x);
    }
    m_navigation_seed_nodes.clear();
}

void Debug_visualizations::characters_visualization(const Render_context& context, Scene_root& scene_root)
{
    ERHE_PROFILE_FUNCTION();

    {
        // Render phase: the next frame's physics steps write the controllers' state while this runs.
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> physics_step_lock{scene_root.get_physics_step_mutex()};
        scene_root.get_scene_characters().collect_debug_shapes(m_character_shapes, m_character_path_points);
    }
    if (m_character_shapes.empty()) {
        return;
    }
    constexpr int       segment_count{16};
    constexpr float     facing_length{0.5f};
    constexpr float     normal_length{0.5f};
    constexpr glm::vec4 start_pose_color   {0.55f, 0.70f, 1.00f, 1.0f};
    constexpr glm::vec4 on_ground_color    {0.20f, 1.00f, 0.30f, 1.0f};
    constexpr glm::vec4 steep_color        {1.00f, 0.90f, 0.10f, 1.0f};
    constexpr glm::vec4 not_supported_color{1.00f, 0.50f, 0.10f, 1.0f};
    constexpr glm::vec4 in_air_color       {1.00f, 0.20f, 0.20f, 1.0f};
    constexpr glm::vec4 normal_color       {0.20f, 0.80f, 1.00f, 1.0f};
    constexpr glm::vec4 path_color         {0.85f, 0.85f, 1.00f, 1.0f};
    constexpr glm::vec4 path_stopped_color {1.00f, 0.20f, 0.20f, 1.0f}; // stuck or no path
    constexpr glm::vec4 corner_color       {1.00f, 0.30f, 1.00f, 1.0f};
    constexpr float     corner_size        {0.15f};
    constexpr float     path_lift          {0.05f}; // above the corners, so the floor does not hide the lines
    const float         width = m_selection_node_axis_width;
    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    for (const Character_debug_shape& shape : m_character_shapes) {
        glm::vec4 color = start_pose_color;
        if (shape.playing) {
            switch (shape.ground_state) {
                case erhe::physics::Character_ground_state::on_ground:       color = on_ground_color;     break;
                case erhe::physics::Character_ground_state::on_steep_ground: color = shape.grounded ? on_ground_color : steep_color; break;
                case erhe::physics::Character_ground_state::not_supported:   color = not_supported_color; break;
                case erhe::physics::Character_ground_state::in_air:          color = in_air_color;        break;
                default:                                                     color = in_air_color;        break;
            }
        }
        const float     r      = shape.radius;
        const glm::vec3 bottom = shape.position + glm::vec3{0.0f, r, 0.0f};
        const glm::vec3 top    = shape.position + glm::vec3{0.0f, std::max(shape.height - r, r), 0.0f};
        // The two rings where the half spheres meet the cylinder, and four side lines.
        for (int i = 0; i < segment_count; ++i) {
            const float     a0 = glm::two_pi<float>() * (static_cast<float>(i)     / static_cast<float>(segment_count));
            const float     a1 = glm::two_pi<float>() * (static_cast<float>(i + 1) / static_cast<float>(segment_count));
            const glm::vec3 d0{r * std::cos(a0), 0.0f, r * std::sin(a0)};
            const glm::vec3 d1{r * std::cos(a1), 0.0f, r * std::sin(a1)};
            line_renderer.add_line(color, width, bottom + d0, color, width, bottom + d1);
            line_renderer.add_line(color, width, top    + d0, color, width, top    + d1);
            if ((i % (segment_count / 4)) == 0) {
                line_renderer.add_line(color, width, bottom + d0, color, width, top + d0);
            }
        }
        // The half sphere arcs in the XY and ZY planes.
        for (int i = 0; i < (segment_count / 2); ++i) {
            const float a0 = glm::pi<float>() * (static_cast<float>(i)     / static_cast<float>(segment_count / 2));
            const float a1 = glm::pi<float>() * (static_cast<float>(i + 1) / static_cast<float>(segment_count / 2));
            const float c0 = r * std::cos(a0);
            const float c1 = r * std::cos(a1);
            const float s0 = r * std::sin(a0);
            const float s1 = r * std::sin(a1);
            line_renderer.add_line(color, width, top    + glm::vec3{c0,  s0, 0.0f}, color, width, top    + glm::vec3{c1,  s1, 0.0f});
            line_renderer.add_line(color, width, top    + glm::vec3{0.0f, s0, c0}, color, width, top    + glm::vec3{0.0f, s1, c1});
            line_renderer.add_line(color, width, bottom + glm::vec3{c0, -s0, 0.0f}, color, width, bottom + glm::vec3{c1, -s1, 0.0f});
            line_renderer.add_line(color, width, bottom + glm::vec3{0.0f, -s0, c0}, color, width, bottom + glm::vec3{0.0f, -s1, c1});
        }
        const glm::vec3 middle = shape.position + glm::vec3{0.0f, 0.5f * shape.height, 0.0f};
        line_renderer.add_line(color, width, middle, color, width, middle + (direction_of_yaw(shape.yaw) * (r + facing_length)));
        if (shape.playing) {
            line_renderer.add_line(normal_color, width, shape.position, normal_color, width, shape.position + (shape.ground_normal * normal_length));
        }
        if (shape.bot && (shape.path_count > 0)) {
            // The path's corners, the line from the bot to the corner it walks toward, and that corner's cross.
            const bool      stopped    = (shape.bot_state == Bot_state::stuck) || (shape.bot_state == Bot_state::no_path);
            const glm::vec4 line_color = stopped ? path_stopped_color : path_color;
            const glm::vec3 lift{0.0f, path_lift, 0.0f};
            for (std::size_t i = 1; i < shape.path_count; ++i) {
                const glm::vec3 a = m_character_path_points[shape.path_first + i - 1] + lift;
                const glm::vec3 b = m_character_path_points[shape.path_first + i] + lift;
                line_renderer.add_line(line_color, width, a, line_color, width, b);
            }
            if (shape.path_corner < shape.path_count) {
                const glm::vec3 c = m_character_path_points[shape.path_first + shape.path_corner] + lift;
                if (shape.bot_state == Bot_state::following) {
                    line_renderer.add_line(corner_color, width, shape.position + lift, corner_color, width, c);
                }
                line_renderer.add_line(corner_color, width, c - glm::vec3{corner_size, 0.0f, 0.0f}, corner_color, width, c + glm::vec3{corner_size, 0.0f, 0.0f});
                line_renderer.add_line(corner_color, width, c - glm::vec3{0.0f, 0.0f, corner_size}, corner_color, width, c + glm::vec3{0.0f, 0.0f, corner_size});
                line_renderer.add_line(corner_color, width, c, corner_color, width, c + glm::vec3{0.0f, 2.0f * corner_size, 0.0f});
            }
        }
    }
    m_character_shapes.clear();
    m_character_path_points.clear();
}

void Debug_visualizations::connectors_visualization(const Render_context& context, const Scene_root& scene_root)
{
    ERHE_PROFILE_FUNCTION();

    App_context& app_context = context.app_context;
    if ((app_context.level_kits == nullptr) || (app_context.selection == nullptr)) {
        return;
    }
    const Kit_connector_drag_snap* const drag_snap = (app_context.transform_tool != nullptr) ? &app_context.transform_tool->get_connector_snap() : nullptr;
    Kit_connector_indicators& indicators = app_context.level_kits->get_connector_indicators();
    if (
        (m_settings.connectors == Visualization_mode::off) &&
        ((drag_snap == nullptr) || (drag_snap->get_scene_root() != &scene_root)) &&
        !indicators.has_brush_join(scene_root)
    ) {
        return;
    }
    indicators.collect(scene_root, m_settings.connectors, *app_context.selection, drag_snap, m_connector_indicators);
    if (m_connector_indicators.empty()) {
        return;
    }
    const Debug_visualizations_style& style = app_context.editor_settings->debug_visualizations_style;
    const erhe::scene::Node* const camera_node = context.get_camera_node();
    const glm::vec3 camera_position = (camera_node != nullptr) ? glm::vec3{camera_node->world_from_node()[3]} : glm::vec3{0.0f};

    // X-ray, as the curves: a connector on a face stays visible.
    erhe::renderer::Primitive_renderer line_renderer = context.get(
        {
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = true,
            .draw_hidden       = true,
            .thin_lines        = false,
            .xray              = true
        }
    );
    const float width = style.connector_width;
    for (const Kit_connector_indicator& indicator : m_connector_indicators) {
        const glm::vec4& color = get_connector_indicator_color(style, indicator.role, indicator.frame.types);
        const glm::vec3  p     = indicator.frame.position;
        const glm::vec3  o     = indicator.frame.outward;
        const glm::vec3  up    = indicator.frame.up;
        const glm::vec3  side  = glm::cross(o, up);
        const float      size  = style.connector_size * std::max(glm::distance(camera_position, p), 0.1f);
        const glm::vec3  tip   = p + (size * o);
        const glm::vec3  back  = tip - ((0.25f * size) * o);
        const float      h     = 0.12f * size;
        line_renderer.add_line(color, width, p,   color, width, tip);
        line_renderer.add_line(color, width, tip, color, width, back + ((0.15f * size) * side));
        line_renderer.add_line(color, width, tip, color, width, back - ((0.15f * size) * side));
        line_renderer.add_line(color, width, p,   color, width, p + ((0.5f * size) * up));
        const glm::vec3 a = p + (h * side) + (h * up);
        const glm::vec3 b = p - (h * side) + (h * up);
        const glm::vec3 c = p - (h * side) - (h * up);
        const glm::vec3 d = p + (h * side) - (h * up);
        line_renderer.add_line(color, width, a, color, width, b);
        line_renderer.add_line(color, width, b, color, width, c);
        line_renderer.add_line(color, width, c, color, width, d);
        line_renderer.add_line(color, width, d, color, width, a);
    }
}

namespace {

constexpr int c_kit_layout_circle_segments = 64;
constexpr int c_kit_spacing_circle_segments = 24;

// The unit circle (sin a, 0, cos a) at the spacing circle segment ends, made once.
[[nodiscard]] auto get_spacing_circle_points() -> const std::array<glm::vec3, c_kit_spacing_circle_segments + 1>&
{
    static const std::array<glm::vec3, c_kit_spacing_circle_segments + 1> points = []() {
        std::array<glm::vec3, c_kit_spacing_circle_segments + 1> result{};
        for (int i = 0; i <= c_kit_spacing_circle_segments; ++i) {
            const float a = (2.0f * glm::pi<float>() * static_cast<float>(i)) / static_cast<float>(c_kit_spacing_circle_segments);
            result[static_cast<std::size_t>(i)] = glm::vec3{std::sin(a), 0.0f, std::cos(a)};
        }
        return result;
    }();
    return points;
}

} // anonymous namespace

// Kit layout node outlines (doc/editor/level_tools.md "Kit layout drawing"): the cached outline in the node's frame,
// taken through the node's world matrix as it is drawn.
void Debug_visualizations::kit_layouts_visualization(const Render_context& context, Scene_root& scene_root)
{
    ERHE_PROFILE_FUNCTION();

    App_context& app_context = context.app_context;
    if ((app_context.level_kits == nullptr) || (app_context.selection == nullptr)) {
        return;
    }
    app_context.level_kits->get_layout_indicators().collect(scene_root, m_settings.kit_layouts, *app_context.selection, m_kit_layouts_shown);
    if (m_kit_layouts_shown.empty()) {
        return;
    }
    const Debug_visualizations_style& style = app_context.editor_settings->debug_visualizations_style;
    const erhe::scene::Node* const camera_node = context.get_camera_node();
    const glm::vec3 camera_position = (camera_node != nullptr) ? glm::vec3{camera_node->world_from_node()[3]} : glm::vec3{0.0f};

    // X-ray, as the curves: an outline on the ground stays visible.
    erhe::renderer::Primitive_renderer line_renderer = context.get(
        {
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = true,
            .draw_hidden       = true,
            .thin_lines        = false,
            .xray              = true
        }
    );
    const glm::vec4& color        = style.kit_layout_color;
    const float      width        = style.kit_layout_width;
    const float      circle_width = style.kit_layout_circle_width;
    const std::array<glm::vec3, c_kit_spacing_circle_segments + 1>& unit_circle = get_spacing_circle_points();
    for (const Kit_layout_shown& shown : m_kit_layouts_shown) {
        const Kit_layout_outline& outline         = *shown.outline;
        const glm::mat4           world_from_node = shown.node->world_from_node();
        const auto to_world = [&world_from_node](const glm::vec3& p) -> glm::vec3 {
            return glm::vec3{world_from_node * glm::vec4{p, 1.0f}};
        };
        const std::size_t point_count = outline.polyline.size();
        for (std::size_t i = 1; i < point_count; ++i) {
            line_renderer.add_line(color, width, to_world(outline.polyline[i - 1]), color, width, to_world(outline.polyline[i]));
        }
        if (outline.closed && (point_count > 2)) {
            line_renderer.add_line(color, width, to_world(outline.polyline[point_count - 1]), color, width, to_world(outline.polyline[0]));
        }
        for (const Kit_layout_arc& arc : outline.arcs) {
            const int segments = std::max(1, static_cast<int>(std::ceil((static_cast<float>(c_kit_layout_circle_segments) * arc.degrees) / 360.0f)));
            glm::vec3 previous = to_world(get_arc_point(arc, 0.0f));
            for (int k = 1; k <= segments; ++k) {
                const glm::vec3 next = to_world(get_arc_point(arc, (arc.degrees * static_cast<float>(k)) / static_cast<float>(segments)));
                line_renderer.add_line(color, width, previous, color, width, next);
                previous = next;
            }
        }
        for (const Kit_layout_tick& tick : outline.ticks) {
            const glm::vec3 p         = to_world(tick.position);
            const glm::vec3 direction = glm::normalize(glm::mat3{world_from_node} * tick.direction);
            const float     h         = style.kit_layout_tick_size * std::max(glm::distance(camera_position, p), 0.1f);
            line_renderer.add_line(color, width, p - (h * direction), color, width, p + (h * direction));
        }
        if (shown.circles != Kit_layout_circles::shown) {
            continue;
        }
        const auto add_circle = [&](const glm::vec3& center, const float radius, const glm::vec4& circle_color) {
            glm::vec3 previous = to_world(center + (radius * unit_circle[0]));
            for (std::size_t k = 1; k < unit_circle.size(); ++k) {
                const glm::vec3 next = to_world(center + (radius * unit_circle[k]));
                line_renderer.add_line(circle_color, circle_width, previous, circle_color, circle_width, next);
                previous = next;
            }
        };
        for (const Kit_layout_spacing_circle& circle : outline.circles) {
            add_circle(circle.center, circle.footprint_radius, style.kit_layout_footprint_color);
            add_circle(circle.center, circle.spacing_radius,   style.kit_layout_spacing_color);
        }
    }
    m_kit_layouts_shown.clear();
}

void Debug_visualizations::animation_paths_visualization(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    const std::shared_ptr<Scene_root> scene_root = context.scene_view.get_scene_root();
    if (!scene_root) {
        return;
    }
    const Scene_animation&                        playback  = scene_root->get_scene_animation();
    const std::shared_ptr<erhe::scene::Animation> animation = playback.get_edit_animation();
    if (!animation || animation->channels.empty()) {
        return;
    }
    const erhe::scene::Scene* const view_scene = scene_root->get_hosted_scene();
    const float first_time = animation->get_first_time();
    const float last_time  = animation->get_last_time();
    if (last_time < first_time) {
        return;
    }
    const float interval = std::max(m_settings.animation_path_interval, 0.001f);
    const std::optional<float> now = playback.get_edit_time(playback.get_time()); // empty outside the clip that shows the animation

    constexpr glm::vec4 cyan   {0.0f, 1.0f, 1.0f, 1.0f};
    constexpr glm::vec4 magenta{1.0f, 0.0f, 1.0f, 1.0f};
    constexpr glm::vec4 red    {1.0f, 0.0f, 0.0f, 1.0f};
    constexpr glm::vec4 green  {0.0f, 1.0f, 0.0f, 1.0f};
    constexpr glm::vec4 blue   {0.0f, 0.0f, 1.0f, 1.0f};
    const float path_width = m_selection_node_axis_width;

    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});

    // One pass per distinct target node: the node's first channel owns it,
    // and its translation / rotation / scale channels are looked up from
    // there, so a node with several channels is drawn once.
    const std::size_t channel_count = animation->channels.size();
    for (std::size_t owner_index = 0; owner_index < channel_count; ++owner_index) {
        erhe::scene::Animation_channel& owner_channel = animation->channels[owner_index];
        const std::shared_ptr<erhe::scene::Node> node = erhe::scene::get_target_node(owner_channel);
        if (!node || (node->get_scene() != view_scene)) {
            continue;
        }
        bool first_channel_of_node = true;
        for (std::size_t j = 0; j < owner_index; ++j) {
            if (erhe::scene::get_target_node(animation->channels[j]) == node) {
                first_channel_of_node = false;
                break;
            }
        }
        if (!first_channel_of_node || !should_visualize(m_settings.animation_paths, node)) {
            continue;
        }

        erhe::scene::Animation_channel* translation_channel = nullptr;
        erhe::scene::Animation_channel* rotation_channel    = nullptr;
        erhe::scene::Animation_channel* scale_channel       = nullptr;
        for (std::size_t j = owner_index; j < channel_count; ++j) {
            erhe::scene::Animation_channel& channel = animation->channels[j];
            if (erhe::scene::get_target_node(channel) != node) {
                continue;
            }
            switch (erhe::scene::get_animation_path(channel)) {
                case erhe::scene::Animation_path::TRANSLATION: translation_channel = &channel; break;
                case erhe::scene::Animation_path::ROTATION:    rotation_channel    = &channel; break;
                case erhe::scene::Animation_path::SCALE:       scale_channel       = &channel; break;
                default: break;
            }
        }
        if ((translation_channel == nullptr) && (rotation_channel == nullptr) && (scale_channel == nullptr)) {
            continue;
        }

        // The sampled local transform at a time: the authored transform with
        // the animated components replaced, in the parent's current frame.
        const erhe::scene::Trs_transform authored = node->authored_parent_from_node_transform();
        const std::shared_ptr<erhe::scene::Node> parent = node->get_parent_node();
        const glm::mat4 world_from_parent = parent ? parent->world_from_node() : glm::mat4{1.0f};
        const auto sample = [&](const float time) -> erhe::scene::Trs_transform {
            glm::vec3 translation = authored.get_translation();
            glm::quat rotation    = authored.get_rotation();
            glm::vec3 scale       = authored.get_scale();
            if (translation_channel != nullptr) {
                translation = glm::vec3{animation->samplers.at(translation_channel->sampler_index).evaluate(*translation_channel, time)};
            }
            if (rotation_channel != nullptr) {
                const glm::vec4 q = animation->samplers.at(rotation_channel->sampler_index).evaluate(*rotation_channel, time);
                rotation = glm::normalize(glm::quat{q.w, q.x, q.y, q.z});
            }
            if (scale_channel != nullptr) {
                scale = glm::vec3{animation->samplers.at(scale_channel->sampler_index).evaluate(*scale_channel, time)};
            }
            return erhe::scene::Trs_transform{translation, rotation, scale};
        };

        if (translation_channel != nullptr) {
            glm::vec3 previous = glm::vec3{world_from_parent * glm::vec4{sample(first_time).get_translation(), 1.0f}};
            bool      odd      = false;
            for (float time = first_time + interval; time < last_time + (0.5f * interval); time += interval) {
                const float     clamped = std::min(time, last_time);
                const glm::vec3 current = glm::vec3{world_from_parent * glm::vec4{sample(clamped).get_translation(), 1.0f}};
                const glm::vec4& color = odd ? magenta : cyan;
                line_renderer.add_line(color, path_width, previous, color, path_width, current);
                previous = current;
                odd      = !odd;
            }
        }

        if (!now.has_value()) {
            continue;
        }
        const glm::mat4 world_from_node_now = world_from_parent * sample(now.value()).get_matrix();
        line_renderer.set_thickness(m_selection_node_axis_width);
        line_renderer.add_lines(world_from_node_now, red,   {{ O, axis_x }});
        line_renderer.add_lines(world_from_node_now, green, {{ O, axis_y }});
        line_renderer.add_lines(world_from_node_now, blue,  {{ O, axis_z }});
    }
}

void Debug_visualizations::physics_nodes_visualization(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});

    const auto& scene_root = context.scene_view.get_scene_root();
    const auto* camera     = context.camera;
    if (!scene_root || (camera == nullptr)) {
        return;
    }

    const auto projection_transforms = camera->projection_transforms(
        context.viewport,
        context.scene_view.get_reverse_depth(),
        context.scene_view.get_depth_range(),
        context.scene_view.get_conventions()
    );
    const glm::mat4 clip_from_world = projection_transforms.clip_from_world.get_matrix();

    // Render phase: the body state read below is written by the next
    // frame's overlap phase (physics steps) while this runs.
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> physics_step_lock{scene_root->get_physics_step_mutex()};

    for (erhe::scene::Mesh_layer* layer : scene_root->layers().mesh_layers()) {
        for (const auto& mesh : layer->meshes) {
            if (!should_visualize(m_settings.physics, mesh)) {
                continue;
            }
            const auto* node = mesh.get();
            if (node == nullptr) {
                continue;
            }

            Node_physics_system* const physics_system = find_node_physics_system(*node);
            if (physics_system == nullptr) {
                continue;
            }
            const erhe::physics::IRigid_body* rigid_body = physics_system->get_rigid_body(*node);
            if (rigid_body == nullptr) {
                continue;
            }
            const glm::mat4 m = rigid_body->get_world_transform();

            const glm::vec4 p4_in_world  = m * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f};
            const glm::vec3 p3_in_window = context.viewport.project_to_screen_space(
                clip_from_world,
                glm::vec3{p4_in_world},
                0.0f,
                1.0f,
                context.scene_view.get_conventions()
            );
            const auto label_text = "<" + node->describe() + ">";
            const glm::vec2 label_size = context.app_context.text_renderer->measure(label_text).size();
            const glm::vec3 p3_in_window_z_negated{
                 p3_in_window.x - label_size.x * 0.5,
                 p3_in_window.y - label_size.y * 0.5,
                -p3_in_window.z
            };
            glm::vec4 label_text_color{0.3f, 1.0f, 0.3f, 1.0f};
            const uint32_t text_color = erhe::math::convert_float4_to_uint32(label_text_color);

            context.app_context.text_renderer->print(
                p3_in_window_z_negated,
                text_color,
                label_text
            );
            const glm::vec3 dx{0.1f, 0.0f, 0.0f};
            const glm::vec3 dy{0.0f, 0.1f, 0.0f};
            const glm::vec3 dz{0.0f, 0.0f, 0.1f};
            const Node_physics_entry* const physics_entry = physics_system->find(*node);
            for (const glm::vec3& marker : physics_entry->markers) {
                const glm::vec4 blue{0.0f, 0.0f, 1.0f, 1.0f};
                line_renderer.add_lines(
                    m,
                    blue,
                    {
                        { marker - dx, marker + dx },
                        { marker - dy, marker + dy },
                        { marker - dz, marker + dz },
                    }
                );
            }

            {
                const glm::vec4 half_red  {0.5f, 0.0f, 0.0f, 0.5f};
                const glm::vec4 half_green{0.0f, 0.5f, 0.0f, 0.5f};
                const glm::vec4 half_blue {0.0f, 0.0f, 0.5f, 0.5f};
                line_renderer.add_lines( m, half_red,   {{ O, axis_x }} );
                line_renderer.add_lines( m, half_green, {{ O, axis_y }} );
                line_renderer.add_lines( m, half_blue,  {{ O, axis_z }} );
            }
            {
                const glm::vec4 cyan{0.0f, 1.0f, 1.0f, 0.5f};
                const glm::vec3 velocity = rigid_body->get_linear_velocity();
                line_renderer.add_lines( m, cyan, {{ O, 4.0f * velocity }} );
            }

            const auto collision_shape = rigid_body->get_collision_shape();
            if (!collision_shape) {
                continue;
            }
            {
                const glm::vec4 purple{1.0f, 0.0f, 1.0f, 1.0f};
                // This would return center of mass in world space
                //const glm::vec3 center_of_mass = rigid_body->get_center_of_mass();
                const glm::vec3 center_of_mass = collision_shape->get_center_of_mass();
                line_renderer.add_lines(
                    m,
                    purple,
                    {
                        { O, center_of_mass },
                        { center_of_mass - dx, center_of_mass + dx },
                        { center_of_mass - dy, center_of_mass + dy },
                        { center_of_mass - dz, center_of_mass + dz },
                    }
                );

            }
        }
    }

    // Resolve per scene (#239): physics debug draw follows the scene's override.
    if (scene_root->has_physics_world() && scene_root->get_scene_settings().physics.debug_draw) {
        Physics_debug_draw     physics_debug_draw{line_renderer};
        erhe::physics::IWorld& world = scene_root->get_physics_world();
        world.debug_draw(physics_debug_draw, glm::vec3{camera->position_in_world()});
    }
}

void Debug_visualizations::raytrace_nodes_visualization(const Render_context& context)
{
    if (m_settings.raytrace == Visualization_mode::off) {
        return;
    }

    const auto& scene_root = context.scene_view.get_scene_root();
    if (!scene_root) {
        return;
    }

    ERHE_PROFILE_FUNCTION();

    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});

    const glm::vec4 red  {1.0f, 0.0f, 0.0f, 1.0f};
    const glm::vec4 green{0.0f, 1.0f, 0.0f, 1.0f};
    const glm::vec4 blue {0.0f, 0.0f, 1.0f, 1.0f};

    for (erhe::scene::Mesh_layer* layer : scene_root->layers().mesh_layers()) {
        for (const auto& mesh : layer->meshes) {
            const auto* node = mesh.get();
            if (node == nullptr) {
                continue;
            }
            if (!should_visualize(m_settings.raytrace, node)) {
                continue;
            }

            for (const auto& rt_primitive : mesh->get_rt_primitives()) {
                const auto m = rt_primitive->rt_instance->get_transform();
                line_renderer.add_lines( m, red,   {{ O, axis_x }} );
                line_renderer.add_lines( m, green, {{ O, axis_y }} );
                line_renderer.add_lines( m, blue,  {{ O, axis_z }} );
            }
        }
    }
}

void Debug_visualizations::mesh_labels(const Render_context& context, erhe::scene::Mesh* scene_mesh)
{
    const Debug_visualizations_style& style = context.app_context.editor_settings->debug_visualizations_style;
    ERHE_PROFILE_FUNCTION();

    if (
        (m_settings.vertex_labels == Visualization_mode::off) &&
        (m_settings.edge_labels   == Visualization_mode::off) &&
        (m_settings.facet_labels  == Visualization_mode::off) &&
        (m_settings.corner_labels == Visualization_mode::off)
    ) {
        return;
    }

    if (scene_mesh == nullptr) {
        return;
    }
    const erhe::scene::Node*   node   = scene_mesh;
    const erhe::scene::Camera* camera = context.camera;
    if (camera == nullptr) {
        return;
    }

    const auto projection_transforms = camera->projection_transforms(
        context.viewport,
        context.scene_view.get_reverse_depth(),
        context.scene_view.get_depth_range(),
        context.scene_view.get_conventions()
    );
    const glm::mat4 clip_from_world = projection_transforms.clip_from_world.get_matrix();
    const glm::mat4 world_from_node = node->world_from_node();

    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});

    erhe::scene::Mesh* hovered_scene_mesh{nullptr};
    const Hover_entry& content_hover = context.scene_view.get_hover(Hover_entry::content_slot);
    hovered_scene_mesh = content_hover.scene_mesh_weak.lock().get();

    // TODO: Cache set of primitives that pass filters
    for (const erhe::scene::Mesh_primitive& mesh_primitive : scene_mesh->get_primitives()) {
        const erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
        if (!primitive.render_shape) {
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry>& geometry = primitive.render_shape->get_geometry_const();
        if (!geometry) {
            continue;
        }

        const bool             is_mesh_hovered  = scene_mesh == hovered_scene_mesh;
        const bool             is_mesh_selected = scene_mesh->is_selected();
        const GEO::Mesh&       geo_mesh         = geometry->get_mesh();
        const Mesh_attributes& attributes       = geometry->get_attributes();

        if (should_visualize(m_settings.vertex_labels, is_mesh_selected, is_mesh_hovered)) {
            int label_count = 0;
            for (GEO::index_t vertex : geo_mesh.vertices) {
                const glm::vec3 p0 = to_glm_vec3(get_pointf(geo_mesh.vertices, vertex));
                glm::vec3 n{0.0f, 0.0f, 0.0f};
                const std::optional<GEO::vec3f> vertex_normal_smooth = attributes.vertex_normal_smooth.try_get(vertex);
                if (vertex_normal_smooth.has_value()) {
                    n = to_glm_vec3(vertex_normal_smooth.value());
                } else {
                    const std::optional<GEO::vec3f> vertex_normal = attributes.vertex_normal.try_get(vertex);
                    if (vertex_normal.has_value()) {
                        n = to_glm_vec3(vertex_normal.value());
                    }
                }
                const glm::vec3 p = p0 + style.vertex_label_line_length * n;

                line_renderer.set_thickness(style.vertex_label_line_width);
                line_renderer.add_lines(
                    world_from_node,
                    style.vertex_label_line_color,
                    { { p0, p } }
                );

                const std::string label_text = m_settings.vertex_positions ? fmt::format("{}: {}", vertex, p0) : fmt::format("{}", vertex);
                const uint32_t    text_color = erhe::math::convert_float4_to_uint32(style.vertex_label_text_color);
                label(context, clip_from_world, world_from_node, p, text_color, label_text);
                if (++label_count >= m_settings.max_labels) {
                    break;
                }
            }
        }

        //auto polygon_normals = geometry->polygon_attributes().find<glm::vec3>(erhe::geometry::c_polygon_normals);
        //if (polygon_normals == nullptr) {
        //    geometry->compute_polygon_normals();
        //    polygon_normals = geometry->polygon_attributes().find<glm::vec3>(erhe::geometry::c_polygon_normals);
        //}

        if (should_visualize(m_settings.edge_labels, is_mesh_selected, is_mesh_hovered)) {
            int label_count = 0;
            const float t = style.edge_label_line_length;
            for (GEO::index_t edge : geo_mesh.edges) {
                const GEO::index_t edge_a = geo_mesh.edges.vertex(edge, 0);
                const GEO::index_t edge_b = geo_mesh.edges.vertex(edge, 1);

                GEO::vec3f normal_sum{0.0f, 0.0f, 0.0f};

                const std::span<const GEO::index_t> facets = geometry->get_edge_facets(edge);
                for (GEO::index_t facet : facets) {
                    GEO::vec3f facet_normal = GEO::normalize(mesh_facet_normalf(geo_mesh, facet));
                    normal_sum += facet_normal;
                }
                const GEO::vec3f n  = GEO::normalize(normal_sum);
                const GEO::vec3f a  = get_pointf(geo_mesh.vertices, edge_a) + 0.001f * n;
                const GEO::vec3f b  = get_pointf(geo_mesh.vertices, edge_b) + 0.001f * n;
                const GEO::vec3f p0 = (a + b) / 2.0f;
                const GEO::vec3f p  = p0 + style.edge_label_text_offset * n;

                line_renderer.set_thickness(style.edge_label_line_width);
                line_renderer.add_lines(
                    world_from_node,
                    style.edge_label_line_color,
                    {
                        {
                            to_glm_vec3(t * a + (1.0f - t) * p0),
                            to_glm_vec3(t * b + (1.0f - t) * p0)
                        },
                        {
                            to_glm_vec3(p0),
                            to_glm_vec3(p)
                        }
                    }
                );

                const std::string label_text = fmt::format("{}", edge);
                const uint32_t    text_color = erhe::math::convert_float4_to_uint32(style.edge_label_text_color);
                label(context, clip_from_world, world_from_node, to_glm_vec3(p), text_color, label_text);
                if (++label_count >= m_settings.max_labels) {
                    break;
                }
            }
        }

        if (should_visualize(m_settings.facet_labels, is_mesh_selected, is_mesh_hovered)) {
            int label_count = 0;
            for (GEO::index_t facet : geo_mesh.facets) {
                if (!attributes.facet_centroid.has(facet)) {
                    continue;
                }
                const GEO::vec3f p = attributes.facet_centroid.get(facet);
                const GEO::vec3f n = GEO::normalize(mesh_facet_normalf(geo_mesh, facet));
                const GEO::vec3f l = p + style.facet_label_line_length * n;

                line_renderer.set_thickness(style.facet_label_line_width);
                line_renderer.add_lines(
                    world_from_node,
                    style.facet_label_line_color,
                    {{ to_glm_vec3(p), to_glm_vec3(l) }}
                );

                {
                    const std::string label_text = fmt::format("{}", facet);
                    const glm::vec4   p4_in_node = glm::vec4{to_glm_vec3(p) + style.facet_label_line_length * to_glm_vec3(n), 1.0f};
                    const uint32_t    text_color = erhe::math::convert_float4_to_uint32(style.facet_label_text_color);

                    label(context, clip_from_world, world_from_node, glm::vec3{p4_in_node}, text_color, label_text);
                }

                if (should_visualize(m_settings.corner_labels, is_mesh_selected, is_mesh_hovered)) {
                    for (GEO::index_t corner : geo_mesh.facets.corners(facet)) {
                        const GEO::index_t vertex      = geo_mesh.facet_corners.vertex(corner);
                        const GEO::vec3f   corner_p    = get_pointf(geo_mesh.vertices, vertex);
                        const GEO::vec3f   to_centroid = GEO::normalize(l - corner_p);
                        const GEO::vec3f   label_p     = corner_p + style.corner_label_line_length * to_centroid;

                        line_renderer.set_thickness(style.corner_label_line_width);
                        line_renderer.add_lines(
                            world_from_node,
                            style.corner_label_line_color,
                            {{ to_glm_vec3(corner_p), to_glm_vec3(label_p) }}
                        );

                        const std::string label_text = fmt::format("{}", corner);
                        const uint32_t    text_color = erhe::math::convert_float4_to_uint32(style.corner_label_text_color);
                        label(context, clip_from_world, world_from_node, to_glm_vec3(label_p), text_color, label_text);
                        if (++label_count >= m_settings.max_labels) {
                            break;
                        }
                    }
                }
                if (++label_count >= m_settings.max_labels) {
                    break;
                }
            }
        }
    }
}

void Debug_visualizations::label(
    const Render_context&  context,
    const glm::mat4&       clip_from_world,
    const glm::mat4&       world_from_node,
    const glm::vec3&       position_in_world,
    const uint32_t         text_color,
    const std::string_view label_text
)
{
    const glm::vec4 p4_in_node   = glm::vec4{position_in_world, 1.0f};
    const glm::vec4 p4_in_world  = world_from_node * p4_in_node;
    const glm::vec3 p3_in_window = context.viewport.project_to_screen_space(
        clip_from_world,
        glm::vec3{p4_in_world},
        0.0f,
        1.0f,
        context.scene_view.get_conventions()
    );
    const glm::vec2 label_size = context.app_context.text_renderer->measure(label_text).size();
    const glm::vec3 p3_in_window_z_negated{
         p3_in_window.x - label_size.x * 0.5,
         p3_in_window.y - label_size.y * 0.5,
        -p3_in_window.z
    };
    context.app_context.text_renderer->print(p3_in_window_z_negated, text_color, label_text);
}

void Debug_visualizations::shadow_debug(const Render_context& render_context)
{
    ERHE_VERIFY(render_context.render_pass != nullptr);
    // The Texel_renderer is a single shared instance owned by Editor; the
    // shadow_debug shader program is owned by Programs. Both are reached via
    // App_context (Debug_visualizations is per-view and default-constructed, so
    // it cannot own either).
    erhe::scene_renderer::Texel_renderer::Render_parameters parameters{
        .render_encoder    = *render_context.encoder,
        .shader_stages     = &render_context.app_context.programs->shadow_debug.shader_stages,
        .render_pass       = *render_context.render_pass,
        .camera            = render_context.camera_snapshot,
        .light_projections = render_context.scene_view.get_light_projections(),
        .viewport          = render_context.viewport
    };
    render_context.app_context.texel_renderer->render(parameters);
}

void Debug_visualizations::world_axes_visualization(const Render_context& render_context)
{
    constexpr glm::vec3 o    {0.0f, 0.0f, 0.0f};
    constexpr glm::vec3 x    {1.0f, 0.0f, 0.0f};
    constexpr glm::vec3 y    {0.0f, 1.0f, 0.0f};
    constexpr glm::vec3 z    {0.0f, 0.0f, 1.0f};
    constexpr glm::vec4 red  {1.0f, 0.0f, 0.0f, 1.0f};
    constexpr glm::vec4 green{0.0f, 1.0f, 0.0f, 1.0f};
    constexpr glm::vec4 blue {0.0f, 0.0f, 1.0f, 1.0f};
    erhe::renderer::Primitive_renderer line_renderer = render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    line_renderer.set_thickness(-1.0f);
    line_renderer.add_lines(red,   {{o, 100.0f * x}});
    line_renderer.add_lines(green, {{o, 100.0f * y}});
    line_renderer.add_lines(blue,  {{o, 100.0f * z}});
}


void Debug_visualizations::render(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    // render_viewport_renderables() runs twice per viewport: first the CPU
    // phase (no encoder; M2, Viewport_scene_view::record_view_tools) where
    // debug lines / labels are generated, then the encoder phase (render
    // phase) for renderables that issue draw calls. Everything below
    // generates lines / labels and must run only in the CPU phase.
    if (context.encoder != nullptr) {
        // The shadow texel visualization draws in the frames whose shadow
        // node declared its vertex shader read of the depth map (the node
        // took this view's toggle as the frame's input in M2,
        // Shadow_render_node::prepare()); the live toggle may already have
        // changed since.
        const Shadow_render_node* const shadow_render_node = context.scene_view.get_shadow_render_node();
        const Shadow_frame_result* const shadow_result = (shadow_render_node != nullptr)
            ? shadow_render_node->get_frame_result(context.app_context.graphics_device->get_frame_index())
            : nullptr;
        if ((shadow_result != nullptr) && shadow_result->texel_visualization) {
            shadow_debug(context);
        }
        return;
    }

    if (m_settings.world_axes) {
        world_axes_visualization(context);
    }

    if (
        m_settings.tool_hide &&
        context.app_context.transform_tool->is_transform_tool_active()
    ) {
        return;
    }

    std::shared_ptr<erhe::scene::Camera> selected_camera;
    const auto& selection = context.app_context.selection->get_selected_items();
    for (const auto& item : selection) {
        if (erhe::is<erhe::scene::Camera>(item)) {
            selected_camera = std::dynamic_pointer_cast<erhe::scene::Camera>(item);
        }
    }

    if (m_settings.selection) {
        selection_visualization(context);
    }

    const auto scene_root = context.scene_view.get_scene_root();
    if (!scene_root) {
        return;
    }

    erhe::renderer::Primitive_renderer line_renderer = context.get({erhe::graphics::Primitive_type::line, 2, true, true});

    scene_root->get_hosted_scene()->for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
        if (node && should_visualize(m_settings.node_axises, node)) {
            const glm::vec4 red  {1.0f, 0.0f, 0.0f, 1.0f};
            const glm::vec4 green{0.0f, 1.0f, 0.0f, 1.0f};
            const glm::vec4 blue {0.0f, 0.0f, 1.0f, 1.0f};
            const mat4 m{node->world_from_node()};
            line_renderer.set_thickness(m_selection_node_axis_width);
            line_renderer.add_lines( m, red,   {{ O, axis_x }} );
            line_renderer.add_lines( m, green, {{ O, axis_y }} );
            line_renderer.add_lines( m, blue,  {{ O, axis_z }} );
        }
        return true;
    });

    if (m_settings.animation_paths != Visualization_mode::off) {
        animation_paths_visualization(context);
    }

    if (m_settings.navigation_seeds) {
        navigation_seeds_visualization(context, *scene_root);
    }

    if (m_settings.characters) {
        characters_visualization(context, *scene_root);
    }

    if (m_settings.curves != Visualization_mode::off) {
        curves_visualization(context, *scene_root);
    }

    connectors_visualization(context, *scene_root);

    if (m_settings.kit_layouts != Visualization_mode::off) {
        kit_layouts_visualization(context, *scene_root);
    }

    for (erhe::scene::Mesh_layer* layer : scene_root->layers().mesh_layers()) {
        for (const auto& mesh : layer->meshes) {
            mesh_labels(context, mesh.get());
        }
    }

    for (const auto& light : scene_root->layers().light()->lights) {
        if (is_light_visualized(m_settings, *light)) {
            light_visualization(context, selected_camera, light.get());
        }
    }

    if (m_settings.shadow_fit_debug) {
        shadow_frustum_fit_visualization(context);
    }

    //if (m_viewport_config->debug_visualizations.camera == Visualization_mode::all)
    for (const auto& camera : scene_root->get_scene().get_cameras()) {
        if (should_visualize(m_settings.cameras, camera)) {
            camera_visualization(context, camera.get());
        }
    }

    // The scene's layout system holds every layout node with its effective
    // container values, so this reads the records instead of scanning the
    // hierarchy and allocates nothing.
    if (m_settings.layouts != Visualization_mode::off) {
        for (const std::pair<erhe::scene::Node* const, erhe::scene::Layout_data>& record :
             scene_root->get_scene().get_layout_system().get_records()
        ) {
            erhe::scene::Node* const layout_node = record.first;
            if (!should_visualize(m_settings.layouts, static_cast<const erhe::Item_base*>(layout_node))) {
                continue;
            }
            layout_visualization(context, *layout_node, record.second);
        }
    }

    // Skins can be shared by multiple meshes.
    // Visualize each skin only once.
    // In the solid style the pickable bone proxies ARE the bone display, so the
    // line drawing would just double up on them.
    // Bone selection mode shows every skeleton regardless of the Skins mode:
    // the bones are pickable there, and you cannot click what you cannot see.
    {
        const bool bone_mode = (context.app_context.mesh_component_selection != nullptr) &&
            (context.app_context.mesh_component_selection->get_mode() == Mesh_component_mode::bone);
        const bool line_style = !context.app_context.editor_settings->debug_visualizations_style.bone_solid;
        if (line_style && (bone_mode || (m_settings.skins != Visualization_mode::off))) {
            std::set<erhe::scene::Skin*> skins;
            for (erhe::scene::Mesh_layer* layer : scene_root->layers().mesh_layers()) {
                for (const auto& mesh : layer->meshes) {
                    if (!mesh->skin) {
                        continue;
                    }
                    // In bone selection mode, selection and hover land on the
                    // JOINT nodes, never on the skinned mesh - so a skin also
                    // counts as selected / hovered when any of its joints is.
                    // Without this, skins=Selected shows no skeleton lines
                    // exactly when working with bones in the line style.
                    bool selected = mesh->is_selected();
                    bool hovered  = editor::is_hovered(*mesh);
                    for (const std::shared_ptr<erhe::scene::Node>& joint : mesh->skin->skin_data.joints) {
                        if (joint) {
                            selected = selected || joint->is_selected();
                            hovered  = hovered  || editor::is_hovered(*joint);
                        }
                    }
                    if (bone_mode || should_visualize(m_settings.skins, selected, hovered)) {
                        skins.insert(mesh->skin.get());
                    }
                }
            }
            for (auto* skin : skins) {
                skin_visualization(context, *skin);
            }
        }
    }

    if (m_settings.mesh_primitive_boxes) {
        mesh_primitive_boxes_visualization(context);
    }

    if (m_settings.bone_boxes) {
        bone_boxes_visualization(context);
    }

    physics_nodes_visualization(context);

    m_joint_constraint_visualization.render(context, m_settings, context.app_context.editor_settings->debug_visualizations_style);

    raytrace_nodes_visualization(context);

    lightmap_tiles_visualization(context);

    pvs_visualization(context);
}

void Debug_visualizations::pvs_visualization(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    const Pvs_window* const window = context.app_context.pvs_window;
    if ((window == nullptr) || !window->is_overlay_enabled() || (context.camera == nullptr)) {
        return;
    }
    const std::shared_ptr<Scene_root> scene_root = context.scene_view.get_scene_root();
    if (!scene_root) {
        return;
    }
    const std::shared_ptr<erhe::scene::Pvs_database> database = scene_root->get_pvs_database();
    erhe::renderer::Primitive_renderer line_renderer = context.get(
        erhe::renderer::Debug_renderer_config{
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = true,
            .draw_hidden       = true,
            .xray              = true
        }
    );
    line_renderer.set_thickness(-2.0f);

    // The camera's query box (Render_settings::pvs_query_margin around the
    // camera position, the box the view registers).
    const glm::vec3 position = glm::vec3{context.camera->world_from_node()[3]};
    const float     margin   = context.app_context.render_settings->pvs_query_margin;
    constexpr glm::vec4 query_color{1.0f, 1.0f, 0.0f, 1.0f};
    line_renderer.add_cube(glm::mat4{1.0f}, query_color, position - glm::vec3{margin}, position + glm::vec3{margin});
    if (!database) {
        return;
    }

    // The cells of the grid within one cell of the camera's cell (clamped
    // to the grid): white the camera's cell, green a cell with a PVS, gray
    // one without (everything visible).
    const erhe::scene::Pvs_header& header = database->get_header();
    const glm::vec3  local  = (position - header.grid_origin) / header.cell_size;
    const glm::ivec3 counts = glm::ivec3{header.cell_counts};
    const glm::ivec3 center = glm::clamp(glm::ivec3{glm::floor(local)}, glm::ivec3{0}, counts - glm::ivec3{1});
    const std::optional<uint32_t> camera_cell = database->find_cell(position);
    constexpr glm::vec4 camera_color {1.0f, 1.0f, 1.0f, 1.0f};
    constexpr glm::vec4 pvs_color    {0.2f, 1.0f, 0.3f, 1.0f};
    constexpr glm::vec4 no_pvs_color {0.5f, 0.5f, 0.5f, 1.0f};
    for (int z = std::max(0, center.z - 1); z <= std::min(counts.z - 1, center.z + 1); ++z) {
        for (int y = std::max(0, center.y - 1); y <= std::min(counts.y - 1, center.y + 1); ++y) {
            for (int x = std::max(0, center.x - 1); x <= std::min(counts.x - 1, center.x + 1); ++x) {
                const uint32_t  cell     = static_cast<uint32_t>(x + (counts.x * (y + (counts.y * z))));
                const glm::vec3 cell_min = header.grid_origin + (glm::vec3{glm::ivec3{x, y, z}} * header.cell_size);
                const glm::vec4 color =
                    (camera_cell.has_value() && (camera_cell.value() == cell)) ? camera_color :
                    database->has_cell_pvs(cell)                               ? pvs_color    :
                                                                                 no_pvs_color;
                line_renderer.add_cube(glm::mat4{1.0f}, color, cell_min, cell_min + glm::vec3{header.cell_size});
            }
        }
    }
}

void Debug_visualizations::lightmap_tiles_visualization(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    const Lightmap_baker* const baker = context.app_context.lightmap_baker;
    if ((baker == nullptr) || !baker->get_show_tile_bounds()) {
        return;
    }
    const Lightmap_baker::Atlas_layout& layout = baker->get_layout();
    if (layout.tiles.empty()) {
        return;
    }
    // X-ray so tiles read through the very geometry they contain.
    erhe::renderer::Primitive_renderer line_renderer = context.get(
        erhe::renderer::Debug_renderer_config{
            .primitive_type    = erhe::graphics::Primitive_type::line,
            .stencil_reference = 2,
            .draw_visible      = true,
            .draw_hidden       = true,
            .xray              = true
        }
    );
    line_renderer.set_thickness(-2.0f); // negative = pixels, no distance scaling
    constexpr glm::vec4 active_color      {1.0f, 1.0f, 1.0f, 1.0f}; // white: gathering (camera clamp)
    constexpr glm::vec4 resident_color    {0.0f, 1.0f, 1.0f, 1.0f}; // cyan: display slot, not gathering
    constexpr glm::vec4 non_resident_color{0.6f, 0.2f, 0.9f, 1.0f}; // purple: no display slot
    for (int tile = 0; tile < layout.get_tile_count(); ++tile) {
        const Lightmap_baker::Tile& layout_tile = layout.tiles[static_cast<std::size_t>(tile)];
        if (!layout_tile.world_bounds.is_valid_3d()) {
            continue;
        }
        const glm::vec4 color = baker->is_tile_active(tile) ? active_color
            : (layout_tile.slot >= 0)                       ? resident_color
            :                                                 non_resident_color;
        line_renderer.add_cube(
            glm::mat4{1.0f},
            color,
            layout_tile.world_bounds.min,
            layout_tile.world_bounds.max
        );
    }
}

void Debug_visualizations::make_combo(const char* label, Visualization_mode& visualization)
{
    erhe::imgui::make_combo(
        label,
        visualization,
        c_visualization_mode_strings,
        IM_ARRAYSIZE(c_visualization_mode_strings)
    );
}

void Debug_visualizations::apply_debug_renderer_style(erhe::renderer::Debug_renderer& debug_renderer, const Debug_visualizations_style& style)
{
    debug_renderer.set_anti_aliasing(
        style.anti_aliased_lines ? erhe::renderer::Anti_aliasing::on : erhe::renderer::Anti_aliasing::off
    );
}

void Debug_visualizations::style_imgui(Property_editor& p, App_context& context, Debug_visualizations_style& style)
{
    ERHE_PROFILE_FUNCTION();

    // Combined color (+ optional width) row, matching the former Debug
    // Visualization popup layout. Negative line widths are in pixels and do not
    // scale by distance. Captured by value into each deferred entry (the lambda
    // is stateless), so it stays valid after this function returns - the caller
    // (Settings window) flushes the entries via show_entries() later.
    auto style_row = [](glm::vec4* color, float* width) {
        ImGui::ColorEdit4("##c", &color->x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        if (width != nullptr) {
            ImGui::SameLine();
            erhe::imgui::make_line_width_edit("##w", *width);
        }
    };

    // Top-level framed group, matching how the Settings window renders the
    // other editor config sections (add_config_section).
    p.push_group(Property_row_id::debug_debug_visualizations_style, "Debug Visualizations Style", ImGuiTreeNodeFlags_Framed);

    // Debug renderer configuration. The checkbox is the change site: the
    // renderer is updated on the edit, not per frame.
    p.push_group(Property_row_id::debug_lines, "Lines", ImGuiTreeNodeFlags_None);
    p.add_entry(Property_row_id::debug_anti_aliased, "Anti-aliased", [&context, &style]() {
        if (ImGui::Checkbox("##", &style.anti_aliased_lines) && (context.debug_renderer != nullptr)) {
            apply_debug_renderer_style(*context.debug_renderer, style);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Analytic anti-aliasing of wide debug lines (one-pixel fringe, sub-pixel fade); off draws a binary edge");
        }
    });
    p.pop_group();

    p.push_group(Property_row_id::debug_shadow_fit, "Shadow Fit", ImGuiTreeNodeFlags_None);
    // Casters: affecting color, culled color, line width.
    p.add_entry(Property_row_id::debug_casters, "Casters", [&style]() {
        ImGui::ColorEdit4("##affecting", &style.shadow_fit_casters_color.x,        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##culled",    &style.shadow_fit_casters_culled_color.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        erhe::imgui::make_line_width_edit("##w", style.shadow_fit_casters_width);
    });
    p.add_entry(Property_row_id::debug_caster_hull, "Caster Hull",  [style_row, &style](){ style_row(&style.shadow_fit_caster_hull_color,  &style.shadow_fit_caster_hull_width); });
    p.add_entry(Property_row_id::debug_view_frustum, "View Frustum", [style_row, &style](){ style_row(&style.shadow_fit_view_frustum_color, &style.shadow_fit_view_frustum_width); });
    // Receivers: passing color, culled color, line width.
    p.add_entry(Property_row_id::debug_receivers, "Receivers", [&style]() {
        ImGui::ColorEdit4("##pass",   &style.shadow_fit_receivers_color.x,        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##culled", &style.shadow_fit_receivers_culled_color.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        erhe::imgui::make_line_width_edit("##w", style.shadow_fit_receivers_width);
    });
    p.add_entry(Property_row_id::debug_receiver_hull_unclipped, "Receiver Hull Unclipped", [style_row, &style](){ style_row(&style.shadow_fit_receiver_hull_unclipped_color, &style.shadow_fit_receiver_hull_unclipped_width); });
    p.add_entry(Property_row_id::debug_receiver_hull_clipped, "Receiver Hull Clipped",   [style_row, &style](){ style_row(&style.shadow_fit_receiver_hull_color,           &style.shadow_fit_receiver_hull_width); });
    p.add_entry(Property_row_id::debug_volume_planes, "Volume Planes",    [style_row, &style](){ style_row(&style.shadow_fit_volume_planes_color,    &style.shadow_fit_volume_planes_width); });
    p.add_entry(Property_row_id::debug_far_plane_hull, "Far Plane Hull",   [style_row, &style](){ style_row(&style.shadow_fit_far_plane_hull_color,   &style.shadow_fit_far_plane_hull_width); });
    p.add_entry(Property_row_id::debug_fit_points, "Fit Points",       [style_row, &style](){ style_row(&style.shadow_fit_points_color,           &style.shadow_fit_points_width); });
    p.add_entry(Property_row_id::debug_light_plane_hull, "Light Plane Hull", [style_row, &style](){ style_row(&style.shadow_fit_light_plane_hull_color, &style.shadow_fit_light_plane_hull_width); });
    p.add_entry(Property_row_id::debug_obb, "OBB",              [style_row, &style](){ style_row(&style.shadow_fit_obb_color,              &style.shadow_fit_obb_width); });
    p.add_entry(Property_row_id::debug_obb_edge, "OBB Edge",         [style_row, &style](){ style_row(&style.shadow_fit_obb_edge_color,         &style.shadow_fit_obb_edge_width); });
    p.add_entry(Property_row_id::debug_box_points, "Box: Points",      [style_row, &style](){ style_row(&style.shadow_fit_box_fit_color,          nullptr); });
    p.add_entry(Property_row_id::debug_box_frustum, "Box: Frustum",     [style_row, &style](){ style_row(&style.shadow_fit_box_frustum_color,      nullptr); });
    p.add_entry(Property_row_id::debug_box_range_cap, "Box: Range Cap",   [style_row, &style](){ style_row(&style.shadow_fit_box_cap_color,          nullptr); });
    p.add_entry(Property_row_id::debug_box_final, "Box: Final",       [style_row, &style](){ style_row(&style.shadow_fit_box_final_color,        nullptr); });
    p.add_entry(Property_row_id::debug_box_width, "Box Width",        [&style](){ erhe::imgui::make_line_width_edit("##", style.shadow_fit_box_width); });
    p.pop_group();

    p.push_group(Property_row_id::debug_selection, "Selection", ImGuiTreeNodeFlags_None);
    p.add_entry(Property_row_id::debug_selection_major_color, "Selection Major Color", [&style](){ ImGui::ColorEdit4 ("##", &style.selection_major_color.x, ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_selection_minor_color, "Selection Minor Color", [&style](){ ImGui::ColorEdit4 ("##", &style.selection_minor_color.x, ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_group_major_color, "Group Major Color",     [&style](){ ImGui::ColorEdit4 ("##", &style.group_selection_major_color.x, ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_group_minor_color, "Group Minor Color",     [&style](){ ImGui::ColorEdit4 ("##", &style.group_selection_minor_color.x, ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_selection_major_width, "Selection Major Width", [&style](){ ImGui::SliderFloat("##", &style.selection_major_width, 0.1f, 100.0f); });
    p.add_entry(Property_row_id::debug_selection_minor_width, "Selection Minor Width", [&style](){ ImGui::SliderFloat("##", &style.selection_minor_width, 0.1f, 100.0f); });
    p.pop_group();

    p.add_entry(Property_row_id::debug_sphere_step_count, "Sphere Step Count", [&style](){ ImGui::SliderInt  ("##", &style.sphere_step_count,    1,    200); });
    p.add_entry(Property_row_id::debug_light_line_width, "Light Line Width",  [&style](){ ImGui::SliderFloat("##", &style.light_line_width,     0.1f, 100.0f); });
    p.add_entry(Property_row_id::debug_light_ray_count, "Light Ray Count",   [&style](){ ImGui::SliderInt  ("##", &style.light_ray_count,        0,    64); });
    p.add_entry(Property_row_id::debug_light_ray_inner_radius_px, "Light Ray Inner Radius (px)", [&style](){ ImGui::SliderFloat("##", &style.light_ray_inner_radius, 0.0f, 100.0f); });
    p.add_entry(Property_row_id::debug_light_ray_length_px, "Light Ray Length (px)",       [&style](){ ImGui::SliderFloat("##", &style.light_ray_length,       0.0f, 100.0f); });
    p.add_entry(Property_row_id::debug_light_ray_width_px, "Light Ray Width (px)",        [&style](){ ImGui::SliderFloat("##", &style.light_ray_width,        0.1f, 20.0f); });
    p.add_entry(Property_row_id::debug_spot_light_ring, "Spot Light Ring",             [&style](){ ImGui::Checkbox   ("##", &style.spot_light_ring); });
    p.add_entry(Property_row_id::debug_spot_light_cone, "Spot Light Cone",             [&style](){ ImGui::Checkbox   ("##", &style.spot_light_cone); });
    p.add_entry(Property_row_id::debug_spot_light_cylinder, "Spot Light Cylinder",         [&style](){ ImGui::Checkbox   ("##", &style.spot_light_cylinder); });
    p.add_entry(Property_row_id::debug_point_light_range_sphere, "Point Light Range Sphere",    [&style](){ ImGui::Checkbox   ("##", &style.point_light_range_sphere); });
    p.add_entry(Property_row_id::debug_camera_line_width, "Camera Line Width", [&style](){ ImGui::SliderFloat("##", &style.camera_line_width,    0.1f, 100.0f); });
    p.add_entry(Property_row_id::debug_camera_line_color, "Camera Line Color", [&style](){ ImGui::ColorEdit4 ("##", &style.camera_line_color.x,  ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_layout_line_width, "Layout Line Width", [&style](){ ImGui::SliderFloat("##", &style.layout_line_width,    0.1f, 100.0f); });
    p.add_entry(Property_row_id::debug_layout_line_color, "Layout Line Color", [&style](){ ImGui::ColorEdit4 ("##", &style.layout_line_color.x,  ImGuiColorEditFlags_Float); });
    // Curve prims (doc/editor/curves.md "Drawing"); read at draw time, so an edit shows on the next frame.
    p.push_group(Property_row_id::debug_curves_style, "Curves", ImGuiTreeNodeFlags_None);
    p.add_entry(Property_row_id::debug_curve_selected,     "Selected",     [style_row, &style](){ style_row(&style.curve_selected_color,    &style.curve_selected_width); });
    p.add_entry(Property_row_id::debug_curve_unselected,   "Unselected",   [style_row, &style](){ style_row(&style.curve_unselected_color,  &style.curve_unselected_width); });
    p.add_entry(Property_row_id::debug_curve_handle_lines, "Handle Lines", [style_row, &style](){ style_row(&style.curve_handle_line_color, &style.curve_handle_line_width); });
    p.add_entry(Property_row_id::debug_curve_point_markers, "Markers", [&style]() {
        ImGui::ColorEdit4("##point",  &style.curve_point_marker_color.x,  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##corner", &style.curve_corner_marker_color.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##handle", &style.curve_handle_marker_color.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        erhe::imgui::make_line_width_edit("##w", style.curve_marker_width);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Point, corner and handle end crosses; line width");
        }
    });
    p.add_entry(Property_row_id::debug_curve_marker_size, "Marker Size", [&style](){ ImGui::SetNextItemWidth(80.0f); ImGui::DragFloat("##", &style.curve_marker_size, 0.0005f, 0.0f, 0.1f, "%.4f"); });
    p.add_entry(Property_row_id::debug_curve_hidden, "Hidden Strength", [&style](){ ImGui::SetNextItemWidth(80.0f); ImGui::SliderFloat("##", &style.curve_hidden_strength, 0.0f, 1.0f, "%.2f"); });
    p.pop_group();

    // The camera-facing point circles of the curve and lattice tools (doc/editor/point_set_editing.md).
    p.push_group(Property_row_id::debug_point_handles_style, "Point Handles", ImGuiTreeNodeFlags_None);
    const auto point_row = [](glm::vec4* color, float* size) {
        ImGui::ColorEdit4("##c", &color->x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.0f);
        ImGui::DragFloat("##s", size, 0.0005f, 0.0f, 0.1f, "%.4f");
    };
    p.add_entry(Property_row_id::debug_point_handle,   "Handle",   [point_row, &style](){ point_row(&style.point_handle_color,   &style.point_handle_size); });
    p.add_entry(Property_row_id::debug_point_hover,    "Hovered",  [point_row, &style](){ point_row(&style.point_hover_color,    &style.point_hover_size); });
    p.add_entry(Property_row_id::debug_point_selected, "Selected", [point_row, &style](){ point_row(&style.point_selected_color, &style.point_selected_size); });
    p.add_entry(Property_row_id::debug_point_hidden,   "Hidden Strength", [&style](){ ImGui::SetNextItemWidth(80.0f); ImGui::SliderFloat("##", &style.point_hidden_strength, 0.0f, 1.0f, "%.2f"); });
    p.add_entry(Property_row_id::debug_point_circle_width, "Line Width", [&style](){ erhe::imgui::make_line_width_edit("##", style.point_circle_width); });
    p.pop_group();

    // Kit piece connector indicators (doc/editor/level_tools.md "Connector indicators").
    p.push_group(Property_row_id::debug_connectors_style, "Connectors", ImGuiTreeNodeFlags_None);
    p.add_entry(Property_row_id::debug_connector_roles, "Colors", [&style]() {
        ImGui::ColorEdit4("##piece",   &style.connector_color.x,         ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##chosen",  &style.connector_chosen_color.x,  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##moved",   &style.connector_moved_color.x,   ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##target",  &style.connector_target_color.x,  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##snapped", &style.connector_snapped_color.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        erhe::imgui::make_line_width_edit("##w", style.connector_width);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Piece, chosen, moved, target and snapped connectors; line width");
        }
    });
    p.add_entry(Property_row_id::debug_connector_size, "Size", [&style](){ ImGui::SetNextItemWidth(80.0f); ImGui::DragFloat("##", &style.connector_size, 0.001f, 0.0f, 0.5f, "%.3f"); });
    p.pop_group();

    // Parameter handles of the selected kit piece (doc/editor/level_tools.md "Parameter handles").
    p.push_group(Property_row_id::debug_parameter_handles_style, "Parameter Handles", ImGuiTreeNodeFlags_None);
    const auto handle_row = [](glm::vec4* color, float* size, float* width) {
        ImGui::ColorEdit4("##c", &color->x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.0f);
        ImGui::DragFloat("##s", size, 0.0005f, 0.0f, 0.1f, "%.4f");
        ImGui::SameLine();
        erhe::imgui::make_line_width_edit("##w", *width);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Line width");
        }
    };
    p.add_entry(Property_row_id::debug_parameter_handle_idle,  "Idle",    [handle_row, &style](){ handle_row(&style.parameter_handle_idle_color,  &style.parameter_handle_idle_size,  &style.parameter_handle_idle_width); });
    p.add_entry(Property_row_id::debug_parameter_handle_hover, "Hovered", [handle_row, &style](){ handle_row(&style.parameter_handle_hover_color, &style.parameter_handle_hover_size, &style.parameter_handle_hover_width); });
    p.add_entry(Property_row_id::debug_parameter_handle_fill,  "Fill Strength", [&style](){ ImGui::SetNextItemWidth(80.0f); ImGui::SliderFloat("##", &style.parameter_handle_fill_strength, 0.0f, 1.0f, "%.2f"); });
    p.pop_group();

    // Kit layout node outlines (doc/editor/level_tools.md "Kit layout drawing").
    p.push_group(Property_row_id::debug_kit_layouts_style, "Kit Layouts", ImGuiTreeNodeFlags_None);
    p.add_entry(Property_row_id::debug_kit_layout_colors, "Colors", [&style]() {
        ImGui::ColorEdit4("##outline",   &style.kit_layout_color.x,           ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        erhe::imgui::make_line_width_edit("##w", style.kit_layout_width);
        ImGui::SameLine();
        ImGui::ColorEdit4("##footprint", &style.kit_layout_footprint_color.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##spacing",   &style.kit_layout_spacing_color.x,   ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        erhe::imgui::make_line_width_edit("##cw", style.kit_layout_circle_width);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Outline and ticks, their width; scatter footprint and spacing circles, their width");
        }
    });
    p.add_entry(Property_row_id::debug_kit_layout_tick_size, "Tick Size", [&style](){ ImGui::SetNextItemWidth(80.0f); ImGui::DragFloat("##", &style.kit_layout_tick_size, 0.001f, 0.0f, 0.5f, "%.3f"); });
    p.pop_group();

    // The Foliage Paint tool's brush (doc/editor/level_tools.md "Foliage paint").
    p.add_entry(Property_row_id::debug_foliage_brush_colors, "Foliage Brush", [&style]() {
        ImGui::ColorEdit4("##paint",  &style.foliage_paint_color.x,  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##remove", &style.foliage_remove_color.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("The foliage brush circle and normal: idle and painting, removing");
        }
    });
    // The Terrain tool's brush (doc/editor/terrain.md "Terrain tool").
    p.add_entry(Property_row_id::debug_terrain_brush_colors, "Terrain Brush", [&style]() {
        ImGui::ColorEdit4("##brush",  &style.terrain_brush_color.x,  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        ImGui::ColorEdit4("##stroke", &style.terrain_stroke_color.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("The terrain brush circles: idle, during a stroke");
        }
    });

    p.add_entry(Property_row_id::debug_primitive_boxes, "Primitive Boxes",   [style_row, &style](){ style_row(&style.mesh_primitive_box_color, &style.mesh_primitive_box_width); });
    p.add_entry(Property_row_id::debug_bone_boxes, "Bone Boxes",        [style_row, &style](){ style_row(&style.bone_box_color,           &style.bone_box_width); });
    // Skin bone visualization: colors alternate by joint hierarchy depth (A = even, B = odd) + line width.
    p.add_entry(Property_row_id::debug_skin_bones, "Skin Bones", [&style, &context]() {
        // Color A also feeds the unselected bone proxy material.
        if (ImGui::ColorEdit4("##a", &style.skin_bone_color_a.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float)) {
            if (context.bone_visualization != nullptr) {
                context.bone_visualization->apply_style_colors();
            }
        }
        ImGui::SameLine();
        ImGui::ColorEdit4("##b", &style.skin_bone_color_b.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float);
        ImGui::SameLine();
        erhe::imgui::make_line_width_edit("##w", style.skin_bone_width);
        ImGui::SameLine();
        ImGui::Checkbox("X-Ray##skin_xray", &style.skin_bone_xray);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Draw bones occluded by geometry at full strength instead of the dim hidden-line look.\n"
                "Bone visibility is then controlled by the bone colors' alpha."
            );
        }
    });

    // Bone selection colors. The solid bone style draws these through the bone
    // proxy materials, which Bone_visualization owns - so the edit is pushed
    // into it here, on the frame the color actually changed, rather than
    // re-applied every frame. Color A above feeds the same materials.
    p.add_entry(Property_row_id::debug_bone_selected_color, "Bone Selected Color", [&style, &context]() {
        const bool changed = ImGui::ColorEdit4("##", &style.bone_selected_color.x, ImGuiColorEditFlags_Float);
        if (changed && (context.bone_visualization != nullptr)) {
            context.bone_visualization->apply_style_colors();
        }
    });
    p.add_entry(Property_row_id::debug_bone_hover_color, "Bone Hover Color", [&style, &context]() {
        if (ImGui::ColorEdit4("##", &style.bone_hover_color.x, ImGuiColorEditFlags_Float)) {
            if (context.bone_visualization != nullptr) {
                context.bone_visualization->apply_style_colors();
            }
        }
    });
    // Solid style and width are pushed into Bone_visualization at the edit,
    // like the colors above: solid re-derives proxy visibility, width rebuilds
    // the proxy transforms.
    p.add_entry(Property_row_id::debug_solid_bones, "Solid Bones", [&style, &context]() {
        if (ImGui::Checkbox("##", &style.bone_solid)) {
            if (context.bone_visualization != nullptr) {
                context.bone_visualization->apply_style_shape();
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Draw skeleton bones as N.V shaded solid octahedra (the pickable bone\n"
                "proxies) instead of lines. The bones sit inside the skinned mesh, so\n"
                "at small bone widths they are hidden by it."
            );
        }
    });
    p.add_entry(Property_row_id::debug_bone_aspect_ratio, "Bone Aspect Ratio", [&style, &context]() {
        if (ImGui::DragFloat("##", &style.bone_aspect_ratio, 0.005f, 0.005f, 2.0f, "%.3f")) {
            if (context.bone_visualization != nullptr) {
                context.bone_visualization->apply_style_shape();
            }
        }
    });

    // The surface normal Hover_tool draws at the hovered point.
    p.push_group(Property_row_id::debug_hover_ray, "Hover Ray", ImGuiTreeNodeFlags_None);
    p.add_entry(Property_row_id::debug_hover_ray_length,     "Length",         [&style](){ ImGui::SetNextItemWidth(80.0f); ImGui::DragFloat("##", &style.hover_normal_length, 0.01f, 0.0f, 100.0f, "%.2f"); });
    p.add_entry(Property_row_id::debug_hover_ray_width,      "Line Width",     [&style](){ erhe::imgui::make_line_width_edit("##", style.hover_normal_width); });
    p.add_entry(Property_row_id::debug_hover_ray_mesh_color, "Mesh Hit Color", [&style](){ ImGui::ColorEdit4("##", &style.hover_normal_mesh_color.x, ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_hover_ray_grid_color, "Grid Hit Color", [&style](){ ImGui::ColorEdit4("##", &style.hover_normal_grid_color.x, ImGuiColorEditFlags_Float); });
    p.pop_group();

    p.push_group(Property_row_id::debug_annotations, "Annotations", ImGuiTreeNodeFlags_None);
    p.add_entry(Property_row_id::debug_vertex_label_text_color, "Vertex Label Text Color",  [&style](){ ImGui::ColorEdit4 ("##", &style.vertex_label_text_color.x, ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_vertex_label_line_color, "Vertex Label Line Color",  [&style](){ ImGui::ColorEdit4 ("##", &style.vertex_label_line_color.x, ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_vertex_label_line_width, "Vertex Label Line Width",  [&style](){ ImGui::SliderFloat("##", &style.vertex_label_line_width,   0.0f, 4.0f); });
    p.add_entry(Property_row_id::debug_vertex_label_line_length, "Vertex Label Line Length", [&style](){ ImGui::SliderFloat("##", &style.vertex_label_line_length,  0.0f, 1.0f); });
    p.add_entry(Property_row_id::debug_edge_label_text_color, "Edge Label Text Color",    [&style](){ ImGui::ColorEdit4 ("##", &style.edge_label_text_color.x,   ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_edge_label_text_offset, "Edge Label Text Offset",   [&style](){ ImGui::SliderFloat("##", &style.edge_label_text_offset,    0.0f, 1.0f); });
    p.add_entry(Property_row_id::debug_edge_label_line_color, "Edge Label Line Color",    [&style](){ ImGui::ColorEdit4 ("##", &style.edge_label_line_color.x,   ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_edge_label_line_width, "Edge Label Line Width",    [&style](){ ImGui::SliderFloat("##", &style.edge_label_line_width,     0.0f, 4.0f); });
    p.add_entry(Property_row_id::debug_edge_label_line_length, "Edge Label Line Length",   [&style](){ ImGui::SliderFloat("##", &style.edge_label_line_length,    0.0f, 1.0f); });
    p.add_entry(Property_row_id::debug_facet_label_text_color, "Facet Label Text Color",   [&style](){ ImGui::ColorEdit4 ("##", &style.facet_label_text_color.x,  ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_facet_label_line_color, "Facet Label Line Color",   [&style](){ ImGui::ColorEdit4 ("##", &style.facet_label_line_color.x,  ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_facet_label_line_width, "Facet Label Line Width",   [&style](){ ImGui::SliderFloat("##", &style.facet_label_line_width,    0.0f, 4.0f); });
    p.add_entry(Property_row_id::debug_facet_label_line_length, "Facet Label Line Length",  [&style](){ ImGui::SliderFloat("##", &style.facet_label_line_length,   0.0f, 1.0f); });
    p.add_entry(Property_row_id::debug_corner_label_text_color, "Corner Label Text Color",  [&style](){ ImGui::ColorEdit4 ("##", &style.corner_label_text_color.x, ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_corner_label_line_color, "Corner Label Line Color",  [&style](){ ImGui::ColorEdit4 ("##", &style.corner_label_line_color.x, ImGuiColorEditFlags_Float); });
    p.add_entry(Property_row_id::debug_corner_label_line_width, "Corner Label Line Width",  [&style](){ ImGui::SliderFloat("##", &style.corner_label_line_width,   0.0f, 4.0f); });
    p.add_entry(Property_row_id::debug_corner_label_line_length, "Corner Label Line Length", [&style](){ ImGui::SliderFloat("##", &style.corner_label_line_length,  0.0f, 1.0f); });
    p.pop_group();

    // Joint constraint visualization (doc/editor/tools.md "Debug_visualizations").
    p.push_group(Property_row_id::debug_joint_constraints, "Joint Constraints", ImGuiTreeNodeFlags_None);
    p.add_entry(Property_row_id::debug_joint_size, "Joint Size", [&style](){
        ImGui::DragFloat("##", &style.joint_size, 0.005f, 0.0f, 10.0f, "%.3f");
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("World-space size; 0 derives it per joint from the body size or the bone length");
        }
    });
    p.add_entry(Property_row_id::debug_line_widths, "Line Widths", [&style](){
        erhe::imgui::make_line_width_edit("##w", style.joint_line_width);
        ImGui::SameLine();
        erhe::imgui::make_line_width_edit("##t", style.joint_thin_line_width);
    });
    p.add_entry(Property_row_id::debug_limit, "Limit",        [style_row, &style](){ style_row(&style.joint_limit_color,        nullptr); });
    p.add_entry(Property_row_id::debug_free, "Free",         [style_row, &style](){ style_row(&style.joint_free_color,         nullptr); });
    p.add_entry(Property_row_id::debug_value, "Value",        [style_row, &style](){ style_row(&style.joint_value_color,        nullptr); });
    p.add_entry(Property_row_id::debug_violation, "Violation",    [style_row, &style](){ style_row(&style.joint_violation_color,    nullptr); });
    p.add_entry(Property_row_id::debug_pending, "Pending",      [style_row, &style](){ style_row(&style.joint_pending_color,      nullptr); });
    p.add_entry(Property_row_id::debug_approximated, "Approximated", [style_row, &style](){ style_row(&style.joint_approximated_color, nullptr); });
    p.add_entry(Property_row_id::debug_backend, "Backend",      [style_row, &style](){ style_row(&style.joint_backend_color,      nullptr); });
    p.add_entry(Property_row_id::debug_body_link, "Body Link",    [style_row, &style](){ style_row(&style.joint_body_link_color,    nullptr); });
    p.add_entry(Property_row_id::debug_ik_swing, "IK Swing",     [style_row, &style](){ style_row(&style.ik_limit_swing_color,     nullptr); });
    p.add_entry(Property_row_id::debug_ik_twist, "IK Twist",     [style_row, &style](){ style_row(&style.ik_limit_twist_color,     nullptr); });
    p.pop_group();

    p.pop_group();
}

void Debug_visualizations::imgui(Scene_view& scene_view, App_context& app_context)
{
    ERHE_PROFILE_FUNCTION();

    Property_editor& p = m_property_editor;
    const auto scene_view_camera = scene_view.get_camera();
    if (!scene_view_camera) {
        ImGui::Text("- Scene_view without Camera - ");
    } else {
        const std::string text = fmt::format(
            "- Scene_view with Camera {} @ {} - ",
            scene_view_camera->get_name(),
            glm::vec3{scene_view_camera->position_in_world()}
        );
        ImGui::TextUnformatted(text.c_str());
    }

    p.reset();
    p.add_entry(Property_row_id::debug_node_axises, "Node Axises", [this](){ make_combo("##", m_settings.node_axises); });
    p.add_entry(Property_row_id::debug_animation_paths, "Animation Paths", [this](){
        // The targeted animation's paths: no hovered mode, a path is per
        // target node and hover picks meshes.
        static constexpr const char* c_animation_path_mode_strings[] = { "Off", "Selected", "All" };
        static constexpr Visualization_mode c_animation_path_modes[] = { Visualization_mode::off, Visualization_mode::selected, Visualization_mode::all };
        int index = 0;
        for (int i = 0; i < 3; ++i) {
            if (c_animation_path_modes[i] == m_settings.animation_paths) {
                index = i;
            }
        }
        if (ImGui::Combo("##", &index, c_animation_path_mode_strings, 3)) {
            m_settings.animation_paths = c_animation_path_modes[index];
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Paths of the animation targeted in the Animation window:\n"
                "translation sampled at Path Interval (cyan / magenta segments)\n"
                "and the node axes at the current time."
            );
        }
    });
    p.add_entry(Property_row_id::debug_curves, "Curves", [this](){
        static constexpr const char* c_curve_mode_strings[] = { "Off", "Selected", "All" };
        static constexpr Visualization_mode c_curve_modes[] = { Visualization_mode::off, Visualization_mode::selected, Visualization_mode::all };
        int index = 0;
        for (int i = 0; i < 3; ++i) {
            if (c_curve_modes[i] == m_settings.curves) {
                index = i;
            }
        }
        if (ImGui::Combo("##", &index, c_curve_mode_strings, 3)) {
            m_settings.curves = c_curve_modes[index];
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Curve prims: a selected curve with its control points and handles,\nan unselected one (All) as a thin dim line.");
        }
    });
    p.add_entry(Property_row_id::debug_connectors, "Connectors", [this](){
        static constexpr const char* c_connector_mode_strings[] = { "Off", "Selected", "All" };
        static constexpr Visualization_mode c_connector_modes[] = { Visualization_mode::off, Visualization_mode::selected, Visualization_mode::all };
        int index = 0;
        for (int i = 0; i < 3; ++i) {
            if (c_connector_modes[i] == m_settings.connectors) {
                index = i;
            }
        }
        if (ImGui::Combo("##", &index, c_connector_mode_strings, 3)) {
            m_settings.connectors = c_connector_modes[index];
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Kit piece connectors: an outward arrow and an up tick.\nA Transform tool drag with Connector Snap shows its own: the moved ones,\nthe targets in reach and the snapped pair.");
        }
    });
    p.add_entry(Property_row_id::debug_kit_layouts, "Kit Layouts", [this](){
        static constexpr const char* c_kit_layout_mode_strings[] = { "Off", "Selected", "All" };
        static constexpr Visualization_mode c_kit_layout_modes[] = { Visualization_mode::off, Visualization_mode::selected, Visualization_mode::all };
        int index = 0;
        for (int i = 0; i < 3; ++i) {
            if (c_kit_layout_modes[i] == m_settings.kit_layouts) {
                index = i;
            }
        }
        if (ImGui::Combo("##", &index, c_kit_layout_mode_strings, 3)) {
            m_settings.kit_layouts = c_kit_layout_modes[index];
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Kit layout nodes: the line, grid, ring or scatter region outline with a tick per element;\na selected scatter also shows a footprint and a spacing circle per piece.");
        }
    });
    p.add_entry(Property_row_id::debug_parameter_handles, "Parameter Handles", [this, &app_context](){
        if (ImGui::Checkbox("##", &m_settings.parameter_handles)) {
            // In the next frame's prepare phase: the end of a drag changes the scene.
            app_context.imgui_windows->queue([&app_context]() {
                app_context.kit_piece_handle_tool->on_handles_hidden();
                app_context.schematic_handle_tool->on_handles_hidden();
            });
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Handles of the selected kit piece's dimension parameters (width, height, radius, ...)\nand of the handle nodes of the schematic: small and dim until the pointer is on one.");
        }
    });
    p.add_entry(Property_row_id::debug_path_interval, "Path Interval", [this](){ ImGui::DragFloat("##", &m_settings.animation_path_interval, 0.01f, 0.001f, 10.0f, "%.3f s"); });
    p.add_entry(Property_row_id::debug_navigation_seeds, "Navigation Seeds", [this](){ ImGui::Checkbox("##", &m_settings.navigation_seeds); });
    p.add_entry(Property_row_id::debug_characters, "Characters", [this](){
        ImGui::Checkbox("##", &m_settings.characters);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Game characters: the capsule and facing at the start pose (blue), and while playing\nthe ground normal with the capsule colored by ground state: green grounded, yellow steep, orange not supported, red in air.");
        }
    });
#if defined(ERHE_USE_DETOUR)
    // The edit is the change site: the navigation passes read the view's setting as they prepare (doc/editor/navigation.md "Visualization").
    p.add_entry(Property_row_id::debug_navigation_mesh, "Navigation Mesh", [this](){
        static constexpr const char* c_navigation_mesh_strings[] = { "Off", "Reachable", "All" };
        erhe::imgui::make_combo("##", m_settings.navigation_mesh, c_navigation_mesh_strings, IM_ARRAYSIZE(c_navigation_mesh_strings));
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Polygons of the scene's navigation mesh: the reachable ones (green), or all (unreachable in magenta).");
        }
    });
    p.add_entry(Property_row_id::debug_navigation_span_tops, "Navigation Span Tops", [this](){
        ImGui::Checkbox("##", &m_settings.navigation_span_tops);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("The voxel span tops the navigation mesh build kept (Keep Span Tops in the scene's Navigation settings):\nwalkable blue, steep yellow, no area grey; every other cell height darker.");
        }
    });
    if ((m_settings.navigation_mesh != Navigation_mesh_visualization::off) || m_settings.navigation_span_tops) {
        p.add_entry(Property_row_id::debug_navigation_mesh_depth_bias, "Navigation Depth Bias", [this](){
            ImGui::SliderFloat("##", &m_settings.navigation_mesh_depth_bias, 0.0f, 5.0f, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Meters the navigation mesh is drawn nearer to the camera:\npolygons up to this much under a surface show, those behind bigger features stay hidden.");
            }
        });
    }
#endif
    p.add_entry(Property_row_id::debug_physics, "Physics",     [this](){ make_combo("##", m_settings.physics  ); });
    p.add_entry(Property_row_id::debug_raytrace, "Raytrace",    [this](){ make_combo("##", m_settings.raytrace ); });
    // Joint constraints (doc/editor/tools.md "Debug_visualizations"):
    // which ones are drawn, and which kinds.
    p.add_entry(Property_row_id::debug_joint_constraints_2, "Joint Constraints", [this](){
        static constexpr const char* c_joint_constraint_filter_strings[] = {
            "Off",
            "All",
            "Hovered Mesh",
            "Hovered Bone"
        };
        erhe::imgui::make_combo("##", m_settings.joint_constraints, c_joint_constraint_filter_strings, IM_ARRAYSIZE(c_joint_constraint_filter_strings));
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "All: every physics joint and IK-limited bone.\n"
                "Hovered Mesh: the constraints that move the hovered mesh.\n"
                "Hovered Bone: the constraints of the hovered bone\n"
                "(bones are hovered in the viewport in bone selection mode, or in the item tree)."
            );
        }
    });
    if (m_settings.joint_constraints != Joint_constraint_filter::off) {
        p.add_entry(Property_row_id::debug_physics_joints, "Physics Joints", [this](){ ImGui::Checkbox("##", &m_settings.joint_constraints_physics); });
        if (m_settings.joint_constraints_physics) {
            p.add_entry(Property_row_id::debug_contract_level, "Contract Level", [this](){
                ImGui::Checkbox("##", &m_settings.joint_constraints_contract);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("The limits as the erhe::physics joint contract states them (D6: twist about X, swing about Y and Z),\nthe same on every physics backend.");
                }
            });
            p.add_entry(Property_row_id::debug_backend_level, "Backend Level", [this](){
                ImGui::Checkbox("##", &m_settings.joint_constraints_backend);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("The limits as the built physics backend simulates them, in the backend color;\nmagenta where the backend differs from the contract.");
                }
            });
        }
        p.add_entry(Property_row_id::debug_ik_limits, "IK Limits",      [this](){ ImGui::Checkbox("##", &m_settings.joint_constraints_ik); });
    }

    p.add_entry(Property_row_id::debug_world_axes, "World Axes",   [this](){ ImGui::Checkbox   ("##", &m_settings.world_axes); });
    p.add_entry(Property_row_id::debug_shadow_debug, "Shadow Debug", [this](){ ImGui::Checkbox   ("##", &m_settings.shadow_debug); }); // shadow texel visualization
    p.add_entry(Property_row_id::debug_shadow_fit_2, "Shadow Fit",   [this](){ ImGui::Checkbox   ("##", &m_settings.shadow_fit_debug); });

    if (m_settings.shadow_fit_debug) {
        // Shadow frustum fit visualizations; data is collected per light only
        // when the Shadow Frustum Fit setting "Collect Debug Data" is enabled.
        // These are the per-view enable toggles; their appearance (colors, line
        // widths) is editor-global and edited in the Settings window
        // (Debug_visualizations_style, via Debug_visualizations::style_imgui).
        const std::shared_ptr<Scene_root> shadow_fit_scene_root = scene_view.get_scene_root();
        p.push_group(Property_row_id::debug_shadow_fit_3, "Shadow Fit", ImGuiTreeNodeFlags_None);
        // Master switch for the fit's debug-data collection
        // (Shadow_frustum_fit_settings::collect_debug of the scene; the same
        // setting as in the scene's Properties). Every element below renders from
        // the collected data, so they are all empty while this is off. Keep it
        // off when profiling: with collection off the fit performs no
        // debug-related work at all.
        if (shadow_fit_scene_root) {
            p.add_entry(Property_row_id::debug_collect_debug_data, "Collect Debug Data", [&app_context, shadow_fit_scene_root]() {
                Scene_settings after = shadow_fit_scene_root->get_scene_settings();
                if (ImGui::Checkbox("##", &after.shadow_frustum_fit.collect_debug)) {
                    app_context.operation_stack->queue(
                        std::make_shared<Scene_settings_operation>(shadow_fit_scene_root, shadow_fit_scene_root->get_scene_settings(), std::move(after), "Edit settings")
                    );
                }
            });
        }
        // Dump the current view's fit debug geometry once to the log (also
        // available over MCP as get_shadow_fit_debug). Needs Collect Debug on.
        p.add_entry(Property_row_id::debug_dump, "Dump", [this]() {
            if (ImGui::Button("Dump to Log")) {
                m_shadow_fit_dump_requested = true;
            }
        });
        // The fit and its caster classification target a single light.
        p.add_entry(Property_row_id::debug_fit_light, "Fit Light", [this, shadow_fit_scene_root]() {
            const std::shared_ptr<erhe::scene::Light> current = m_shadow_fit_light.lock();
            ImGui::SetNextItemWidth(180.0f);
            if (ImGui::BeginCombo("##fit_light", current ? current->get_name().c_str() : "(first shadow light)")) {
                if (shadow_fit_scene_root) {
                    for (const std::shared_ptr<erhe::scene::Light>& light : shadow_fit_scene_root->layers().light()->lights) {
                        if (!light) {
                            continue;
                        }
                        const bool is_selected = (light == current);
                        if (ImGui::Selectable(light->get_name().c_str(), is_selected)) {
                            m_shadow_fit_light = light;
                        }
                        if (is_selected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                }
                ImGui::EndCombo();
            }
        });
        p.add_entry(Property_row_id::debug_casters_2, "Casters",                 [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_casters); });
        p.add_entry(Property_row_id::debug_caster_hull_2, "Caster Hull",             [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_caster_hull); });
        p.add_entry(Property_row_id::debug_view_frustum_2, "View Frustum",            [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_view_frustum); });
        p.add_entry(Property_row_id::debug_receivers_2, "Receivers",               [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_receivers); });
        p.add_entry(Property_row_id::debug_receiver_hull_unclipped_2, "Receiver Hull Unclipped", [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_receiver_hull_unclipped); });
        p.add_entry(Property_row_id::debug_receiver_hull_clipped_2, "Receiver Hull Clipped",   [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_receiver_hull); });
        p.add_entry(Property_row_id::debug_volume_planes_2, "Volume Planes",           [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_volume_planes); });
        p.add_entry(Property_row_id::debug_far_plane_hull_2, "Far Plane Hull",          [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_far_plane_hull); });
        p.add_entry(Property_row_id::debug_fit_points_2, "Fit Points",              [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_points); });
        p.add_entry(Property_row_id::debug_light_plane_hull_2, "Light Plane Hull",        [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_light_plane_hull); });
        p.add_entry(Property_row_id::debug_box_points_2, "Box: Points",             [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_box_fit); });
        p.add_entry(Property_row_id::debug_box_frustum_2, "Box: Frustum",            [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_box_frustum); });
        p.add_entry(Property_row_id::debug_box_range_cap_2, "Box: Range Cap",          [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_box_cap); });
        p.add_entry(Property_row_id::debug_box_final_2, "Box: Final",              [this](){ ImGui::Checkbox("##", &m_settings.shadow_fit_box_final); });
        p.pop_group();
    }

    p.push_group(Property_row_id::debug_selection_2, "Selection",  ImGuiTreeNodeFlags_DefaultOpen); //ImGuiTreeNodeFlags_DefaultOpen);
    p.add_entry(Property_row_id::debug_selection_3, "Selection",       [this](){ ImGui::Checkbox   ("##", &m_settings.selection); });
    p.add_entry(Property_row_id::debug_bounding_points, "Bounding points", [this](){ ImGui::Checkbox   ("##", &m_settings.selection_bounding_points); });
    if (m_settings.selection_bounding_points) {
        erhe::math::Aabb   selection_bounding_box;
        erhe::math::Sphere selection_bounding_sphere;
        erhe::math::calculate_bounding_volume(m_selection_bounding_volume, selection_bounding_box, selection_bounding_sphere);
        const float box_volume    = selection_bounding_box.volume();
        const float sphere_volume = selection_bounding_sphere.volume();
        p.add_entry(Property_row_id::debug_box_volume, "Box Volume",    [this, box_volume               ](){ ImGui::Text("%f", box_volume); });
        p.add_entry(Property_row_id::debug_sphere_radius, "Sphere radius", [this, selection_bounding_sphere](){ ImGui::Text("%f", selection_bounding_sphere.radius); });
        p.add_entry(Property_row_id::debug_sphere_volume, "Sphere Volume", [this, sphere_volume            ](){ ImGui::Text("%f", sphere_volume); });
    }
    p.add_entry(Property_row_id::debug_selection_box, "Selection Box",            [this](){ ImGui::Checkbox   ("##", &m_settings.selection_box); });
    p.add_entry(Property_row_id::debug_selection_sphere, "Selection Sphere",         [this](){ ImGui::Checkbox   ("##", &m_settings.selection_sphere); });
    p.add_entry(Property_row_id::debug_selection_parts, "Selection Parts",          [this](){ ImGui::Checkbox   ("##", &m_settings.selection_parts); });
    p.add_entry(Property_row_id::debug_selection_convex_hull, "Selection Convex Hull",    [this](){ ImGui::Checkbox   ("##", &m_settings.selection_convex_hull); });
    p.add_entry(Property_row_id::debug_selection_projected_hull, "Selection Projected Hull", [this](){ ImGui::Checkbox   ("##", &m_settings.selection_convex_hull_projected); });
    p.add_entry(Property_row_id::debug_debug_convex_hull, "Debug Convex Hull",        [this](){ ImGui::Checkbox   ("##", &m_settings.debug_convex_hull); });
    p.add_entry(Property_row_id::debug_convex_hull_edge, "Convex Hull Edge",         [this](){ ImGui::InputInt("##", &m_settings.convex_hull_edge, 1, 10, ImGuiInputTextFlags_None); });
    p.pop_group();

    p.add_entry(Property_row_id::debug_gap, "Gap",                   [this](){ ImGui::SliderFloat("##", &m_settings.gap, 0.0001f, 0.1f); });
    p.add_entry(Property_row_id::debug_tool_hide, "Tool Hide",             [this](){ ImGui::Checkbox   ("##", &m_settings.tool_hide); });
    //ImGui::Checkbox   ("Raytrace",              &m_settings.raytrace);

    p.add_entry(Property_row_id::debug_frustum_box, "Frustum Box",       [this](){ ImGui::Checkbox("##", &m_settings.frustum_box); });
    p.add_entry(Property_row_id::debug_frustum_planes, "Frustum Planes",    [this](){ ImGui::Checkbox("##", &m_settings.frustum_planes); });
    p.add_entry(Property_row_id::debug_lights, "Lights",            [this](){ make_combo("##", m_settings.lights); });
    p.add_entry(Property_row_id::debug_cameras, "Cameras",           [this](){ make_combo("##", m_settings.cameras); });
    if (m_settings.cameras != Visualization_mode::off) {
        p.add_entry(Property_row_id::debug_camera_cull_test, "Camera Cull Test",  [this](){ ImGui::Checkbox   ("##", &m_settings.camera_cull_test); });
    }

    p.add_entry(Property_row_id::debug_layouts, "Layouts",           [this](){ make_combo("##", m_settings.layouts); });

    p.add_entry(Property_row_id::debug_primitive_boxes_2, "Primitive Boxes", [this](){ ImGui::Checkbox("##", &m_settings.mesh_primitive_boxes); });
    p.add_entry(Property_row_id::debug_bone_boxes_2, "Bone Boxes",      [this](){ ImGui::Checkbox("##", &m_settings.bone_boxes); });

    p.add_entry(Property_row_id::debug_skins, "Skins",          [this](){ make_combo("##", m_settings.skins); });
    // Bone display. Both only have an effect while Skins is showing something.

    p.push_group(Property_row_id::debug_annotiations, "Annotiations", ImGuiTreeNodeFlags_DefaultOpen); //ImGuiTreeNodeFlags_DefaultOpen);
    p.add_entry(Property_row_id::debug_max_labels, "Max Labels", [this](){ ImGui::SliderInt("##", &m_settings.max_labels, 0, 2000); });
    
    p.add_entry(Property_row_id::debug_show_vertices, "Show Vertices",    [this](){ make_combo("##", m_settings.vertex_labels); });
    p.add_entry(Property_row_id::debug_vertex_positions, "Vertex Positions", [this](){ ImGui::Checkbox("##", &m_settings.vertex_positions); });
    p.add_entry(Property_row_id::debug_show_facets, "Show Facets",      [this](){ make_combo("##", m_settings.facet_labels ); });
    p.add_entry(Property_row_id::debug_show_edges, "Show Edges",       [this](){ make_combo("##", m_settings.edge_labels  ); });
    p.add_entry(Property_row_id::debug_show_corners, "Show Corners",     [this](){ make_combo("##", m_settings.corner_labels); });
    p.pop_group();
    p.show_entries();
}

}

