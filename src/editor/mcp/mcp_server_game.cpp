// Game character MCP tools (doc/editor/character_controller.md "MCP").

#include "mcp/mcp_server.hpp"
#include "mcp/mcp_server_shared.hpp"
#include "app_context.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "game/character_properties.hpp"
#include "game/game_play.hpp"
#include "game/scene_characters.hpp"
#include "operations/exclusivity_resolution.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_exclusivity.hpp"
#include "scene/scene_play.hpp"
#include "scene/scene_root.hpp"

#include "erhe_physics/icharacter.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"

#include <fmt/format.h>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

using json = nlohmann::json;
using namespace mcp_server_detail;

namespace {

[[nodiscard]] auto make_vec3_json(const glm::vec3& v) -> json
{
    return json::array({v.x, v.y, v.z});
}

// The one open scene named `scene_name`; out_error names an unknown or ambiguous name.
[[nodiscard]] auto find_game_scene(App_context& context, const json& args, std::string& out_error) -> std::shared_ptr<Scene_root>
{
    const std::string scene_name = args.value("scene_name", "");
    if (scene_name.empty()) {
        out_error = "'scene_name' is required";
        return {};
    }
    std::shared_ptr<Scene_root> found{};
    std::size_t                 match_count{0};
    if (context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
            if (scene_root->get_name() == scene_name) {
                if (!found) {
                    found = scene_root;
                }
                ++match_count;
            }
        }
    }
    if (!found) {
        out_error = "Scene not found: " + scene_name;
        return {};
    }
    if (match_count > 1) {
        out_error = fmt::format("Scene name '{}' matches {} open scenes", scene_name, match_count);
        return {};
    }
    return found;
}

// A finite number argument; false with out_error when it is present and not one.
[[nodiscard]] auto read_number(const json& args, const char* key, float& io_value, std::string& out_error) -> bool
{
    if (!args.contains(key)) {
        return true;
    }
    const json& value = args.at(key);
    if (!value.is_number() || !std::isfinite(value.get<float>())) {
        out_error = fmt::format("'{}' must be a finite number", key);
        return false;
    }
    io_value = value.get<float>();
    return true;
}

[[nodiscard]] auto read_number_array(const json& args, const char* key, const std::size_t count, float* out_values, std::string& out_error) -> bool
{
    const json& value = args.at(key);
    if (!value.is_array() || (value.size() != count)) {
        out_error = fmt::format("'{}' must be an array of {} numbers", key, count);
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (!value[i].is_number() || !std::isfinite(value[i].get<float>())) {
            out_error = fmt::format("'{}' must hold finite numbers", key);
            return false;
        }
        out_values[i] = value[i].get<float>();
    }
    return true;
}

[[nodiscard]] auto make_settings_json(const Character_settings& settings) -> json
{
    json result = json::object();
    for (const Character_setting_property& setting : Character::get_setting_properties()) {
        result[setting.name] = settings.*(setting.member);
    }
    return result;
}

[[nodiscard]] auto make_overrides_json(const erhe::scene::Node& node) -> json
{
    json result = json::object();
    for (const Character_setting_property& setting : Character::get_setting_properties()) {
        if (node.has_local_value(setting.property->get())) {
            result[setting.name] = node.get_value(*setting.property);
        }
    }
    return result;
}

[[nodiscard]] auto make_bot_settings_json(const Bot_settings& settings) -> json
{
    return json{{"speed_scale", settings.speed_scale}};
}

[[nodiscard]] auto make_optional_vec3_json(const std::optional<glm::vec3>& v) -> json
{
    return v.has_value() ? make_vec3_json(v.value()) : json(nullptr);
}

// null for a character without a bot driver.
[[nodiscard]] auto make_bot_report_json(const Character_report& report) -> json
{
    if (!report.bot.has_value()) {
        return nullptr;
    }
    const Bot_report& bot = report.bot.value();
    json corners = json::array();
    for (const glm::vec3& corner : report.path_corners) {
        corners.push_back(make_vec3_json(corner));
    }
    return json{
        {"state",            c_str(bot.state)},
        {"failure",          c_str(bot.failure)},
        {"goal",             make_optional_vec3_json(bot.goal)},
        {"plan_pending",     bot.plan_pending},
        {"corner_index",     bot.corner_index},
        {"corner_count",     bot.corner_count},
        {"corners",          corners},
        {"path_complete",    bot.path_complete},
        {"path_length",      bot.path_length},
        {"remaining_length", bot.remaining_length},
        {"distance_to_goal", bot.distance_to_goal.has_value() ? json(bot.distance_to_goal.value()) : json(nullptr)},
        {"distance_to_path_end", bot.distance_to_path_end.has_value() ? json(bot.distance_to_path_end.value()) : json(nullptr)},
        {"plan_count",       bot.plan_count},
        {"stuck_count",      bot.stuck_count},
        {"arrival_radius",   bot.arrival_radius},
        {"reach_height",     bot.reach_height},
        {"fall_height",      bot.fall_height},
        {"stuck_time",       std::isfinite(bot.stuck_time) ? json(bot.stuck_time) : json(nullptr)},
        {"leave_distance",   std::isfinite(bot.leave_distance) ? json(bot.leave_distance) : json(nullptr)},
        {"speed_scale",      bot.speed_scale}
    };
}

[[nodiscard]] auto ground_state_name(const erhe::physics::Character_ground_state ground_state) -> const char*
{
    switch (ground_state) {
        case erhe::physics::Character_ground_state::on_ground:       return "on_ground";
        case erhe::physics::Character_ground_state::on_steep_ground: return "on_steep_ground";
        case erhe::physics::Character_ground_state::not_supported:   return "not_supported";
        case erhe::physics::Character_ground_state::in_air:          return "in_air";
        default:                                                     return "?";
    }
}

[[nodiscard]] auto make_quat_json(const glm::quat& q) -> json
{
    return json::array({q.x, q.y, q.z, q.w});
}

// The round of the collection game (doc/editor/game.md "MCP").
[[nodiscard]] auto make_round_json(const Scene_characters& characters) -> json
{
    const Round_report round = characters.get_round_report();
    std::vector<Pickup_report> pickup_reports;
    characters.get_pickup_reports(pickup_reports);
    json pickups = json::array();
    for (const Pickup_report& pickup : pickup_reports) {
        pickups.push_back(json{
            {"node_id",   pickup.node_id},
            {"name",      pickup.name},
            {"position",  make_vec3_json(pickup.position)},
            {"in_round",  pickup.in_round},
            {"collected", pickup.collected},
            {"player_enter_count", pickup.player_enter_count},
            {"other_enter_count",  pickup.other_enter_count}
        });
    }
    json bots = json::array();
    for (const std::size_t node_id : characters.get_bot_node_ids()) {
        Character_report report{};
        if (!characters.get_report(node_id, report)) {
            continue;
        }
        bots.push_back(json{
            {"node_id",    node_id},
            {"name",       report.node_name},
            {"playing",    report.has_controller},
            {"position",   make_vec3_json(report.state.position)},
            {"driver",     report.driver},
            {"state",      report.bot.has_value() ? json(c_str(report.bot->state)) : json(nullptr)},
            {"goal",       report.bot.has_value() ? make_optional_vec3_json(report.bot->goal) : json(nullptr)},
            {"plan_count", report.bot.has_value() ? json(report.bot->plan_count) : json(nullptr)},
            {"plan_pending", report.bot.has_value() ? json(report.bot->plan_pending) : json(nullptr)},
            {"remaining_length", report.bot.has_value() ? json(report.bot->remaining_length) : json(nullptr)},
            {"arrival_radius", report.bot.has_value() ? json(report.bot->arrival_radius) : json(nullptr)}
        });
    }
    return json{
        {"state",          c_str(round.state)},
        {"score",          round.score},
        {"pickup_count",   round.pickup_count},
        {"pickups_left",   round.pickups_left},
        {"caught_count",   round.caught_count},
        {"start_position", make_vec3_json(round.start_position)},
        {"player_driver",  c_str(round.player_driver)},
        {"pickups",        pickups},
        {"bots",           bots}
    };
}

[[nodiscard]] auto binding_name(const Physics_binding binding) -> const char*
{
    switch (binding) {
        case Physics_binding::rigid_body: return "rigid_body";
        case Physics_binding::character:  return "character";
        case Physics_binding::pickup:     return "pickup";
        default:                          return "none";
    }
}

[[nodiscard]] auto make_refusal_json(const std::string& refusal) -> json
{
    return refusal.empty() ? json(nullptr) : json(refusal);
}

// doc/editor/physics.md "Conflicts in loaded data".
[[nodiscard]] auto make_conflicts_json(App_context& context, Scene_root& scene_root) -> json
{
    Scene_exclusivity& exclusivity = scene_root.get_scene_exclusivity();
    exclusivity.update(context); // an edit of this frame may have marked the list
    json        result = json::array();
    std::string text;
    for (const Node_conflict& conflict : exclusivity.get_conflicts()) {
        const std::shared_ptr<erhe::scene::Node> node = conflict.bound_node.lock();
        if (!node) {
            continue;
        }
        json bindings = json::array();
        for (const Physics_binding binding : c_physics_bindings) {
            if (carries_binding(*node, binding)) {
                bindings.push_back(binding_name(binding));
            }
        }
        json animated_nodes = json::array();
        for (const Conflict_source& source : conflict.sources) {
            const std::shared_ptr<const erhe::scene::Node> animated_node = source.node.lock();
            if (!animated_node) {
                continue;
            }
            json animations = json::array();
            for (const std::weak_ptr<erhe::scene::Animation>& weak_animation : source.animations) {
                const std::shared_ptr<erhe::scene::Animation> animation = weak_animation.lock();
                if (animation) {
                    animations.push_back(json{{"id", animation->get_id()}, {"name", animation->get_name()}});
                }
            }
            animated_nodes.push_back(json{{"node_id", animated_node->get_id()}, {"node_name", animated_node->get_name()}, {"animations", animations}});
        }
        describe_conflict(conflict, text);
        result.push_back(json{
            {"node_id",                 node->get_id()},
            {"node_name",               node->get_name()},
            {"bindings",                bindings},
            {"animated_nodes",          animated_nodes},
            {"text",                    text},
            {"remove_physics_refusal",  make_refusal_json(get_resolution_refusal(conflict, Conflict_resolution::remove_physics))},
            {"remove_channels_refusal", make_refusal_json(get_resolution_refusal(conflict, Conflict_resolution::remove_channels))}
        });
    }
    return result;
}

// The refusal of a play; one by conflicts also names the tools that list and resolve them.
[[nodiscard]] auto describe_play_refusal(const char* const tool, const Scene_root& scene_root, const std::string& refusal) -> std::string
{
    const char* const conflict_refusal = scene_root.get_scene_exclusivity().get_play_refusal();
    const bool        is_conflict      = (conflict_refusal != nullptr) && (refusal == conflict_refusal);
    return fmt::format("{}: {}{}", tool, refusal, is_conflict ? " (get_physics_play_state lists them, resolve_physics_conflict resolves one)" : "");
}

// doc/editor/physics.md "Play".
[[nodiscard]] auto make_physics_play_state_json(App_context& context, Scene_root& scene_root) -> json
{
    const Scene_play&                scene_play     = scene_root.get_scene_play();
    const std::optional<std::size_t> player_node_id = scene_root.get_scene_characters().get_player_node_id();
    return json{
        {"scene_name",     scene_root.get_name()},
        {"state",          scene_play.is_playing() ? "playing" : "stopped"},
        {"step_count",     scene_play.get_step_count()},
        {"player_node_id", player_node_id.has_value() ? json(player_node_id.value()) : json(nullptr)},
        {"conflicts",      make_conflicts_json(context, scene_root)}
    };
}

[[nodiscard]] auto make_game_state_json(App_context& context, Scene_root& scene_root) -> json
{
    const Scene_characters&                characters     = scene_root.get_scene_characters();
    const Scene_play&                      scene_play     = scene_root.get_scene_play();
    const std::optional<std::size_t>       player_node_id = characters.get_player_node_id();
    const bool                             player_scene   = (context.game_play != nullptr) && context.game_play->is_player_scene(scene_root);
    json camera = nullptr;
    Follow_camera_report report{};
    if (player_scene && context.game_play->get_follow_camera(report)) {
        camera = json{
            {"node_id",          report.camera_node_id.has_value() ? json(report.camera_node_id.value()) : json(nullptr)},
            {"position",         make_vec3_json(report.pose.position)},
            {"rotation_xyzw",    make_quat_json(report.pose.rotation)},
            {"target",           make_vec3_json(report.pose.pivot)},
            {"boom_length",      report.pose.boom_length},
            {"full_boom_length", report.full_boom_length},
            {"shortened",        report.pose.shortened},
            {"yaw",              report.yaw},
            {"pitch",            report.pitch}
        };
    }
    return json{
        {"scene_name",         scene_root.get_name()},
        {"playing",            scene_play.is_playing()},
        {"character_count",    characters.get_character_count()},
        {"playing_count",      characters.get_playing_count()},
        {"step_count",         scene_play.get_step_count()},
        {"simulation_running", scene_play.is_playing()},
        {"player_node_id",     player_node_id.has_value() ? json(player_node_id.value()) : json(nullptr)},
        {"input_focus",        player_scene && context.game_play->has_input_focus()},
        {"camera",             camera},
        {"round",              make_round_json(characters)}
    };
}

} // anonymous namespace

auto Mcp_server::action_character_create(const json& args) -> std::string
{
    std::string error;
    const std::shared_ptr<Scene_root> scene_root = find_game_scene(m_context, args, error);
    if (!scene_root) {
        return make_error_content(error);
    }
    const std::string kind_name = args.value("kind", "player");
    Character_kind kind{Character_kind::player};
    if (kind_name == "player") {
        kind = Character_kind::player;
    } else if (kind_name == "bot") {
        kind = Character_kind::bot;
    } else {
        return make_error_content("'kind' must be 'player' or 'bot'; got '" + kind_name + "'");
    }
    float position[3]{0.0f, 0.0f, 0.0f};
    if (args.contains("position") && !read_number_array(args, "position", 3, position, error)) {
        return make_error_content(error);
    }
    float yaw{0.0f};
    if (!read_number(args, "yaw", yaw, error)) {
        return make_error_content(error);
    }
    const json settings_args = args.value("settings", json::object());
    if (!settings_args.is_object()) {
        return make_error_content("'settings' must be an object of Character_settings fields");
    }
    for (const auto& [key, value] : settings_args.items()) {
        bool known = false;
        for (const Character_setting_property& setting : Character::get_setting_properties()) {
            known = known || (key == setting.name);
        }
        if (!known) {
            return make_error_content("Unknown character setting '" + key + "'");
        }
        if (!value.is_number() || !std::isfinite(value.get<float>()) || (value.get<float>() < 0.0f)) {
            return make_error_content("Character setting '" + key + "' must be a finite number, not negative");
        }
    }
    std::optional<float> bot_speed_scale{};
    if (args.contains("bot_speed_scale")) {
        float value{0.0f};
        if (!read_number(args, "bot_speed_scale", value, error) || (value < 0.0f)) {
            return make_error_content("'bot_speed_scale' must be a finite number, not negative");
        }
        bot_speed_scale = value;
    }
    const std::string name = args.value("name", (kind == Character_kind::bot) ? std::string{"Bot"} : std::string{"Player"});

    const std::shared_ptr<erhe::scene::Node> node = make_character_node(name, kind);
    for (const Character_setting_property& setting : Character::get_setting_properties()) {
        if (settings_args.contains(setting.name)) {
            node->set_value(*setting.property, settings_args.at(setting.name).get<float>());
        }
    }
    if (bot_speed_scale.has_value()) {
        node->set_value(Character::bot_speed_scale_property, bot_speed_scale.value());
    }
    // Set before the insert; the insert keeps the world transform.
    node->set_world_from_node(
        erhe::scene::Trs_transform{
            glm::vec3{position[0], position[1], position[2]},
            glm::angleAxis(yaw, glm::vec3{0.0f, 1.0f, 0.0f})
        }
    );
    const std::shared_ptr<Item_insert_remove_operation> insert = std::make_shared<Item_insert_remove_operation>(
        Item_insert_remove_operation::Parameters{
            .context         = m_context,
            .item            = node,
            .parent          = std::static_pointer_cast<erhe::Hierarchy>(scene_root->get_scene().get_root_node()),
            .mode            = Item_insert_remove_operation::Mode::insert,
            .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
        }
    );
    if (m_context.operation_stack->execute_now(insert) == Operation_outcome::refused) {
        return make_error_content("character_create: " + insert->get_error() + "; nothing was changed");
    }
    log_mcp->info("character_create: '{}' ({}) in '{}'", node->get_name(), c_str(kind), scene_root->get_name());
    return make_json_content({
        {"scene_name", scene_root->get_name()},
        {"node",       node->get_name()},
        {"node_id",    node->get_id()},
        {"kind",       c_str(get_character_kind(*node))},
        {"overrides",  make_overrides_json(*node)},
        {"settings",   make_settings_json(resolve_character_settings(*node))},
        {"bot",        make_bot_settings_json(resolve_bot_settings(*node))}
    }).dump();
}

auto Mcp_server::action_character_set_input(const json& args) -> std::string
{
    if (!args.contains("node_id") || !args.at("node_id").is_number_integer()) {
        return make_error_content("'node_id' (an integer) is required");
    }
    const std::size_t node_id = to_integer<std::size_t>(args.at("node_id"), "node_id");
    std::string     error;
    Character_input input{};
    if (args.contains("move")) {
        float move[2]{0.0f, 0.0f};
        if (!read_number_array(args, "move", 2, move, error)) {
            return make_error_content(error);
        }
        input.move_direction = glm::vec3{move[0], 0.0f, move[1]};
    }
    if (args.contains("facing_yaw")) {
        float facing_yaw{0.0f};
        if (!read_number(args, "facing_yaw", facing_yaw, error)) {
            return make_error_content(error);
        }
        input.facing_yaw = facing_yaw;
    }
    if (!read_number(args, "speed_scale", input.speed_scale, error)) {
        return make_error_content(error);
    }
    if (args.contains("jump") && !args.at("jump").is_boolean()) {
        return make_error_content("'jump' must be true or false");
    }
    input.jump_pressed = args.value("jump", false);

    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        const Character_input_result result = scene_root->get_scene_characters().set_scripted_input(node_id, input);
        switch (result) {
            case Character_input_result::no_character: continue;
            case Character_input_result::not_playing:  return make_error_content(fmt::format("Character {} has no controller: its scene '{}' is not playing (game_play)", node_id, scene_root->get_name()));
            case Character_input_result::not_scripted: return make_error_content(fmt::format("Character {} is not driven by the scripted driver", node_id));
            case Character_input_result::applied:
            default: {
                return make_json_content({
                    {"node_id",     node_id},
                    {"scene_name",  scene_root->get_name()},
                    {"move",        json::array({input.move_direction.x, input.move_direction.z})},
                    {"facing_yaw",  input.facing_yaw.has_value() ? json(input.facing_yaw.value()) : json(nullptr)},
                    {"speed_scale", input.speed_scale},
                    {"jump",        input.jump_pressed}
                }).dump();
            }
        }
    }
    return make_error_content(fmt::format("No character with node id {}", node_id));
}

auto Mcp_server::action_character_set_goal(const json& args) -> std::string
{
    if (!args.contains("node_id") || !args.at("node_id").is_number_integer()) {
        return make_error_content("'node_id' (an integer) is required");
    }
    const std::size_t node_id = to_integer<std::size_t>(args.at("node_id"), "node_id");
    std::string error;
    if (args.contains("clear") && !args.at("clear").is_boolean()) {
        return make_error_content("'clear' must be true or false");
    }
    const bool clear = args.value("clear", false);
    if (clear == args.contains("goal")) {
        return make_error_content("give either 'goal' [x, y, z] or 'clear': true");
    }
    std::optional<glm::vec3> goal{};
    if (!clear) {
        float position[3]{0.0f, 0.0f, 0.0f};
        if (!read_number_array(args, "goal", 3, position, error)) {
            return make_error_content(error);
        }
        goal = glm::vec3{position[0], position[1], position[2]};
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        Scene_characters& characters = scene_root->get_scene_characters();
        const Bot_goal_result result = characters.set_bot_goal(node_id, goal);
        switch (result) {
            case Bot_goal_result::no_character: continue;
            case Bot_goal_result::not_bot:      return make_error_content(fmt::format("Character {} is not a bot (character_create kind 'bot') nor a player played with player_driver 'bot'", node_id));
            case Bot_goal_result::not_playing:  return make_error_content(fmt::format("Character {} has no controller: its scene '{}' is not playing (game_play)", node_id, scene_root->get_name()));
            case Bot_goal_result::player:       return make_error_content(fmt::format("Character {} is the play's player, driven by the player's input", node_id));
            case Bot_goal_result::applied:
            default: {
                Character_report report{};
                static_cast<void>(characters.get_report(node_id, report));
                log_mcp->info("character_set_goal: {} in '{}' {}", node_id, scene_root->get_name(), goal.has_value() ? fmt::format("to [{}, {}, {}]", goal->x, goal->y, goal->z) : std::string{"cleared"});
                return make_json_content({
                    {"node_id",    node_id},
                    {"scene_name", scene_root->get_name()},
                    {"goal",       make_optional_vec3_json(goal)},
                    {"bot",        make_bot_report_json(report)}
                }).dump();
            }
        }
    }
    return make_error_content(fmt::format("No character with node id {}", node_id));
}

auto Mcp_server::query_character_state(const json& args) -> std::string
{
    if (!args.contains("node_id") || !args.at("node_id").is_number_integer()) {
        return make_error_content("'node_id' (an integer) is required");
    }
    const std::size_t node_id = to_integer<std::size_t>(args.at("node_id"), "node_id");
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        Character_report report{};
        if (!scene_root->get_scene_characters().get_report(node_id, report)) {
            continue;
        }
        const Character_state& state = report.state;
        json overrides = json::object();
        const std::array<Character_setting_property, Character::setting_count>& setting_properties = Character::get_setting_properties();
        for (std::size_t i = 0; i < setting_properties.size(); ++i) {
            if (report.overridden[i]) {
                overrides[setting_properties[i].name] = report.settings.*(setting_properties[i].member);
            }
        }
        return make_json_content({
            {"scene_name",           scene_root->get_name()},
            {"node",                 report.node_name},
            {"node_id",              report.node_id},
            {"kind",                 c_str(report.kind)},
            {"playing",              report.has_controller},
            {"scripted",             report.scripted},
            {"player",               report.player},
            {"driver",               report.driver},
            {"bot",                  make_bot_report_json(report)},
            {"bot_settings",         make_bot_settings_json(report.bot_settings)},
            {"input",                json{
                {"move",        json::array({report.input.move_direction.x, report.input.move_direction.z})},
                {"facing_yaw",  report.input.facing_yaw.has_value() ? json(report.input.facing_yaw.value()) : json(nullptr)},
                {"speed_scale", report.input.speed_scale},
                {"jump",        report.input.jump_pressed}
            }},
            {"position",             make_vec3_json(state.position)},
            {"velocity",             make_vec3_json(state.velocity)},
            {"horizontal_speed",     glm::length(glm::vec2{state.velocity.x, state.velocity.z})},
            {"yaw",                  state.yaw},
            {"ground_state",         ground_state_name(state.ground_state)},
            {"ground_normal",        make_vec3_json(state.ground_normal)},
            {"ground_node_id",       report.ground_node_id.has_value() ? json(report.ground_node_id.value()) : json(nullptr)},
            {"grounded",             report.has_controller && state.is_grounded()},
            {"steps_since_grounded", (state.steps_since_grounded == c_character_never_grounded) ? json(nullptr) : json(state.steps_since_grounded)},
            {"step_count",           report.step_count},
            {"teleport_count",       report.teleport_count},
            {"overrides",            overrides},
            {"settings",             make_settings_json(report.settings)}
        }).dump();
    }
    return make_error_content(fmt::format("No character with node id {}", node_id));
}

auto Mcp_server::action_game_play(const json& args) -> std::string
{
    std::string error;
    const std::shared_ptr<Scene_root> scene_root = find_game_scene(m_context, args, error);
    if (!scene_root) {
        return make_error_content(error);
    }
    Play_options options{};
    if (args.contains("player_node_id")) {
        if (!args.at("player_node_id").is_number_integer()) {
            return make_error_content("'player_node_id' must be an integer");
        }
        const std::size_t player_node_id = to_integer<std::size_t>(args.at("player_node_id"), "player_node_id");
        options.player = scene_root->get_scene_characters().find_character_node(player_node_id);
        if (options.player == nullptr) {
            return make_error_content(fmt::format("game_play: node {} is not a character of '{}'", player_node_id, scene_root->get_name()));
        }
    }
    if (args.contains("round")) {
        if (!args.at("round").is_boolean()) {
            return make_error_content("'round' must be true or false");
        }
        options.round = args.at("round").get<bool>() ? Round_rules::on : Round_rules::off;
    }
    if (args.contains("player_driver") && !args.at("player_driver").is_string()) {
        return make_error_content("'player_driver' must be 'input' or 'bot'");
    }
    const std::string player_driver = args.value("player_driver", "input");
    if (player_driver == "input") {
        options.player_driver = Player_driver_kind::input;
    } else if (player_driver == "bot") {
        options.player_driver = Player_driver_kind::bot;
    } else {
        return make_error_content("'player_driver' must be 'input' or 'bot'; got '" + player_driver + "'");
    }
    const Scene_play_result result = m_context.game_play->play(*scene_root, options);
    if (!result.started) {
        return make_error_content(describe_play_refusal("game_play", *scene_root, result.refusal));
    }
    return make_json_content(make_game_state_json(m_context, *scene_root)).dump();
}

auto Mcp_server::action_game_stop(const json& args) -> std::string
{
    std::string error;
    const std::shared_ptr<Scene_root> scene_root = find_game_scene(m_context, args, error);
    if (!scene_root) {
        return make_error_content(error);
    }
    const Scene_stop_result result = m_context.game_play->stop(*scene_root, Play_end::revert);
    if (!result.refusal.empty()) {
        return make_error_content("game_stop: " + result.refusal);
    }
    json reply = make_game_state_json(m_context, *scene_root);
    reply["stopped"] = result.stopped;
    return make_json_content(reply).dump();
}

auto Mcp_server::query_game_state(const json& args) -> std::string
{
    std::string error;
    const std::shared_ptr<Scene_root> scene_root = find_game_scene(m_context, args, error);
    if (!scene_root) {
        return make_error_content(error);
    }
    return make_json_content(make_game_state_json(m_context, *scene_root)).dump();
}

auto Mcp_server::action_physics_play(const json& args) -> std::string
{
    std::string error;
    const std::shared_ptr<Scene_root> scene_root = find_game_scene(m_context, args, error);
    if (!scene_root) {
        return make_error_content(error);
    }
    const Scene_play_result result = play_scene(m_context, *scene_root, Play_options{});
    if (!result.started) {
        return make_error_content(describe_play_refusal("physics_play", *scene_root, result.refusal));
    }
    return make_json_content(make_physics_play_state_json(m_context, *scene_root)).dump();
}

auto Mcp_server::action_physics_stop(const json& args) -> std::string
{
    std::string error;
    const std::shared_ptr<Scene_root> scene_root = find_game_scene(m_context, args, error);
    if (!scene_root) {
        return make_error_content(error);
    }
    const json result_arg = args.value("result", json{});
    Play_end end{Play_end::revert};
    if (result_arg == "keep") {
        end = Play_end::keep;
    } else if (result_arg != "revert") {
        return make_error_content("physics_stop: 'result' must be 'keep' or 'revert'; got " + result_arg.dump());
    }
    if (!scene_root->get_scene_play().is_playing()) {
        return make_error_content(fmt::format("physics_stop: '{}' is not playing", scene_root->get_name()));
    }
    const Scene_stop_result result = m_context.game_play->stop(*scene_root, end);
    if (!result.refusal.empty()) {
        return make_error_content("physics_stop: " + result.refusal);
    }
    json reply = make_physics_play_state_json(m_context, *scene_root);
    reply["result"]             = c_str(end);
    reply["changed_node_count"] = result.changed_node_count;
    return make_json_content(reply).dump();
}

auto Mcp_server::action_resolve_physics_conflict(const json& args) -> std::string
{
    std::string error;
    const std::shared_ptr<Scene_root> scene_root = find_game_scene(m_context, args, error);
    if (!scene_root) {
        return make_error_content(error);
    }
    const json    remove_arg = args.value("remove", json{});
    const bool    channels   = (remove_arg == "channels");
    if (!channels && (remove_arg != "physics")) {
        return make_error_content("resolve_physics_conflict: 'remove' must be 'physics' or 'channels'; got " + remove_arg.dump());
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*scene_root, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("resolve_physics_conflict: Node not found (give node_id or node_name)");
    }
    Scene_exclusivity& exclusivity = scene_root->get_scene_exclusivity();
    exclusivity.update(m_context);
    const std::vector<Node_conflict>&          conflicts = exclusivity.get_conflicts();
    const std::vector<Node_conflict>::const_iterator i = std::find_if(
        conflicts.begin(), conflicts.end(),
        [&node](const Node_conflict& conflict) { return conflict.bound_node.lock() == node; }
    );
    if (i == conflicts.end()) {
        return make_error_content(fmt::format("resolve_physics_conflict: '{}' is in no conflict", node->get_name()));
    }
    const Conflict_resolution resolution = channels ? Conflict_resolution::remove_channels : Conflict_resolution::remove_physics;
    const std::string         refusal    = get_resolution_refusal(*i, resolution);
    if (!refusal.empty()) {
        return make_error_content("resolve_physics_conflict: " + refusal);
    }
    const std::shared_ptr<Operation> operation = make_resolution_operation(*i, resolution);
    if (!operation) {
        return make_error_content("resolve_physics_conflict: nothing to remove");
    }
    const Operation_outcome outcome = m_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        return make_error_content("resolve_physics_conflict: " + operation->get_error());
    }
    return make_json_content(json{
        {"scene_name", scene_root->get_name()},
        {"node_id",    node->get_id()},
        {"removed",    remove_arg},
        {"queued",     outcome == Operation_outcome::deferred},
        {"conflicts",  make_conflicts_json(m_context, *scene_root)}
    }).dump();
}

auto Mcp_server::query_physics_play_state(const json& args) -> std::string
{
    std::string error;
    const std::shared_ptr<Scene_root> scene_root = find_game_scene(m_context, args, error);
    if (!scene_root) {
        return make_error_content(error);
    }
    return make_json_content(make_physics_play_state_json(m_context, *scene_root)).dump();
}

} // namespace editor
