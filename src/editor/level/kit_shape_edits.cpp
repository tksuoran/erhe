#include "level/kit_shape_edits.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_level.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_member_nodes.hpp"
#include "level/kit_graph_shape.hpp"
#include "level/kit_shape_drag.hpp"
#include "level/kit_shape_files.hpp"
#include "level/kit_shape_instances.hpp"
#include "level/kit_shape_library.hpp"
#include "level/level_kits.hpp"
#include "operations/compound_operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

namespace editor {

Kit_shape_edits::Kit_shape_edits(App_context& context, Level_kits& level_kits, Kit_shape_library& library)
    : m_context   {context}
    , m_level_kits{level_kits}
    , m_library   {library}
    , m_drag      {std::make_unique<Kit_shape_drag>(context, *this)}
{
}

Kit_shape_edits::~Kit_shape_edits() noexcept = default;

void Kit_shape_edits::set_homes(Kit_shape_homes&& homes)
{
    m_homes = std::move(homes);
}

auto Kit_shape_edits::get_homes() const -> const Kit_shape_homes&
{
    return m_homes;
}

auto Kit_shape_edits::is_shipped_writable() -> bool
{
#if defined(ERHE_OS_ANDROID)
    return false; // the APK's assets
#else
    if (erhe::file::get_resource_path(c_kit_shape_directory) != c_kit_shape_directory) {
        return false; // the resource root is only read
    }
    if (!m_is_shipped_writable.has_value()) {
        // Opened, nothing written: the permission bits do not say it on every system.
        std::error_code                     error;
        std::filesystem::directory_iterator i{std::filesystem::path{c_kit_shape_directory}, error};
        bool                                is_writable = true;
        for (const std::filesystem::directory_iterator end; !error && is_writable && (i != end); i.increment(error)) {
            if (i->path().extension() == ".json") {
                is_writable = std::ofstream{i->path(), std::ios::binary | std::ios::app}.is_open();
            }
        }
        m_is_shipped_writable = is_writable;
    }
    return m_is_shipped_writable.value();
#endif
}

auto Kit_shape_edits::explain_taken_id(const std::string& id) const -> std::string
{
    if (const Kit_shape_definition* const shape = m_library.find(id); shape != nullptr) {
        return shape->file.empty() ? fmt::format("'{}' is the id of a shape made by code", id) : fmt::format("'{}' is the id of the shape of '{}'", id, shape->file);
    }
    if (const Kit_failed_shape* const failed = m_library.find_failed_shape(id); failed != nullptr) {
        return fmt::format("'{}' is the id of '{}', which gives no shape", id, failed->file);
    }
    if (const auto deleted = m_deleted_ids.find(id); (deleted != m_deleted_ids.end()) && !deleted->second.expired()) {
        return fmt::format("'{}' is the id of a shape deleted since the start, which Undo brings back", id);
    }
    const std::string file = m_homes.get_file(id);
    std::error_code   error;
    if (!file.empty() && std::filesystem::exists(std::filesystem::path{file}, error)) {
        return fmt::format("there is a file '{}'", file);
    }
    std::size_t piece_count = 0;
    m_level_kits.for_each_placed_piece(id, [&piece_count](const Scene_root&, const std::shared_ptr<erhe::scene::Mesh>&, const Kit_piece_data&) { ++piece_count; });
    return (piece_count > 0) ? fmt::format("'{}' is the id of a missing shape {} pieces of the open scenes are of", id, piece_count) : std::string{};
}

auto Kit_shape_edits::find_free_id(const std::string& id) const -> std::string
{
    return find_free_kit_shape_id(id, [this](const std::string& other) { return !explain_taken_id(other).empty(); });
}

auto Kit_shape_edits::refuse_new_id(const std::string& id) const -> std::string
{
    const std::string reason = explain_taken_id(id);
    return reason.empty() ? std::string{} : fmt::format("{}; '{}' is free", reason, find_free_id(id));
}

auto Kit_shape_edits::prepare_new_file(const std::string& path) const -> std::string
{
    const std::string    id   = get_kit_shape_file_id(path);
    const Kit_shape_home home = get_kit_shape_home(id);
    if (m_homes.is_in(path, (home == Kit_shape_home::user) ? Kit_shape_home::shipped : Kit_shape_home::user)) {
        if (home == Kit_shape_home::user) {
            return fmt::format("'{}' is the id of a user's shape, whose file is not in {}", id, c_kit_shape_directory);
        }
        const std::string user_id = make_user_kit_shape_id(std::string_view{id}.substr(id.find_last_of('.') + 1)); // npos + 1 is 0
        return fmt::format("the id of a shape in {} starts with '{}'{}", m_homes.get_user_directory(), c_user_kit_shape_prefix, user_id.empty() ? std::string{} : fmt::format("; '{}' is free", find_free_id(user_id)));
    }
    if (m_homes.find_id(path).empty()) {
        return {}; // no kit shape
    }
    if (std::string refusal = refuse_new_id(id); !refusal.empty()) {
        return refusal;
    }
    if ((home == Kit_shape_home::user) && !erhe::file::ensure_directory_exists(std::filesystem::path{m_homes.get_user_directory()})) {
        return fmt::format("the directory of the user shapes, '{}', cannot be made", m_homes.get_user_directory());
    }
    return {};
}

auto Kit_shape_edits::refuse_copy(const std::string_view source_id) const -> std::string
{
    const Kit_shape_definition* const shape = m_library.find(source_id);
    if (shape == nullptr) {
        return m_library.explain_missing_shape(source_id);
    }
    return !shape->file.empty() ? std::string{} : fmt::format("'{}' is made by code; a shape made of a geometry graph can be copied", source_id);
}

auto Kit_shape_edits::create(const std::string& id, const std::string& display_name, const std::string& kit, const std::string& source_id) -> std::string
{
    if (m_homes.get_user_directory().empty()) {
        return "there is no directory for user shapes: the setting is empty or names that of the shipped ones";
    }
    if (std::string refusal = get_hold_reason(); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = refuse_kit_name(kit); !refusal.empty()) {
        return refusal;
    }
    if (display_name.empty()) {
        return "the shape has no name";
    }
    if (std::string refusal = source_id.empty() ? std::string{} : refuse_copy(source_id); !refusal.empty()) {
        return refusal;
    }
    if (const std::shared_ptr<Group_node> source = source_id.empty() ? std::shared_ptr<Group_node>{} : find_open_group(source_id); source && source->holds_unsaved_edits()) {
        return fmt::format("the graph of '{}' holds edits that are not saved; a copy is one of the file", source_id);
    }
    const std::string file = m_homes.get_file(id);
    nlohmann::json    asset;
    if (std::string refusal = make_kit_shape_copy(m_context, source_id.empty() ? std::string{c_new_kit_shape_file} : m_homes.get_file(source_id), id, display_name, kit, asset); !refusal.empty()) {
        return refusal;
    }
    std::vector<Geometry_group_reload_result> results;
    if (std::string refusal = save_geometry_group_file(m_context, file, asset, results); !refusal.empty()) {
        return refusal;
    }
    m_saved_ids.erase(id);
    Kit_graph_shape shape;
    std::string     refusal = read_kit_shape_file(m_context, file, c_kit_shape_instance_limit, shape);
    put_in_use(id, make_state(id, nullptr, std::move(shape), std::move(refusal), {})); // no undo entry: the file stays
    m_made_instances.reset();
    return edit(id);
}

auto Kit_shape_edits::refuse_delete(const std::string& id) const -> std::string
{
    if (get_kit_shape_home(id) != Kit_shape_home::user) {
        return fmt::format("'{}' is shipped with the editor", id);
    }
    if ((m_library.find(id) == nullptr) && (m_library.find_failed_shape(id) == nullptr)) {
        return m_library.explain_missing_shape(id);
    }
    std::size_t piece_count = 0;
    m_level_kits.for_each_placed_piece(id, [&piece_count](const Scene_root&, const std::shared_ptr<erhe::scene::Mesh>&, const Kit_piece_data&) { ++piece_count; });
    return (piece_count > 0) ? fmt::format("{} pieces of the open scenes are of it: replace or delete them first", piece_count) : std::string{};
}

auto Kit_shape_edits::refuse_open_graph(const std::string& id) const -> std::string
{
    bool is_open      = false;
    bool holds_edits  = false;
    for_each_open_geometry_group_file([this, &id, &is_open, &holds_edits](Group_node& group) {
        if (m_homes.find_id(group.get_path()) == id) {
            is_open     = true;
            holds_edits = holds_edits || group.holds_unsaved_edits();
        }
    });
    return
        holds_edits ? std::string{"its graph holds edits that are not saved: save it and leave it first"} :
        is_open     ? std::string{"its graph is open in a Geometry Graph window: leave it first"} : std::string{};
}

auto Kit_shape_edits::delete_shape(const std::string& id) -> std::string
{
    for (std::string refusal : {refuse_delete(id), get_hold_reason()}) {
        if (!refusal.empty()) {
            return refusal;
        }
    }
    const auto graph = m_graphs.find(id);
    if ((graph != m_graphs.end()) && (m_context.geometry_graph_window != nullptr) && (m_context.geometry_graph_window->get_target() == graph->second)) {
        m_context.geometry_graph_window->set_target({}); // saves the edits, which the undo then gives back
    }
    if (std::string refusal = refuse_open_graph(id); !refusal.empty()) {
        return refusal;
    }
    check_saved_files();
    const std::shared_ptr<Operation> operation = std::make_shared<Kit_shape_delete_operation>(id, m_homes.get_file(id), Kit_shape_state{get_state(id)});
    return (m_context.operation_stack->execute_now(operation) == Operation_outcome::refused) ? operation->get_error() : std::string{};
}

void Kit_shape_edits::take_out_of_use(const std::string& id, const std::weak_ptr<const bool>& hold)
{
    if (m_drag->is_live_of(id)) {
        m_drag->revert();
    }
    const Kit_shape_definition* const old_shape = m_library.find(id);
    m_library.remove_shape(id);
    m_states.erase(id);
    m_saved_ids.erase(id);
    m_node_problems.erase(id);
    std::erase_if(m_file_problems, [&id](const Kit_shape_file_problem& problem) { return problem.id == id; });
    m_deleted_ids.insert_or_assign(id, hold);
    m_has_changed_shapes = true;
    m_level_kits.on_shape_deleted(old_shape, id);
}

auto Kit_shape_edits::read_missing(const std::string& id) -> std::string
{
    const std::string file = m_homes.get_file(id);
    std::error_code   error;
    if (file.empty() || !std::filesystem::exists(erhe::file::get_configuration_path(file), error)) {
        return file.empty() ? std::string{"there is no directory for user shapes"} : fmt::format("there is no file '{}'", file);
    }
    return register_file(id);
}

auto Kit_shape_edits::refuse_edit(const std::string_view id) const -> std::string
{
    if (const Kit_shape_definition* const shape = m_library.find(id); shape != nullptr) {
        return !shape->file.empty() ? std::string{} : fmt::format("'{}' is made by code; a shape made of a geometry graph can be edited", id);
    }
    return (m_library.find_failed_shape(id) != nullptr) ? std::string{} : m_library.explain_missing_shape(id);
}

namespace {

[[nodiscard]] auto get_shape_group(const Graph_mesh& graph) -> std::shared_ptr<Group_node>
{
    for (const std::shared_ptr<Geometry_graph_node>& node : graph.nodes()) {
        if (const std::shared_ptr<Group_node> group = std::dynamic_pointer_cast<Group_node>(node); group) {
            return group;
        }
    }
    return {};
}

} // anonymous namespace

void Kit_shape_edits::set_lengths(const Kit_lengths& lengths)
{
    if (m_lengths == lengths) {
        return;
    }
    m_lengths = lengths;
    for (const auto& [id, graph_mesh] : m_graphs) {
        if (const std::shared_ptr<Group_node> group = graph_mesh ? get_shape_group(*graph_mesh) : std::shared_ptr<Group_node>{}; group) {
            group->set_shape_lengths(lengths);
        }
    }
}

auto Kit_shape_edits::edit(const std::string& id) -> std::string
{
    if (std::string refusal = refuse_edit(id); !refusal.empty()) {
        return refusal;
    }
    if (m_context.geometry_graph_window == nullptr) {
        return "there is no Geometry Graph window";
    }
    if ((get_kit_shape_home(id) == Kit_shape_home::shipped) && !is_shipped_writable()) {
        return fmt::format("'{}' cannot be written here; New Shape makes a copy that can be edited", m_homes.get_file(id));
    }
    std::shared_ptr<Graph_mesh>& graph_mesh = m_graphs[id];
    std::shared_ptr<Group_node>  group      = graph_mesh ? get_shape_group(*graph_mesh) : std::shared_ptr<Group_node>{};
    if (!group || !group->is_open()) { // an open one is entered in a window, or holds edits a save refused
        group = std::make_shared<Group_node>(m_context);
        group->read_parameters(nlohmann::json{{"path", m_homes.get_file(id)}});
        for (const std::string* const refusal : {&group->get_definition_error(), &group->get_nested_error()}) {
            if (!refusal->empty()) {
                return *refusal;
            }
        }
        group->set_name(id);
        group->set_shape_lengths(m_lengths);
        graph_mesh = std::make_shared<Graph_mesh>("Kit Shape");
        graph_mesh->set_parameter_preview(m_drag.get());
        Geometry_graph_level{graph_mesh}.insert_node(group);
        m_saved_ids.insert(id); // the file may have changed since it was read
    }
    std::string refusal = m_context.geometry_graph_window->show_entered(graph_mesh, group);
    check_saved_files(); // the version in use knows its nodes before the first edit of them
    return refusal;
}

auto Kit_shape_edits::find_edited_id(const Graph_mesh* const graph_mesh) const -> std::string
{
    const auto i = std::ranges::find_if(m_graphs, [graph_mesh](const auto& entry) { return entry.second.get() == graph_mesh; });
    return ((graph_mesh != nullptr) && (i != m_graphs.end())) ? i->first : std::string{};
}

auto Kit_shape_edits::find_open_group(const std::string& id) const -> std::shared_ptr<Group_node>
{
    std::shared_ptr<Group_node> found;
    for_each_open_geometry_group_file([this, &id, &found](Group_node& group) {
        if (!found && (m_homes.find_id(group.get_path()) == id)) {
            found = std::static_pointer_cast<Group_node>(group.node_from_this());
        }
    });
    return found;
}

auto Kit_shape_edits::get_state(const std::string& id) -> const Kit_shape_state&
{
    if (const auto known = m_states.find(id); known != m_states.end()) {
        return known->second;
    }
    Kit_shape_state                                   state;
    const Kit_shape_definition* const                 shape     = m_library.find(id);
    const std::shared_ptr<Kit_shape_instances_holder> instances = m_library.find_instances(id);
    if ((shape != nullptr) && instances) {
        const std::shared_ptr<Kit_shape_instances> pool = instances->get_instances();
        state.version = std::make_shared<const Kit_shape_version>(Kit_shape_version{
            .definition         = shape,
            .instances          = instances,
            .group              = pool->get_group(),
            .asset_node_indices = pool->get_asset_node_indices(),
            .content_key        = pool->make_content_key(),
            .mesh_revision      = instances->get_mesh_revision(),
            .triangle_budget    = shape->triangle_budget
        });
    } else if (const Kit_failed_shape* const failed = m_library.find_failed_shape(id); failed != nullptr) {
        state.problem = failed->failure;
    }
    return m_states.emplace(id, std::move(state)).first->second;
}

auto Kit_shape_edits::take_mesh_revision(const std::string& id) -> std::uint64_t
{
    return ++m_mesh_revisions[id]; // a shape starts at 0
}

auto Kit_shape_edits::read_graph(const std::string& id, const Group_node& group, Kit_graph_shape& out_shape, std::string& out_problem_node_key) -> std::string
{
    ERHE_PROFILE_FUNCTION();
    std::string                                 refusal;
    const std::shared_ptr<const Embedded_group> entry = make_live_geometry_group_entry(group, refusal);
    if (!entry) {
        return refusal;
    }
    std::optional<std::size_t> problem_node_index;
    refusal = make_kit_file_shape(m_context, m_homes.get_file(id), entry, c_kit_shape_instance_limit, out_shape, &problem_node_index);
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = group.get_subgraph_nodes();
    if (problem_node_index.has_value() && (problem_node_index.value() < nodes.size())) {
        out_problem_node_key = nodes[problem_node_index.value()]->get_content_key();
    }
    return refusal;
}

auto Kit_shape_edits::read_member_names(const Group_node& group) -> std::vector<Kit_shape_member_name>
{
    std::vector<Kit_shape_member_name> names;
    for (const std::shared_ptr<Geometry_graph_node>& node : group.get_subgraph_nodes()) {
        if (const Group_input_node* const input = dynamic_cast<const Group_input_node*>(node.get()); input != nullptr) {
            names.push_back(Kit_shape_member_name{.kind = Kit_shape_member_name::Kind::parameter, .node_key = node->get_content_key(), .name = input->get_group_pin().name});
        } else if (const Connector_node* const connector = dynamic_cast<const Connector_node*>(node.get()); connector != nullptr) {
            names.push_back(Kit_shape_member_name{.kind = Kit_shape_member_name::Kind::connector, .node_key = node->get_content_key(), .name = connector->get_fields().name});
        }
    }
    return names;
}

auto Kit_shape_edits::make_state(const std::string& id, const Group_node* const group, Kit_graph_shape&& shape, std::string&& refusal, std::string&& problem_node_key) -> Kit_shape_state
{
    const std::shared_ptr<const Kit_shape_version>& current  = get_state(id).version;
    std::shared_ptr<const Kit_shape_version>        fallback = m_drag->is_live_of(id) ? m_drag->make_last_good_version() : std::shared_ptr<const Kit_shape_version>{};
    if (!fallback) {
        fallback = current;
    }
    if (!refusal.empty()) {
        return Kit_shape_state{.version = fallback, .problem = std::move(refusal), .problem_node_key = std::move(problem_node_key)};
    }
    const std::shared_ptr<Kit_shape_instances> pool        = shape.instances->get_instances();
    std::string                                content_key = pool->make_content_key();
    std::vector<Kit_shape_member_name> member_names = (group != nullptr) ? read_member_names(*group) : std::vector<Kit_shape_member_name>{};
    if (current && (current->content_key == content_key)) {
        if ((current->asset_node_indices == pool->get_asset_node_indices()) && ((group == nullptr) || (current->member_names == member_names))) {
            return Kit_shape_state{.version = current};
        }
        // The same shape, its nodes at other places among those it does not depend on, or known by other keys.
        Kit_shape_version moved = *current;
        if (group != nullptr) {
            moved.member_names = std::move(member_names);
        }
        moved.group              = pool->get_group();
        moved.asset_node_indices = pool->get_asset_node_indices();
        m_made_instances         = pool;
        return Kit_shape_state{.version = std::make_shared<const Kit_shape_version>(std::move(moved))};
    }
    Kit_shape_version version{
        .group              = pool->get_group(),
        .asset_node_indices = pool->get_asset_node_indices(),
        .member_names       = std::move(member_names),
        .content_key        = std::move(content_key),
        .mesh_revision      = 0,
        .triangle_budget    = shape.definition.triangle_budget
    };
    // What the last step of a drag showed keeps its meshes and thumbnail.
    version.mesh_revision = (m_drag->is_live_of(id) && (current->instances->get_instances()->make_content_key() == version.content_key))
        ? current->instances->get_mesh_revision()
        : take_mesh_revision(id);
    if (current && is_same_kit_shape_declaration(*current->definition, shape.definition)) {
        version.definition = current->definition;
        version.instances  = current->instances;
        m_made_instances   = pool;
    } else {
        version.instances = shape.instances;
        version.instances->set_mesh_revision(version.mesh_revision); // the carry makes brushes before it is in use
        version.definition = m_library.store_graph_shape(std::move(shape));
    }
    return Kit_shape_state{.version = std::make_shared<const Kit_shape_version>(std::move(version))};
}

auto Kit_shape_edits::make_change(const std::string& id, Kit_shape_state&& state) -> std::shared_ptr<Operation>
{
    const Kit_shape_state& current = get_state(id);
    if ((state.version == current.version) && (state.problem == current.problem) && (state.problem_node_key == current.problem_node_key)) {
        return {};
    }
    Kit_shape_renames                       renames;
    std::vector<std::shared_ptr<Operation>> carry;
    if (state.version && current.version && (state.version->definition != current.version->definition)) {
        renames = find_kit_shape_renames(*current.version, *state.version);
        m_level_kits.append_shape_carry(*current.version->definition, *state.version->definition, renames, carry);
    }
    return std::make_shared<Kit_shape_change_operation>(id, Kit_shape_state{current}, std::move(state), std::move(renames), std::move(carry));
}

void Kit_shape_edits::note_graph_edited()
{
    m_is_graph_edited       = true;
    m_are_node_problems_new = true; // a node an undo made anew shows none
}

auto Kit_shape_edits::follow_graph_edits() -> std::shared_ptr<Operation>
{
    if (!std::exchange(m_is_graph_edited, false) || m_is_closing) {
        return {};
    }
    ERHE_PROFILE_FUNCTION();
    std::map<std::string, std::shared_ptr<Group_node>> groups;
    for_each_open_geometry_group_file([this, &groups](Group_node& group) {
        if (const std::string id = m_homes.find_id(group.get_path()); !id.empty() && !m_deleted_ids.contains(id)) {
            groups.emplace(id, std::static_pointer_cast<Group_node>(group.node_from_this()));
        }
    });
    Compound_operation::Parameters parameters;
    for (const auto& [id, group] : groups) {
        m_change_begin = std::chrono::steady_clock::now();
        Kit_graph_shape shape;
        std::string     problem_node_key;
        std::string     refusal = read_graph(id, *group, shape, problem_node_key);
        if (std::shared_ptr<Operation> change = make_change(id, make_state(id, group.get(), std::move(shape), std::move(refusal), std::move(problem_node_key))); change) {
            change->execute(m_context);
            parameters.operations.push_back(std::move(change));
        }
        m_change_begin.reset();
        m_made_instances.reset();
    }
    if (parameters.operations.size() < 2) {
        return parameters.operations.empty() ? std::shared_ptr<Operation>{} : parameters.operations.front();
    }
    return std::make_shared<Compound_operation>(std::move(parameters));
}

void Kit_shape_edits::take_instances(const Kit_shape_version& version)
{
    const std::shared_ptr<Kit_shape_instances> pool = version.instances->get_instances();
    if ((pool->get_group() == version.group) && !pool->has_applied_changes() && (pool->get_instance_count() == c_kit_shape_instance_limit)) {
        return;
    }
    if (m_made_instances && (m_made_instances->get_group() == version.group)) {
        version.instances->swap(m_made_instances);
        return;
    }
    std::string                                refusal;
    const std::shared_ptr<Kit_shape_instances> made = std::make_shared<Kit_shape_instances>(
        m_context, version.group, std::vector<std::size_t>{version.asset_node_indices}, c_kit_shape_instance_limit, refusal
    );
    if (!refusal.empty()) { // a group file it nests is another by now
        log_scene->error("Kit shape '{}' keeps its last graph: {}", version.definition->id, refusal);
        return;
    }
    version.instances->swap(made);
}

void Kit_shape_edits::trim_instances(const Kit_shape_version& version)
{
    std::string                                refusal;
    const std::shared_ptr<Kit_shape_instances> made = std::make_shared<Kit_shape_instances>(
        m_context, version.group, std::vector<std::size_t>{version.asset_node_indices}, 1, refusal
    );
    if (refusal.empty()) {
        version.instances->swap(made);
    }
}

void Kit_shape_edits::put_in_use(const std::string& id, const Kit_shape_state& state, const Kit_shape_renames& renames, const std::function<void()>& change_records)
{
    m_deleted_ids.erase(id);
    const std::chrono::steady_clock::time_point    begin   = m_change_begin.value_or(std::chrono::steady_clock::now());
    const std::shared_ptr<const Kit_shape_version> before  = get_state(id).version;
    const std::shared_ptr<const Kit_shape_version> version = state.version ? state.version : before; // with no shape the last one stays
    if (m_drag->is_live_of(id)) {
        if (version == before) {
            m_drag->revert();
        } else {
            m_drag->forget();
        }
    }
    m_states[id] = Kit_shape_state{.version = version, .problem = state.problem, .problem_node_key = state.problem_node_key};
    if (version != before) {
        const Kit_shape_definition* const old_shape = m_library.find(id);
        take_instances(*version);
        version->instances->set_mesh_revision(version->mesh_revision);
        m_library.set_triangle_budget(*version->definition, version->triangle_budget);
        if (version->definition != old_shape) {
            m_library.put_graph_shape(*version->definition, version->instances);
            if (before) {
                trim_instances(*before);
            }
            if (change_records) {
                m_level_kits.rename_schematic_parameters(id, renames.parameters);
                change_records();
            }
        }
        if ((version->definition == old_shape) && before && (version->mesh_revision == before->mesh_revision)) {
            show_problem(id, state.problem, state.problem_node_key);
            return;
        }
        m_has_changed_shapes = true;
        const double      milliseconds = std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - begin}.count();
        const std::size_t piece_count  = m_level_kits.on_shape_changed(old_shape, *version->definition, &renames);
        log_scene->info("Kit shape '{}' is in use after {:.1f} ms: {} placed pieces take its mesh", id, milliseconds, piece_count);
    }
    if (!state.problem.empty()) {
        log_scene->warn("The graph of kit shape '{}' is not in use: {}", id, state.problem);
    }
    show_problem(id, state.problem, state.problem_node_key);
}

void Kit_shape_edits::show_problem(const std::string& id, const std::string& problem, const std::string& problem_node_key)
{
    const Kit_shape_file_problem* const shown = find_file_problem(m_homes.get_file(id));
    const bool                          is_new = (shown != nullptr) ? (shown->message != problem) : !problem.empty();
    std::erase_if(m_file_problems, [&id](const Kit_shape_file_problem& other) { return other.id == id; });
    m_node_problems.erase(id);
    m_are_node_problems_new = true;
    if (problem.empty()) {
        if (is_new) {
            m_context.app_message_bus->kit_shape_problems_changed.send_message(Kit_shape_problems_changed_message{});
        }
        return;
    }
    if (m_library.find(id) != nullptr) {
        m_file_problems.push_back(Kit_shape_file_problem{.id = id, .file = m_homes.get_file(id), .message = problem});
    } else {
        m_library.add_failed_shape(Kit_failed_shape{.id = id, .file = m_homes.get_file(id), .failure = problem});
    }
    if (!problem_node_key.empty()) {
        m_node_problems.emplace(id, Node_problem{.node_key = problem_node_key, .message = problem});
    }
    if (is_new) {
        m_context.app_message_bus->kit_shape_problems_changed.send_message(Kit_shape_problems_changed_message{});
    }
}

void Kit_shape_edits::show_node_problems()
{
    for_each_open_geometry_group_file([this](Group_node& group) {
        const std::string id = m_homes.find_id(group.get_path());
        if (id.empty()) {
            return;
        }
        const auto problem = m_node_problems.find(id);
        for (const std::shared_ptr<Geometry_graph_node>& node : group.get_subgraph_nodes()) {
            const bool is_of_node = (problem != m_node_problems.end()) && (problem->second.node_key == node->get_content_key());
            node->set_use_problem(is_of_node ? problem->second.message : std::string{});
        }
    });
}

void Kit_shape_edits::on_group_file_saved(const std::string& path)
{
    const std::string id = m_homes.find_id(path);
    if (id.empty()) {
        return;
    }
    if (m_is_closing) {
        Kit_graph_shape shape;
        if (const std::string refusal = read_kit_shape_file(m_context, m_homes.get_file(id), 1, shape); !refusal.empty()) {
            log_scene->warn("Kit shape file '{}' gives no shape, and will not at the next start: {}", path, refusal);
        }
        return;
    }
    m_saved_ids.insert(id); // not here: an undo step that writes the file is not done yet
}

auto Kit_shape_edits::register_file(const std::string& id) -> std::string
{
    ERHE_PROFILE_FUNCTION();
    if (std::string refusal = get_hold_reason(); !refusal.empty()) {
        return refusal;
    }
    m_change_begin = std::chrono::steady_clock::now();
    Kit_graph_shape                   shape;
    std::string                       problem_node_key;
    const std::shared_ptr<Group_node> group   = find_open_group(id);
    std::string                       refusal = group
        ? read_graph(id, *group, shape, problem_node_key)
        : read_kit_shape_file(m_context, m_homes.get_file(id), c_kit_shape_instance_limit, shape);
    Kit_shape_state   state   = make_state(id, group.get(), std::move(shape), std::move(refusal), std::move(problem_node_key));
    const std::string problem = state.problem;
    const std::shared_ptr<const Kit_shape_version>& current = get_state(id).version;
    if ((state.version == current) || (state.version && current && (state.version->mesh_revision == current->mesh_revision))) {
        put_in_use(id, state); // no step to undo
    } else if (const std::shared_ptr<Operation> change = make_change(id, std::move(state)); m_context.operation_stack->execute_now(change) == Operation_outcome::refused) {
        refusal = change->get_error();
    }
    m_change_begin.reset();
    m_made_instances.reset();
    return refusal.empty() ? problem : refusal;
}

auto Kit_shape_edits::get_hold_reason() const -> std::string
{
    const char* const block_reason = m_context.operation_stack->get_undo_block_reason();
    return (block_reason != nullptr) ? std::string{block_reason} : m_context.operation_stack->get_execute_now_refusal();
}

void Kit_shape_edits::check_saved_files()
{
    if (m_saved_ids.empty() || !get_hold_reason().empty()) {
        return;
    }
    const std::set<std::string> ids = std::exchange(m_saved_ids, std::set<std::string>{});
    for (const std::string& id : ids) {
        static_cast<void>(register_file(id)); // logged, and kept for the windows
    }
}

auto Kit_shape_edits::write_graphs_of_scene(const Scene_root& scene_root) -> std::string
{
    ERHE_PROFILE_FUNCTION();
    std::set<std::string> ids;
    m_level_kits.collect_named_shapes(scene_root, ids);
    std::string warnings;
    for (const std::string& id : ids) {
        const auto known = m_states.find(id);
        if ((known == m_states.end()) || !known->second.version) {
            continue; // no graph of it was looked at
        }
        const std::string content_key = known->second.version->content_key;
        const std::string file        = m_homes.get_file(id);
        const auto        is_of_file  = [this, &content_key, &file]() {
            Kit_graph_shape shape;
            return read_kit_shape_file(m_context, file, 1, shape).empty() && (shape.instances->get_instances()->make_content_key() == content_key);
        };
        if (is_of_file()) {
            continue;
        }
        std::shared_ptr<Group_node> edited;
        for_each_open_geometry_group_file([this, &id, &edited](Group_node& group) {
            if (!edited && group.holds_unsaved_edits() && (m_homes.find_id(group.get_path()) == id)) {
                edited = std::static_pointer_cast<Group_node>(group.node_from_this());
            }
        });
        std::string refusal = known->second.problem; // a file of it would give no shape
        if (refusal.empty()) {
            refusal = edited ? save_geometry_group_edits(m_context, *edited) : std::string{"it was changed or undone since the shape in use was read"};
        }
        if (refusal.empty() && !is_of_file()) {
            refusal = "the saved graph is of another version";
        }
        if (!refusal.empty()) {
            const std::string warning = fmt::format("the scene's pieces of '{}' are of a version its file does not have: {}", id, refusal);
            warnings += warnings.empty() ? warning : fmt::format("; {}", warning);
        }
    }
    return warnings;
}

void Kit_shape_edits::update()
{
    m_drag->update();
    check_saved_files();
    if (std::exchange(m_are_node_problems_new, false)) {
        show_node_problems();
    }
}

auto Kit_shape_edits::get_waiting_count() const -> std::size_t
{
    return m_drag->get_waiting_piece_count() + (get_hold_reason().empty() ? m_saved_ids.size() : 0) + (m_are_node_problems_new ? 1 : 0);
}

auto Kit_shape_edits::get_file_problems() const -> const std::vector<Kit_shape_file_problem>&
{
    return m_file_problems;
}

auto Kit_shape_edits::find_file_problem(const std::string_view file) const -> const Kit_shape_file_problem*
{
    const std::vector<Kit_shape_file_problem>::const_iterator i = std::ranges::find(m_file_problems, file, &Kit_shape_file_problem::file);
    return (i != m_file_problems.end()) ? &*i : nullptr;
}

auto Kit_shape_edits::has_changed_shapes() const -> bool
{
    return m_has_changed_shapes;
}

void Kit_shape_edits::begin_close()
{
    m_is_closing = true;
}

void Kit_shape_edits::for_each_graph(const std::function<void(const std::shared_ptr<Graph_mesh>& graph_mesh)>& visit) const
{
    for (const auto& [id, graph_mesh] : m_graphs) {
        if (graph_mesh) {
            visit(graph_mesh);
        }
    }
}

void Kit_shape_edits::close()
{
    for (const auto& [id, graph_mesh] : m_graphs) {
        if (graph_mesh) {
            graph_mesh->set_parameter_preview(nullptr);
            if (!m_deleted_ids.contains(id)) {
                write_geometry_group_file_edits(m_context, graph_mesh->nodes());
            }
        }
    }
    m_graphs.clear();
}

} // namespace editor
