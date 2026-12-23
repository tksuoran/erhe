#pragma once

#include "level/kit_shape_home.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

// The kit shapes that are geometry graph group files (doc/plans/level_kit_graph_shapes.md D6).

namespace editor {

class App_context;
class Embedded_group;
class Kit_graph_shape;
class Kit_shape_library;

// The most instances a shape's pool gets: a thread that finds none free waits for one.
inline constexpr std::size_t c_kit_shape_instance_limit = 2;

// Main thread. Adds the shape of each .json file of the directory, <id>.json, in the order of the names; a file that gives
// no shape adds a failed one, one whose id is not of the home a refused one. Subdirectories are not read. Without the
// directory nothing is added.
void load_kit_shape_files(App_context& context, Kit_shape_home home, std::string_view directory, std::size_t instance_count, Kit_shape_library& library);

// Main thread. The shape of the file, <id>.json; returns why it gives none, which leaves out_shape as it was, else empty.
[[nodiscard]] auto read_kit_shape_file(App_context& context, const std::string& path, std::size_t instance_count, Kit_graph_shape& out_shape) -> std::string;

// Main thread. The same of a group that is, or is to be, the content of the file; out_problem_node_index as
// make_kit_shape_definition() gives it.
[[nodiscard]] auto make_kit_file_shape(
    App_context&                                 context,
    const std::string&                           path,
    const std::shared_ptr<const Embedded_group>& group,
    std::size_t                                  instance_count,
    Kit_graph_shape&                             out_shape,
    std::optional<std::size_t>*                  out_problem_node_index = nullptr
) -> std::string;

// The id a file of the path gives a shape: the name without .json.
[[nodiscard]] auto get_kit_shape_file_id(std::string_view path) -> std::string;

// Main thread. The asset of the kit shape file with another id, name and kit. Returns the refusal, else empty.
[[nodiscard]] auto make_kit_shape_copy(
    App_context&       context,
    const std::string& path,
    const std::string& id,
    const std::string& display_name,
    const std::string& kit,
    nlohmann::json&    out_asset
) -> std::string;

// Main thread. The same of one file; returns why it gives no shape, else empty.
auto load_kit_shape_file(App_context& context, const std::string& path, std::size_t instance_count, Kit_shape_library& library) -> std::string;

} // namespace editor
