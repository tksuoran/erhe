// Mcp_server animation tools (issue #243): query scene animations, drive the
// Animation window / the scenes' playback, and edit keyframes (undoable).
// Split out of mcp_server.cpp; shares helpers via mcp_server_shared.hpp.

#include "mcp/mcp_server.hpp"
#include "mcp/mcp_server_shared.hpp"

#include "erhe_scene/animation_edit.hpp"
#include "animation/animation_keying.hpp"
#include "animation/animation_window.hpp"
#include "animation/scene_animation.hpp"
#include "app_context.hpp"
#include "app_scenes.hpp"
#include "content_library/content_library.hpp"
#include "operations/animation_edit_operation.hpp"
#include "operations/operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/item_lookup.hpp"
#include "scene/scene_root.hpp"
#include "tools/selection_tool.hpp"

#include "erhe_item/item.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <optional>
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

[[nodiscard]] auto playback_state_json(const std::string& scene_name, const Scene_animation& playback, const Autokey_mode autokey_mode) -> json
{
    const std::shared_ptr<erhe::scene::Animation> animation   = playback.get_edit_animation();
    const bool                                    in_sequence = (playback.get_source() == Playback_source::sequence);
    const std::optional<std::size_t>              edit_clip   = in_sequence ? playback.get_edit_clip() : std::optional<std::size_t>{};
    const std::optional<float>                    edit_time   = animation ? playback.get_edit_time(playback.get_time()) : std::optional<float>{};
    return json{
        {"scene",      scene_name},
        {"source",     in_sequence ? "sequence" : "animation"},
        {"sequence",   in_sequence ? json(playback.get_sequence()->get_name()) : json(nullptr)},
        {"edit_clip",  edit_clip.has_value() ? json(edit_clip.value()) : json(nullptr)},
        {"edit_time",  edit_time.has_value() ? json(edit_time.value()) : json(nullptr)},
        {"state",      c_str(playback.get_state())},
        {"animation",  animation ? animation->get_name() : ""},
        {"playing",    playback.is_playing()},
        {"looping",    playback.get_loop() == Playback_loop::repeat},
        {"speed",      playback.get_speed()},
        {"time",       playback.get_time()},
        {"start_time", playback.get_start_time()},
        {"end_time",   playback.get_end_time()},
        {"autokey",    autokey_mode_lc(autokey_mode)}
    };
}

// The item an entry of the keying tools' 'items' names: a session id, else a name or a path, which is in 'scene_name'
// when given and in one open scene alone otherwise.
[[nodiscard]] auto find_keying_item(
    App_context&       context,
    const json&        element,
    const std::string& scene_name,
    std::string&       out_error
) -> std::shared_ptr<erhe::Item_base>
{
    if (!element.is_string() && !element.is_number_unsigned()) {
        out_error = "'items' entries are item names, paths or ids; got " + element.dump();
        return {};
    }
    std::shared_ptr<erhe::Item_base> found;
    std::string                      found_in;
    bool                             any_scene{false};
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        if (!scene_name.empty() && (scene_root->get_name() != scene_name)) {
            continue;
        }
        any_scene = true;
        std::shared_ptr<erhe::Item_base> in_scene = element.is_string()
            ? find_item_in_scene_by_reference(*scene_root, element.get<std::string>())
            : find_item_in_scene_by_id(*scene_root, element.get<std::size_t>());
        if (!in_scene || (in_scene == found)) {
            continue;
        }
        if (found) {
            out_error = fmt::format(
                "Item name {} is in scenes '{}' and '{}'; pass scene_name",
                element.dump(), found_in, scene_root->get_name()
            );
            return {};
        }
        found    = std::move(in_scene);
        found_in = scene_root->get_name();
    }
    if (!found) {
        out_error = any_scene ? ("Item not found: " + element.dump()) : ("Scene not found: " + scene_name);
    }
    return found;
}

// What a keying tool without 'properties' means.
enum class Default_properties : unsigned int {
    transform = 0, // translation, rotation and scale of each item, which has to be a node
    every_channel  // no list: the caller takes each channel of the item
};

// The requests of the keying tools: 'items', else the selection, each with 'properties'. Empty with the error text set
// when an argument names nothing.
[[nodiscard]] auto collect_keying_requests(
    App_context&             context,
    const json&              args,
    const Default_properties default_properties,
    std::string&             out_error
) -> std::vector<Keying_request>
{
    const std::optional<std::string> unknown = find_unknown_key(args, {"scene_name", "items", "properties", "time"});
    if (unknown.has_value()) {
        out_error = fmt::format("unknown argument '{}'", unknown.value());
        return {};
    }
    const bool has_properties = args.contains("properties");
    const bool takes_nodes    = !has_properties && (default_properties == Default_properties::transform);
    for (const char* const name : {"items", "properties"}) {
        if (args.contains(name) && (!args[name].is_array() || args[name].empty())) {
            out_error = fmt::format("'{}' must be an array with an entry", name);
            return {};
        }
    }

    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (args.contains("items")) {
        const std::string scene_name = args.value("scene_name", "");
        for (const json& element : args["items"]) {
            std::shared_ptr<erhe::Item_base> item = find_keying_item(context, element, scene_name, out_error);
            if (!item) {
                return {};
            }
            items.push_back(std::move(item));
        }
    } else if (context.selection != nullptr) {
        for (const std::shared_ptr<erhe::Item_base>& item : context.selection->get_selected_items()) {
            if (item && (!takes_nodes || erhe::is<erhe::scene::Node>(item))) {
                items.push_back(item);
            }
        }
    }
    if (items.empty()) {
        out_error = "No target items: pass 'items' or select items first";
        return {};
    }

    std::vector<Keying_request> requests;
    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        Keying_request& request = requests.emplace_back();
        request.item = item;
        if (takes_nodes) {
            if (!erhe::is<erhe::scene::Node>(item)) {
                out_error = fmt::format("'{}' ({}) has no transform; pass 'properties'", item->get_name(), item->get_type_name());
                return {};
            }
            request.properties = {
                erhe::scene::Xformable::translation_property.get_ptr(),
                erhe::scene::Xformable::rotation_property.get_ptr(),
                erhe::scene::Xformable::scale_property.get_ptr()
            };
        }
        if (!has_properties) {
            continue;
        }
        for (const json& element : args["properties"]) {
            const erhe::property::Dependency_property* const property = element.is_string()
                ? erhe::property::Property_registry::get().find_for_object(*item, element.get<std::string>())
                : nullptr;
            if (property == nullptr) {
                out_error = fmt::format("'{}' ({}) has no property {}", item->get_name(), item->get_type_name(), element.dump());
                return {};
            }
            request.properties.push_back(property);
        }
    }
    return requests;
}

// The time argument; empty for the playhead, and with the error text set when it is no time.
[[nodiscard]] auto get_key_time(const json& args, std::string& out_error) -> std::optional<float>
{
    if (!args.contains("time")) {
        return {};
    }
    if (!args["time"].is_number()) {
        out_error = "'time' must be a number of seconds; got " + args["time"].dump();
        return {};
    }
    return args["time"].get<float>();
}

// What the keying tools acted on, for the reply.
[[nodiscard]] auto keying_requests_json(const std::vector<Keying_request>& requests) -> json
{
    json result = json::array();
    for (const Keying_request& request : requests) {
        json properties = json::array();
        for (const erhe::property::Dependency_property* const property : request.properties) {
            properties.push_back(erhe::property::Property_registry::get().qualified_name(*request.item, *property));
        }
        result.push_back({{"name", request.item->get_name()}, {"id", request.item->get_id()}, {"properties", properties}});
    }
    return result;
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
                json component_names = json::array();
                for (const char* const component_name : get_channel_component_names(channel)) {
                    component_names.push_back(component_name);
                }
                json interpolation_modes = json::array();
                for (const erhe::scene::Animation_interpolation_mode mode : get_channel_interpolation_modes(channel)) {
                    interpolation_modes.push_back(erhe::scene::c_str(mode));
                }
                channels.push_back({
                    {"label",         make_channel_label(channel)},
                    {"component_names",     component_names},
                    {"interpolation_modes", interpolation_modes},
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
    Animation_window* const window = m_context.animation_window;
    if (window == nullptr) {
        return make_error_content("Animation window not available");
    }

    // 'source' is "sequence" or the name of an animation; 'animation' names one whatever it is called.
    const std::string source      = args.value("source", "");
    const bool        to_sequence = (source == "sequence");
    const std::string name        = args.contains("animation") ? args.value("animation", "") : (to_sequence ? std::string{} : source);
    const std::string scene_name  = args.value("scene_name", "");
    if (!source.empty() && args.contains("animation")) {
        return make_error_content("animation_playback: pass 'source' or 'animation', not both");
    }
    Scene_root*       scene_root  = nullptr;
    if (!name.empty()) {
        const std::shared_ptr<erhe::scene::Animation> found = find_animation_in_scenes(m_context.app_scenes, name, scene_name);
        if (!found) {
            return make_error_content("Animation not found: " + name);
        }
        Scene_animation* const named = source.empty() ? nullptr : find_scene_animation(m_context, *found);
        if (named != nullptr) {
            named->set_animation(found); // the window keeps the sequence as source for the animation of its edit clip
        }
        window->set_animation(found);
        scene_root = find_scene_root_for_item(m_context, *found);
    } else if (!scene_name.empty()) {
        scene_root = find_scene(scene_name);
        if (scene_root == nullptr) {
            return make_error_content("Scene not found: " + scene_name);
        }
    } else if (window->get_animation()) {
        scene_root = find_scene_root_for_item(m_context, *window->get_animation());
    }
    if (to_sequence) {
        if (scene_root == nullptr) {
            return make_error_content("No animation targeted; pass 'scene_name' to play the sequence of a scene");
        }
        if (!scene_root->get_scene_animation().set_source(Playback_source::sequence)) {
            return make_error_content("Scene '" + scene_root->get_name() + "' has no sequence to play; sequence_edit makes one");
        }
    }
    if ((scene_root == nullptr) || !scene_root->get_scene_animation().has_source()) {
        return make_error_content(
            scene_name.empty()
                ? std::string{"No animation targeted; pass 'animation' or call set_animation_target first"}
                : fmt::format("Scene '{}' has no animation to play; pass 'animation'", scene_name)
        );
    }
    Scene_animation& playback = scene_root->get_scene_animation();

    const bool in_sequence = (playback.get_source() == Playback_source::sequence);
    if (in_sequence && args.contains("looping")) {
        return make_error_content("animation_playback: a sequence has its own loop; set its 'loop' property with set_item_property");
    }
    if (args.contains("edit_clip")) {
        const json& edit_clip = args["edit_clip"];
        if (!edit_clip.is_null() && !edit_clip.is_number_unsigned()) {
            return make_error_content("animation_playback: 'edit_clip' is the index of a clip or null; got " + edit_clip.dump());
        }
        const std::string refusal = playback.set_edit_clip(edit_clip.is_null() ? std::optional<std::size_t>{} : std::optional<std::size_t>{edit_clip.get<std::size_t>()});
        if (!refusal.empty()) {
            return make_error_content("animation_playback: " + refusal);
        }
    }
    if (args.contains("autokey") && args["autokey"].is_string()) {
        const std::string autokey = args["autokey"].get<std::string>();
        if (autokey == "off") {
            window->set_autokey_mode(Autokey_mode::off);
        } else if (autokey == "modified") {
            window->set_autokey_mode(Autokey_mode::modified_paths);
        } else if (autokey == "all") {
            window->set_autokey_mode(Autokey_mode::all_paths);
        } else {
            return make_error_content("Unknown autokey mode: " + autokey + " (use off, modified or all)");
        }
    }
    if (args.contains("speed") && args["speed"].is_number()) {
        playback.set_speed(args["speed"].get<float>());
    }
    if (args.contains("looping") && args["looping"].is_boolean()) {
        playback.set_loop(args["looping"].get<bool>() ? Playback_loop::repeat : Playback_loop::once);
    }
    if (args.contains("time") && args["time"].is_number()) {
        playback.seek(args["time"].get<float>());
    }
    const std::string action = args.value("action", "");
    if (action == "play") {
        playback.play();
    } else if (action == "pause") {
        playback.pause();
    } else if (action == "stop") {
        playback.stop();
    } else if (!action.empty()) {
        return make_error_content("Unknown action: " + action + " (use play, pause or stop)");
    }

    // The pose shows now, for a capture_screenshot on the next frame.
    playback.update(0);

    return make_json_content(playback_state_json(scene_root->get_name(), playback, window->get_autokey_mode())).dump();
}

auto Mcp_server::action_animation_create_key(const json& args) -> std::string
{
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }

    std::string error;
    const std::vector<Keying_request> requests = collect_keying_requests(m_context, args, Default_properties::transform, error);
    const std::optional<float>        time     = requests.empty() ? std::optional<float>{} : get_key_time(args, error);
    if (!error.empty()) {
        return make_error_content("animation_create_key: " + error);
    }

    const Insert_keys_result result = insert_keys(m_context, requests, Insert_keys_parameters{.entry = Key_entry::immediate, .time = time});
    if (!result.refusal.empty()) {
        return make_error_content("animation_create_key: " + result.refusal + "; nothing was changed");
    }
    return make_json_content({
        {"animation",        result.animation->get_name()},
        {"items",            keying_requests_json(requests)},
        {"time",             result.time},
        {"key_time",         result.key_time},
        {"channels_created", result.channels_created},
        {"channels",         result.animation->channels.size()}
    }).dump();
}

auto Mcp_server::action_animation_delete_key(const json& args) -> std::string
{
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }

    std::string error;
    const std::vector<Keying_request> requests = collect_keying_requests(m_context, args, Default_properties::every_channel, error);
    const std::optional<float>        time     = requests.empty() ? std::optional<float>{} : get_key_time(args, error);
    if (!error.empty()) {
        return make_error_content("animation_delete_key: " + error);
    }
    const Scene_animation* const playback = find_scene_animation(m_context, *requests.front().item);
    if ((playback == nullptr) || !playback->get_edit_animation()) {
        return make_error_content("No animation targeted in the scene of '" + requests.front().item->get_name() + "'; call set_animation_target first");
    }
    const float reply_time = time.value_or(playback->get_time());

    std::string                refusal;
    std::shared_ptr<Operation> operation = make_delete_keys_operation(m_context, requests, time, refusal);
    if (!refusal.empty()) {
        return make_error_content("animation_delete_key: " + refusal + "; nothing was changed");
    }
    if (!operation) {
        return make_error_content("No keys at the given time for the given items");
    }
    m_context.operation_stack->execute_now(std::move(operation));

    return make_json_content({{"deleted", true}, {"items", keying_requests_json(requests)}, {"time", reply_time}}).dump();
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
