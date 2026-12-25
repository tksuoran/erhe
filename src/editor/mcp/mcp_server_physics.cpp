// Mcp_server physics tools (bodies, joints, materials, collision filters, joint settings).
// Split out of mcp_server.cpp; shares helpers via mcp_server_shared.hpp.

#include "mcp/mcp_server.hpp"
#include "prefabs/instance_structure.hpp"
#include "level/kit_layout.hpp"
#include "mcp/mcp_server_shared.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "content_library/content_library.hpp"
#include "operations/create_physics_body_operation.hpp"
#include "operations/exclusivity_refusal.hpp"
#include "operations/exclusivity_resolution.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/ik_properties.hpp"
#include "scene/joint.hpp"
#include "scene/joint_system.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_commands.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "tools/debug_visualizations.hpp"
#include "tools/joint_constraint_visualization.hpp"
#include "transform/ik_drag.hpp"
#include "transform/transform_tool.hpp"
#include "windows/viewport_window.hpp"

#include "erhe_math/math_util.hpp"
#include "erhe_physics/box3d_six_dof_classifier.hpp"
#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace editor {

using namespace mcp_server_detail;

auto Mcp_server::action_wake_physics_bodies(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    if (const std::string refusal = get_stopped_scene_refusal(*sr); !refusal.empty()) {
        return make_error_content("wake_physics_bodies: " + refusal);
    }

    // Scoped wake (2026-08-09): node_ids wakes exactly those nodes' bodies,
    // node_id / node_name wakes the whole SUBTREE under that node, and the
    // two combine as a union; no filter wakes the whole scene. Iterating one
    // object (--only rebuilds) must not wake every settled body elsewhere -
    // an unscoped wake could topple an already-built structure.
    std::unordered_set<std::size_t> id_filter;
    if (args.contains("node_ids")) {
        const json& ids = args.at("node_ids");
        if (!ids.is_array()) {
            json r = make_text_content("node_ids must be an array of node ids");
            r["isError"] = true;
            return r.dump();
        }
        for (const auto& id : ids) {
            id_filter.insert(to_integer<std::size_t>(id, "node_ids"));
        }
    }
    std::shared_ptr<erhe::scene::Node> subtree_root{};
    if (args.contains("node_id") || args.contains("node_name")) {
        subtree_root = find_node_in_scene(*sr, args, "node_id", "node_name");
        if (!subtree_root) {
            json r = make_text_content("Node not found (node_id / node_name subtree filter)");
            r["isError"] = true;
            return r.dump();
        }
    }
    const bool scoped = !id_filter.empty() || static_cast<bool>(subtree_root);
    auto in_scope = [&](const std::shared_ptr<erhe::scene::Node>& node) -> bool {
        if (!scoped) {
            return true;
        }
        if (id_filter.contains(node->get_id())) {
            return true;
        }
        if (subtree_root) {
            for (const erhe::scene::Node* ancestor = node.get(); ancestor != nullptr; ancestor = ancestor->get_parent_node().get()) {
                if (ancestor == subtree_root.get()) {
                    return true;
                }
            }
        }
        return false;
    };

    // Bodies enter the world deactivated (quiet scene loading); wake the
    // dynamic ones the same way Joint_system does after constraint creation.
    std::size_t woken = 0;
    sr->get_scene().for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
        if (!in_scope(node)) {
            return true;
        }
        erhe::physics::IRigid_body* rigid_body = get_node_rigid_body(*node.get());
        if (rigid_body == nullptr) {
            return true;
        }
        if (rigid_body->get_motion_mode() != erhe::physics::Motion_mode::e_dynamic) {
            return true;
        }
        rigid_body->begin_move();
        rigid_body->end_move();
        ++woken;
        return true;
    });
    return make_json_content({
        {"woken", woken},
        {"scoped", scoped}
    }).dump();
}

auto Mcp_server::action_apply_physics_force(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    if (const std::string refusal = get_stopped_scene_refusal(*sr); !refusal.empty()) {
        return make_error_content("apply_physics_force: " + refusal);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    if (const std::optional<std::string> refusal = read_only_part_refusal(*node); refusal.has_value()) {
        return make_error_content("apply_physics_force: " + refusal.value() + "; nothing was changed");
    }
    erhe::physics::IRigid_body* rigid_body = get_node_rigid_body(*node.get());
    if (rigid_body == nullptr) {
        return make_error_content("Node has no live rigid body: " + node->get_name());
    }
    if (rigid_body->get_motion_mode() != erhe::physics::Motion_mode::e_dynamic) {
        return make_error_content("Rigid body is not dynamic: " + node->get_name());
    }

    json applied = json::array();
    const bool has_point = args.contains("point");
    const glm::vec3 point = get_vec3(args, "point", glm::vec3{0.0f});
    if (args.contains("force")) {
        const glm::vec3 force = get_vec3(args, "force", glm::vec3{0.0f});
        if (has_point) {
            rigid_body->apply_force_at(force, point);
        } else {
            rigid_body->apply_force(force);
        }
        applied.push_back("force");
    }
    if (args.contains("torque")) {
        rigid_body->apply_torque(get_vec3(args, "torque", glm::vec3{0.0f}));
        applied.push_back("torque");
    }
    if (args.contains("impulse")) {
        const glm::vec3 impulse = get_vec3(args, "impulse", glm::vec3{0.0f});
        if (has_point) {
            rigid_body->apply_impulse_at(impulse, point);
        } else {
            rigid_body->apply_impulse(impulse);
        }
        applied.push_back("impulse");
    }
    if (applied.empty()) {
        return make_error_content("Nothing to apply: give force, torque and/or impulse");
    }
    return make_json_content({
        {"node_id", node->get_id()},
        {"applied", applied}
    }).dump();
}

auto Mcp_server::query_physics_items(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }

    json materials = json::array();
    for (const std::shared_ptr<erhe::physics::Physics_material>& material : library->get_all<erhe::physics::Physics_material>()) {
        materials.push_back({
            {"name",                material->get_name()},
            {"id",                  material->get_id()},
            {"static_friction",     material->get_static_friction()},
            {"dynamic_friction",    material->get_dynamic_friction()},
            {"restitution",         material->get_restitution()},
            {"friction_combine",    combine_mode_to_string(material->get_friction_combine())},
            {"restitution_combine", combine_mode_to_string(material->get_restitution_combine())},
            {"linear_damping",      material->get_linear_damping()},
            {"angular_damping",     material->get_angular_damping()},
            {"wind_receptivity",    material->get_wind_receptivity()},
            {"density",             material->get_density()}
        });
    }
    json filters = json::array();
    for (const std::shared_ptr<erhe::physics::Collision_filter>& filter : library->get_all<erhe::physics::Collision_filter>()) {
        filters.push_back({
            {"name",                      filter->get_name()},
            {"id",                        filter->get_id()},
            {"collision_systems",         filter->get_collision_systems()},
            {"collide_with_systems",      filter->get_collide_with_systems()},
            {"not_collide_with_systems",  filter->get_not_collide_with_systems()}
        });
    }
    json joint_settings = json::array();
    for (const std::shared_ptr<erhe::physics::Physics_joint_settings>& settings : library->get_all<erhe::physics::Physics_joint_settings>()) {
        joint_settings.push_back(joint_settings_to_json(*settings));
    }
    return make_json_content({
        {"physics_materials",      materials},
        {"collision_filters",      filters},
        {"physics_joint_settings", joint_settings}
    }).dump();
}

auto Mcp_server::action_create_physics_body(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? physics_body_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("create_physics_body: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    if (node->is_sealed()) {
        return make_error_content("create_physics_body: " + get_item_edit_refusal(*node) + "; nothing was changed");
    }
    if (carries_node_physics(*node.get())) {
        return make_error_content("Node already has a rigid body: " + node->get_name());
    }
    if (const std::string refusal = get_scene_exclusivity_refusal(*node, Exclusivity_change::add_body); !refusal.empty()) {
        return make_error_content("create_physics_body: " + refusal + "; nothing was changed");
    }
    if (!sr->has_physics_world()) {
        return make_error_content("Scene has no physics world (physics is disabled in editor settings)");
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }

    erhe::physics::IRigid_body_create_info create_info{};
    create_info.motion_mode = parse_motion_mode(args.value("motion_mode", "dynamic"), erhe::physics::Motion_mode::e_dynamic);

    std::string shape_error;
    create_info.collision_shape = build_collision_shape_from_args(args, node.get(), shape_error);
    if (!create_info.collision_shape) {
        return make_error_content(shape_error);
    }
    if ((args.value("shape", "auto") == "mesh") && (create_info.motion_mode == erhe::physics::Motion_mode::e_dynamic)) {
        return make_error_content("Triangle mesh shapes are static / kinematic only (Jolt restriction); use convex_hull for dynamic bodies");
    }

    if (args.contains("mass")) {
        create_info.mass = args["mass"].get<float>();
    }
    create_info.gravity_factor   = args.value("gravity_factor",  create_info.gravity_factor);
    create_info.is_sensor        = args.value("is_trigger",      false);
    create_info.linear_velocity  = get_vec3(args, "linear_velocity",  create_info.linear_velocity);
    create_info.angular_velocity = get_vec3(args, "angular_velocity", create_info.angular_velocity);

    const std::string material_name = args.value("material_name", "");
    if (!material_name.empty()) {
        create_info.physics_material = find_library_item<erhe::physics::Physics_material>(library, material_name);
        if (!create_info.physics_material) {
            return make_error_content("Physics material not found: " + material_name);
        }
    }
    const std::string filter_name = args.value("filter_name", "");
    if (!filter_name.empty()) {
        create_info.collision_filter = find_library_item<erhe::physics::Collision_filter>(library, filter_name);
        if (!create_info.collision_filter) {
            return make_error_content("Collision filter not found: " + filter_name);
        }
    }

    const glm::vec3 center_of_mass = get_vec3(args, "center_of_mass", glm::vec3{0.0f});
    if (center_of_mass != glm::vec3{0.0f}) {
        create_info.collision_shape = erhe::physics::ICollision_shape::create_offset_center_of_mass_shape_shared(create_info.collision_shape, center_of_mass);
    }
    create_info.debug_label = node->get_name();

    const std::shared_ptr<Operation> operation = make_create_physics_body_operation(node, create_info);
    const Operation_outcome          outcome   = m_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        return make_error_content("create_physics_body: " + operation->get_error() + "; nothing was changed");
    }
    return make_json_content({
        {"created",     outcome == Operation_outcome::executed},
        {"queued",      outcome == Operation_outcome::deferred},
        {"node",        node->get_name()},
        {"node_id",     node->get_id()},
        {"shape",       create_info.collision_shape->describe()},
        {"motion_mode", motion_mode_to_string(create_info.motion_mode)}
    }).dump();
}

auto Mcp_server::action_edit_physics_body(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? physics_body_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("edit_physics_body: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    if (!carries_node_physics(*node.get())) {
        return make_error_content("Node has no rigid body: " + node->get_name());
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }

    // Validate everything before applying anything, so an error leaves the
    // body unchanged.
    const erhe::physics::Motion_mode current_motion_mode = node->get_value(Node_physics::motion_mode_property);
    const erhe::physics::Motion_mode motion_mode = args.contains("motion_mode")
        ? parse_motion_mode(args["motion_mode"].get<std::string>(), current_motion_mode)
        : current_motion_mode;
    std::shared_ptr<erhe::physics::ICollision_shape> new_shape{};
    if (args.contains("shape")) {
        std::string shape_error;
        new_shape = build_collision_shape_from_args(args, node.get(), shape_error);
        if (!new_shape) {
            return make_error_content(shape_error);
        }
        if ((args["shape"].get<std::string>() == "mesh") && (motion_mode == erhe::physics::Motion_mode::e_dynamic)) {
            return make_error_content("Triangle mesh shapes are static / kinematic only (Jolt restriction); use convex_hull for dynamic bodies");
        }
    }
    std::shared_ptr<erhe::physics::Physics_material> material{};
    if (args.contains("material_name")) {
        const std::string material_name = args["material_name"].get<std::string>();
        if (!material_name.empty()) {
            material = find_library_item<erhe::physics::Physics_material>(library, material_name);
            if (!material) {
                return make_error_content("Physics material not found: " + material_name);
            }
        }
    }
    std::shared_ptr<erhe::physics::Collision_filter> filter{};
    if (args.contains("filter_name")) {
        const std::string filter_name = args["filter_name"].get<std::string>();
        if (!filter_name.empty()) {
            filter = find_library_item<erhe::physics::Collision_filter>(library, filter_name);
            if (!filter) {
                return make_error_content("Collision filter not found: " + filter_name);
            }
        }
    }

    json applied = json::array();
    if (args.contains("motion_mode")) {
        node->set_value(Node_physics::motion_mode_property, motion_mode);
        applied.push_back("motion_mode");
    }
    // Body-recreating edits first so live scalar edits below land on the
    // final rigid body.
    if (new_shape) {
        sr->get_node_physics_system().set_collision_shape(*node.get(), new_shape);
        applied.push_back("shape");
    }
    if (args.contains("is_trigger")) {
        node->set_value(Node_physics::is_trigger_property, args["is_trigger"].get<bool>());
        applied.push_back("is_trigger");
    }
    if (args.contains("center_of_mass")) {
        node->set_value(Node_physics::center_of_mass_offset_property, get_vec3(args, "center_of_mass", glm::vec3{0.0f}));
        applied.push_back("center_of_mass");
    }
    if (args.contains("gravity_factor")) {
        node->set_value(Node_physics::gravity_factor_property, args["gravity_factor"].get<float>());
        applied.push_back("gravity_factor");
    }
    if (args.contains("linear_velocity")) {
        node->set_value(Node_physics::initial_linear_velocity_property, get_vec3(args, "linear_velocity", glm::vec3{0.0f}));
        applied.push_back("linear_velocity");
    }
    if (args.contains("angular_velocity")) {
        node->set_value(Node_physics::initial_angular_velocity_property, get_vec3(args, "angular_velocity", glm::vec3{0.0f}));
        applied.push_back("angular_velocity");
    }
    if (args.contains("material_name")) {
        node->set_value(Node_physics::physics_material_property, erhe::property::Object_reference{material});
        applied.push_back("material_name");
    }
    if (args.contains("filter_name")) {
        node->set_value(Node_physics::collision_filter_property, erhe::property::Object_reference{filter});
        applied.push_back("filter_name");
    }

    // The mass is a Node_physics value: the create info keeps the authored
    // value and the live body (if any) gets it now. Damping, wind receptivity
    // and density belong to the physics material (edit_physics_material).
    if (args.contains("mass")) {
        node->set_value(Node_physics::mass_property, args["mass"].get<float>());
        applied.push_back("mass");
    }

    const std::shared_ptr<erhe::physics::ICollision_shape> shape = get_node_collision_shape(*node.get());
    return make_json_content({
        {"node",        node->get_name()},
        {"applied",     applied},
        {"motion_mode", motion_mode_to_string(node->get_value(Node_physics::motion_mode_property))},
        {"shape",       shape ? shape->describe() : ""},
        {"is_trigger",  node->get_value(Node_physics::is_trigger_property)}
    }).dump();
}

auto Mcp_server::action_create_joint(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? physics_body_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("create_joint: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }

    std::shared_ptr<erhe::scene::Node> connected{};
    if (args.contains("connected_node_id") || args.contains("connected_node_name")) {
        connected = find_node_in_scene(*sr, args, "connected_node_id", "connected_node_name");
        if (!connected) {
            return make_error_content("Connected node not found");
        }
        if (connected == node) {
            return make_error_content("Connected node must differ from the joint node");
        }
    }

    std::shared_ptr<erhe::physics::Physics_joint_settings> settings{};
    const std::string settings_name = args.value("settings_name", "");
    if (!settings_name.empty()) {
        const std::shared_ptr<Content_library> library = sr->get_content_library();
        settings = find_library_item<erhe::physics::Physics_joint_settings>(library, settings_name);
        if (!settings) {
            return make_error_content("Joint settings not found: " + settings_name);
        }
    }
    const bool enable_collision = args.value("enable_collision", false);

    const std::shared_ptr<Joint> joint = m_context.scene_commands->create_new_joint(node.get(), node, connected, settings, enable_collision);
    if (!joint) {
        return make_error_content("Failed to create joint on node: " + node->get_name());
    }
    return make_json_content({
        {"created",          true},
        {"queued",           true}, // the insert operation executes on the next editor frame
        {"joint_id",         joint->get_id()},
        {"node",             node->get_name()},
        {"node_id",          node->get_id()},
        {"connected_node",   connected ? connected->get_name() : "(world)"},
        {"settings",         settings ? settings->get_name() : ""},
        {"enable_collision", enable_collision}
    }).dump();
}

auto Mcp_server::action_edit_joint(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("edit_joint: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    std::vector<std::shared_ptr<Joint>> joints;
    for (const std::shared_ptr<erhe::Hierarchy>& child : node->get_children()) {
        const std::shared_ptr<Joint> joint = std::dynamic_pointer_cast<Joint>(child);
        if (joint) {
            joints.push_back(joint);
        }
    }
    if (joints.empty()) {
        return make_error_content("Node has no joint: " + node->get_name());
    }
    const std::size_t joint_index = get_integer(args, "joint_index", std::size_t{0});
    if (joint_index >= joints.size()) {
        return make_error_content("joint_index out of range: node has " + std::to_string(joints.size()) + " joint(s)");
    }
    const std::shared_ptr<Joint> node_joint = joints[joint_index];

    json applied = json::array();
    if (args.value("connect_to_world", false)) {
        node_joint->set_body_1({});
        applied.push_back("connect_to_world");
    } else if (args.contains("connected_node_id") || args.contains("connected_node_name")) {
        const std::shared_ptr<erhe::scene::Node> connected = find_node_in_scene(*sr, args, "connected_node_id", "connected_node_name");
        if (!connected) {
            return make_error_content("Connected node not found");
        }
        if (connected == node) {
            return make_error_content("Connected node must differ from the joint node");
        }
        node_joint->set_body_1(connected);
        applied.push_back("connected_node");
    }
    if (args.contains("settings_name")) {
        const std::string settings_name = args["settings_name"].get<std::string>();
        if (settings_name.empty()) {
            node_joint->set_settings({});
        } else {
            const std::shared_ptr<Content_library> library = sr->get_content_library();
            const std::shared_ptr<erhe::physics::Physics_joint_settings> settings =
                find_library_item<erhe::physics::Physics_joint_settings>(library, settings_name);
            if (!settings) {
                return make_error_content("Joint settings not found: " + settings_name);
            }
            node_joint->set_settings(settings);
        }
        applied.push_back("settings");
    }
    if (args.contains("enable_collision")) {
        node_joint->set_enable_collision(args["enable_collision"].get<bool>());
        applied.push_back("enable_collision");
    }
    if (args.value("rebuild", false)) {
        node_joint->rebuild();
        applied.push_back("rebuild");
    }

    const std::shared_ptr<erhe::scene::Node>                     connected = node_joint->get_body_1();
    const std::shared_ptr<erhe::physics::Physics_joint_settings> settings  = node_joint->get_settings();
    return make_json_content({
        {"node",             node->get_name()},
        {"applied",          applied},
        {"connected_node",   connected ? connected->get_name() : "(world)"},
        {"settings",         settings ? settings->get_name() : ""},
        {"enable_collision", node_joint->get_enable_collision()},
        {"constraint",       (node_joint->get_constraint() != nullptr) ? "created" : "pending"}
    }).dump();
}

auto Mcp_server::action_create_physics_material(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::string name = args.value("name", "");
    if (name.empty()) {
        return make_error_content("name is required");
    }
    if (find_library_item<erhe::physics::Physics_material>(library, name)) {
        return make_error_content("Physics material already exists: " + name);
    }

    std::shared_ptr<erhe::Hierarchy> parent{};
    const std::optional<std::string> parent_error = find_resource_parent(*sr, args, parent);
    if (parent_error.has_value()) {
        return make_error_content(parent_error.value());
    }

    auto item = std::make_shared<erhe::physics::Physics_material>(name);
    item->set_static_friction    (args.value("static_friction",  item->get_static_friction()));
    item->set_dynamic_friction   (args.value("dynamic_friction", item->get_dynamic_friction()));
    item->set_restitution        (args.value("restitution",      item->get_restitution()));
    item->set_friction_combine   (parse_combine_mode(args.value("friction_combine",    ""), item->get_friction_combine()));
    item->set_restitution_combine(parse_combine_mode(args.value("restitution_combine", ""), item->get_restitution_combine()));
    item->set_linear_damping     (args.value("linear_damping",   item->get_linear_damping()));
    item->set_angular_damping    (args.value("angular_damping",  item->get_angular_damping()));
    item->set_wind_receptivity   (args.value("wind_receptivity", item->get_wind_receptivity()));
    item->set_density            (args.value("density",          item->get_density()));

    m_context.operation_stack->queue(
        make_resource_insert_operation(m_context, library, item, parent)
    );
    return make_json_content({
        {"created", true},
        {"queued",  true}, // the insert operation executes on the next editor frame
        {"name",    name},
        {"id",      item->get_id()}
    }).dump();
}

auto Mcp_server::action_edit_physics_material(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::string name = args.value("name", "");
    const std::shared_ptr<erhe::physics::Physics_material> item = find_library_item<erhe::physics::Physics_material>(library, name);
    if (!item) {
        return make_error_content("Physics material not found: " + name);
    }

    json applied = json::array();
    if (args.contains("new_name")) {
        // Sibling-unique names (doc/erhe/usd_compatibility_design.md M2).
        const std::string new_name = args["new_name"].get<std::string>();
        if (!item->is_name_available(new_name)) {
            log_mcp->warn("rename of '{}' to '{}' refused: a sibling already has that name", item->get_name(), new_name);
            return make_error_content("'" + new_name + "' is already the name of a sibling of '" + item->get_name() + "'");
        }
        item->set_name(new_name);
        applied.push_back("new_name");
    }
    if (args.contains("static_friction"))  { item->set_static_friction (args["static_friction"].get<float>());  applied.push_back("static_friction"); }
    if (args.contains("dynamic_friction")) { item->set_dynamic_friction(args["dynamic_friction"].get<float>()); applied.push_back("dynamic_friction"); }
    if (args.contains("restitution"))      { item->set_restitution     (args["restitution"].get<float>());      applied.push_back("restitution"); }
    if (args.contains("friction_combine")) {
        item->set_friction_combine(parse_combine_mode(args["friction_combine"].get<std::string>(), item->get_friction_combine()));
        applied.push_back("friction_combine");
    }
    if (args.contains("restitution_combine")) {
        item->set_restitution_combine(parse_combine_mode(args["restitution_combine"].get<std::string>(), item->get_restitution_combine()));
        applied.push_back("restitution_combine");
    }
    if (args.contains("linear_damping"))   { item->set_linear_damping  (args["linear_damping"].get<float>());   applied.push_back("linear_damping"); }
    if (args.contains("angular_damping"))  { item->set_angular_damping (args["angular_damping"].get<float>());  applied.push_back("angular_damping"); }
    if (args.contains("wind_receptivity")) { item->set_wind_receptivity(args["wind_receptivity"].get<float>()); applied.push_back("wind_receptivity"); }
    if (args.contains("density"))          { item->set_density         (args["density"].get<float>());          applied.push_back("density"); }

    return make_json_content({
        {"name",                item->get_name()},
        {"applied",             applied},
        {"static_friction",     item->get_static_friction()},
        {"dynamic_friction",    item->get_dynamic_friction()},
        {"restitution",         item->get_restitution()},
        {"friction_combine",    combine_mode_to_string(item->get_friction_combine())},
        {"restitution_combine", combine_mode_to_string(item->get_restitution_combine())},
        {"linear_damping",      item->get_linear_damping()},
        {"angular_damping",     item->get_angular_damping()},
        {"wind_receptivity",    item->get_wind_receptivity()},
        {"density",             item->get_density()}
    }).dump();
}

auto Mcp_server::action_create_collision_filter(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::string name = args.value("name", "");
    if (name.empty()) {
        return make_error_content("name is required");
    }
    if (find_library_item<erhe::physics::Collision_filter>(library, name)) {
        return make_error_content("Collision filter already exists: " + name);
    }

    std::shared_ptr<erhe::Hierarchy> parent{};
    const std::optional<std::string> parent_error = find_resource_parent(*sr, args, parent);
    if (parent_error.has_value()) {
        return make_error_content(parent_error.value());
    }

    auto item = std::make_shared<erhe::physics::Collision_filter>(name);
    if (args.contains("collision_systems"))        { item->set_collision_systems       (args["collision_systems"       ].get<std::vector<std::string>>()); }
    if (args.contains("collide_with_systems"))     { item->set_collide_with_systems    (args["collide_with_systems"    ].get<std::vector<std::string>>()); }
    if (args.contains("not_collide_with_systems")) { item->set_not_collide_with_systems(args["not_collide_with_systems"].get<std::vector<std::string>>()); }

    m_context.operation_stack->queue(
        make_resource_insert_operation(m_context, library, item, parent)
    );
    return make_json_content({
        {"created", true},
        {"queued",  true}, // the insert operation executes on the next editor frame
        {"name",    name},
        {"id",      item->get_id()}
    }).dump();
}

auto Mcp_server::action_edit_collision_filter(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::string name = args.value("name", "");
    const std::shared_ptr<erhe::physics::Collision_filter> item = find_library_item<erhe::physics::Collision_filter>(library, name);
    if (!item) {
        return make_error_content("Collision filter not found: " + name);
    }

    json applied = json::array();
    if (args.contains("new_name")) {
        // Sibling-unique names (doc/erhe/usd_compatibility_design.md M2).
        const std::string new_name = args["new_name"].get<std::string>();
        if (!item->is_name_available(new_name)) {
            log_mcp->warn("rename of '{}' to '{}' refused: a sibling already has that name", item->get_name(), new_name);
            return make_error_content("'" + new_name + "' is already the name of a sibling of '" + item->get_name() + "'");
        }
        item->set_name(new_name);
        applied.push_back("new_name");
    }
    // Every list is a property, so the write reaches the bodies that use
    // this filter through the body's own observer (section 4.21); this
    // tool re-applies nothing of its own.
    if (args.contains("collision_systems")) {
        item->set_collision_systems(args["collision_systems"].get<std::vector<std::string>>());
        applied.push_back("collision_systems");
    }
    if (args.contains("collide_with_systems")) {
        item->set_collide_with_systems(args["collide_with_systems"].get<std::vector<std::string>>());
        applied.push_back("collide_with_systems");
    }
    if (args.contains("not_collide_with_systems")) {
        item->set_not_collide_with_systems(args["not_collide_with_systems"].get<std::vector<std::string>>());
        applied.push_back("not_collide_with_systems");
    }

    return make_json_content({
        {"name",                     item->get_name()},
        {"applied",                  applied},
        {"collision_systems",        item->get_collision_systems()},
        {"collide_with_systems",     item->get_collide_with_systems()},
        {"not_collide_with_systems", item->get_not_collide_with_systems()}
    }).dump();
}

auto Mcp_server::action_create_physics_joint_settings(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::string name = args.value("name", "");
    if (name.empty()) {
        return make_error_content("name is required");
    }
    if (find_library_item<erhe::physics::Physics_joint_settings>(library, name)) {
        return make_error_content("Joint settings already exist: " + name);
    }

    std::shared_ptr<erhe::Hierarchy> parent{};
    const std::optional<std::string> parent_error = find_resource_parent(*sr, args, parent);
    if (parent_error.has_value()) {
        return make_error_content(parent_error.value());
    }

    auto item = std::make_shared<erhe::physics::Physics_joint_settings>(name);
    if (args.contains("limits")) {
        const std::optional<std::string> error = parse_joint_limits(args["limits"], *item.get());
        if (error.has_value()) {
            return make_error_content(error.value());
        }
    }
    if (args.contains("drives")) {
        const std::optional<std::string> error = parse_joint_drives(args["drives"], *item.get());
        if (error.has_value()) {
            return make_error_content(error.value());
        }
    }

    m_context.operation_stack->queue(
        make_resource_insert_operation(m_context, library, item, parent)
    );
    json result = joint_settings_to_json(*item);
    result["created"] = true;
    result["queued"]  = true; // the insert operation executes on the next editor frame
    return make_json_content(result).dump();
}

auto Mcp_server::action_edit_physics_joint_settings(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::string name = args.value("name", "");
    const std::shared_ptr<erhe::physics::Physics_joint_settings> item = find_library_item<erhe::physics::Physics_joint_settings>(library, name);
    if (!item) {
        return make_error_content("Joint settings not found: " + name);
    }

    json applied = json::array();
    if (args.contains("new_name")) {
        // Sibling-unique names (doc/erhe/usd_compatibility_design.md M2).
        const std::string new_name = args["new_name"].get<std::string>();
        if (!item->is_name_available(new_name)) {
            log_mcp->warn("rename of '{}' to '{}' refused: a sibling already has that name", item->get_name(), new_name);
            return make_error_content("'" + new_name + "' is already the name of a sibling of '" + item->get_name() + "'");
        }
        item->set_name(new_name);
        applied.push_back("new_name");
    }
    if (args.contains("limits")) {
        const std::optional<std::string> error = parse_joint_limits(args["limits"], *item.get());
        if (error.has_value()) {
            return make_error_content(error.value());
        }
        applied.push_back("limits");
    }
    if (args.contains("drives")) {
        const std::optional<std::string> error = parse_joint_drives(args["drives"], *item.get());
        if (error.has_value()) {
            return make_error_content(error.value());
        }
        applied.push_back("drives");
    }
    // Every write above goes through the property store, so the joints using
    // these settings rebuild their constraints on their own
    // (doc/erhe/property_system.md section 4.22).

    json result = joint_settings_to_json(*item);
    result["applied"] = applied;
    return make_json_content(result).dump();
}


// Joint constraint visualization (doc/editor/tools.md "Debug_visualizations").

namespace {

[[nodiscard]] auto limit_to_json(const erhe::physics::Constraint_axis_limit& limit) -> json
{
    if (!limit.limited) {
        return json{{"limited", false}};
    }
    return json{{"limited", true}, {"min", limit.min}, {"max", limit.max}};
}

[[nodiscard]] auto vec3_to_json(const glm::vec3 v) -> json
{
    return json::array({v.x, v.y, v.z});
}

// One level of a joint's limits: the shape, the current coordinates measured
// against it, which lie in range, and whether the shape is the contract
// (always true at the contract level).
[[nodiscard]] auto limit_view_to_json(const Joint_limit_view& view) -> json
{
    const erhe::physics::Joint_limit_shape& shape       = view.shape;
    const erhe::physics::Joint_coordinates& coordinates = view.coordinates;
    const erhe::physics::Joint_range_check& check       = view.range_check;
    return json{
        {"exact", shape.is_exact},
        {"limits", {
            {"translation_model", (shape.translation_model == erhe::physics::Translation_limit_model::box) ? "box" : "sphere"},
            {"translation", json::array({limit_to_json(shape.translation[0]), limit_to_json(shape.translation[1]), limit_to_json(shape.translation[2])})},
            {"distance",    limit_to_json(shape.distance)},
            {"twist_axis",  shape.twist_axis},
            {"twist",       limit_to_json(shape.twist)},
            {"swing_model", (shape.swing_model == erhe::physics::Swing_limit_model::pyramid) ? "pyramid" : "cone"},
            {"swing",       json::array({limit_to_json(shape.swing[0]), limit_to_json(shape.swing[1])})},
            {"cone",        limit_to_json(shape.cone)}
        }},
        {"coordinates", {
            {"translation", vec3_to_json(coordinates.translation)},
            {"distance",    coordinates.distance},
            {"twist",       coordinates.twist},
            {"swing",       json::array({coordinates.swing[0], coordinates.swing[1]})},
            {"cone",        coordinates.cone}
        }},
        {"in_range", {
            {"translation", json::array({check.translation_ok[0], check.translation_ok[1], check.translation_ok[2]})},
            {"twist",       check.twist_ok},
            {"swing",       check.swing_ok},
            {"all",         check.all_ok()}
        }}
    };
}

} // anonymous namespace

auto Mcp_server::action_set_joint_constraint_visualization(const json& args) -> std::string
{
    if (m_context.scene_views == nullptr) {
        return make_error_content("No scene views available");
    }
    std::optional<Joint_constraint_filter> filter{};
    if (args.contains("filter")) {
        const std::string filter_string = args.value("filter", std::string{});
        Joint_constraint_filter value{Joint_constraint_filter::off};
        if (!from_string(filter_string, value)) {
            return make_error_content("Unknown filter '" + filter_string + "' (off, all, hovered_mesh, hovered_bone)");
        }
        filter = value;
    }
    const std::string viewport_title = args.value("viewport", std::string{});
    json viewports = json::array();
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
        const std::shared_ptr<Viewport_scene_view> scene_view = viewport_window->viewport_scene_view();
        if (!scene_view) {
            continue;
        }
        if (!viewport_title.empty() && (viewport_window->get_title() != viewport_title)) {
            continue;
        }
        Debug_visualizations_settings& settings = scene_view->get_debug_visualizations().edit_settings();
        if (filter.has_value()) {
            settings.joint_constraints = filter.value();
        }
        if (args.contains("physics")) {
            settings.joint_constraints_physics = args.value("physics", true);
        }
        if (args.contains("ik")) {
            settings.joint_constraints_ik = args.value("ik", true);
        }
        if (args.contains("contract")) {
            settings.joint_constraints_contract = args.value("contract", true);
        }
        if (args.contains("backend")) {
            settings.joint_constraints_backend = args.value("backend", false);
        }
        viewports.push_back({
            {"viewport", viewport_window->get_title()},
            {"filter",   std::string{to_string(settings.joint_constraints)}},
            {"physics",  settings.joint_constraints_physics},
            {"ik",       settings.joint_constraints_ik},
            {"contract", settings.joint_constraints_contract},
            {"backend",  settings.joint_constraints_backend}
        });
    }
    if (viewports.empty()) {
        return make_error_content(
            viewport_title.empty()
                ? std::string{"No viewport scene views available"}
                : ("No viewport window titled '" + viewport_title + "' (see get_viewports)")
        );
    }
    return make_json_content({{"viewports", viewports}}).dump();
}

auto Mcp_server::query_physics_raycast(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* const sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    if (!sr->has_physics_world()) {
        return make_error_content("physics_raycast: the scene has no physics world");
    }
    if (!args.contains("origin") || !args.contains("direction")) {
        return make_error_content("physics_raycast needs origin [x, y, z] and direction [x, y, z]");
    }
    const glm::vec3 origin       = get_vec3(args, "origin",    glm::vec3{0.0f});
    const glm::vec3 direction    = get_vec3(args, "direction", glm::vec3{0.0f});
    const float     max_distance = args.value("max_distance", 9999.0f);
    if ((glm::length(direction) == 0.0f) || !(max_distance > 0.0f)) {
        return make_error_content("physics_raycast needs a non-zero direction and a positive max_distance");
    }
    const erhe::physics::Scene_query_filter filter{};
    erhe::physics::Scene_query_hit          hit{};
    if (!sr->get_physics_world().cast_ray(origin, glm::normalize(direction) * max_distance, filter, hit)) {
        return make_json_content({{"hit", false}}).dump();
    }
    const erhe::scene::Node* const node = (hit.rigid_body != nullptr) ? Node_physics_system::get_rigid_body_node(*hit.rigid_body) : nullptr;
    return make_json_content({
        {"hit",       true},
        {"node_name", (node != nullptr) ? json(node->get_name()) : json(nullptr)},
        {"node_id",   (node != nullptr) ? json(node->get_id())   : json(nullptr)},
        {"position",  vec3_to_json(hit.position)},
        {"normal",    vec3_to_json(hit.normal)},
        {"distance",  hit.distance}
    }).dump();
}

auto Mcp_server::query_joint_constraint_state(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }

    json physics_joints = json::array();
    Physics_joint_state state{};
    for (const std::unique_ptr<Joint_entry>& entry : sr->get_joint_system().get_entries()) {
        if (!get_physics_joint_state(*entry, state)) {
            continue;
        }
        const std::shared_ptr<erhe::physics::Physics_joint_settings> settings = state.joint->get_settings();
        const std::array<erhe::physics::Constraint_axis_limit, 6> authored = settings
            ? settings->get_axis_limits()
            : std::array<erhe::physics::Constraint_axis_limit, 6>{};
        const std::optional<std::string> box3d_note = erhe::physics::describe_box3d_incompatibility(authored);
        physics_joints.push_back({
            {"name",             state.joint->get_name()},
            {"id",               state.joint->get_id()},
            {"live",             state.live},
            {"frame_a_origin",   vec3_to_json(state.frame_a.origin)},
            {"frame_b_origin",   vec3_to_json(state.frame_b.origin)},
            {"contract",         limit_view_to_json(state.contract)},
            {"backend",          limit_view_to_json(state.backend)},
            {"box3d_compatible", !box3d_note.has_value()},
            {"box3d_note",       box3d_note.value_or(std::string{})}
        });
    }

    const Transform_tool* const transform_tool = m_context.transform_tool;
    const Ik_drag* const        ik_drag        = (transform_tool != nullptr) ? &transform_tool->get_ik_drag() : nullptr;
    json ik_bones = json::array();
    erhe::scene::Scene* const scene = sr->get_hosted_scene();
    if (scene != nullptr) {
        Ik_limit_state ik_state{};
        scene->for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
            if (!node) {
                return true;
            }
            const bool candidate = erhe::scene::is_bone(static_cast<const erhe::Item_base*>(node.get())) || has_local_ik_value(*node);
            if (!candidate || !get_ik_limit_state(*node, ik_drag, ik_state)) {
                return true;
            }
            const Ik_joint_constraint& constraint = ik_state.constraint;
            ik_bones.push_back({
                {"name",          node->get_name()},
                {"id",            node->get_id()},
                {"from_drag",     ik_state.from_drag},
                {"twist_axis",    constraint.twist_axis},
                {"lock",          json::array({constraint.lock[0], constraint.lock[1], constraint.lock[2]})},
                {"limit",         json::array({constraint.limit[0], constraint.limit[1], constraint.limit[2]})},
                {"limit_min",     vec3_to_json(constraint.limit_min)},
                {"limit_max",     vec3_to_json(constraint.limit_max)},
                {"twist_angle",   ik_state.current.twist_angle},
                {"swing",         json::array({ik_state.current.swing.x, ik_state.current.swing.y, ik_state.current.swing.z, ik_state.current.swing.w})},
                {"within_limits", ik_state.within_limits}
            });
            return true;
        });
    }

    json viewports = json::array();
    if (m_context.scene_views != nullptr) {
        for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
            const std::shared_ptr<Viewport_scene_view> scene_view = viewport_window->viewport_scene_view();
            if (!scene_view || (scene_view->get_scene_root().get() != sr)) {
                continue;
            }
            Debug_visualizations&                 debug_visualizations = scene_view->get_debug_visualizations();
            const Debug_visualizations_settings&  settings             = debug_visualizations.get_settings();
            const Joint_constraint_visualization& visualization        = debug_visualizations.get_joint_constraint_visualization();
            viewports.push_back({
                {"viewport",             viewport_window->get_title()},
                {"filter",               std::string{to_string(settings.joint_constraints)}},
                {"physics",              settings.joint_constraints_physics},
                {"ik",                   settings.joint_constraints_ik},
                {"contract",             settings.joint_constraints_contract},
                {"backend",              settings.joint_constraints_backend},
                {"drawn_physics_joints", visualization.get_drawn_physics_joints()},
                {"drawn_ik_bones",       visualization.get_drawn_ik_bones()}
            });
        }
    }

    return make_json_content({
        {"physics_joints", physics_joints},
        {"ik_bones",       ik_bones},
        {"viewports",      viewports}
    }).dump();
}

} // namespace editor
