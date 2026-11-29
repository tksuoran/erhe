#include "parsers/physics_export.hpp"

#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_mesh_system.hpp"
#include "scene/joint.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"

#include "erhe_item/hierarchy.hpp"
#include "erhe_item/item_flags.hpp"
#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"

#include <fmt/format.h>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <optional>
#include <unordered_map>
#include <vector>

namespace editor {

namespace {

constexpr float k_scale_epsilon     = 1.0e-4f;
constexpr float k_transform_epsilon = 1.0e-5f;

[[nodiscard]] auto to_neutral_combine_mode(const erhe::physics::Combine_mode mode) -> erhe::scene::Physics_combine_mode
{
    switch (mode) {
        case erhe::physics::Combine_mode::e_average:  return erhe::scene::Physics_combine_mode::e_average;
        case erhe::physics::Combine_mode::e_minimum:  return erhe::scene::Physics_combine_mode::e_minimum;
        case erhe::physics::Combine_mode::e_maximum:  return erhe::scene::Physics_combine_mode::e_maximum;
        case erhe::physics::Combine_mode::e_multiply: return erhe::scene::Physics_combine_mode::e_multiply;
        default:                                      return erhe::scene::Physics_combine_mode::e_average;
    }
}

// Rotation taking the Y axis (the glTF implicit shape axis) onto the erhe
// shape axis. Inverse of the axis handling in the Jolt shape wrappers.
[[nodiscard]] auto axis_rotation(const erhe::physics::Axis axis) -> glm::quat
{
    switch (axis) {
        case erhe::physics::Axis::X: return glm::angleAxis(-glm::half_pi<float>(), glm::vec3{0.0f, 0.0f, 1.0f});
        case erhe::physics::Axis::Z: return glm::angleAxis( glm::half_pi<float>(), glm::vec3{1.0f, 0.0f, 0.0f});
        case erhe::physics::Axis::Y:
        default:                     return glm::quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
}

[[nodiscard]] auto is_identity_rotation(const glm::quat& q) -> bool
{
    return std::abs(1.0f - std::abs(q.w)) < k_transform_epsilon;
}

[[nodiscard]] auto same_shape(const erhe::scene::Physics_shape& a, const erhe::scene::Physics_shape& b) -> bool
{
    return
        (a.type          == b.type)          &&
        (a.radius        == b.radius)        &&
        (a.size          == b.size)          &&
        (a.height        == b.height)        &&
        (a.radius_bottom == b.radius_bottom) &&
        (a.radius_top    == b.radius_top);
}

// One collider geometry contributed by a body's collision shape after
// unwrapping: the wrapper-free base shape plus the transform of its
// (possibly synthesized) collider node relative to the body node. The
// accumulated wrapper scale is what import re-applies from the collider
// node's world scale.
class Flat_shape_entry
{
public:
    const erhe::physics::ICollision_shape* base{nullptr};
    glm::quat                               rotation     {1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3                               translation  {0.0f};
    glm::vec3                               wrapper_scale{1.0f};
};

// Unwraps scale wrappers (uniform / non-uniform), accumulating their scale.
// Center-of-mass offset wrappers do not appear here: the body-level shape has
// its OCOM wrapper removed before flattening (the offset is exported as
// motion.centerOfMass), and inner shapes never carry one.
[[nodiscard]] auto unwrap_scale(const erhe::physics::ICollision_shape* shape, glm::vec3& scale) -> const erhe::physics::ICollision_shape*
{
    std::shared_ptr<erhe::physics::ICollision_shape> inner = shape->get_inner_shape();
    while (inner) {
        const std::optional<glm::vec3> wrapper_scale = shape->get_scale();
        if (wrapper_scale.has_value()) {
            scale *= wrapper_scale.value();
        }
        shape = inner.get();
        inner = shape->get_inner_shape();
    }
    return shape;
}

class Physics_builder
{
public:
    erhe::scene::Physics_description data;

    Physics_description_items items; // items.materials[i] is what data.materials[i] describes, and so on
    std::unordered_map<const erhe::physics::Physics_material*,       std::size_t> material_index_map;
    std::unordered_map<const erhe::physics::Collision_filter*,       std::size_t> filter_index_map;
    std::unordered_map<const erhe::physics::Physics_joint_settings*, std::size_t> joint_index_map;
    std::optional<std::size_t> free_joint_index; // shared empty description for settings-less (free six-dof) joints

    [[nodiscard]] auto get_material_index(const std::shared_ptr<erhe::physics::Physics_material>& material) -> std::optional<std::size_t>
    {
        if (!material) {
            return std::nullopt;
        }
        const auto it = material_index_map.find(material.get());
        if (it != material_index_map.end()) {
            return it->second;
        }
        const std::size_t index = data.materials.size();
        material_index_map.emplace(material.get(), index);
        erhe::scene::Physics_material_description description{};
        description.name                = material->get_name();
        description.static_friction     = material->get_static_friction();
        description.dynamic_friction    = material->get_dynamic_friction();
        description.restitution         = material->get_restitution();
        description.friction_combine    = to_neutral_combine_mode(material->get_friction_combine());
        description.restitution_combine = to_neutral_combine_mode(material->get_restitution_combine());
        data.materials.push_back(std::move(description));
        items.materials.push_back(material);
        return index;
    }

    [[nodiscard]] auto get_filter_index(const std::shared_ptr<erhe::physics::Collision_filter>& filter) -> std::optional<std::size_t>
    {
        if (!filter) {
            return std::nullopt;
        }
        const auto it = filter_index_map.find(filter.get());
        if (it != filter_index_map.end()) {
            return it->second;
        }
        const std::size_t index = data.collision_filters.size();
        filter_index_map.emplace(filter.get(), index);
        erhe::scene::Physics_collision_filter_description description{};
        description.name                     = filter->get_name();
        description.collision_systems        = filter->get_collision_systems();
        description.collide_with_systems     = filter->get_collide_with_systems();
        description.not_collide_with_systems = filter->get_not_collide_with_systems();
        data.collision_filters.push_back(std::move(description));
        items.collision_filters.push_back(filter);
        return index;
    }

    [[nodiscard]] auto get_joint_index(const std::shared_ptr<erhe::physics::Physics_joint_settings>& settings) -> std::size_t
    {
        if (!settings) {
            // A joint without settings is a free six-dof joint; it is
            // representable as a joint description with no limits and no
            // drives. Share one such description across all settings-less
            // joints (the importer materializes a settings item from it).
            if (!free_joint_index.has_value()) {
                free_joint_index = data.joints.size();
                data.joints.push_back(erhe::scene::Physics_joint_description{});
                items.joint_settings.push_back(std::shared_ptr<erhe::physics::Physics_joint_settings>{});
            }
            return free_joint_index.value();
        }
        const auto it = joint_index_map.find(settings.get());
        if (it != joint_index_map.end()) {
            return it->second;
        }
        const std::size_t index = data.joints.size();
        joint_index_map.emplace(settings.get(), index);
        erhe::scene::Physics_joint_description description{};
        description.name = settings->get_name();
        // One entry per axis the settings item limits, and one per axis it
        // drives: the item states one limit and one drive per degree of
        // freedom, and that is what erhe simulates either way. `min` and
        // `max` travel only where the item supplies a value; the unwritten
        // side is the unbounded one.
        using erhe::physics::Physics_joint_settings;
        const std::array<erhe::physics::Constraint_axis_limit, erhe::physics::c_joint_axis_count>& limits = settings->get_axis_limits();
        const std::array<erhe::physics::Constraint_axis_drive, erhe::physics::c_joint_axis_count>& drives = settings->get_axis_drives();
        for (std::size_t axis = 0; axis < erhe::physics::c_joint_axis_count; ++axis) {
            const bool rotation   = erhe::physics::is_joint_rotation_axis(axis);
            const int  axis_index = static_cast<int>(rotation ? (axis - 3) : axis);
            if (limits[axis].limited) {
                erhe::scene::Physics_joint_limit out_limit{};
                if (rotation) {
                    out_limit.angular_axes.push_back(axis_index);
                } else {
                    out_limit.linear_axes.push_back(axis_index);
                }
                if (settings->get_value_source(Physics_joint_settings::limit_min_property[axis].get()) != erhe::property::Value_source::default_value) {
                    out_limit.min = limits[axis].min;
                }
                if (settings->get_value_source(Physics_joint_settings::limit_max_property[axis].get()) != erhe::property::Value_source::default_value) {
                    out_limit.max = limits[axis].max;
                }
                out_limit.stiffness = limits[axis].stiffness;
                out_limit.damping   = limits[axis].damping;
                description.limits.push_back(std::move(out_limit));
            }
            const erhe::physics::Joint_axis_drive drive_mode = settings->get_value(Physics_joint_settings::drive_property[axis]);
            if (drive_mode != erhe::physics::Joint_axis_drive::off) {
                erhe::scene::Physics_joint_drive out_drive{};
                out_drive.type = rotation
                    ? erhe::scene::Physics_drive_type::e_angular
                    : erhe::scene::Physics_drive_type::e_linear;
                out_drive.mode = (drive_mode == erhe::physics::Joint_axis_drive::acceleration)
                    ? erhe::scene::Physics_drive_mode::e_acceleration
                    : erhe::scene::Physics_drive_mode::e_force;
                out_drive.axis            = axis_index;
                // Zero is the unlimited drive force, and it is a JSON number
                // where the previous infinity was not.
                out_drive.max_force       = settings->get_value(Physics_joint_settings::drive_max_force_property[axis]);
                out_drive.position_target = drives[axis].position_target;
                out_drive.velocity_target = drives[axis].velocity_target;
                out_drive.stiffness       = drives[axis].stiffness;
                out_drive.damping         = drives[axis].damping;
                description.drives.push_back(out_drive);
            }
        }
        data.joints.push_back(std::move(description));
        items.joint_settings.push_back(settings);
        return index;
    }

    // Returns the deduplicated index into data.shapes for an implicit shape
    // (Y-aligned, per KHR_implicit_shapes), or nullopt when the base shape is
    // not an implicit shape type. out_axis receives the erhe shape axis (Y
    // when the shape type has none).
    [[nodiscard]] auto get_implicit_shape_index(
        const erhe::physics::ICollision_shape& base,
        erhe::physics::Axis&                   out_axis
    ) -> std::optional<std::size_t>
    {
        using erhe::physics::Collision_shape_type;
        erhe::scene::Physics_shape shape{};
        out_axis = base.get_axis().value_or(erhe::physics::Axis::Y);
        switch (base.get_shape_type()) {
            case Collision_shape_type::e_sphere: {
                shape.type   = erhe::scene::Physics_shape_type::e_sphere;
                shape.radius = base.get_radius().value_or(0.5f);
                break;
            }
            case Collision_shape_type::e_box: {
                shape.type = erhe::scene::Physics_shape_type::e_box;
                shape.size = 2.0f * base.get_half_extents().value_or(glm::vec3{0.5f});
                break;
            }
            case Collision_shape_type::e_capsule: {
                const float radius  = base.get_radius().value_or(0.25f);
                shape.type          = erhe::scene::Physics_shape_type::e_capsule;
                shape.height        = base.get_length().value_or(0.5f);
                shape.radius_bottom = radius;
                shape.radius_top    = radius;
                break;
            }
            case Collision_shape_type::e_tapered_capsule: {
                shape.type          = erhe::scene::Physics_shape_type::e_capsule;
                shape.height        = base.get_length().value_or(0.5f);
                shape.radius_bottom = base.get_bottom_radius().value_or(0.25f);
                shape.radius_top    = base.get_top_radius().value_or(0.25f);
                break;
            }
            case Collision_shape_type::e_cylinder: {
                // Jolt cylinder half extents: x = radius, y = half height.
                const glm::vec3 half_extents = base.get_half_extents().value_or(glm::vec3{0.25f});
                shape.type          = erhe::scene::Physics_shape_type::e_cylinder;
                shape.height        = 2.0f * half_extents.y;
                shape.radius_bottom = half_extents.x;
                shape.radius_top    = half_extents.x;
                break;
            }
            case Collision_shape_type::e_tapered_cylinder: {
                shape.type          = erhe::scene::Physics_shape_type::e_cylinder;
                shape.height        = base.get_length().value_or(0.5f);
                shape.radius_bottom = base.get_bottom_radius().value_or(0.25f);
                shape.radius_top    = base.get_top_radius().value_or(0.25f);
                break;
            }
            default: {
                return std::nullopt;
            }
        }
        for (std::size_t i = 0, end = data.shapes.size(); i < end; ++i) {
            if (same_shape(data.shapes[i], shape)) {
                return i;
            }
        }
        data.shapes.push_back(shape);
        return data.shapes.size() - 1;
    }

    // Flattens a body-level collision shape (OCOM wrapper already removed)
    // into per-collider entries: compound children become individual entries
    // with their transforms; everything else is a single identity-transform
    // entry. Scale wrappers are unwrapped into Flat_shape_entry::wrapper_scale.
    [[nodiscard]] auto flatten_shape(const erhe::physics::ICollision_shape* shape) -> std::vector<Flat_shape_entry>
    {
        std::vector<Flat_shape_entry> entries;
        glm::vec3 top_scale{1.0f};
        const erhe::physics::ICollision_shape* base = unwrap_scale(shape, top_scale);
        if (base->get_shape_type() == erhe::physics::Collision_shape_type::e_compound) {
            for (const erhe::physics::Compound_child& child : base->get_children()) {
                if (!child.shape) {
                    continue;
                }
                Flat_shape_entry entry{};
                entry.wrapper_scale = top_scale;
                entry.base          = unwrap_scale(child.shape.get(), entry.wrapper_scale);
                entry.rotation      = glm::quat_cast(child.transform.basis);
                entry.translation   = child.transform.origin;
                entries.push_back(entry);
            }
        } else {
            Flat_shape_entry entry{};
            entry.wrapper_scale = top_scale;
            entry.base          = base;
            entries.push_back(entry);
        }
        return entries;
    }
};

} // anonymous namespace

namespace {

// Every `Joint` prim of a tree, whatever prim it sits below, by the node its
// `body_0` names: that node is the one both formats state the joint on (D3).
void collect_joints(
    const erhe::Hierarchy&                                                                       parent,
    std::unordered_map<const erhe::scene::Node*, std::vector<std::shared_ptr<Joint>>>&           out_joints
)
{
    for (const std::shared_ptr<erhe::Hierarchy>& child : parent.get_children()) {
        const std::shared_ptr<Joint> joint = std::dynamic_pointer_cast<Joint>(child);
        if (joint) {
            const std::shared_ptr<erhe::scene::Node> frame_0 = joint->get_body_0();
            if (frame_0) {
                out_joints[frame_0.get()].push_back(joint);
            } else {
                log_parsers->warn(
                    "physics export: joint '{}' names no first frame node - skipping joint",
                    joint->get_name()
                );
            }
        }
        collect_joints(*child.get(), out_joints);
    }
}

// The exporters write no session_only item and nothing below one (the terrain's chunk bodies).
[[nodiscard]] auto is_in_session_only_subtree(const erhe::Hierarchy& node) -> bool
{
    if ((node.get_flag_bits() & erhe::Item_flags::session_only) != 0) {
        return true;
    }
    for (std::shared_ptr<erhe::Hierarchy> parent = node.get_parent().lock(); parent; parent = parent->get_parent().lock()) {
        if ((parent->get_flag_bits() & erhe::Item_flags::session_only) != 0) {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

auto build_physics_description(
    const erhe::scene::Scene&  scene,
    const Content_library*     content_library,
    Physics_description_items* items
) -> erhe::scene::Physics_description
{
    Physics_builder builder{};

    std::unordered_map<const erhe::scene::Node*, std::vector<std::shared_ptr<Joint>>> joints_by_frame_0;
    const std::shared_ptr<erhe::scene::Node>& root_node = scene.get_root_node();
    if (root_node) {
        collect_joints(*root_node.get(), joints_by_frame_0);
    }

    scene.for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
        if (is_in_session_only_subtree(*node.get())) {
            return true;
        }
        std::optional<Node_physics_data> node_physics = read_node_physics(*node.get());
        // A rigid body a node's geometry graph controls is a baked artifact
        // the graph rebuilds on load - persisting it would duplicate the rigid
        // body on every save/load round-trip (same check as save_scene;
        // doc/editor/gltf_scene_roundtrip.md phase 3 exclusion hook).
        if (node_physics.has_value()) {
            const Geometry_graph_mesh_system* const system = find_geometry_graph_mesh_system(*node.get());
            const Geometry_graph_mesh_entry*  const entry  =
                (system != nullptr) ? system->find_entry(*node.get()) : nullptr;
            if ((entry != nullptr) && entry->owns_rigid_body) {
                node_physics.reset();
            }
        }
        std::shared_ptr<Joint> node_joint{};
        std::size_t            joint_count = 0;
        const std::unordered_map<const erhe::scene::Node*, std::vector<std::shared_ptr<Joint>>>::const_iterator joints_it =
            joints_by_frame_0.find(node.get());
        if (joints_it != joints_by_frame_0.end()) {
            node_joint  = joints_it->second.front();
            joint_count = joints_it->second.size();
        }
        if (!node_physics.has_value() && !node_joint) {
            return true;
        }

        erhe::scene::Physics_node_description description{};
        description.node = node;
        bool has_content = false;
        // The collider entry of a body whose shape was built from a mesh prim
        // below it: an entry of its own, on that prim (see below).
        std::optional<erhe::scene::Physics_node_description> mesh_collider_description;

        if (node_physics.has_value()) {
            const Node_physics_data&         physics_data = node_physics.value();
            const erhe::physics::Motion_mode motion_mode  = physics_data.motion_mode;
            const bool is_trigger = physics_data.is_trigger;

            if (motion_mode != erhe::physics::Motion_mode::e_static) {
                erhe::scene::Physics_node_motion motion{};
                motion.is_kinematic = (motion_mode != erhe::physics::Motion_mode::e_dynamic);
                // Only an authored mass is written: a body without one weighs its shape volume times the material
                // density (doc/editor/physics.md), which a reload derives again at the node's scale.
                if (physics_data.mass.has_value()) {
                    motion.mass = physics_data.mass.value();
                }
                motion.center_of_mass = physics_data.center_of_mass_offset;
                // Initial velocities are stored in world space; the spec wants
                // them in node space.
                const glm::quat world_rotation_inverse = glm::inverse(node->world_from_node_transform().get_rotation());
                motion.linear_velocity  = world_rotation_inverse * physics_data.initial_linear_velocity;
                motion.angular_velocity = world_rotation_inverse * physics_data.initial_angular_velocity;
                motion.gravity_factor   = physics_data.gravity_factor;
                description.motion = motion;
                has_content = true;
            }

            const std::optional<std::size_t> material_index = is_trigger
                ? std::optional<std::size_t>{}
                : builder.get_material_index(physics_data.physics_material);
            const std::optional<std::size_t> filter_index = builder.get_filter_index(physics_data.collision_filter);

            // The center-of-mass offset wrapper is the outermost wrapper when
            // present; it is exported as motion.centerOfMass above.
            const std::shared_ptr<erhe::physics::ICollision_shape> body_shape = get_node_collision_shape(*node.get());
            const erhe::physics::ICollision_shape* shape = body_shape.get();
            if ((shape != nullptr) && (shape->get_shape_type() == erhe::physics::Collision_shape_type::e_offset_center_of_mass)) {
                shape = shape->get_inner_shape().get();
            }

            if ((shape != nullptr) && (shape->get_shape_type() != erhe::physics::Collision_shape_type::e_empty)) {
                const glm::vec3 node_world_scale = glm::abs(node->world_from_node_transform().get_scale());
                std::vector<Flat_shape_entry> entries = builder.flatten_shape(shape);

                // Build the geometry for each entry; decide whether it can sit
                // directly on the body node (single entry, identity transform,
                // Y axis, wrapper scale matching the node world scale - the
                // form import produces for simple colliders) or needs a
                // synthesized child node.
                std::vector<erhe::scene::Physics_synthesized_collider> synthesized;
                std::optional<erhe::scene::Physics_node_geometry>      direct_geometry;

                for (std::size_t entry_index = 0; entry_index < entries.size(); ++entry_index) {
                    const Flat_shape_entry& entry = entries[entry_index];
                    erhe::physics::Axis axis = erhe::physics::Axis::Y;
                    erhe::scene::Physics_node_geometry geometry{};
                    const erhe::physics::Collision_shape_type base_type = entry.base->get_shape_type();
                    const std::optional<std::size_t> shape_index = builder.get_implicit_shape_index(*entry.base, axis);
                    if (shape_index.has_value()) {
                        geometry.shape_index = shape_index;
                    } else if (
                        (base_type == erhe::physics::Collision_shape_type::e_convex_hull) ||
                        (base_type == erhe::physics::Collision_shape_type::e_mesh)
                    ) {
                        // A hull / mesh shape names the mesh it was built
                        // from (Node_physics::collision_mesh_property); a body
                        // that names none is its own geometry, the convention
                        // a body whose prim is a mesh follows. Compound
                        // children carry no source mesh reference and cannot
                        // be exported.
                        if (entries.size() > 1) {
                            log_parsers->warn(
                                "physics export: body '{}' compound child {} is a {} shape with no source mesh reference - skipping child",
                                node->get_name(),
                                entry_index,
                                (base_type == erhe::physics::Collision_shape_type::e_convex_hull) ? "convex hull" : "triangle mesh"
                            );
                            continue;
                        }
                        std::shared_ptr<erhe::scene::Mesh> mesh = physics_data.collision_mesh;
                        if (!mesh) {
                            if (physics_data.lost_collision_mesh) {
                                log_parsers->warn(
                                    "physics export: body '{}' names a collision mesh that has left the scene - the collider is exported from the body's own mesh",
                                    node->get_name()
                                );
                            }
                            mesh = erhe::scene::get_mesh(node.get());
                        }
                        if (!mesh) {
                            log_parsers->warn(
                                "physics export: body '{}' has a {} shape but no mesh prim - skipping collider",
                                node->get_name(),
                                (base_type == erhe::physics::Collision_shape_type::e_convex_hull) ? "convex hull" : "triangle mesh"
                            );
                            continue;
                        }
                        geometry.mesh        = mesh;
                        geometry.convex_hull = (base_type == erhe::physics::Collision_shape_type::e_convex_hull);
                    } else if (base_type == erhe::physics::Collision_shape_type::e_empty) {
                        continue;
                    } else {
                        log_parsers->warn(
                            "physics export: body '{}' has unsupported collision shape type {} - skipping collider",
                            node->get_name(),
                            static_cast<int>(base_type)
                        );
                        continue;
                    }

                    const glm::quat rotation = entry.rotation * axis_rotation(axis);
                    const glm::vec3 scale_ratio{
                        (node_world_scale.x > 0.0f) ? (entry.wrapper_scale.x / node_world_scale.x) : 1.0f,
                        (node_world_scale.y > 0.0f) ? (entry.wrapper_scale.y / node_world_scale.y) : 1.0f,
                        (node_world_scale.z > 0.0f) ? (entry.wrapper_scale.z / node_world_scale.z) : 1.0f
                    };
                    const bool identity_transform =
                        is_identity_rotation(rotation) &&
                        (glm::length(entry.translation) < k_transform_epsilon);
                    const bool unit_scale_ratio =
                        (std::abs(scale_ratio.x - 1.0f) < k_scale_epsilon) &&
                        (std::abs(scale_ratio.y - 1.0f) < k_scale_epsilon) &&
                        (std::abs(scale_ratio.z - 1.0f) < k_scale_epsilon);

                    if ((entries.size() == 1) && identity_transform && unit_scale_ratio) {
                        direct_geometry = geometry;
                    } else {
                        erhe::scene::Physics_synthesized_collider collider{};
                        collider.parent         = node;
                        collider.name           = fmt::format("{}_collider_{}", node->get_name(), entry_index);
                        collider.rotation       = rotation;
                        collider.translation    = entry.translation;
                        collider.scale          = scale_ratio;
                        collider.geometry       = geometry;
                        collider.material_index = material_index;
                        collider.filter_index   = filter_index;
                        collider.is_trigger     = is_trigger;
                        synthesized.push_back(std::move(collider));
                    }
                }

                if (is_trigger) {
                    if (direct_geometry.has_value()) {
                        erhe::scene::Physics_node_trigger trigger{};
                        trigger.geometry     = direct_geometry;
                        trigger.filter_index = filter_index;
                        description.trigger  = std::move(trigger);
                        has_content = true;
                    } else if (!synthesized.empty()) {
                        // Compound trigger: the node gets a node-list trigger
                        // over its synthesized trigger children (the exporter
                        // resolves the children; see erhe_scene/physics_description.hpp).
                        description.trigger = erhe::scene::Physics_node_trigger{};
                        has_content = true;
                    } else {
                        log_parsers->warn("physics export: trigger '{}' has no exportable geometry - skipping trigger", node->get_name());
                    }
                } else if (direct_geometry.has_value()) {
                    erhe::scene::Physics_node_collider collider{};
                    collider.geometry       = direct_geometry.value();
                    collider.material_index = material_index;
                    collider.filter_index   = filter_index;
                    const std::shared_ptr<erhe::scene::Mesh>& source_mesh = collider.geometry.mesh;
                    if (source_mesh && (static_cast<const erhe::Item_base*>(source_mesh.get()) != static_cast<const erhe::Item_base*>(node.get()))) {
                        // The shape was built from a mesh prim below the body.
                        // Both formats state such a collider on that prim -
                        // USD's collision schemas belong on the `Mesh` prim,
                        // and a glTF collider on a descendant node belongs to
                        // the nearest ancestor body - so it becomes an entry
                        // of its own, and the body states its motion alone.
                        erhe::scene::Physics_node_description mesh_description{};
                        mesh_description.node     = source_mesh;
                        mesh_description.collider = std::move(collider);
                        mesh_collider_description = std::move(mesh_description);
                    } else {
                        description.collider = std::move(collider);
                        has_content = true;
                    }
                }
                // Bodies represented purely by synthesized child colliders
                // (static compounds without motion) need no rigid-body entry
                // on the body node itself.

                for (erhe::scene::Physics_synthesized_collider& collider : synthesized) {
                    builder.data.synthesized_colliders.push_back(std::move(collider));
                }
            } else if (description.motion.has_value()) {
                // Motion-only body (empty or missing shape): exported without
                // collider; import recreates it with an empty shape.
            } else {
                log_parsers->warn("physics export: static body '{}' has no collision shape - node not exported as physics", node->get_name());
            }
        }

        if (node_joint) {
            if (joint_count > 1) {
                log_parsers->warn(
                    "physics export: node '{}' has {} joints - glTF supports one joint per node, exporting the first",
                    node->get_name(),
                    joint_count
                );
            }
            const std::shared_ptr<erhe::scene::Node> connected_node = node_joint->get_body_1();
            if (!connected_node) {
                log_parsers->warn(
                    "physics export: node '{}' joint has no connected node (world attachment is not representable) - skipping joint",
                    node->get_name()
                );
            } else {
                erhe::scene::Physics_node_joint joint{};
                joint.name             = node_joint->get_name();
                joint.connected_node   = connected_node;
                joint.joint_index      = builder.get_joint_index(node_joint->get_settings());
                joint.enable_collision = node_joint->get_enable_collision();
                description.joint = std::move(joint);
                has_content = true;
                builder.items.node_joints.emplace_back(node.get(), node_joint);
            }
        }

        if (has_content) {
            builder.data.node_physics.push_back(std::move(description));
        }
        if (mesh_collider_description.has_value()) {
            // Right after the body's own entry, which is the order the scene
            // walk visits the two prims in.
            builder.data.node_physics.push_back(std::move(mesh_collider_description.value()));
        }
        return true;
    });

    if (!builder.data.node_physics.empty() || !builder.data.synthesized_colliders.empty()) {
        log_parsers->info(
            "physics export: {} shapes, {} materials, {} collision filters, {} joint settings, {} physics nodes, {} synthesized colliders",
            builder.data.shapes.size(),
            builder.data.materials.size(),
            builder.data.collision_filters.size(),
            builder.data.joints.size(),
            builder.data.node_physics.size(),
            builder.data.synthesized_colliders.size()
        );
    }

    // Append content-library physics items no body / joint references, so
    // editor-authored assets survive save / load (parity with scene.json
    // v3+). get_*_index() deduplicates against the referenced entries above.
    if (content_library != nullptr) {
        if (content_library) {
            for (const std::shared_ptr<erhe::physics::Physics_material>& material : content_library->get_all<erhe::physics::Physics_material>()) {
                static_cast<void>(builder.get_material_index(material));
            }
        }
        if (content_library) {
            for (const std::shared_ptr<erhe::physics::Collision_filter>& filter : content_library->get_all<erhe::physics::Collision_filter>()) {
                static_cast<void>(builder.get_filter_index(filter));
            }
        }
        if (content_library) {
            for (const std::shared_ptr<erhe::physics::Physics_joint_settings>& settings : content_library->get_all<erhe::physics::Physics_joint_settings>()) {
                static_cast<void>(builder.get_joint_index(settings));
            }
        }
    }

    if (items != nullptr) {
        *items = std::move(builder.items);
    }
    return builder.data;
}

}
