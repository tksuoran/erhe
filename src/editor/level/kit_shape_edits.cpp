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
#include "level/kit_shape_files.hpp"
#include "level/kit_shape_instances.hpp"
#include "level/kit_shape_library.hpp"
#include "level/level_kits.hpp"
#include "scene/scene_root.hpp"

#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <utility>

namespace editor {

namespace {

// As the startup names them, so that a definition states one path however it was made.
[[nodiscard]] auto get_file(const std::string_view id) -> std::string
{
    return fmt::format("{}/{}.json", c_kit_shape_directory, id);
}

} // anonymous namespace

Kit_shape_edits::Kit_shape_edits(App_context& context, Level_kits& level_kits, Kit_shape_library& library)
    : m_context   {context}
    , m_level_kits{level_kits}
    , m_library   {library}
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
        Geometry_graph_level{graph_mesh}.insert_node(group);
    }
    return m_context.geometry_graph_window->show_entered(graph_mesh, group);
}

void Kit_shape_edits::on_group_file_saved(const std::string& path)
{
    const std::string id = get_kit_shape_file_id(path);
    if (make_geometry_group_file_key(get_file(id)) == make_geometry_group_file_key(path)) {
        static_cast<void>(register_file(id)); // logged, and kept for the windows
    }
}

auto Kit_shape_edits::register_file(const std::string& id) -> std::string
{
    ERHE_PROFILE_FUNCTION();
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    const std::string file = get_file(id);
    Kit_graph_shape   shape;
    std::string       refusal = read_kit_shape_file(m_context, file, c_kit_shape_instance_limit, shape);
    if (m_is_closing) {
        if (!refusal.empty()) {
            log_scene->warn("Kit shape file '{}' gives no shape, and will not at the next start: {}", file, refusal);
        }
        return refusal;
    }
    const Kit_shape_definition* const old_shape = m_library.find(id);
    if (refusal.empty()) {
        refusal = refuse_placed_pieces(shape.definition);
    }
    if (refusal.empty()) {
        const std::shared_ptr<Kit_shape_instances_holder> instances = m_library.find_instances(id);
        const std::uint64_t                               revision  = (instances ? instances->get_mesh_revision() : 0) + 1;
        if ((old_shape != nullptr) && instances && is_same_kit_shape_declaration(*old_shape, shape.definition)) {
            instances->swap(shape.instances->get_instances());
            instances->set_mesh_revision(revision);
        } else {
            shape.instances->set_mesh_revision(revision);
            refusal = m_library.add_graph_shape(std::move(shape));
        }
    }
    std::erase_if(m_file_problems, [&id](const Kit_shape_file_problem& problem) { return problem.id == id; });
    if (!refusal.empty()) {
        log_scene->warn("Kit shape file '{}' is not in use: {}", file, refusal);
        if (old_shape != nullptr) {
            m_file_problems.push_back(Kit_shape_file_problem{.id = id, .file = file, .message = refusal});
        } else {
            m_library.add_failed_shape(Kit_failed_shape{.id = id, .file = file, .failure = refusal});
        }
        return refusal;
    }
    m_has_changed_shapes = true;
    const double      milliseconds = std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - begin}.count();
    const std::size_t piece_count  = m_level_kits.on_shape_changed(old_shape, *m_library.find(id));
    log_scene->info("Kit shape file '{}' is in use after {:.1f} ms: {} placed pieces take its mesh", file, milliseconds, piece_count);
    return {};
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
            write_geometry_group_file_edits(m_context, graph_mesh->nodes());
        }
    }
    m_graphs.clear();
}

} // namespace editor
