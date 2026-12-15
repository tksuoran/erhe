// Mcp_server animation tools (issue #243): query scene animations, drive the
// Animation window / Animation_player, and edit keyframes (undoable).
// Split out of mcp_server.cpp; shares helpers via mcp_server_shared.hpp.

#include "mcp/mcp_server.hpp"
#include "prefabs/instance_structure.hpp"
#include "level/kit_layout.hpp"
#include "mcp/mcp_server_shared.hpp"

#include "erhe_scene/animation_edit.hpp"
#include "animation/animation_keying.hpp"
#include "animation/animation_player.hpp"
#include "animation/animation_window.hpp"
#include "app_context.hpp"
#include "app_scenes.hpp"
#include "assets/asset_manager.hpp"
#include "content_library/content_library.hpp"
#include "operations/animation_edit_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"
#include "tools/selection_tool.hpp"

#include "erhe_item/item.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <vector>

namespace editor {

using namespace mcp_server_detail;

namespace {

[[nodiscard]] auto find_animation_in_scenes(
    App_scenes*        app_scenes,
    const std::string& name,
    const std::string& scene_name
) -> std::shared_ptr<erhe::scene::Animation>
{
    if (app_scenes == nullptr) {
        return {};
    }
    for (const std::shared_ptr<Scene_root>& scene_root : app_scenes->get_scene_roots()) {
        if (!scene_name.empty() && (scene_root->get_name() != scene_name)) {
            continue;
        }
        const std::shared_ptr<Content_library>& library = scene_root->get_content_library();
        if (!library) {
            continue;
        }
        std::shared_ptr<erhe::scene::Animation> found = find_library_item<erhe::scene::Animation>(library, name);
        if (found) {
            return found;
        }
    }
    return {};
}

[[nodiscard]] auto autokey_mode_lc(const Autokey_mode mode) -> const char*
{
    switch (mode) {
        case Autokey_mode::off:            return "off";
        case Autokey_mode::modified_paths: return "modified";
        case Autokey_mode::all_paths:      return "all";
        default:                           return "?";
    }
}

[[nodiscard]] auto playback_state_json(const Animation_player& player) -> json
{
    const std::shared_ptr<erhe::scene::Animation>& animation = player.get_animation();
    return json{
        {"animation",  animation ? animation->get_name() : ""},
        {"playing",    player.is_playing()},
        {"looping",    player.is_looping()},
        {"speed",      player.get_speed()},
        {"time",       player.get_time()},
        {"start_time", player.get_start_time()},
        {"end_time",   player.get_end_time()},
        {"autokey",    autokey_mode_lc(player.get_autokey_mode())}
    };
}

// Collects the target nodes for the keying tools: named nodes when 'nodes'
// is given (in 'scene_name' when given; a name found in several scenes is
// an error), the current selection otherwise.
[[nodiscard]] auto collect_keying_nodes(
    App_context&       context,
    const json&        args,
    std::string&       out_error
) -> std::vector<std::shared_ptr<erhe::scene::Node>>
{
    std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
    if (args.contains("nodes") && args["nodes"].is_array()) {
        const std::string scene_name = args.value("scene_name", "");
        std::vector<std::shared_ptr<Scene_root>> scene_roots;
        if (context.app_scenes != nullptr) {
            for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
                if (scene_name.empty() || (scene_root->get_name() == scene_name)) {
                    scene_roots.push_back(scene_root);
                }
            }
        }
        if (!scene_name.empty() && scene_roots.empty()) {
            out_error = "Scene not found: " + scene_name;
            return {};
        }
        for (const auto& element : args["nodes"]) {
            if (!element.is_string()) {
                continue;
            }
            const std::string node_name = element.get<std::string>();
            std::shared_ptr<erhe::scene::Node> found;
            std::string found_in;
            for (const std::shared_ptr<Scene_root>& scene_root : scene_roots) {
                std::shared_ptr<erhe::scene::Node> in_scene;
                scene_root->get_scene().for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
                    if (node && (node->get_name() == node_name)) {
                        in_scene = node;
                        return false;
                    }
                    return true;
                });
                if (!in_scene) {
                    continue;
                }
                if (found) {
                    out_error = fmt::format(
                        "Node name '{}' is in scenes '{}' and '{}'; pass scene_name",
                        node_name, found_in, scene_root->get_name()
                    );
                    return {};
                }
                found    = in_scene;
                found_in = scene_root->get_name();
            }
            if (!found) {
                out_error = "Node not found: " + node_name;
                return {};
            }
            nodes.push_back(std::move(found));
        }
    } else if (context.selection != nullptr) {
        for (const std::shared_ptr<erhe::Item_base>& item : context.selection->get_selected_items()) {
            std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
            if (node) {
                nodes.push_back(std::move(node));
            }
        }
    }
    if (nodes.empty()) {
        out_error = "No target nodes: pass 'nodes' or select nodes first";
    }
    return nodes;
}

} // anonymous namespace

auto Mcp_server::query_scene_animations(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    json animations = json::array();
    const auto append_from = [&animations](Scene_root& scene_root) {
        const std::shared_ptr<Content_library>& library = scene_root.get_content_library();
        if (!library) {
            return;
        }
        for (const std::shared_ptr<erhe::scene::Animation>& animation : library->get_all<erhe::scene::Animation>()) {
            json channels = json::array();
            for (std::size_t channel_index = 0; channel_index < animation->channels.size(); ++channel_index) {
                const erhe::scene::Animation_channel& channel = animation->channels[channel_index];
                const erhe::scene::Animation_sampler& sampler = animation->samplers.at(channel.sampler_index);
                channels.push_back({
                    {"index",         channel_index},
                    {"target",        channel.target ? channel.target->get_name() : ""},
                    {"path",          erhe::scene::c_str(erhe::scene::get_animation_path(channel))},
                    {"property",      (channel.property != nullptr) ? erhe::property::Property_registry::get().qualified_name(*channel.property) : std::string{}},
                    {"components",    erhe::scene::get_component_count(channel)},
                    {"interpolation", erhe::scene::c_str(sampler.interpolation_mode)},
                    {"sampler_index", channel.sampler_index},
                    {"keyframes",     sampler.timestamps.size()},
                    {"animated",      is_channel_animated(*animation.get(), channel_index)},
                    {"refusal",       (channel.target && (channel.property != nullptr)) ? std::string{erhe::scene::get_animation_refusal(*channel.target, *channel.property)} : std::string{}}
                });
            }
            animations.push_back({
                {"name",       animation->get_name()},
                {"id",         animation->get_id()},
                {"scene",      scene_root.get_name()},
                {"start_time", animation->channels.empty() ? 0.0f : animation->get_first_time()},
                {"end_time",   animation->channels.empty() ? 0.0f : animation->get_last_time()},
                {"channels",   channels}
            });
        }
    };
    if (!scene_name.empty()) {
        Scene_root* sr = find_scene(scene_name);
        if (sr == nullptr) {
            return make_error_content("Scene not found: " + scene_name);
        }
        append_from(*sr);
    } else if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& sr : m_context.app_scenes->get_scene_roots()) {
            append_from(*sr);
        }
    }
    json result;
    result["animations"] = animations;
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_animation_target(const json& args) -> std::string
{
    Animation_window* window = m_context.animation_window;
    if (window == nullptr) {
        return make_error_content("Animation window not available");
    }
    const std::string name = args.value("animation", "");
    if (name.empty()) {
        window->set_animation(std::shared_ptr<erhe::scene::Animation>{});
        return make_json_content({{"target_cleared", true}}).dump();
    }
    const std::string scene_name = args.value("scene_name", "");
    const std::shared_ptr<erhe::scene::Animation> found = find_animation_in_scenes(m_context.app_scenes, name, scene_name);
    if (!found) {
        return make_error_content("Animation not found: " + name);
    }
    window->set_animation(found);
    window->show_window();

    if (args.contains("visible_channels") && args["visible_channels"].is_array()) {
        for (std::size_t channel_index = 0; channel_index < found->channels.size(); ++channel_index) {
            window->set_channel_visibility(channel_index, 0u);
        }
        for (const auto& element : args["visible_channels"]) {
            if (element.is_number_integer()) {
                window->set_channel_visibility(static_cast<std::size_t>(element.get<int>()), 0xffffffffu);
            }
        }
        window->frame_all();
    }

    return make_json_content({
        {"target",     name},
        {"id",         found->get_id()},
        {"channels",   found->channels.size()},
        {"start_time", found->channels.empty() ? 0.0f : found->get_first_time()},
        {"end_time",   found->channels.empty() ? 0.0f : found->get_last_time()}
    }).dump();
}

auto Mcp_server::action_animation_playback(const json& args) -> std::string
{
    Animation_player* player = m_context.animation_player;
    if (player == nullptr) {
        return make_error_content("Animation player not available");
    }

    // Optional retarget by name so playback can be driven without the window.
    const std::string name = args.value("animation", "");
    if (!name.empty()) {
        const std::shared_ptr<erhe::scene::Animation> found = find_animation_in_scenes(m_context.app_scenes, name, args.value("scene_name", ""));
        if (!found) {
            return make_error_content("Animation not found: " + name);
        }
        if (m_context.animation_window != nullptr) {
            m_context.animation_window->set_animation(found); // keeps window and player in sync
        } else {
            player->set_animation(found);
        }
    }

    if (!player->get_animation()) {
        return make_error_content("No animation targeted; pass 'animation' or call set_animation_target first");
    }

    if (args.contains("autokey") && args["autokey"].is_string()) {
        const std::string autokey = args["autokey"].get<std::string>();
        if (autokey == "off") {
            player->set_autokey_mode(Autokey_mode::off);
        } else if (autokey == "modified") {
            player->set_autokey_mode(Autokey_mode::modified_paths);
        } else if (autokey == "all") {
            player->set_autokey_mode(Autokey_mode::all_paths);
        } else {
            return make_error_content("Unknown autokey mode: " + autokey + " (use off, modified or all)");
        }
    }
    if (args.contains("speed") && args["speed"].is_number()) {
        player->set_speed(args["speed"].get<float>());
    }
    if (args.contains("looping") && args["looping"].is_boolean()) {
        player->set_looping(args["looping"].get<bool>());
    }
    if (args.contains("time") && args["time"].is_number()) {
        player->seek(args["time"].get<float>());
    }
    const std::string action = args.value("action", "");
    if (action == "play") {
        player->play();
    } else if (action == "pause") {
        player->pause();
    } else if (action == "stop") {
        player->stop();
    } else if (!action.empty()) {
        return make_error_content("Unknown action: " + action + " (use play, pause or stop)");
    }

    // Apply pending seek immediately so the pose is visible to a
    // capture_screenshot on the next frame.
    player->update(0.0f);

    return make_json_content(playback_state_json(*player)).dump();
}

auto Mcp_server::action_animation_create_key(const json& args) -> std::string
{
    Animation_window* window = m_context.animation_window;
    Animation_player* player = m_context.animation_player;
    if ((window == nullptr) || (player == nullptr) || (m_context.operation_stack == nullptr)) {
        return make_error_content("Animation window / player not available");
    }

    std::string error;
    const std::vector<std::shared_ptr<erhe::scene::Node>> nodes = collect_keying_nodes(m_context, args, error);
    if (nodes.empty()) {
        return make_error_content(error);
    }
    if (const std::optional<std::string> refusal = read_only_part_refusal_of_any(std::span<const std::shared_ptr<erhe::scene::Node>>{nodes}); refusal.has_value()) {
        return make_error_content("animation keying: " + refusal.value() + "; nothing was changed");
    }

    // No animation targeted: create one in the keyed scene's content library
    // and target it -- the same Unity-record-button behavior as the Animation
    // window's "+ Key" button (Animation_window::create_key_for_selection).
    erhe::scene::Scene* scene      = nodes.front()->get_scene();
    Scene_root*         scene_root = (scene != nullptr) ? static_cast<Scene_root*>(scene->get_item_host()) : nullptr;
    const std::shared_ptr<Content_library> library = (scene_root != nullptr) ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
    for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
        if (node->get_scene() != scene) {
            return make_error_content("Keyed nodes are in different scenes; key one scene at a time");
        }
    }
    std::shared_ptr<erhe::scene::Animation> animation = window->get_animation();
    // The saved animation is the keyed scene's: a target from another scene would save without these nodes.
    bool animation_in_scene = true;
    if (animation && library) {
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
        animation_in_scene = library->has_item(*animation);
    }
    if (!animation_in_scene) {
        return make_error_content(fmt::format(
            "The targeted animation '{}' is not in scene '{}'; target one of its animations with set_animation_target first",
            animation->get_name(), scene_root->get_name()
        ));
    }

    bool key_translation = true;
    bool key_rotation    = true;
    bool key_scale       = true;
    if (args.contains("paths") && args["paths"].is_array()) {
        key_translation = false;
        key_rotation    = false;
        key_scale       = false;
        for (const auto& element : args["paths"]) {
            if (!element.is_string()) {
                continue;
            }
            const std::string path = element.get<std::string>();
            if      (path == "translation") key_translation = true;
            else if (path == "rotation")    key_rotation    = true;
            else if (path == "scale")       key_scale       = true;
            else {
                return make_error_content("Unknown path: " + path + " (use translation, rotation or scale)");
            }
        }
    }

    std::vector<Keying_request> requests;
    requests.reserve(nodes.size());
    for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
        requests.push_back(
            Keying_request{
                .node            = node,
                .key_translation = key_translation,
                .key_rotation    = key_rotation,
                .key_scale       = key_scale
            }
        );
    }

    std::string refusal = get_keying_refusal(requests);
    if (!refusal.empty()) {
        return make_error_content("animation_create_key: " + refusal + "; nothing was changed");
    }

    if (!animation) {
        if (!library || (m_context.asset_manager == nullptr)) {
            return make_error_content("No animation targeted and the keyed scene cannot host a new one");
        }
        animation = m_context.asset_manager->create<erhe::scene::Animation>(*scene_root, "Animation");
        animation->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        m_context.operation_stack->execute_now(
            make_library_attach_operation(
                m_context,
                library,
                animation,
                Gltf_source_reference{
                    .item_name = animation->get_name(),
                    .item_type = "animation"
                }
            )
        );
        window->set_animation(animation);
    }

    const float time = args.contains("time") && args["time"].is_number()
        ? args["time"].get<float>()
        : player->get_time();

    const std::size_t channels_before = animation->channels.size();
    std::shared_ptr<Operation> operation = key_nodes(animation, requests, time, refusal);
    if (!operation) {
        return make_error_content("Nothing to key");
    }
    m_context.operation_stack->execute_now(std::move(operation));
    player->on_animation_edited(animation);

    return make_json_content({
        {"keyed_nodes",      nodes.size()},
        {"time",             time},
        {"channels_created", animation->channels.size() - channels_before},
        {"channels",         animation->channels.size()}
    }).dump();
}

auto Mcp_server::action_animation_delete_key(const json& args) -> std::string
{
    Animation_window* window = m_context.animation_window;
    Animation_player* player = m_context.animation_player;
    if ((window == nullptr) || (player == nullptr) || (m_context.operation_stack == nullptr)) {
        return make_error_content("Animation window / player not available");
    }
    const std::shared_ptr<erhe::scene::Animation> animation = window->get_animation();
    if (!animation) {
        return make_error_content("No animation targeted; call set_animation_target first");
    }

    std::string error;
    const std::vector<std::shared_ptr<erhe::scene::Node>> nodes = collect_keying_nodes(m_context, args, error);
    if (nodes.empty()) {
        return make_error_content(error);
    }
    if (const std::optional<std::string> refusal = read_only_part_refusal_of_any(std::span<const std::shared_ptr<erhe::scene::Node>>{nodes}); refusal.has_value()) {
        return make_error_content("animation keying: " + refusal.value() + "; nothing was changed");
    }

    const float time = args.contains("time") && args["time"].is_number()
        ? args["time"].get<float>()
        : player->get_time();

    std::shared_ptr<Operation> operation = delete_keys(animation, nodes, time);
    if (!operation) {
        return make_error_content("No keys at the given time for the given nodes");
    }
    m_context.operation_stack->execute_now(std::move(operation));
    player->on_animation_edited(animation);

    return make_json_content({{"deleted", true}, {"time", time}}).dump();
}

namespace {

// The animation an edit tool acts on: the named one, else the Animation
// window's target. Empty with the error text set when there is none.
auto resolve_edit_animation(App_context& context, const json& args, std::string& out_error) -> std::shared_ptr<erhe::scene::Animation>
{
    const std::string name = args.value("animation", "");
    std::shared_ptr<erhe::scene::Animation> animation;
    if (!name.empty()) {
        animation = find_animation_in_scenes(context.app_scenes, name, args.value("scene_name", ""));
        if (!animation) {
            out_error = "Animation not found: " + name;
            return {};
        }
    } else if (context.animation_window != nullptr) {
        animation = context.animation_window->get_animation();
    }
    if (!animation) {
        out_error = "No animation targeted; pass 'animation' or call set_animation_target first";
    }
    return animation;
}

} // anonymous namespace

auto Mcp_server::action_animation_set_interpolation(const json& args) -> std::string
{
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }
    std::string error;
    const std::shared_ptr<erhe::scene::Animation> animation = resolve_edit_animation(m_context, args, error);
    if (!animation) {
        return make_error_content(error);
    }
    if (!args.contains("channel_index") || !args["channel_index"].is_number_integer()) {
        return make_error_content("Missing required 'channel_index'");
    }
    const std::size_t channel_index = static_cast<std::size_t>(args["channel_index"].get<int>());
    if (channel_index >= animation->channels.size()) {
        return make_error_content("channel_index out of range");
    }
    const std::string mode_name = args.value("mode", "");
    erhe::scene::Animation_interpolation_mode mode{};
    if (mode_name == "step") {
        mode = erhe::scene::Animation_interpolation_mode::STEP;
    } else if (mode_name == "linear") {
        mode = erhe::scene::Animation_interpolation_mode::LINEAR;
    } else if (mode_name == "cubicspline") {
        mode = erhe::scene::Animation_interpolation_mode::CUBICSPLINE;
    } else {
        return make_error_content("Unknown mode: '" + mode_name + "' (use step, linear or cubicspline)");
    }
    const std::size_t sampler_index = animation->channels.at(channel_index).sampler_index;
    std::vector<erhe::scene::Animation_sampler_state> before;
    before.push_back(capture_sampler_state(*animation.get(), sampler_index));
    const bool changed = set_sampler_interpolation_mode(*animation.get(), sampler_index, mode);
    if (changed) {
        std::vector<erhe::scene::Animation_sampler_state> after;
        after.push_back(capture_sampler_state(*animation.get(), sampler_index));
        m_context.operation_stack->execute_now(
            std::make_shared<Animation_edit_operation>(
                "MCP set interpolation " + mode_name,
                animation,
                std::move(before),
                std::move(after)
            )
        );
    }
    json result;
    result["channel_index"] = channel_index;
    result["sampler_index"] = sampler_index;
    result["interpolation"] = erhe::scene::c_str(animation->samplers.at(sampler_index).interpolation_mode);
    result["changed"]       = changed;
    return make_json_content(result).dump();
}

auto Mcp_server::action_animation_set_tangents(const json& args) -> std::string
{
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }
    std::string error;
    const std::shared_ptr<erhe::scene::Animation> animation = resolve_edit_animation(m_context, args, error);
    if (!animation) {
        return make_error_content(error);
    }
    if (!args.contains("channel_index") || !args["channel_index"].is_number_integer()) {
        return make_error_content("Missing required 'channel_index'");
    }
    const std::size_t channel_index = static_cast<std::size_t>(args["channel_index"].get<int>());
    if (channel_index >= animation->channels.size()) {
        return make_error_content("channel_index out of range");
    }
    const erhe::scene::Animation_channel& channel       = animation->channels.at(channel_index);
    const std::size_t                     sampler_index = channel.sampler_index;
    if (animation->samplers.at(sampler_index).interpolation_mode != erhe::scene::Animation_interpolation_mode::CUBICSPLINE) {
        return make_error_content("The channel's sampler is not cubicspline (animation_set_interpolation first)");
    }
    const std::size_t key_count = animation->samplers.at(sampler_index).timestamps.size();
    std::vector<erhe::scene::Animation_sampler_state> before;
    before.push_back(capture_sampler_state(*animation.get(), sampler_index));
    json result;
    if (args.value("smooth", false)) {
        recompute_sampler_tangents(*animation.get(), sampler_index);
        result["smooth"] = true;
    } else {
        if (!args.contains("key_index") || !args["key_index"].is_number_integer()) {
            return make_error_content("Missing required 'key_index' (or pass smooth: true)");
        }
        if (!args.contains("component") || !args["component"].is_number_integer()) {
            return make_error_content("Missing required 'component'");
        }
        const std::size_t key_index = static_cast<std::size_t>(args["key_index"].get<int>());
        const std::size_t component = static_cast<std::size_t>(args["component"].get<int>());
        if (key_index >= key_count) {
            return make_error_content("key_index out of range");
        }
        if (component >= erhe::scene::get_component_count(channel)) {
            return make_error_content("component out of range for channel path");
        }
        if (args.contains("in_tangent") && args["in_tangent"].is_number()) {
            set_keyframe_tangent(*animation.get(), channel_index, key_index, component, erhe::scene::Tangent_side::in, args["in_tangent"].get<float>());
        }
        if (args.contains("out_tangent") && args["out_tangent"].is_number()) {
            set_keyframe_tangent(*animation.get(), channel_index, key_index, component, erhe::scene::Tangent_side::out, args["out_tangent"].get<float>());
        }
        result["key_index"]   = key_index;
        result["component"]   = component;
        result["in_tangent"]  = get_keyframe_tangent(*animation.get(), channel_index, key_index, component, erhe::scene::Tangent_side::in);
        result["out_tangent"] = get_keyframe_tangent(*animation.get(), channel_index, key_index, component, erhe::scene::Tangent_side::out);
    }
    std::vector<erhe::scene::Animation_sampler_state> after;
    after.push_back(capture_sampler_state(*animation.get(), sampler_index));
    // A read (no tangent given) changes nothing and records no undo entry.
    const bool changed = after.front().data != before.front().data;
    if (changed) {
        m_context.operation_stack->execute_now(
            std::make_shared<Animation_edit_operation>(
                "MCP set tangents",
                animation,
                std::move(before),
                std::move(after)
            )
        );
    }
    result["changed"]       = changed;
    result["channel_index"] = channel_index;
    return make_json_content(result).dump();
}

auto Mcp_server::action_animation_edit_keyframe(const json& args) -> std::string
{
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }
    const std::string name = args.value("animation", "");
    std::shared_ptr<erhe::scene::Animation> animation;
    if (!name.empty()) {
        animation = find_animation_in_scenes(m_context.app_scenes, name, args.value("scene_name", ""));
        if (!animation) {
            return make_error_content("Animation not found: " + name);
        }
    } else if (m_context.animation_window != nullptr) {
        animation = m_context.animation_window->get_animation();
    }
    if (!animation) {
        return make_error_content("No animation targeted; pass 'animation' or call set_animation_target first");
    }

    const std::string edit = args.value("edit", "");
    if (!args.contains("channel_index") || !args["channel_index"].is_number_integer()) {
        return make_error_content("Missing required 'channel_index'");
    }
    const std::size_t channel_index = static_cast<std::size_t>(args["channel_index"].get<int>());
    if (channel_index >= animation->channels.size()) {
        return make_error_content("channel_index out of range");
    }
    const erhe::scene::Animation_channel& channel       = animation->channels.at(channel_index);
    const std::size_t                     sampler_index = channel.sampler_index;
    erhe::scene::Animation_sampler&       sampler       = animation->samplers.at(sampler_index);
    const std::size_t                     key_count     = sampler.timestamps.size();

    std::vector<erhe::scene::Animation_sampler_state> before;
    before.push_back(capture_sampler_state(*animation.get(), sampler_index));

    json result;
    if (edit == "move") {
        if (!args.contains("key_index") || !args["key_index"].is_number_integer()) {
            return make_error_content("move requires 'key_index'");
        }
        const std::size_t key_index = static_cast<std::size_t>(args["key_index"].get<int>());
        if (key_index >= key_count) {
            return make_error_content("key_index out of range");
        }
        if (args.contains("time") && args["time"].is_number()) {
            const float applied_time = set_keyframe_time(*animation.get(), sampler_index, key_index, args["time"].get<float>());
            result["applied_time"] = applied_time;
        }
        if (args.contains("value") && args["value"].is_number()) {
            if (!args.contains("component") || !args["component"].is_number_integer()) {
                return make_error_content("move with 'value' requires 'component'");
            }
            const std::size_t component = static_cast<std::size_t>(args["component"].get<int>());
            if (component >= erhe::scene::get_component_count(channel)) {
                return make_error_content("component out of range for channel path");
            }
            set_keyframe_value(*animation.get(), channel_index, key_index, component, args["value"].get<float>());
            result["applied_value"] = args["value"].get<float>();
        }
        result["key_index"] = key_index;
    } else if (edit == "insert") {
        if (!args.contains("time") || !args["time"].is_number()) {
            return make_error_content("insert requires 'time'");
        }
        const std::size_t key_index = insert_keyframe(*animation.get(), sampler_index, args["time"].get<float>());
        result["key_index"] = key_index;
    } else if (edit == "delete") {
        if (!args.contains("key_index") || !args["key_index"].is_number_integer()) {
            return make_error_content("delete requires 'key_index'");
        }
        const std::size_t key_index = static_cast<std::size_t>(args["key_index"].get<int>());
        if (key_index >= key_count) {
            return make_error_content("key_index out of range");
        }
        if (!delete_keyframe(*animation.get(), sampler_index, key_index)) {
            return make_error_content("Cannot delete the last remaining keyframe of a sampler");
        }
    } else {
        return make_error_content("Unknown edit: '" + edit + "' (use move, insert or delete)");
    }

    std::vector<erhe::scene::Animation_sampler_state> after;
    after.push_back(capture_sampler_state(*animation.get(), sampler_index));
    m_context.operation_stack->execute_now(
        std::make_shared<Animation_edit_operation>(
            "MCP " + edit + " keyframe",
            animation,
            std::move(before),
            std::move(after)
        )
    );

    result["edit"]      = edit;
    result["keyframes"] = sampler.timestamps.size();
    return make_json_content(result).dump();
}

}
