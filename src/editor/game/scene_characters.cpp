#include "game/scene_characters.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "game/bot_driver.hpp"
#include "game/player_driver.hpp"
#include "game/scripted_driver.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_save_service.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_settings_resolve.hpp"
#if defined(ERHE_USE_DETOUR)
#   include "scene/scene_navigation.hpp"
#endif

#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace editor {

namespace {

constexpr float c_teleport_position_tolerance{1.0e-4f}; // meters
constexpr float c_teleport_yaw_tolerance     {1.0e-4f}; // radians

// Feet position and yaw of a node's world transform: its origin, and its -Z axis seen from above.
void get_node_pose(const erhe::scene::Node& node, glm::vec3& out_position, float& out_yaw)
{
    const erhe::scene::Trs_transform& world_from_node = node.world_from_node_transform();
    out_position = world_from_node.get_translation();
    const glm::vec3 forward = world_from_node.get_rotation() * glm::vec3{0.0f, 0.0f, -1.0f};
    const glm::vec3 flat{forward.x, 0.0f, forward.z};
    out_yaw = (glm::dot(flat, flat) > 1.0e-12f) ? yaw_of_direction(flat) : 0.0f;
}

} // anonymous namespace

Scene_bot_path_source::Scene_bot_path_source(Scene_root& scene_root)
    : m_scene_root{scene_root}
{
}

auto Scene_bot_path_source::find_path(const glm::vec3& start, const glm::vec3& goal, Navigation_path_result& out_path) -> bool
{
#if defined(ERHE_USE_DETOUR)
    // The fixed steps run on the main thread, which the mesh's one Detour query needs.
    erhe::utility::Thread_roles::assert_main_thread();
    const Scene_navigation&                navigation = m_scene_root.get_navigation();
    const std::shared_ptr<Navigation_mesh> mesh       = navigation.get_mesh();
    if (!mesh) {
        return false;
    }
    // The seeds' search extents: a bot's start and goal are found on the mesh as a seed is.
    mesh->find_path(start, goal, navigation.get_settings().get_seed_search_half_extents(), out_path);
    return true;
#else
    static_cast<void>(start);
    static_cast<void>(goal);
    static_cast<void>(out_path);
    return false;
#endif
}

auto Scene_bot_path_source::get_cell_height() const -> float
{
#if defined(ERHE_USE_DETOUR)
    return m_scene_root.get_navigation().get_settings().cell_height;
#else
    return 0.0f;
#endif
}

Scene_characters::Scene_characters(Scene_root& scene_root)
    : m_scene_root     {scene_root}
    , m_bot_path_source{scene_root}
{
}

Scene_characters::~Scene_characters() noexcept
{
    // Controllers go before the world: Scene_root destroys this system before its physics world.
    abandon_play();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_entries.clear();
}

auto Scene_characters::find(const erhe::scene::Node& node) const -> Character_entry*
{
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (entry->node == &node) {
            return entry.get();
        }
    }
    return nullptr;
}

auto Scene_characters::find_by_id(const std::size_t node_id) const -> Character_entry*
{
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (entry->node->get_id() == node_id) {
            return entry.get();
        }
    }
    return nullptr;
}

void Scene_characters::refresh_shape(Character_entry& entry)
{
    const Character_settings settings = resolve_character_settings(*entry.node);
    entry.radius = settings.radius;
    entry.height = settings.height;
}

void Scene_characters::add_entry(erhe::scene::Node& node)
{
    Character_entry* entry = find(node);
    if (entry == nullptr) {
        m_entries.push_back(std::make_unique<Character_entry>());
        entry = m_entries.back().get();
        entry->node = &node;
    }
    entry->kind      = get_character_kind(node);
    entry->is_player = m_player_node_id.has_value() && (m_player_node_id.value() == node.get_id());
    refresh_shape(*entry);
    if (m_playing) {
        record_start(*entry);
        if (!entry->controller) {
            start_controller(*entry);
        }
    }
}

void Scene_characters::remove_entry(erhe::scene::Node& node)
{
    const std::vector<std::unique_ptr<Character_entry>>::iterator i = std::find_if(
        m_entries.begin(), m_entries.end(),
        [&node](const std::unique_ptr<Character_entry>& entry) { return entry->node == &node; }
    );
    if (i == m_entries.end()) {
        return;
    }
    // The node leaves play at its start pose, so an undo brings it back there.
    drop_controller(*i->get());
    restore_start(*i->get());
    m_entries.erase(i);
}

void Scene_characters::record_start(Character_entry& entry)
{
    if (entry.start_world_from_node.has_value()) {
        return;
    }
    entry.start_world_from_node = entry.node->world_from_node_transform();
    entry.teleport_count        = 0;
}

void Scene_characters::restore_start(Character_entry& entry)
{
    if (!entry.start_world_from_node.has_value()) {
        return;
    }
    // The start world pose through the current parent, so a reparent during play restores the same place.
    entry.node->set_world_from_node(entry.start_world_from_node.value());
    entry.start_world_from_node.reset();
}

void Scene_characters::start_controller(Character_entry& entry)
{
    if (!m_scene_root.has_physics_world() || !entry.node->is_active()) {
        return;
    }
    glm::vec3 position{0.0f};
    float     yaw{0.0f};
    get_node_pose(*entry.node, position, yaw);
    entry.controller = std::make_unique<Character_controller>(
        m_scene_root.get_physics_world(),
        resolve_character_settings(*entry.node),
        position,
        yaw
    );
    if (!entry.driver && entry.is_player) {
        std::unique_ptr<Player_driver> player_driver = std::make_unique<Player_driver>();
        player_driver->set_controls(m_player_controls);
        entry.driver = std::move(player_driver);
    } else if (!entry.driver) {
        entry.driver = std::make_unique<Scripted_driver>();
    }
    entry.input            = Character_input{};
    entry.ground_node_id   = {};
    entry.written_position = position;
    entry.written_yaw      = yaw;
    entry.written          = true;
    entry.stepped          = false;
    entry.teleport_pending = false;
    // The entry is heap-held, so the pointer stays valid until the token is released with it.
    Character_entry* const entry_pointer = &entry;
    entry.transform_observer = entry.node->add_transform_observer(
        [this, entry_pointer](erhe::scene::Xformable&) {
            if (m_writing_nodes) {
                return; // write_node_transforms(): the controller already has this pose
            }
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
            entry_pointer->teleport_pending = true;
        }
    );
    log_game->info("character '{}' ({}) plays from [{}, {}, {}] yaw {}", entry.node->get_name(), c_str(entry.kind), position.x, position.y, position.z, yaw);
}

void Scene_characters::drop_controller(Character_entry& entry)
{
    entry.transform_observer.release();
    entry.controller.reset();
    entry.driver.reset();
    entry.ground_node_id   = {};
    entry.teleport_pending = false;
    entry.stepped          = false;
}

void Scene_characters::on_node_registered(erhe::scene::Node& node)
{
    if (!carries_character(node)) {
        return;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    add_entry(node);
}

void Scene_characters::on_node_unregistered(erhe::scene::Node& node)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    remove_entry(node);
}

void Scene_characters::on_values_changed(erhe::scene::Node& node, const erhe::property::Dependency_property& property)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (&property == Character::kind_property.get_ptr()) {
        if (carries_character(node)) {
            add_entry(node);
        } else {
            remove_entry(node);
        }
        return;
    }
    // A controller reads the settings when it is made; the visualization's capsule follows at once.
    Character_entry* const entry = find(node);
    if (entry != nullptr) {
        refresh_shape(*entry);
    }
}

void Scene_characters::on_node_active_changed(erhe::scene::Node& node)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    Character_entry* const entry = find(node);
    if ((entry == nullptr) || !m_playing) {
        return;
    }
    // The start pose stays recorded across the controller's loss; stop() restores it either way.
    if (node.is_active() && !entry->controller) {
        start_controller(*entry);
    } else if (!node.is_active() && entry->controller) {
        drop_controller(*entry);
    }
}

void Scene_characters::on_navigation_settings_changed()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        refresh_shape(*entry.get());
    }
}

auto Scene_characters::play(const erhe::scene::Node* const player) -> bool
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (!m_scene_root.has_physics_world()) {
        return false;
    }
    if (m_playing) {
        return true;
    }
    m_playing         = true;
    m_step_count      = 0;
    m_player_moved    = false;
    m_player_controls = Player_controls{};
    m_player_node_id  = (player != nullptr) ? std::optional<std::size_t>{player->get_id()} : std::optional<std::size_t>{};
    record_bodies();
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        entry->is_player = (entry->node == player);
        record_start(*entry.get());
        start_controller(*entry.get());
    }
    log_game->info("play '{}': {} characters, {} dynamic bodies", m_scene_root.get_name(), m_entries.size(), m_body_starts.size());
    return true;
}

void Scene_characters::record_bodies()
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

void Scene_characters::restore_bodies(std::vector<Body_start>& body_starts)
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
    body_starts.clear();
}

void Scene_characters::stop()
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    std::vector<Body_start>      body_starts;
    std::vector<Character_start> character_starts;
    uint64_t                     step_count{0};
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        if (!m_playing) {
            return;
        }
        // Every controller (and its node's observer) goes first: the body nodes' writes may move character nodes.
        for (const std::unique_ptr<Character_entry>& entry : m_entries) {
            drop_controller(*entry.get());
            if (entry->start_world_from_node.has_value()) {
                character_starts.push_back(Character_start{.node = entry->node, .world_from_node = entry->start_world_from_node.value()});
                entry->start_world_from_node.reset();
            }
            entry->is_player = false;
        }
        std::swap(body_starts, m_body_starts);
        m_playing        = false;
        m_player_node_id = {};
        m_play_observer  = nullptr;
        step_count       = m_step_count;
    }
    // Outside the system's mutex: the transform propagation takes the scene's item host mutex, which the change sites
    // hold when they take this system's.
    const std::size_t body_count = body_starts.size();
    restore_bodies(body_starts);
    // The start world pose through the current parent, so a reparent during play restores the same place.
    for (const Character_start& start : character_starts) {
        start.node->set_world_from_node(start.world_from_node);
    }
    log_game->info("stop '{}' after {} fixed steps, {} dynamic bodies restored", m_scene_root.get_name(), step_count, body_count);
}

void Scene_characters::abandon_play()
{
    Play_observer* observer = nullptr;
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        for (const std::unique_ptr<Character_entry>& entry : m_entries) {
            drop_controller(*entry.get());
            entry->start_world_from_node.reset();
            entry->is_player = false;
        }
        m_body_starts.clear();
        m_player_node_id = {};
        m_playing        = false;
        observer         = m_play_observer;
        m_play_observer  = nullptr;
    }
    if (observer != nullptr) {
        observer->on_play_abandoned();
    }
}

void Scene_characters::set_play_observer(Play_observer* const observer)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_play_observer = observer;
}

void Scene_characters::notify_player_moved()
{
    Play_observer* observer = nullptr;
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        if (!m_player_moved) {
            return;
        }
        m_player_moved = false;
        observer       = m_play_observer;
    }
    if (observer != nullptr) {
        observer->on_player_moved();
    }
}

auto Scene_characters::is_playing() const -> bool
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    return m_playing;
}

auto Scene_characters::get_character_count() const -> std::size_t
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    return m_entries.size();
}

auto Scene_characters::get_playing_count() const -> std::size_t
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    return static_cast<std::size_t>(
        std::count_if(
            m_entries.begin(), m_entries.end(),
            [](const std::unique_ptr<Character_entry>& entry) { return static_cast<bool>(entry->controller); }
        )
    );
}

auto Scene_characters::get_step_count() const -> uint64_t
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    return m_step_count;
}

void Scene_characters::apply_pending_teleports()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (!m_playing) {
        return;
    }
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (!entry->teleport_pending || !entry->controller) {
            continue;
        }
        entry->teleport_pending = false;
        glm::vec3 position{0.0f};
        float     yaw{0.0f};
        get_node_pose(*entry->node, position, yaw);
        // A propagation pass that left the node where the writeback put it is no move.
        const float position_change = glm::length(position - entry->written_position);
        const float yaw_change      = std::abs(std::remainder(yaw - entry->written_yaw, glm::two_pi<float>()));
        if (entry->written && (position_change <= c_teleport_position_tolerance) && (yaw_change <= c_teleport_yaw_tolerance)) {
            continue;
        }
        entry->controller->teleport(position, yaw);
        ++entry->teleport_count;
        if (entry->driver) {
            entry->driver->on_teleported();
        }
        entry->written_position = position;
        entry->written_yaw      = yaw;
        entry->written          = true;
    }
}

void Scene_characters::update_fixed_step(const float dt)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (!m_playing) {
        return;
    }
    ++m_step_count;
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (entry->controller && entry->driver) {
            entry->driver->update(entry->controller->get_state(), dt, entry->input);
        }
    }
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (!entry->controller) {
            continue;
        }
        entry->controller->update_fixed_step(entry->input, dt);
        entry->stepped = true;
        // Resolved here, while the ground body is known to live (the steps hold the physics step mutex).
        const erhe::physics::IRigid_body* const ground_body = entry->controller->get_state().ground_body;
        const erhe::scene::Node*          const ground_node = (ground_body != nullptr) ? Node_physics_system::get_rigid_body_node(*ground_body) : nullptr;
        entry->ground_node_id = (ground_node != nullptr) ? std::optional<std::size_t>{ground_node->get_id()} : std::optional<std::size_t>{};
    }
}

void Scene_characters::write_node_transforms()
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (!m_playing) {
        return;
    }
    ERHE_VERIFY(!m_writing_nodes);
    m_writing_nodes = true;
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (!entry->controller || !entry->stepped) {
            continue;
        }
        entry->stepped = false;
        const Character_state& state = entry->controller->get_state();
        if (entry->is_player && ((state.position != entry->written_position) || (state.yaw != entry->written_yaw))) {
            m_player_moved = true;
        }
        // The node keeps its world scale, as a body-driven node does.
        const glm::vec3 world_scale = entry->node->world_from_node_transform().get_scale();
        const glm::quat rotation    = glm::angleAxis(state.yaw, glm::vec3{0.0f, 1.0f, 0.0f});
        entry->node->set_world_from_node(erhe::scene::Trs_transform{state.position, rotation, world_scale});
        entry->written_position = state.position;
        entry->written_yaw      = state.yaw;
        entry->written          = true;
    }
    m_writing_nodes = false;
}

auto Scene_characters::set_scripted_input(const std::size_t node_id, const Character_input& input) -> Character_input_result
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    Character_entry* const entry = find_by_id(node_id);
    if (entry == nullptr) {
        return Character_input_result::no_character;
    }
    if (!entry->controller) {
        return Character_input_result::not_playing;
    }
    Scripted_driver* const driver = dynamic_cast<Scripted_driver*>(entry->driver.get());
    if (driver == nullptr) {
        return Character_input_result::not_scripted;
    }
    driver->set_input(input);
    return Character_input_result::applied;
}

auto Scene_characters::set_bot_goal(const std::size_t node_id, const std::optional<glm::vec3>& goal) -> Bot_goal_result
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    Character_entry* const entry = find_by_id(node_id);
    if (entry == nullptr) {
        return Bot_goal_result::no_character;
    }
    if (entry->kind != Character_kind::bot) {
        return Bot_goal_result::not_bot;
    }
    if (!entry->controller) {
        return Bot_goal_result::not_playing;
    }
    if (entry->is_player) {
        return Bot_goal_result::player;
    }
    Bot_driver* bot_driver = dynamic_cast<Bot_driver*>(entry->driver.get());
    if (bot_driver == nullptr) {
        std::unique_ptr<Bot_driver> new_driver = std::make_unique<Bot_driver>(
            m_bot_path_source, entry->controller->get_settings(), resolve_bot_settings(*entry->node)
        );
        bot_driver    = new_driver.get();
        entry->driver = std::move(new_driver);
    }
    if (goal.has_value()) {
        bot_driver->set_goal(goal.value());
    } else {
        bot_driver->clear_goal();
    }
    return Bot_goal_result::applied;
}

void Scene_characters::on_navigation_mesh_changed()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (entry->driver) {
            entry->driver->on_navigation_changed();
        }
    }
}

auto Scene_characters::get_report(const std::size_t node_id, Character_report& out_report) const -> bool
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    const Character_entry* const entry = find_by_id(node_id);
    if (entry == nullptr) {
        return false;
    }
    out_report.node_id        = node_id;
    out_report.node_name      = entry->node->get_name();
    out_report.kind           = entry->kind;
    out_report.has_controller = static_cast<bool>(entry->controller);
    out_report.player         = entry->is_player;
    out_report.bot_settings   = resolve_bot_settings(*entry->node);
    out_report.driver         = "none";
    out_report.scripted       = false;
    out_report.bot.reset();
    out_report.path_corners.clear();
    out_report.ground_node_id = entry->ground_node_id;
    out_report.input          = entry->input;
    out_report.step_count     = m_step_count;
    out_report.teleport_count = entry->teleport_count;
    if (entry->controller) {
        out_report.state    = entry->controller->get_state();
        out_report.settings = entry->controller->get_settings();
        if (entry->driver) {
            Character_driver_description description{};
            entry->driver->describe(out_report.state.position, description);
            out_report.driver = description.name;
            out_report.scripted = (std::string_view{description.name} == "scripted");
            out_report.bot    = description.bot;
            const std::span<const glm::vec3> corners = entry->driver->get_path_corners();
            out_report.path_corners.assign(corners.begin(), corners.end());
        }
    } else {
        out_report.state    = Character_state{};
        out_report.settings = resolve_character_settings(*entry->node);
        get_node_pose(*entry->node, out_report.state.position, out_report.state.yaw);
    }
    const std::array<Character_setting_property, Character::setting_count>& settings = Character::get_setting_properties();
    for (std::size_t i = 0; i < settings.size(); ++i) {
        out_report.overridden[i] = entry->node->has_local_value(settings[i].property->get());
    }
    return true;
}

auto Scene_characters::set_driver(const erhe::scene::Node& node, std::unique_ptr<Character_driver> driver) -> bool
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    Character_entry* const entry = find(node);
    if ((entry == nullptr) || !entry->controller) {
        return false;
    }
    entry->driver = std::move(driver);
    return true;
}

auto Scene_characters::set_player_controls(const Player_controls& controls) -> bool
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_player_controls              = controls;
    m_player_controls.jump_pressed = false;
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (!entry->is_player || !entry->controller) {
            continue;
        }
        Player_driver* const driver = dynamic_cast<Player_driver*>(entry->driver.get());
        if (driver == nullptr) {
            return false;
        }
        driver->set_controls(controls);
        return true;
    }
    return false;
}

auto Scene_characters::get_player_node_id() const -> std::optional<std::size_t>
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    return m_player_node_id;
}

auto Scene_characters::get_player_state(Character_state& out_state, Character_settings& out_settings) const -> bool
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (!entry->is_player || !entry->controller) {
            continue;
        }
        out_state    = entry->controller->get_state();
        out_settings = entry->controller->get_settings();
        return true;
    }
    return false;
}

auto Scene_characters::get_first_player_node() const -> erhe::scene::Node*
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        if (entry->kind == Character_kind::player) {
            return entry->node;
        }
    }
    return nullptr;
}

auto Scene_characters::find_character_node(const std::size_t node_id) const -> erhe::scene::Node*
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    const Character_entry* const entry = find_by_id(node_id);
    return (entry != nullptr) ? entry->node : nullptr;
}

void Scene_characters::collect_debug_shapes(std::vector<Character_debug_shape>& out_shapes, std::vector<glm::vec3>& out_path_points) const
{
    out_shapes.clear();
    out_path_points.clear();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::unique_ptr<Character_entry>& entry : m_entries) {
        Character_debug_shape shape{};
        if (entry->controller) {
            const Character_state&    state    = entry->controller->get_state();
            const Character_settings& settings = entry->controller->get_settings();
            shape.position      = state.position;
            shape.yaw           = state.yaw;
            shape.radius        = settings.radius;
            shape.height        = settings.height;
            shape.ground_normal = state.ground_normal;
            shape.ground_state  = state.ground_state;
            shape.grounded      = state.is_grounded();
            shape.playing       = true;
            if (entry->driver) {
                Character_driver_description description{};
                entry->driver->describe(state.position, description);
                const std::span<const glm::vec3> corners = entry->driver->get_path_corners();
                shape.bot         = description.bot.has_value();
                shape.bot_state   = description.bot.has_value() ? description.bot->state : Bot_state::idle;
                shape.path_first  = out_path_points.size();
                shape.path_count  = corners.size();
                shape.path_corner = description.bot.has_value() ? description.bot->corner_index : 0;
                out_path_points.insert(out_path_points.end(), corners.begin(), corners.end());
            }
        } else {
            get_node_pose(*entry->node, shape.position, shape.yaw);
            shape.radius = entry->radius;
            shape.height = entry->height;
        }
        out_shapes.push_back(shape);
    }
}

auto play_scene_characters(App_context& context, Scene_root& scene_root, const erhe::scene::Node* const player) -> Scene_play_result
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
    const Physics_config& physics = get_effective_physics(*context.editor_settings, scene_root);
    if (!physics.static_enable) {
        result.refusal = "static physics is off (Physics settings, needs an editor restart)";
        return result;
    }
    result.started = scene_root.get_scene_characters().play(player);
    if (!result.started) {
        result.refusal = "the scene has no physics world";
    }
    return result;
}

auto stop_scene_characters(App_context& context, Scene_root& scene_root) -> Scene_stop_result
{
    Scene_stop_result result{};
    // The stop writes the character nodes, which a worker reading the scene must not see change.
    if ((context.scene_save_service != nullptr) && context.scene_save_service->is_read_only(scene_root)) {
        result.refusal = "a save, Export or navigation build of the scene is running";
        return result;
    }
    Scene_characters& characters = scene_root.get_scene_characters();
    result.stopped = characters.is_playing();
    characters.stop();
    return result;
}

} // namespace editor
