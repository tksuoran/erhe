#pragma once

namespace editor {

// The most parts along one direction of a mesh node; the UI's drags stop earlier, a typed or linked value can go up to these.
constexpr int mesh_count_max              = 1024;
constexpr int mesh_box_max_subdivisions   = 256; // six faces

// The count a mesh node uses for a value of a file, a pin or the UI.
[[nodiscard]] constexpr auto get_mesh_count(const int value, const int min_count, const int max_count = mesh_count_max) -> int
{
    return (value < min_count) ? min_count : ((value > max_count) ? max_count : value);
}

// Reports a value of a file that get_mesh_count() lowers.
void report_mesh_count(const char* node, const char* parameter, int value, int max_count = mesh_count_max);

} // namespace editor
