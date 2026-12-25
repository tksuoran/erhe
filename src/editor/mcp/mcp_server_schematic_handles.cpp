// The tools of the handle nodes of a schematic (doc/editor/schematic_view.md "Handle nodes").

#include "mcp/mcp_server.hpp"
#include "mcp/mcp_server_shared.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_views.hpp"
#include "scene/viewport_scene_view.hpp"
#include "windows/viewport_window.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_handle_nodes.hpp"
#include "schematic/schematic_handle_tool.hpp"

#include "erhe_scene/node.hpp"

#include <algorithm>
#include <cmath>

namespace editor {

using namespace mcp_server_detail;

namespace {

constexpr const char* c_axis_names[] = {"x", "y", "z"};

[[nodiscard]] auto make_vec3_json(const glm::vec3& v) -> json
{
    return json::array({v.x, v.y, v.z});
}

[[nodiscard]] auto make_handle_json(const Schematic_handle_node& node, const Schematic_handle_tool& tool, const Viewport_scene_view* const scene_view) -> json
{
    const Schematic_handle                   handle = node.get_handle();
    const std::shared_ptr<erhe::scene::Node> anchor = node.get_anchor();
    json entry{
        {"node_id",     node.get_id()},
        {"name",        node.get_name()},
        {"type",        node.get_factory_type_name()},
        {"value",       node.get_value_json()},
        {"anchor_uid",  node.get_anchor_uid()},
        {"anchor_id",   anchor ? json(anchor->get_id())   : json(nullptr)},
        {"anchor_name", anchor ? json(anchor->get_name()) : json(nullptr)},
        {"problem",     (handle.problem != nullptr) ? json(handle.problem) : json(nullptr)}
    };
    const std::string refusal = tool.get_drag_refusal(node);
    entry["refusal"] = refusal.empty() ? json(nullptr) : json(refusal);
    if (handle.problem == nullptr) {
        entry["start"]          = make_vec3_json(handle.start);
        entry["position"]       = make_vec3_json(handle.grip);
        entry["direction"]      = make_vec3_json(handle.direction);
        if (handle.kind == Schematic_handle_kind::distance) {
            entry["world_per_unit"] = handle.world_per_unit;
        } else if (handle.kind == Schematic_handle_kind::angle) {
            entry["axis_u"] = make_vec3_json(handle.axis_u);
            entry["axis_v"] = make_vec3_json(handle.axis_v);
        } else {
            entry.erase("direction");
            entry["axes"] = json::object(); // those a drag may change
            for (glm::length_t axis = 0; axis < 3; ++axis) {
                if (handle.moves[axis]) {
                    entry["axes"][c_axis_names[axis]] = make_vec3_json(handle.axes[axis]);
                }
            }
        }
    }
    if (scene_view != nullptr) {
        const std::optional<Kit_view_handle> view_handle = tool.get_view_handle(*scene_view, node);
        entry["shown"]           = view_handle.has_value();
        entry["window_position"] = (handle.problem == nullptr) ? window_position_json(*scene_view, handle.grip) : json(nullptr);
        if (view_handle.has_value() && (view_handle.value().kind == Kit_view_handle_kind::point)) {
            entry["arm_window_positions"] = json::object();
            for (glm::length_t axis = 0; axis < 3; ++axis) {
                const glm::vec3& arm = view_handle.value().arms[static_cast<std::size_t>(axis)].direction;
                if (glm::length(arm) > 0.0f) {
                    entry["arm_window_positions"][c_axis_names[axis]] = window_position_json(*scene_view, handle.grip + (0.75f * arm));
                }
            }
        }
    }
    return entry;
}

[[nodiscard]] auto find_schematic_of(App_context& context, const json& args) -> Scene_schematic*
{
    const std::string scene_name = args.value("scene_name", "");
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        if (scene_root->get_name() == scene_name) {
            Scene_schematic& schematic = scene_root->get_schematic(context);
            schematic.update();
            return &schematic;
        }
    }
    return nullptr;
}

} // anonymous namespace

auto Mcp_server::query_schematic_handles(const json& args) -> std::string
{
    Scene_schematic* const schematic = find_schematic_of(m_context, args);
    if (schematic == nullptr) {
        return make_error_content("Scene not found: " + args.value("scene_name", ""));
    }
    std::shared_ptr<Viewport_scene_view> scene_view;
    if (args.contains("viewport")) {
        for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
            if (viewport_window->get_title() == args.value("viewport", std::string{})) {
                scene_view = viewport_window->viewport_scene_view();
            }
        }
        if (!scene_view) {
            return make_error_content("schematic_get_handles: no viewport window titled " + args.at("viewport").dump() + " (see get_viewports)");
        }
    }
    const Schematic_handle_tool& tool = *m_context.schematic_handle_tool;
    json reply{{"scene_name", args.value("scene_name", "")}, {"handles", json::array()}};
    for (const std::shared_ptr<Schematic_handle_node>& node : schematic->get_handles()) {
        reply["handles"].push_back(make_handle_json(*node, tool, scene_view.get()));
    }
    const auto id_of = [schematic](const std::shared_ptr<Schematic_handle_node>& node) -> json {
        return (node && (std::ranges::find(schematic->get_handles(), node) != schematic->get_handles().end())) ? json(node->get_id()) : json(nullptr);
    };
    reply["hovered"]  = id_of(tool.get_hovered());
    reply["dragging"] = id_of(tool.get_dragged());
    std::string value;
    std::string change;
    const bool  has_readout = (!reply["hovered"].is_null() || !reply["dragging"].is_null()) && tool.get_readout(value, change);
    reply["readout"] = has_readout ? json{{"value", value}, {"change", change.empty() ? json(nullptr) : json(change)}} : json(nullptr);
    return make_json_content(reply).dump();
}

auto Mcp_server::action_schematic_drag_handle(const json& args) -> std::string
{
    const auto refuse = [](const std::string& text) { return make_error_content("schematic_drag_handle: " + text); };
    Scene_schematic* const schematic = find_schematic_of(m_context, args);
    if (schematic == nullptr) {
        return make_error_content("Scene not found: " + args.value("scene_name", ""));
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    const auto        i       = std::ranges::find_if(schematic->get_handles(), [node_id](const auto& handle) { return handle->get_id() == node_id; });
    if (i == schematic->get_handles().end()) {
        return refuse("no handle node " + std::to_string(node_id) + " (schematic_get_handles)");
    }
    const std::shared_ptr<Schematic_handle_node> node   = *i;
    const std::string                            action = args.value("action", "drag");
    const bool begins = (action == "drag");
    const bool steps  = begins || (action == "move");
    if (!steps && (action != "release") && (action != "cancel")) {
        return refuse("action must be drag (the default), move, release or cancel");
    }
    const auto is_offset = [](const json& number) { return number.is_number() && std::isfinite(number.get<float>()); };
    Schematic_handle_motion motion;
    if (steps) {
        const json offset   = args.value("offset", json{});
        const bool is_point = (node->get_handle().kind == Schematic_handle_kind::point);
        if (is_point && offset.is_array() && (offset.size() == 3) && std::ranges::all_of(offset, is_offset)) {
            motion.offset = glm::vec3{offset[0].get<float>(), offset[1].get<float>(), offset[2].get<float>()};
        } else if (!is_point && is_offset(offset)) {
            motion.amount = offset.get<float>();
        } else {
            return refuse("drag and move need offset: meters along the handle's direction, degrees for an angle handle, [x, y, z] meters in world space for a point handle");
        }
    } else if (args.contains("offset")) {
        return refuse("offset is for drag and move");
    }
    Schematic_drag_snap snap{.source = Schematic_snap_step::given};
    if (args.contains("snap")) {
        if (!steps || !args.at("snap").is_number() || !(args.at("snap").get<float>() > 0.0f)) {
            return refuse("snap must be a step above zero, in units of the value, for drag or move");
        }
        const std::string mode = args.value("snap_mode", "absolute");
        if ((mode != "absolute") && (mode != "relative")) {
            return refuse("snap_mode is absolute (the default) or relative");
        }
        snap.mode = (mode == "relative") ? Kit_handle_snap::relative : Kit_handle_snap::absolute;
        snap.step = args.at("snap").get<float>();
    }
    Schematic_handle_tool& tool = *m_context.schematic_handle_tool;
    if (tool.get_drag_source() == Kit_handle_drag_source::pointer) {
        return refuse("a pointer drag of '" + tool.get_dragged()->get_name() + "' runs; nothing was changed");
    }
    if (begins) {
        if (const std::string refusal = tool.begin_drag(node, Kit_handle_drag_source::script); !refusal.empty()) {
            return refuse(refusal + "; nothing was changed");
        }
    } else if (tool.get_dragged() != node) {
        return refuse("no held drag of '" + node->get_name() + "' (any other change of a scene ends it)");
    }
    if (steps) {
        tool.step_drag(motion, snap);
        if (!tool.get_dragged()) {
            return refuse("the drag ended");
        }
    }
    if (action == "cancel") {
        tool.cancel_drag();
    } else if ((action == "release") || (begins && args.value("release", true))) {
        tool.release_drag();
    }
    json reply = make_handle_json(*node, tool, nullptr);
    reply["held"] = (tool.get_dragged() == node);
    return make_json_content(reply).dump();
}

} // namespace editor
