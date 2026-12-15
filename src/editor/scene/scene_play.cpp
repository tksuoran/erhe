#include "scene/scene_play.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"
#include "game/scene_characters.hpp"
#include "operations/node_transform_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/physics_play_operation.hpp"
#include "physics/physics_tool.hpp"
#include "renderers/indirect_diffuse.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_physics/irigid_body.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cstring>
#include <type_traits>
#include <utility>

namespace editor {

namespace {

template <typename T>
[[nodiscard]] auto is_bit_equal(const T& lhs, const T& rhs) -> bool
{
    static_assert(std::is_trivially_copyable_v<T>);
    return std::memcmp(&lhs, &rhs, sizeof(T)) == 0;
}

[[nodiscard]] auto is_bit_equal(const erhe::scene::Trs_transform& lhs, const erhe::scene::Trs_transform& rhs) -> bool
{
    return
        is_bit_equal(lhs.get_matrix(),      rhs.get_matrix()     ) &&
        is_bit_equal(lhs.get_translation(), rhs.get_translation()) &&
        is_bit_equal(lhs.get_rotation(),    rhs.get_rotation()   ) &&
        is_bit_equal(lhs.get_scale(),       rhs.get_scale()      ) &&
        is_bit_equal(lhs.get_skew(),        rhs.get_skew()       );
}

// A drag's spring and gesture must not outlive the poses they were taken from (a play's start and end).
void end_drags(App_context& context, Scene_root& scene_root)
{
    if ((context.physics_tool != nullptr) && (context.physics_tool->get_drag_constraint().get_scene_root() == &scene_root)) {
        context.physics_tool->release_target();
    }
    if (context.transform_tool != nullptr) {
        static_cast<void>(context.transform_tool->cancel_node_drag_in(&scene_root));
    }
}

} // anonymous namespace

auto c_str(const Player_driver_kind kind) -> const char*
{
    switch (kind) {
        case Player_driver_kind::input: return "input";
        case Player_driver_kind::bot:   return "bot";
        default:                        return "?";
    }
}

auto c_str(const Play_end end) -> const char*
{
    switch (end) {
        case Play_end::keep:   return "keep";
        case Play_end::revert: return "revert";
        default:               return "?";
    }
}

Scene_play::Scene_play(Scene_root& scene_root)
    : m_scene_root{scene_root}
{
}

void Scene_play::play(const Play_options& options)
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    ERHE_VERIFY(m_scene_root.has_physics_world());
    std::size_t body_count{0};
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        ERHE_VERIFY(m_state == Scene_play_state::stopped);
        m_state      = Scene_play_state::playing;
        m_step_count = 0;
        record_bodies();
        body_count = m_body_starts.size();
    }
    m_scene_root.get_node_physics_system().wake_dynamic_bodies();
    Scene_characters& characters = m_scene_root.get_scene_characters();
    characters.begin_play(options);
    log_game->info("play '{}': {} characters, {} dynamic bodies", m_scene_root.get_name(), characters.get_character_count(), body_count);
}

auto Scene_play::make_start(erhe::scene::Node& node) -> Play_node_start
{
    return Play_node_start{
        .node             = node.shared_node_from_this(),
        .parent_from_node = node.authored_parent_from_node_transform(),
        .xform_op_stack   = node.copy_xform_op_stack(),
        .parent           = node.get_parent_node().get(),
        .world_from_node  = node.world_from_node_transform()
    };
}

void Scene_play::record_bodies()
{
    m_body_starts.clear();
    for (Node_physics_entry* const body_entry : m_scene_root.get_node_physics_system().get_bodies()) {
        if ((body_entry->node == nullptr) || !body_entry->rigid_body || (body_entry->motion_mode != erhe::physics::Motion_mode::e_dynamic)) {
            continue;
        }
        m_body_starts.push_back(make_start(*body_entry->node));
    }
}

auto Scene_play::has_parent_changed(const Play_node_start& start) -> bool
{
    return start.node->get_parent_node().get() != start.parent;
}

auto Scene_play::is_changed(const Play_node_start& start) -> bool
{
    return
        has_parent_changed(start) ||
        !is_bit_equal(start.node->authored_parent_from_node_transform(), start.parent_from_node) ||
        (start.node->copy_xform_op_stack() != start.xform_op_stack);
}

void Scene_play::restore_node(const Play_node_start& start)
{
    // Without a parent the node is out of the scene (a delete), and an undo puts it back under the recorded parent.
    const std::shared_ptr<erhe::scene::Node> parent = start.node->get_parent_node();
    if (!parent || (parent.get() == start.parent)) {
        start.node->restore_local_transform(start.parent_from_node, start.xform_op_stack);
    } else {
        start.node->set_world_from_node(start.world_from_node);
    }
}

void Scene_play::restore_nodes(const std::vector<Play_node_start>& starts)
{
    std::vector<const Play_node_start*> reparented;
    for (const Play_node_start& start : starts) {
        if (start.node->get_parent_node() && has_parent_changed(start)) {
            reparented.push_back(&start);
        } else {
            restore_node(start);
        }
    }
    // An edit during the play can reparent a recorded node: each goes to its world pose through current ancestors.
    std::sort(
        reparented.begin(), reparented.end(),
        [](const Play_node_start* lhs, const Play_node_start* rhs) -> bool {
            return lhs->node->get_depth() < rhs->node->get_depth();
        }
    );
    for (const Play_node_start* const start : reparented) {
        m_scene_root.get_scene().update_node_transforms();
        restore_node(*start);
    }
}

auto Scene_play::stop(const Play_end end) -> std::vector<Play_node_start>
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    if (!is_playing()) {
        return {};
    }
    // Every controller (and its node's observer) goes first: the body nodes' writes may move character nodes.
    Scene_characters& characters   = m_scene_root.get_scene_characters();
    const std::size_t pickup_count = characters.end_play();
    std::vector<Play_node_start> starts;
    std::vector<Play_node_start> character_starts;
    uint64_t                     step_count{0};
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        std::swap(starts,           m_body_starts);
        std::swap(character_starts, m_character_starts);
        m_state    = Scene_play_state::stopped;
        step_count = m_step_count;
    }
    // A character that also carries a dynamic body has the same start in both records.
    for (Play_node_start& character_start : character_starts) {
        const bool listed = std::any_of(
            starts.begin(), starts.end(),
            [&character_start](const Play_node_start& start) { return start.node == character_start.node; }
        );
        if (!listed) {
            starts.push_back(std::move(character_start));
        }
    }
    std::erase_if(starts, [](const Play_node_start& start) { return !is_changed(start); });

    // Outside both mutexes: the transform propagation takes the scene's item host mutex, which the change sites hold
    // when they take Scene_characters' and this one.
    if (end == Play_end::revert) {
        restore_nodes(starts);
    } else {
        // A node an edit reparented or deleted during the play: the edit's own entry holds it.
        std::erase_if(starts, [](const Play_node_start& start) { return has_parent_changed(start) || (start.node->get_item_host() == nullptr); });
    }
    m_scene_root.get_scene().update_node_transforms();
    m_scene_root.get_node_physics_system().place_bodies_at_rest();
    // The collected pickups' visibility from before the round.
    characters.apply_pickup_visibility();
    log_game->info("stop '{}' ({}) after {} fixed steps: {} changed nodes, {} pickups restored", m_scene_root.get_name(), c_str(end), step_count, starts.size(), pickup_count);
    return starts;
}

void Scene_play::abandon()
{
    uint64_t step_count{0};
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        if (m_state == Scene_play_state::stopped) {
            return;
        }
        m_body_starts.clear();
        m_character_starts.clear();
        m_state    = Scene_play_state::stopped;
        step_count = m_step_count;
    }
    m_scene_root.get_scene_characters().abandon_play();
    log_game->info("play of '{}' abandoned after {} fixed steps", m_scene_root.get_name(), step_count);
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
        [&node](const Play_node_start& start) { return start.node.get() == &node; }
    );
    if (!recorded) {
        m_character_starts.push_back(make_start(node));
    }
}

void Scene_play::restore_character(erhe::scene::Node& node)
{
    Play_node_start character_start{};
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        const std::vector<Play_node_start>::iterator i = std::find_if(
            m_character_starts.begin(), m_character_starts.end(),
            [&node](const Play_node_start& start) { return start.node.get() == &node; }
        );
        if (i == m_character_starts.end()) {
            return;
        }
        character_start = std::move(*i);
        m_character_starts.erase(i);
    }
    restore_node(character_start);
}

auto get_play_refusal(App_context& context, const Scene_root& scene_root) -> const char*
{
    if (!scene_root.has_physics_world()) {
        return "the scene has no physics world";
    }
    if (scene_root.get_scene_play().is_playing()) {
        return "the scene is already playing";
    }
    // A save writes the scene from a worker; play would move the character nodes under it.
    if ((context.scene_save_service != nullptr) && context.scene_save_service->is_read_only(scene_root)) {
        return "a save or Export of the scene is running";
    }
    // A playing scene simulates whatever the simulation setting (App_scenes::is_simulating()); static physics it needs.
    if (!scene_root.get_scene_settings().physics.static_enable) {
        return "static physics is off (Physics settings, needs an editor restart)";
    }
    // The record is taken from a scene no work in flight still changes: what the start of a save waits for.
    return (context.scene_save_service != nullptr) ? context.scene_save_service->get_busy_reason() : nullptr;
}

auto get_stop_refusal(App_context& context, const Scene_root& scene_root, const Play_end end) -> const char*
{
    // The stop writes the character nodes, which a worker reading the scene must not see change.
    if ((context.scene_save_service != nullptr) && context.scene_save_service->is_read_only(scene_root)) {
        return "a save, Export or navigation build of the scene is running";
    }
    if ((end != Play_end::keep) || !scene_root.get_scene_play().is_playing()) {
        return nullptr;
    }
    if (scene_root.get_scene_characters().get_player_node_id().has_value()) {
        return "a play with a player ends with a revert";
    }
    // The kept result is recorded at once, so the stack must take it.
    return context.operation_stack->get_undo_block_reason();
}

auto play_scene(App_context& context, Scene_root& scene_root, const Play_options& options) -> Scene_play_result
{
    Scene_play_result result{};
    const char* const refusal = get_play_refusal(context, scene_root);
    if (refusal != nullptr) {
        result.refusal = refusal;
        return result;
    }
    end_drags(context, scene_root);
    scene_root.get_scene_play().play(options);
    result.started = true;
    context.app_message_bus->scene_play.send_message(Scene_play_message{.scene_root = scene_root.shared_from_this()});
    return result;
}

auto stop_scene(App_context& context, Scene_root& scene_root, const Play_end end) -> Scene_stop_result
{
    Scene_stop_result result{};
    const char* const refusal = get_stop_refusal(context, scene_root, end);
    if (refusal != nullptr) {
        result.refusal = refusal;
        return result;
    }
    Scene_play& scene_play = scene_root.get_scene_play();
    result.stopped = scene_play.is_playing();
    if (!result.stopped) {
        return result;
    }
    end_drags(context, scene_root);
    const std::vector<Play_node_start> changed = scene_play.stop(end);
    context.app_message_bus->scene_play.send_message(Scene_play_message{.scene_root = scene_root.shared_from_this()});
    result.changed_node_count = changed.size();
    if (changed.empty()) {
        return result;
    }
    if (end == Play_end::revert) {
        // What an undo of the nodes' transforms announces.
        for (const Play_node_start& start : changed) {
            if (start.node->get_item_host() == nullptr) {
                continue; // deleted during the play
            }
            context.app_message_bus->node_touched.send_message(
                Node_touched_message{.source = Node_touch_source::operation_stack, .node = start.node.get()}
            );
            announce_committed_node_transform(*context.app_message_bus, *start.node);
        }
        return result;
    }
    Compound_operation::Parameters parameters;
    parameters.operations.reserve(changed.size());
    for (const Play_node_start& start : changed) {
        parameters.operations.push_back(
            std::make_shared<Node_transform_operation>(
                Node_transform_operation::Parameters{
                    .node                    = start.node,
                    .parent_from_node_before = start.parent_from_node,
                    .parent_from_node_after  = start.node->authored_parent_from_node_transform(),
                    .xform_op_stack_before   = start.xform_op_stack,
                    .first_execute           = Node_transform_first_execute::record_only,
                    .xform_op_stack_after    = start.node->copy_xform_op_stack()
                }
            )
        );
    }
    const Operation_outcome outcome = context.operation_stack->execute_now(
        std::make_shared<Physics_play_operation>(scene_root.shared_from_this(), std::move(parameters))
    );
    ERHE_VERIFY(outcome == Operation_outcome::executed);
    return result;
}

} // namespace editor
