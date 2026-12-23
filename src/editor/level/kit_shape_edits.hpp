#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class App_context;
class Graph_mesh;
class Kit_shape_definition;
class Kit_shape_library;
class Level_kits;

// The file of a kit shape as it was last saved is not the shape in use.
class Kit_shape_file_problem
{
public:
    std::string id;
    std::string file;
    std::string message;
};

// Editing the graph shapes of res/editor/kit_shapes in the Geometry Graph window (doc/plans/level_kit_graph_shapes.md D6).
// Main thread.
class Kit_shape_edits
{
public:
    Kit_shape_edits(App_context& context, Level_kits& level_kits, Kit_shape_library& library);
    ~Kit_shape_edits() noexcept;
    Kit_shape_edits(const Kit_shape_edits&) = delete;
    void operator=(const Kit_shape_edits&) = delete;

    // Why Edit Shape cannot open the shape, which may be a failed one; empty: it can.
    [[nodiscard]] auto refuse_edit(std::string_view id) const -> std::string;
    // Shows the Geometry Graph window with the shape's group entered. Returns the refusal, else empty.
    [[nodiscard]] auto edit(const std::string& id) -> std::string;

    // A group file was written, by a save, a leave, Save As or an undo; one that is no kit shape changes nothing.
    void on_group_file_saved(const std::string& path);
    // Makes the file's shape the one in use. Returns why the shape in use stays, which get_file_problems() keeps, else empty.
    auto register_file(const std::string& id) -> std::string;

    [[nodiscard]] auto get_file_problems() const -> const std::vector<Kit_shape_file_problem>&;
    [[nodiscard]] auto find_file_problem(std::string_view file) const -> const Kit_shape_file_problem*;
    // Whether a shape has changed since the start: only then can a mesh an undo entry kept be out of date.
    [[nodiscard]] auto has_changed_shapes() const -> bool;

    // At the exit, while the scenes are whole: writes the edits that are not saved.
    void close();

private:
    // Without the file's shape in use the pieces keep their meshes and records.
    [[nodiscard]] auto refuse_placed_pieces(const Kit_shape_definition& new_shape) const -> std::string;

    App_context&       m_context;
    Level_kits&        m_level_kits;
    Kit_shape_library& m_library;
    // By shape id. In no scene and no content library: a scene neither saves, lists nor closes them.
    std::map<std::string, std::shared_ptr<Graph_mesh>, std::less<>> m_graphs;
    std::vector<Kit_shape_file_problem>                             m_file_problems;
    bool                                                            m_has_changed_shapes{false};
    bool                                                            m_is_closing        {false};
};

} // namespace editor
