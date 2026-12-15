#include "scene/scene_play.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "game/scene_characters.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"
#include "scene/scene_settings_defaults.hpp"

#include "erhe_physics/irigid_body.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_utility/thread_roles.hpp"

#include <algorithm>
#include <utility>

namespace editor {

auto c_str(const Player_driver_kind kind) -> const char*
{
    switch (kind) {
        case Player_driver_kind::input: return "input";
        case Player_driver_kind::bot:   return "bot";
        default:                        return "?";
    }
}

Scene_play::Scene_play(Scene_root& scene_root)
    : m_scene_root{scene_root}
{
}

auto Scene_play::play(const Play_options& options) -> bool
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    if (!m_scene_root.has_physics_world()) {
        return false;
    }
    std::size_t body_count{0};
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        if (m_state == Scene_play_state::playing) {
            return true;
        }
        m_state      = Scene_play_state::playing;
        m_step_count = 0;
        record_bodies();
        body_count = m_body_starts.size();
    }
    Scene_characters& characters = m_scene_root.get_scene_characters();
    characters.begin_play(options);
    log_game->info("play '{}': {} characters, {} dynamic bodies", m_scene_root.get_name(), characters.get_character_count(), body_count);
    return true;
}

void Scene_play::record_bodies()
{
    m_body_starts.clear();
    for (Node_physics_entry* const body_entry : m_scene_root.get_node_physics_system().get_bodies()) {
        if ((body_entry->node == nullptr) || !body_entry->rigid_body || (body_entry->motion_mode != erhe::physics::Motion_mode::e_dynamic)) {
            continue;
        }
        erhe::scene::Node&                       node   = *body_entry->node;
        const std::shared_ptr<erhe::scene::Node> parent = node.get_parent_node();
        m_body_starts.push_back(
            Body_start{
                .node             = node.shared_node_from_this(),
                .parent           = parent.get(),
                .parent_from_node = node.parent_from_node_transform(),
                .world_from_node  = node.world_from_node_transform(),
                .linear_velocity  = body_entry->rigid_body->get_linear_velocity(),
                .angular_velocity = body_entry->rigid_body->get_angular_velocity()
            }
        );
    }
}

void Scene_play::restore_bodies(const std::vector<Body_start>& body_starts)
{
    erhe::scene::Scene& scene = m_scene_root.get_scene();
    // Local poses first: under the recorded parent, or with none (a node a delete took out, which an undo puts back
    // under the recorded parent), the local pose is the exact one and no other restore changes it.
    std::vector<const Body_start*> reparented;
    for (const Body_start& start : body_starts) {
        const std::shared_ptr<erhe::scene::Node> node = start.node.lock();
        if (!node) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> parent = node->get_parent_node();
        if (!parent || (parent.get() == start.parent)) {
            node->set_parent_from_node(start.parent_from_node);
        } else {
            reparented.push_back(&start);
        }
    }
    // The local writes leave the world transforms below them stale (a plain node between two bodies): propagated
    // before anything reads a world transform.
    scene.update_node_transforms();
    // A node under another parent gets its world pose, parents before children, each through current ancestors.
    std::sort(
        reparented.begin(), reparented.end(),
        [](const Body_start* lhs, const Body_start* rhs) -> bool {
            const std::shared_ptr<erhe::scene::Node> lhs_node = lhs->node.lock();
            const std::shared_ptr<erhe::scene::Node> rhs_node = rhs->node.lock();
            return lhs_node->get_depth() < rhs_node->get_depth();
        }
    );
    for (const Body_start* start : reparented) {
        start->node.lock()->set_world_from_node(start->world_from_node);
        scene.update_node_transforms();
    }
    // The bodies after every node: a body takes its node's world pose. One an undo holds gets a body when it comes back.
    for (const Body_start& start : body_starts) {
        const std::shared_ptr<erhe::scene::Node> node = start.node.lock();
        Node_physics_system* const physics = node ? find_node_physics_system(*node) : nullptr;
        erhe::physics::IRigid_body* const rigid_body = (physics != nullptr) ? physics->get_rigid_body(*node) : nullptr;
        if (rigid_body == nullptr) {
            continue;
        }
        // A body held kinematic by a selection is placed without motion; it is dynamic again with the selection's end.
        if (rigid_body->get_motion_mode() != erhe::physics::Motion_mode::e_dynamic) {
            physics->teleport_to_node(*node);
            continue;
        }
        physics->apply_node_pose(*node);
        rigid_body->set_linear_velocity (start.linear_velocity);
        rigid_body->set_angular_velocity(start.angular_velocity);
    }
}

void Scene_play::stop()
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    if (!is_playing()) {
        return;
    }
    // Every controller (and its node's observer) goes first: the body nodes' writes may move character nodes.
    Scene_characters& characters   = m_scene_root.get_scene_characters();
    const std::size_t pickup_count = characters.end_play();
    std::vector<Body_start>      body_starts;
    std::vector<Character_start> character_starts;
    uint64_t                     step_count{0};
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        std::swap(body_starts,      m_body_starts);
        std::swap(character_starts, m_character_starts);
        m_state    = Scene_play_state::stopped;
        step_count = m_step_count;
    }
    // Outside both mutexes: the transform propagation takes the scene's item host mutex, which the change sites hold
    // when they take Scene_characters' and this one.
    restore_bodies(body_starts);
    // The start world pose through the current parent, so a reparent during play restores the same place.
    for (const Character_start& start : character_starts) {
        start.node->set_world_from_node(start.world_from_node);
    }
    // The collected pickups' visibility from before the round.
    characters.apply_pickup_visibility();
    log_game->info("stop '{}' after {} fixed steps, {} dynamic bodies and {} pickups restored", m_scene_root.get_name(), step_count, body_starts.size(), pickup_count);
}

void Scene_play::abandon()
{
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        m_body_starts.clear();
        m_character_starts.clear();
        m_state = Scene_play_state::stopped;
    }
    m_scene_root.get_scene_characters().abandon_play();
}

auto Scene_play::is_playing() const -> bool
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    return m_state == Scene_play_state::playing;
}

auto Scene_play::get_step_count() const -> uint64_t
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    return m_step_count;
}

void Scene_play::on_fixed_step()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (m_state == Scene_play_state::playing) {
        ++m_step_count;
    }
}

void Scene_play::record_character(erhe::scene::Node& node)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    const bool recorded = std::any_of(
        m_character_starts.begin(), m_character_starts.end(),
        [&node](const Character_start& start) { return start.node == &node; }
    );
    if (!recorded) {
        m_character_starts.push_back(Character_start{.node = &node, .world_from_node = node.world_from_node_transform()});
    }
}

void Scene_play::restore_character(erhe::scene::Node& node)
{
    erhe::scene::Trs_transform world_from_node{};
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        const std::vector<Character_start>::iterator i = std::find_if(
            m_character_starts.begin(), m_character_starts.end(),
            [&node](const Character_start& start) { return start.node == &node; }
        );
        if (i == m_character_starts.end()) {
            return;
        }
        world_from_node = i->world_from_node;
        m_character_starts.erase(i);
    }
    // The start world pose through the current parent, so a reparent during play restores the same place.
    node.set_world_from_node(world_from_node);
}

auto play_scene(App_context& context, Scene_root& scene_root, const Play_options& options) -> Scene_play_result
{
    Scene_play_result result{};
    if (!scene_root.has_physics_world()) {
        result.refusal = "the scene has no physics world";
        return result;
    }
    // A save writes the scene from a worker; play would move the character nodes under it.
    if ((context.scene_save_service != nullptr) && context.scene_save_service->is_read_only(scene_root)) {
        result.refusal = "a save or Export of the scene is running";
        return result;
    }
    // A playing scene simulates whatever the simulation setting (App_scenes::is_simulating()); static physics it needs.
    const Physics_config& physics = scene_root.get_scene_settings().physics;
    if (!physics.static_enable) {
        result.refusal = "static physics is off (Physics settings, needs an editor restart)";
        return result;
    }
    result.started = scene_root.get_scene_play().play(options);
    if (!result.started) {
        result.refusal = "the scene has no physics world";
    }
    return result;
}

auto stop_scene(App_context& context, Scene_root& scene_root) -> Scene_stop_result
{
    Scene_stop_result result{};
    // The stop writes the character nodes, which a worker reading the scene must not see change.
    if ((context.scene_save_service != nullptr) && context.scene_save_service->is_read_only(scene_root)) {
        result.refusal = "a save, Export or navigation build of the scene is running";
        return result;
    }
    Scene_play& scene_play = scene_root.get_scene_play();
    result.stopped = scene_play.is_playing();
    scene_play.stop();
    return result;
}

} // namespace editor
