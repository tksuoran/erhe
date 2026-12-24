#pragma once

#include "level/kit_shape.hpp"
#include "level/kit_shape_change.hpp"
#include "level/kit_shape_home.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class App_context;
class Graph_mesh;
class Group_node;
class Kit_graph_shape;
class Kit_shape_drag;
class Kit_shape_instances;
class Kit_shape_library;
class Level_kits;
class Operation;
class Scene_root;

// The graph of a kit shape, or its file as it was last saved, is not the shape in use.
class Kit_shape_file_problem
{
public:
    std::string id;
    std::string file;
    std::string message;
};

// Making, editing and deleting the shapes of the kit shape files in the Geometry Graph window (doc/plans/level_kit_graph_shapes.md D6).
// Main thread.
class Kit_shape_edits
{
public:
    Kit_shape_edits(App_context& context, Level_kits& level_kits, Kit_shape_library& library);
    ~Kit_shape_edits() noexcept;
    Kit_shape_edits(const Kit_shape_edits&) = delete;
    void operator=(const Kit_shape_edits&) = delete;

    void set_homes(Kit_shape_homes&& homes); // at the startup, before the files are loaded
    [[nodiscard]] auto get_homes() const -> const Kit_shape_homes&;
    // Whether the shipped files can be written, looked at once.
    [[nodiscard]] auto is_shipped_writable() -> bool;

    // Why no new shape can have the id, with a free one; empty: it can.
    [[nodiscard]] auto refuse_new_id(const std::string& id) const -> std::string;
    [[nodiscard]] auto find_free_id (const std::string& id) const -> std::string;
    // Before a group is saved to a path that is not its own: refuses a taken id and one that is not of the directory, and
    // makes the user directory. Returns the refusal; empty also for a file that is of no kit shape.
    [[nodiscard]] auto prepare_new_file(const std::string& path) const -> std::string;
    [[nodiscard]] auto refuse_copy(std::string_view source_id) const -> std::string;
    // Writes the file of a new user shape, a copy of the source's or without one the box, takes the shape into use and
    // opens it as edit() does. Returns the refusal, else empty.
    [[nodiscard]] auto create(const std::string& id, const std::string& display_name, const std::string& kit, const std::string& source_id) -> std::string;
    // Deletes a user shape that no piece of the open scenes is of, and its file, as an undo entry.
    [[nodiscard]] auto refuse_delete(const std::string& id) const -> std::string;
    [[nodiscard]] auto delete_shape (const std::string& id) -> std::string;
    // For Kit_shape_delete_operation: the id is that of a deleted shape as long as the hold lives.
    void take_out_of_use(const std::string& id, const std::weak_ptr<const bool>& hold);
    // Why the shape cannot be deleted while its graph is open: a save of it would write the file again. Empty: it is closed.
    [[nodiscard]] auto refuse_open_graph(const std::string& id) const -> std::string;
    // register_file() of a shape that pieces name and the kits do not have. Returns the refusal, else empty.
    [[nodiscard]] auto read_missing(const std::string& id) -> std::string;

    // Why Edit Shape cannot open the shape, which may be a failed one; empty: it can.
    [[nodiscard]] auto refuse_edit(std::string_view id) const -> std::string;
    // Shows the Geometry Graph window with the shape's group entered. Returns the refusal, else empty.
    [[nodiscard]] auto edit(const std::string& id) -> std::string;

    // The level lengths the Level Kit window shows: the previews of the graphs take the defaults at them.
    void set_lengths(const Kit_lengths& lengths);

    // The nodes of an open group changed; the follow-up of the entry looks which shapes that changes.
    void note_graph_edited();
    // The change of the shapes in use the last entry makes, executed; null for none (Operation_stack::set_follow_up_hook()).
    [[nodiscard]] auto follow_graph_edits() -> std::shared_ptr<Operation>;
    // Makes the state the one in use, without an undo entry of its own: for Kit_shape_change_operation. The renames are
    // those from the shape in use; change_records runs when the table has the new definition, before anyone is told.
    void put_in_use(const std::string& id, const Kit_shape_state& state, const Kit_shape_renames& renames = {}, const std::function<void()>& change_records = {});

    // A group file was written, by a save, a leave, Save As or an undo; one that is no kit shape changes nothing.
    void on_group_file_saved(const std::string& path);
    // Makes the file's shape the one in use, as an undo entry. Returns why the shape in use stays, which
    // get_file_problems() keeps, else empty.
    auto register_file(const std::string& id) -> std::string;

    // Before the scene is saved: writes the graphs of the shapes its records name whose version in use is not that of the
    // file. Returns what a user is told of those whose file stays another one; empty: none.
    [[nodiscard]] auto write_graphs_of_scene(const Scene_root& scene_root) -> std::string;

    // Once per frame: a written file whose graph is closed, the pieces a drag step left.
    void update();
    [[nodiscard]] auto get_waiting_count() const -> std::size_t; // what update() has to do

    [[nodiscard]] auto get_file_problems() const -> const std::vector<Kit_shape_file_problem>&;
    [[nodiscard]] auto find_file_problem(std::string_view file) const -> const Kit_shape_file_problem*;
    // Whether a shape has changed since the start: only then can a mesh an undo entry kept be out of date.
    [[nodiscard]] auto has_changed_shapes() const -> bool;

    // At the exit, while the scenes are whole: a file that is written from now on is looked at alone; then writes the
    // edits that are not saved.
    void begin_close();
    void close();

    // The graphs a window has, or had, a shape's group entered in.
    void for_each_graph(const std::function<void(const std::shared_ptr<Graph_mesh>& graph_mesh)>& visit) const;

    // For Kit_shape_drag.
    [[nodiscard]] auto get_hold_reason() const -> std::string; // a play or a running save, which the scenes stay as they are for
    [[nodiscard]] auto find_edited_id    (const Graph_mesh* graph_mesh) const -> std::string; // empty: of no shape
    [[nodiscard]] auto get_state         (const std::string& id) -> const Kit_shape_state&;
    [[nodiscard]] auto take_mesh_revision(const std::string& id) -> std::uint64_t; // one no mesh key had
    [[nodiscard]] auto find_open_group   (const std::string& id) const -> std::shared_ptr<Group_node>;
    // The shape of the open group's nodes as they are now. Returns the refusal, else empty.
    [[nodiscard]] auto read_graph        (const std::string& id, const Group_node& group, Kit_graph_shape& out_shape, std::string& out_problem_node_key) -> std::string;
    [[nodiscard]] static auto read_member_names(const Group_node& group) -> std::vector<Kit_shape_member_name>;
    // What the windows and the node show; the state in use stays.
    void show_problem(const std::string& id, const std::string& problem, const std::string& problem_node_key);

private:
    // The state with the shape in use, for a shape that is not the one in use already.
    [[nodiscard]] auto make_state(const std::string& id, const Group_node* group, Kit_graph_shape&& shape, std::string&& refusal, std::string&& problem_node_key) -> Kit_shape_state;
    [[nodiscard]] auto make_change(const std::string& id, Kit_shape_state&& state) -> std::shared_ptr<Operation>;
    // Gives the version's instances to its definition, when others or fewer are there.
    void take_instances(const Kit_shape_version& version);
    // One without a payload stays for the callbacks of a definition that is replaced: brushes and values point at it.
    void trim_instances(const Kit_shape_version& version);
    void show_node_problems();
    void check_saved_files();
    [[nodiscard]] auto explain_taken_id(const std::string& id) const -> std::string; // empty: it is free

    class Node_problem
    {
    public:
        std::string node_key;
        std::string message;
    };

    App_context&       m_context;
    Level_kits&        m_level_kits;
    Kit_shape_library& m_library;
    std::unique_ptr<Kit_shape_drag>                                 m_drag;
    // By shape id. In no scene and no content library: a scene neither saves, lists nor closes them.
    std::map<std::string, std::shared_ptr<Graph_mesh>, std::less<>> m_graphs;
    std::map<std::string, Kit_shape_state, std::less<>>             m_states;         // of the shapes that were looked at
    std::map<std::string, std::uint64_t, std::less<>>               m_mesh_revisions; // the last one taken
    std::vector<Kit_shape_file_problem>                             m_file_problems;
    std::map<std::string, Node_problem, std::less<>>                m_node_problems;
    std::set<std::string>                                           m_saved_ids;
    std::map<std::string, std::weak_ptr<const bool>, std::less<>>   m_deleted_ids; // since the start, and not undone; held while an undo can be
    Kit_shape_homes                                                 m_homes;
    std::optional<bool>                                             m_is_shipped_writable;
    Kit_lengths                                                     m_lengths;
    std::optional<std::chrono::steady_clock::time_point>            m_change_begin; // of the change that is being made
    std::shared_ptr<Kit_shape_instances>                            m_made_instances; // of it, so that they are made once
    bool                                                            m_is_graph_edited     {false};
    bool                                                            m_are_node_problems_new{false};
    bool                                                            m_has_changed_shapes  {false};
    bool                                                            m_is_closing          {false};
};

} // namespace editor
