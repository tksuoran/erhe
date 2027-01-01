#pragma once

// Internal header shared by the Mcp_server translation units
// (mcp_server*.cpp). Not for use outside mcp/.
//
// Non-template helpers are declared here and defined in
// mcp_server_shared.cpp; only templates stay in the header.

#include "content_library/content_library.hpp"  // Content_library (find_library_item)
#include "json_read.hpp"                         // to_json_integer
#include "renderers/shader_analytics.hpp"        // Shader_analytics, Shader_cost_metric
#include "tools/mesh_component_selection.hpp"   // Mesh_component_mode
#include "transform/transform_tool_settings.hpp" // Transform_reference_mode

#include "erhe_geometry/geometry.hpp"            // Attribute_present, Mesh_attributes, GEO::vecng
#include "erhe_physics/icollision_shape.hpp"     // Axis, ICollision_shape
#include "erhe_physics/irigid_body.hpp"          // Motion_mode
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_physics/physics_material.hpp"     // Combine_mode
#include "erhe_scene/light.hpp"                  // Light_type

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace httplib {
    struct Request;
}

namespace erhe::math {
    class Curve_path;
}
namespace erhe::scene {
    class Mesh;
    class Xformable; using Node = Xformable;
}
namespace erhe::scene_renderer {
    class Lod_level_capture;
    class Overdraw_statistics;
}

namespace editor {

class App_context;
class Component_edit_state;
class Scene_root;
class Tool;
class Viewport_scene_view;

using json = nlohmann::json;

namespace mcp_server_detail {

// The toolbox tools by their stable names in get_input_state (active_tool), set_active_tool and set_tool_asset.
enum class Mcp_tool : unsigned int {
    brush = 0, move, rotate, scale, selection, paint, material_paint, weight_paint, physics, travel, foliage_paint, terrain, navigation_paint, count
};

[[nodiscard]] auto c_str        (Mcp_tool tool) -> const char*;
[[nodiscard]] auto find_mcp_tool(std::string_view name) -> std::optional<Mcp_tool>;
// Null when this build or run has no such tool (the travel tool runs under OpenXR only).
[[nodiscard]] auto get_mcp_tool (const App_context& context, Mcp_tool tool) -> Tool*;
// The tool's stable name; empty for a tool without one.
[[nodiscard]] auto get_mcp_tool_name(const App_context& context, const Tool* tool) -> std::string;

// Build timestamp of mcp_server_shared.cpp and the running process id. Both are
// surfaced in the startup log, the initialize response and get_server_info so a
// stale editor.exe holding the MCP port (a second process launched earlier that
// still owns 127.0.0.1:3743) is easy to detect: compare the reported pid/build
// against the editor you just launched.
extern const char* const c_mcp_build_timestamp;

[[nodiscard]] auto get_process_id() -> long;

// The window pixel a world position is drawn at in the view; null when it is behind the camera.
[[nodiscard]] auto window_position_json(const Viewport_scene_view& scene_view, const glm::vec3& position) -> json;

// The id is echoed verbatim: JSON-RPC 2.0 requires the response id to have
// the same type as the request id (a numeric id must not come back as a
// string). Pass nullptr when no request id is known (parse error, auth).
auto make_jsonrpc_response(const json& id, const json& result) -> std::string;
auto make_jsonrpc_error(const json& id, int code, const std::string& message) -> std::string;
auto make_text_content(const std::string& text) -> json;
auto make_json_content(const json& data) -> json;

// Unknown keys are refused, so a misspelled argument is not silently ignored.
[[nodiscard]] auto find_unknown_key(const json& object, std::initializer_list<std::string_view> known) -> std::optional<std::string>;

// Error result for tools/call: a text content block with isError set.
auto make_error_content(const std::string& message) -> std::string;

// Reads args[key] into io_value, which stays when the key is missing. Returns why it is refused, else an empty string.
[[nodiscard]] auto read_integer(const json& args, const char* key, int min_value, int max_value, int& io_value) -> std::string;

// An argument that the tool refuses; the call answers with its text.
class Argument_error : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

// An integer that T holds; throws Argument_error with the name for any other value.
template <typename T>
    requires (std::integral<T> && !std::same_as<T, bool>)
[[nodiscard]] auto to_integer(const json& value, const std::string_view name, const T min_value = std::numeric_limits<T>::min()) -> T
{
    // An id is far below the upper limit of the 64 bit range.
    constexpr std::int64_t           max_value = std::in_range<std::int64_t>(std::numeric_limits<T>::max()) ? static_cast<std::int64_t>(std::numeric_limits<T>::max()) : std::numeric_limits<std::int64_t>::max();
    const std::optional<std::int64_t> integer  = to_json_integer(value, static_cast<std::int64_t>(min_value), max_value);
    if (!integer.has_value()) {
        throw Argument_error{fmt::format("'{}' must be an integer in [{}, {}]; got {}", name, min_value, max_value, value.dump())};
    }
    return static_cast<T>(integer.value());
}

// args[key], or the fallback when the key is missing.
template <typename T>
[[nodiscard]] auto get_integer(const json& args, const char* const key, const T fallback, const T min_value = std::numeric_limits<T>::min()) -> T
{
    const json* const value = find_json(args, key);
    return (value != nullptr) ? to_integer<T>(*value, key, min_value) : fallback;
}

// The most frames a drag or a wait takes.
inline constexpr int c_max_request_frames = 3600;

// Why a tool that moves bodies refuses the scene: it does not play (doc/editor/physics.md "Bodies of a stopped scene"); else empty.
[[nodiscard]] auto get_stopped_scene_refusal(const Scene_root& scene_root) -> std::string;

// The reply fields of get_lod_selection for a captured frame (also render_scene_image lod_nodes).
[[nodiscard]] auto make_lod_level_capture_json(const erhe::scene_renderer::Lod_level_capture& capture) -> json;

// The shader_debug_range argument: empty when absent; error is set for a value is_valid_shader_debug_range() rejects.
[[nodiscard]] auto parse_shader_debug_range(const json& args, std::string& error) -> std::optional<float>;

auto get_vec3(const json& args, const char* key, const glm::vec3 fallback) -> glm::vec3;

// A rotation argument given as [x, y, z, w] must be a unit quaternion
// (doc/agents/mcp_api_guidelines.md): a length within c_unit_quaternion_tolerance
// of 1 is normalized (decimal rounding of a unit quaternion), anything else -
// non-finite, zero, or a scaled quaternion - is refused with out_error naming
// key and the length, and the result is empty.
constexpr float c_unit_quaternion_tolerance = 1.0e-3f;
[[nodiscard]] auto make_unit_quaternion(const float xyzw[4], std::string_view key, std::string& out_error) -> std::optional<glm::quat>;

// Finds a node by the integer args[id_key], or by the string args[name_key].
// The "points" ([{position, in?, out?, kind?}], at least two) and "closed" keys of args over the path, as
// create_curve reads them (mcp_server_curves.cpp); false with the error when one does not read.
[[nodiscard]] auto read_curve_path_args(const json& args, erhe::math::Curve_path& io_path, std::string& out_error) -> bool;

auto find_node_in_scene(Scene_root& scene_root, const json& args, const char* id_key, const char* name_key) -> std::shared_ptr<erhe::scene::Node>;

// Finds a PRIM by the integer args[id_key], or by the string args[name_key]
// (a name, or a path when it holds '/'), walking the scene tree from the root
// node: any prim may parent any other prim (doc/erhe/usd_compatibility_design.md C5),
// so a lookup that only visits the registered node lists misses the prims that
// are not nodes - a Scope and the prims below it.
auto find_prim_in_scene(Scene_root& scene_root, const json& args, const char* id_key, const char* name_key) -> std::shared_ptr<erhe::Hierarchy>;

// What find_unique_prim_in_scene answers when args hold neither key.
enum class Absent_prim : unsigned int
{
    error,      // the prim is required
    scene_root, // the scene root node (also for an id of 0)
    none        // empty, with no error
};

// The one prim a structural edit (reparent_item, create_scope) addresses:
// by the integer args[id_key], or by the string args[name_key] - a path in
// the erhe::Hierarchy::get_path() form when it holds '/' (a leading '/' is
// accepted, so '/cube' names the root's child 'cube'), else a name that
// names exactly one prim of the scene tree. Any prim qualifies
// (doc/erhe/usd_compatibility_design.md C5). On failure returns empty and sets
// out_error, naming the prim by `role`.
auto find_unique_prim_in_scene(
    Scene_root&       scene_root,
    const json&       args,
    const char*       id_key,
    const char*       name_key,
    const char*       role,
    Absent_prim       absent,
    std::string&      out_error
) -> std::shared_ptr<erhe::Hierarchy>;

// The reason `prim` cannot become a child of `new_parent`, nothing when it
// can: every prim may parent every other prim (C5) except that the scene
// root stays the root, a prim does not move under itself or its own
// subtree, and reference instances keep their structure
// (doc/erhe/usd_compatibility_design.md X2, prefabs/instance_structure.hpp).
auto prim_move_refusal(const erhe::Hierarchy& prim, const erhe::Hierarchy& new_parent) -> std::optional<std::string>;

// The parent a resource creator (create_material, create_style, ...) inserts
// its new resource under: the prim args["parent_id"] / args["parent_name"]
// names (find_unique_prim_in_scene), any prim; empty when args name none,
// which places the resource in its kind scope (make_resource_insert_operation).
// Returns the reason when the named parent is missing or refuses a child
// (a reference instance, prefabs/instance_structure.hpp).
auto find_resource_parent(Scene_root& scene_root, const json& args, std::shared_ptr<erhe::Hierarchy>& out_parent) -> std::optional<std::string>;

auto find_light_in_scene(Scene_root& scene_root, const json& args, const char* id_key, const char* name_key) -> std::shared_ptr<erhe::scene::Light>;

auto parse_light_type(const std::string& type, const erhe::scene::Light_type fallback) -> erhe::scene::Light_type;

template <typename T>
inline auto find_library_item(const std::shared_ptr<Content_library>& library, const std::string& name) -> std::shared_ptr<T>
{
    if (!library || name.empty()) {
        return {};
    }
    for (const std::shared_ptr<T>& item : library->get_all<T>()) {
        if (item->get_name() == name) {
            return item;
        }
    }
    return {};
}

auto parse_axis(const std::string& axis) -> erhe::physics::Axis;

auto parse_motion_mode(const std::string& motion_mode, const erhe::physics::Motion_mode fallback) -> erhe::physics::Motion_mode;

// Mesh component mode <-> lowercase string (matches the MCP tool argument names,
// distinct from the UI-facing c_str() which is capitalized).
auto parse_mesh_component_mode(const std::string& mode, const Mesh_component_mode fallback) -> Mesh_component_mode;

auto mesh_component_mode_lc(const Mesh_component_mode mode) -> const char*;

auto is_valid_mesh_component_mode(const std::string& mode) -> bool;

auto transform_reference_mode_lc(const Transform_reference_mode mode) -> const char*;

// The value and limit of a component edit in progress; null without one (doc/editor/transform.md "Limit of a drag").
[[nodiscard]] auto component_edit_state_to_json(const Component_edit_state* state) -> nlohmann::json;

// Resolve a node's renderable Geometry for a given primitive, mirroring the path
// the node-details query and the component-selection tool use:
// node -> Mesh prim -> primitive[primitive_index] -> render_shape geometry.
auto resolve_mesh_geometry(
    const std::shared_ptr<erhe::scene::Node>&  node,
    const std::size_t                          primitive_index,
    std::shared_ptr<erhe::scene::Mesh>&        out_mesh,
    std::shared_ptr<erhe::geometry::Geometry>& out_geometry
) -> bool;

// ---------------------------------------------------------------------------
// Mesh attribute introspection helpers (for get_mesh_geometry_info /
// get_mesh_attribute_values). The Geometry's per-domain attributes are visited
// generically so a value of any GEO::vecng type serializes uniformly.
// ---------------------------------------------------------------------------

template <typename T>
inline auto geo_type_name() -> const char*
{
    if constexpr (std::is_same_v<T, GEO::vec2f>) { return "vec2f"; }
    else if constexpr (std::is_same_v<T, GEO::vec3f>) { return "vec3f"; }
    else if constexpr (std::is_same_v<T, GEO::vec4f>) { return "vec4f"; }
    else if constexpr (std::is_same_v<T, GEO::vec4u>) { return "vec4u"; }
    else if constexpr (std::is_same_v<T, GEO::vec2i>) { return "vec2i"; }
    else { return "vec"; }
}

template <typename T>
inline auto geo_type_name_of(const erhe::geometry::Attribute_present<T>&) -> const char*
{
    return geo_type_name<T>();
}

template <typename T>
inline auto geo_vec_to_json(const T& v) -> json
{
    json arr = json::array();
    for (GEO::index_t i = 0; i < T::dim; ++i) {
        arr.push_back(v[i]);
    }
    return arr;
}

// {"present": bool, "value": [...]} for one attribute at one element key.
template <typename T>
inline auto attribute_value_json(const erhe::geometry::Attribute_present<T>& ap, const GEO::index_t key) -> json
{
    json e;
    const bool present = ap.has(key);
    e["present"] = present;
    if (present) {
        e["value"] = geo_vec_to_json(ap.get(key));
    }
    return e;
}

// Per-domain summary: one entry per attribute that is present on at least one
// element, with its type and how many elements carry it.
template <typename ForEach>
inline auto attribute_presence_summary(erhe::geometry::Mesh_attributes& attributes, const GEO::index_t element_count, ForEach&& for_each) -> json
{
    json arr = json::array();
    for_each(attributes, [&](const char* name, auto& ap) {
        GEO::index_t present_count = 0;
        for (GEO::index_t key = 0; key < element_count; ++key) {
            if (ap.has(key)) {
                ++present_count;
            }
        }
        if (present_count > 0) {
            arr.push_back({
                {"name",          name},
                {"type",          geo_type_name_of(ap)},
                {"present_count", present_count}
            });
        }
    });
    return arr;
}

auto motion_mode_to_string(const erhe::physics::Motion_mode motion_mode) -> const char*;

auto parse_combine_mode(const std::string& combine_mode, const erhe::physics::Combine_mode fallback) -> erhe::physics::Combine_mode;

auto combine_mode_to_string(const erhe::physics::Combine_mode combine_mode) -> const char*;

// Builds a collision shape from tool arguments. "auto" (the default) builds
// a convex hull from the node's mesh, falling back to a unit box when the
// node has no usable mesh geometry. Returns nullptr with error set on
// failure.
auto build_collision_shape_from_args(const json& args, const erhe::scene::Node* node, std::string& error) -> std::shared_ptr<erhe::physics::ICollision_shape>;

// Applies a JSON array of KHR-shaped limit objects to the per-axis limit
// properties of the settings item: an entry sets the properties of every axis
// it names, a later entry naming one axis wins over an earlier one with a
// warning. Returns an error message naming the entry index when an entry
// names no axis at all.
auto parse_joint_limits(const json& limits_json, erhe::physics::Physics_joint_settings& item) -> std::optional<std::string>;

// The same for a JSON array of KHR-shaped drive objects: one entry names one
// axis. Returns an error message naming the entry index when `axis` is
// outside 0..2.
auto parse_joint_drives(const json& drives_json, erhe::physics::Physics_joint_settings& item) -> std::optional<std::string>;

auto joint_settings_to_json(const erhe::physics::Physics_joint_settings& settings) -> json;

auto schema_no_args() -> json;

// Constant-time comparison so the response timing does not reveal how
// far the first mismatch was. Both inputs are short opaque tokens; the
// constant-time guard is cheap.
auto constant_time_equal(std::string_view a, std::string_view b) -> bool;

// Parses "Authorization: Bearer <token>" out of an httplib::Request.
// Returns the token (possibly empty) or std::nullopt if the header is
// missing or malformed.
auto bearer_token_from(const httplib::Request& req) -> std::optional<std::string>;

// The counts of shaded / rasterized overdraw statistics (get_overdraw_stats,
// render_scene_image output overdraw) added to result.
void add_overdraw_count_statistics(const erhe::scene_renderer::Overdraw_statistics& statistics, json& result);

// Overdraw mode cost (doc/plans/shader_cost.md B2): the metric args "metric"
// names (default: the selected one) checked against the loaded analytics and
// selected; it is global, so cost views elsewhere switch to it too. Nullopt
// with the reason in error.
[[nodiscard]] auto select_shader_cost_metric(Shader_analytics* analytics, const json& args, std::string& error) -> std::optional<Shader_cost_metric>;

// The per-pixel values of cost overdraw statistics in metric units, added to result.
void add_overdraw_cost_statistics(
    const erhe::scene_renderer::Overdraw_statistics& statistics,
    const Shader_analytics&                          analytics,
    Shader_cost_metric                               metric,
    json&                                            result
);

} // namespace mcp_server_detail

} // namespace editor
