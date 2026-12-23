#include "level/kit_shape_edits.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_level.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "level/kit_graph_shape.hpp"
#include "level/kit_piece.hpp"
#include "level/kit_shape_drag.hpp"
#include "level/kit_shape_files.hpp"
#include "level/kit_shape_instances.hpp"
#include "level/kit_shape_library.hpp"
#include "level/level_kits.hpp"
#include "operations/compound_operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"

#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace editor {

namespace {

// As the startup names them, so that a definition states one path however it was made.
[[nodiscard]] auto get_file(const std::string_view id) -> std::string
{
    return fmt::format("{}/{}.json", c_kit_shape_directory, id);
}

// The shape a group file is of by its place; empty: of none.
[[nodiscard]] auto find_shape_id(const std::string& path) -> std::string
{
    const std::string id = get_kit_shape_file_id(path);
    return (make_geometry_group_file_key(get_file(id)) == make_geometry_group_file_key(path)) ? id : std::string{};
}

} // anonymous namespace

Kit_shape_edits::Kit_shape_edits(App_context& context, Level_kits& level_kits, Kit_shape_library& library)
    : m_context   {context}
    , m_level_kits{level_kits}
    , m_library   {library}
    , m_drag      {std::make_unique<Kit_shape_drag>(context, *this)}
{
}

Kit_shape_edits::~Kit_shape_edits() noexcept = default;

auto Kit_shape_edits::refuse_edit(const std::string_view id) const -> std::string
{
    if (const Kit_shape_definition* const shape = m_library.find(id); shape != nullptr) {
        return !shape->file.empty() ? std::string{} : fmt::format("'{}' is made by code; a shape made of a geometry graph can be edited", id);
    }
    return (m_library.find_failed_shape(id) != nullptr) ? std::string{} : m_library.explain_missing_shape(id);
}

auto Kit_shape_edits::edit(const std::string& id) -> std::string
{
    if (std::string refusal = refuse_edit(id); !refusal.empty()) {
        return refusal;
    }
    if (m_context.geometry_graph_window == nullptr) {
        return "there is no Geometry Graph window";
    }
    std::shared_ptr<Graph_mesh>& graph_mesh = m_graphs[id];
    const auto get_group = [](const Graph_mesh& graph) -> std::shared_ptr<Group_node> {
        for (const std::shared_ptr<Geometry_graph_node>& node : graph.nodes()) {
            if (const std::shared_ptr<Group_node> group = std::dynamic_pointer_cast<Group_node>(node); group) {
                return group;
            }
        }
        return {};
    };
    std::shared_ptr<Group_node> group = graph_mesh ? get_group(*graph_mesh) : std::shared_ptr<Group_node>{};
    if (!group || !group->is_open()) { // an open one is entered in a window, or holds edits a save refused
        group = std::make_shared<Group_node>(m_context);
        group->read_parameters(nlohmann::json{{"path", get_file(id)}});
        for (const std::string* const refusal : {&group->get_definition_error(), &group->get_nested_error()}) {
            if (!refusal->empty()) {
                return *refusal;
            }
        }
        group->set_name(id);
        graph_mesh = std::make_shared<Graph_mesh>("Kit Shape");
        graph_mesh->set_parameter_preview(m_drag.get());
        Geometry_graph_level{graph_mesh}.insert_node(group);
        m_saved_ids.insert(id); // the file may have changed since it was read
    }
    return m_context.geometry_graph_window->show_entered(graph_mesh, group);
}

auto Kit_shape_edits::find_edited_id(const Graph_mesh* const graph_mesh) const -> std::string
{
    const auto i = std::ranges::find_if(m_graphs, [graph_mesh](const auto& entry) { return entry.second.get() == graph_mesh; });
    return ((graph_mesh != nullptr) && (i != m_graphs.end())) ? i->first : std::string{};
}

auto Kit_shape_edits::find_open_group(const std::string& id) const -> std::shared_ptr<Group_node>
{
    std::shared_ptr<Group_node> found;
    for_each_open_geometry_group_file([&id, &found](Group_node& group) {
        if (!found && (find_shape_id(group.get_path()) == id)) {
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
            .mesh_revision      = instances->get_mesh_revision()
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
    refusal = make_kit_file_shape(m_context, get_file(id), entry, c_kit_shape_instance_limit, out_shape, &problem_node_index);
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = group.get_subgraph_nodes();
    if (problem_node_index.has_value() && (problem_node_index.value() < nodes.size())) {
        out_problem_node_key = nodes[problem_node_index.value()]->get_content_key();
    }
    return refusal;
}

auto Kit_shape_edits::make_state(const std::string& id, Kit_graph_shape&& shape, std::string&& refusal, std::string&& problem_node_key) -> Kit_shape_state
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
    if (current && (current->content_key == content_key)) {
        if (current->asset_node_indices == pool->get_asset_node_indices()) {
            return Kit_shape_state{.version = current};
        }
        // The same shape, its nodes at other places among those it does not depend on.
        Kit_shape_version moved = *current;
        moved.group              = pool->get_group();
        moved.asset_node_indices = pool->get_asset_node_indices();
        m_made_instances         = pool;
        return Kit_shape_state{.version = std::make_shared<const Kit_shape_version>(std::move(moved))};
    }
    Kit_shape_version version{
        .group              = pool->get_group(),
        .asset_node_indices = pool->get_asset_node_indices(),
        .content_key        = std::move(content_key),
        .mesh_revision      = 0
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
        refusal = refuse_placed_pieces(shape.definition);
        if (refusal.empty()) {
            version.instances  = shape.instances;
            version.definition = m_library.store_graph_shape(std::move(shape), refusal);
        }
        if (!refusal.empty()) {
            return Kit_shape_state{.version = fallback, .problem = std::move(refusal)};
        }
    }
    return Kit_shape_state{.version = std::make_shared<const Kit_shape_version>(std::move(version))};
}

auto Kit_shape_edits::make_change(const std::string& id, Kit_shape_state&& state) -> std::shared_ptr<Operation>
{
    const Kit_shape_state& current = get_state(id);
    if ((state.version == current.version) && (state.problem == current.problem) && (state.problem_node_key == current.problem_node_key)) {
        return {};
    }
    return std::make_shared<Kit_shape_change_operation>(id, Kit_shape_state{current}, std::move(state));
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
    for_each_open_geometry_group_file([&groups](Group_node& group) {
        if (const std::string id = find_shape_id(group.get_path()); !id.empty()) {
            groups.emplace(id, std::static_pointer_cast<Group_node>(group.node_from_this()));
        }
    });
    Compound_operation::Parameters parameters;
    for (const auto& [id, group] : groups) {
        m_change_begin = std::chrono::steady_clock::now();
        Kit_graph_shape shape;
        std::string     problem_node_key;
        std::string     refusal = read_graph(id, *group, shape, problem_node_key);
        if (std::shared_ptr<Operation> change = make_change(id, make_state(id, std::move(shape), std::move(refusal), std::move(problem_node_key))); change) {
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

void Kit_shape_edits::put_in_use(const std::string& id, const Kit_shape_state& state)
{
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
        if (version->definition != old_shape) {
            m_library.put_graph_shape(*version->definition, version->instances);
        }
        if ((version->definition == old_shape) && before && (version->mesh_revision == before->mesh_revision)) {
            show_problem(id, state.problem, state.problem_node_key);
            return;
        }
        m_has_changed_shapes = true;
        const double      milliseconds = std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - begin}.count();
        const std::size_t piece_count  = m_level_kits.on_shape_changed(old_shape, *version->definition);
        log_scene->info("Kit shape '{}' is in use after {:.1f} ms: {} placed pieces take its mesh", id, milliseconds, piece_count);
    }
    if (!state.problem.empty()) {
        log_scene->warn("The graph of kit shape '{}' is not in use: {}", id, state.problem);
    }
    show_problem(id, state.problem, state.problem_node_key);
}

void Kit_shape_edits::show_problem(const std::string& id, const std::string& problem, const std::string& problem_node_key)
{
    std::erase_if(m_file_problems, [&id](const Kit_shape_file_problem& other) { return other.id == id; });
    m_node_problems.erase(id);
    m_are_node_problems_new = true;
    if (problem.empty()) {
        return;
    }
    if (m_library.find(id) != nullptr) {
        m_file_problems.push_back(Kit_shape_file_problem{.id = id, .file = get_file(id), .message = problem});
    } else {
        m_library.add_failed_shape(Kit_failed_shape{.id = id, .file = get_file(id), .failure = problem});
    }
    if (!problem_node_key.empty()) {
        m_node_problems.emplace(id, Node_problem{.node_key = problem_node_key, .message = problem});
    }
}

void Kit_shape_edits::show_node_problems()
{
    for_each_open_geometry_group_file([this](Group_node& group) {
        const std::string id = find_shape_id(group.get_path());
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
    const std::string id = find_shape_id(path);
    if (id.empty()) {
        return;
    }
    if (m_is_closing) {
        Kit_graph_shape shape;
        if (const std::string refusal = read_kit_shape_file(m_context, get_file(id), 1, shape); !refusal.empty()) {
            log_scene->warn("Kit shape file '{}' gives no shape, and will not at the next start: {}", path, refusal);
        }
        return;
    }
    m_saved_ids.insert(id); // not here: an undo step that writes the file is not done yet
}

auto Kit_shape_edits::register_file(const std::string& id) -> std::string
{
    ERHE_PROFILE_FUNCTION();
    m_change_begin = std::chrono::steady_clock::now();
    Kit_graph_shape                   shape;
    std::string                       problem_node_key;
    const std::shared_ptr<Group_node> group   = find_open_group(id);
    std::string                       refusal = group
        ? read_graph(id, *group, shape, problem_node_key)
        : read_kit_shape_file(m_context, get_file(id), c_kit_shape_instance_limit, shape);
    Kit_shape_state   state   = make_state(id, std::move(shape), std::move(refusal), std::move(problem_node_key));
    const std::string problem = state.problem;
    if (state.version == get_state(id).version) {
        put_in_use(id, state); // no step to undo
    } else if (const std::shared_ptr<Operation> change = make_change(id, std::move(state)); m_context.operation_stack->execute_now(change) == Operation_outcome::refused) {
        refusal = change->get_error();
    }
    m_change_begin.reset();
    m_made_instances.reset();
    return refusal.empty() ? problem : refusal;
}

void Kit_shape_edits::check_saved_files()
{
    if (m_saved_ids.empty() || !m_context.operation_stack->get_execute_now_refusal().empty()) {
        return;
    }
    const std::set<std::string> ids = std::exchange(m_saved_ids, std::set<std::string>{});
    for (const std::string& id : ids) {
        static_cast<void>(register_file(id)); // logged, and kept for the windows
    }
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
    return m_drag->get_waiting_piece_count() + m_saved_ids.size() + (m_are_node_problems_new ? 1 : 0);
}

auto Kit_shape_edits::refuse_placed_pieces(const Kit_shape_definition& new_shape) const -> std::string
{
    std::map<std::string, std::string> problems; // by parameter text: many pieces share one
    std::size_t                        count = 0;
    std::string                        first;
    m_level_kits.for_each_placed_piece(new_shape.id, [&](const Scene_root& scene_root, const std::shared_ptr<erhe::scene::Mesh>& mesh, const Kit_piece_data& record) {
        const auto [i, is_new] = problems.try_emplace(record.parameters);
        if (is_new) {
            // One that keeps its loaded mesh already has nothing to lose.
            Kit_parameter_values values;
            if (read_kit_piece_record(m_library, record.shape, record.parameters, values).empty()) {
                i->second = read_kit_parameters_text(new_shape, record.parameters, values);
            }
        }
        const std::size_t slot_count = mesh->get_primitives().size();
        const Kit_shape_definition* const old_shape = m_library.find(new_shape.id);
        const bool loses_slots = (old_shape != nullptr) && (slot_count == old_shape->material_slots.size()) && (slot_count != new_shape.material_slots.size());
        if (i->second.empty() && !loses_slots) {
            return;
        }
        ++count;
        if (first.empty()) {
            first = fmt::format(
                "'{}' in scene '{}': {}", mesh->get_name(), scene_root.get_name(),
                !i->second.empty() ? i->second : fmt::format("it has {} material slots, the file's shape {}", slot_count, new_shape.material_slots.size())
            );
        }
    });
    return (count == 0)
        ? std::string{}
        : fmt::format("{} placed pieces do not fit the changed parameters or slots, and keep the shape in use. The first is {}", count, first);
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

void Kit_shape_edits::close()
{
    m_is_closing = true;
    for (const auto& [id, graph_mesh] : m_graphs) {
        if (graph_mesh) {
            graph_mesh->set_parameter_preview(nullptr);
            write_geometry_group_file_edits(m_context, graph_mesh->nodes());
        }
    }
    m_graphs.clear();
}

} // namespace editor
