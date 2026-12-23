#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// The kit shapes that are geometry graph group files (doc/plans/level_kit_graph_shapes.md D6).

namespace editor {

class App_context;
class Kit_shape_library;

inline constexpr const char* c_kit_shape_directory = "res/editor/kit_shapes";

// The most instances a shape's pool gets: a thread that finds none free waits for one.
inline constexpr std::size_t c_kit_shape_instance_limit = 2;

// Main thread. Adds the shape of each .json file of the directory, <id>.json, in the order of the names; a file that gives
// no shape adds a failed one. Subdirectories are not read. Without the directory nothing is added.
void load_kit_shape_files(App_context& context, std::string_view directory, std::size_t instance_count, Kit_shape_library& library);

// Main thread. The same of one file; returns why it gives no shape, else empty.
auto load_kit_shape_file(App_context& context, const std::string& path, std::size_t instance_count, Kit_shape_library& library) -> std::string;

} // namespace editor
