#pragma once

#include "geometry_graph/geometry_group_file.hpp"

#include "erhe_asset_store/key.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

class App_context;
class Embedded_group;
class Geometry_graph_level;
class Geometry_graph_node;
class Geometry_graph_window;
class Geometry_group_interface;
class Graph_mesh;
class Group_definition;
class Group_definitions;
class Group_node;
class Operation;
class Scene_root;

// Editing entered groups (doc/editor/geometry_nodes.md "Entered groups"). Main thread.

class Group_content_node
{
public:
    std::shared_ptr<const nlohmann::json>           json;      // as the asset saves it, without "interface" and, for a nested entry, "type"
    std::shared_ptr<Group_definition>               nested;    // of an instance of an entry
    std::shared_ptr<const Geometry_group_interface> file_pins; // of an instance of a file; not compared
    // What the live instance worked with, which an outdated one needs for its links and a file one for its bytes; not compared.
    std::shared_ptr<const Geometry_group_definition> built;
};

// One state of a group definition. Immutable once shared; the states of successive edits share the unchanged nodes.
class Group_content
{
public:
    std::shared_ptr<const nlohmann::json>     header; // the asset without nodes, links and groups
    std::vector<std::string>                  order;  // the node keys
    std::map<std::string, Group_content_node> nodes;
    std::vector<nlohmann::json>               links;  // ends by node key; group node pins by name, others by slot
};

[[nodiscard]] auto is_same_content(const Group_content& lhs, const Group_content& rhs) -> bool;

// A group that has been entered, or is beside one: what its instances have in common while its content changes.
class Group_definition
{
public:
    std::weak_ptr<Group_definitions>      owner;
    std::shared_ptr<const Group_content>  content;
    std::shared_ptr<const Embedded_group> entry;         // what the instances have; for a file, its asset
    std::shared_ptr<const Group_content>  entry_content; // of entry; content unless that is held
    std::string                           held_reason;   // not empty: why the instances cannot take content; they keep entry
    std::weak_ptr<Group_node>             open;        // the instance that is entered

    // Contents that have an entry already, so that an undo gives back the name and the text of the start.
    std::vector<std::pair<std::shared_ptr<const Group_content>, std::shared_ptr<const Embedded_group>>> made;
};

// The definitions of one group table: that of a Graph Mesh, or that of a group file with the file itself.
class Group_definitions
{
public:
    std::weak_ptr<Graph_mesh>                      graph_mesh;
    std::string                                    path;       // of a file
    erhe::asset_store::Key                         hash;       // of the bytes the last save or step left in the file
    std::string                                    start_text; // of the file when it was first entered
    std::shared_ptr<const Embedded_group>          start_entry;
    std::shared_ptr<Group_definition>              file;       // null: a Graph Mesh
    std::vector<std::shared_ptr<Group_definition>> definitions;
};

void for_each_geometry_graph_window(App_context& context, const std::function<void(Geometry_graph_window&)>& visit);

// The entries a level may use changed: the palettes list them again when they are next drawn.
void note_geometry_groups_changed(App_context& context);

// Whether the entry is what a group was before an edit, and no group is now.
[[nodiscard]] auto is_superseded_geometry_group(const Geometry_graph_level& level, std::string_view entry_name) -> bool;

// Opens the group for editing, content that is held as unsaved edits; returns the refusal, else empty.
[[nodiscard]] auto open_geometry_group(App_context& context, Group_node& group) -> std::string;

// The content of an open group's live subgraph; previous gives the nodes that did not change.
[[nodiscard]] auto capture_geometry_group(const Group_node& group, const std::shared_ptr<const Group_content>& previous) -> std::shared_ptr<const Group_content>;

// Operation_stack::set_record_hook(): the undo entry of an edit in an open group is the change of its definition.
[[nodiscard]] auto record_geometry_group_edit(App_context& context, const std::shared_ptr<Operation>& operation) -> std::shared_ptr<Operation>;

// The open groups that are instances of a file, whichever graph they are in.
void for_each_open_geometry_group_file(const std::function<void(Group_node&)>& visit);

// The entry of an open group's nodes as they are now, with those of the groups entered through it, saved or not. Its nodes
// are in the order of the group's. Null with the refusal when they make no valid group.
[[nodiscard]] auto make_live_geometry_group_entry(const Group_node& group, std::string& out_refusal) -> std::shared_ptr<const Embedded_group>;

// A group node enters the level: it takes the definition its group has by now.
void note_geometry_group_arrival(const Geometry_graph_level& level, Geometry_graph_node& node);

// Saves the unsaved edits of the group and of the groups entered through it, inner ones first; each instance of a
// definition follows. The group stays open. Returns the refusal, else empty; what is refused stays unsaved.
[[nodiscard]] auto save_geometry_group_edits(App_context& context, Group_node& group) -> std::string;

// Takes the group and the groups in it back to what is saved, as one undo entry. The group stays open. Returns the refusal, else empty.
[[nodiscard]] auto discard_geometry_group_edits(App_context& context, Group_node& group) -> std::string;

// Group_node::close_edits().
void close_geometry_group(App_context& context, Group_node& group);

// Saves the edits in every graph of the scene, for a save or an export of it, which then waits for the evaluation.
// Returns the edits that are not saved, each with its refusal (logged); empty when all are.
auto save_scene_geometry_group_edits(App_context& context, Scene_root& scene_root) -> std::string;

// Writes the edits of group files alone, before the graph or the scene goes away.
void write_geometry_group_file_edits(App_context& context, const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes);
void write_geometry_group_file_edits(App_context& context, Scene_root& scene_root);

// Closes the group, and those entered through it, unless a window is in it or it holds unsaved edits.
void close_idle_geometry_group(App_context& context, Group_node& group);

// Writes a group file and reloads its instances in every open scene (doc/editor/geometry_nodes.md "Group files").
// Returns the refusal, else empty; a refusal leaves the file and the instances as they were. No undo entry.
[[nodiscard]] auto save_geometry_group_file(
    App_context&                               context,
    const std::string&                         path,
    const nlohmann::json&                      asset,
    std::vector<Geometry_group_reload_result>& out_results
) -> std::string;

} // namespace editor
