#include "geometry_graph/nodes/mesh_count.hpp"
#include "editor_log.hpp"

namespace editor {

void report_mesh_count(const char* const node, const char* const parameter, const int value, const int max_count)
{
    if (value > max_count) {
        log_graph_editor->warn("{} node: '{}' is {}, the mesh is made with {}", node, parameter, value, max_count);
    }
}

} // namespace editor
