#include "level/kit_shape_drag.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_services.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "level/kit_graph_shape.hpp"
#include "level/kit_piece.hpp"
#include "level/kit_shape_change.hpp"
#include "level/kit_shape_edits.hpp"
#include "level/kit_shape_instances.hpp"
#include "level/kit_shape_member.hpp"
#include "level/level_kits.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"

#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/camera.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <utility>

namespace editor {

namespace {

// The time the pieces of one step get in a frame; one brush is made in any case.
constexpr std::chrono::microseconds c_step_budget{3000};

// Nodes that state the shape's declaration, or have pins their parameters make: a change is of more than their values.
constexpr std::string_view c_structural_types[] = {
    "group", "group_input", "group_output", "expression", c_shape_output_type, c_connector_node_type, c_handle_node_type, c_supply_node_type
};

constexpr const char* c_name_keys[] = {"name", "connector"};

// A step changes meshes and makes brushes, which waits for the next frame's prepare phase while windows are drawn.
void run_outside_windows(App_context& context, std::function<void()>&& function)
{
    if (context.imgui_windows->is_iterating()) {
        context.imgui_windows->queue(std::move(function));
    } else {
        function();
    }
}

} // anonymous namespace

Kit_shape_drag::Kit_shape_drag(App_context& context, Kit_shape_edits& edits)
    : m_context{context}
    , m_edits  {edits}
{
}

Kit_shape_drag::~Kit_shape_drag() noexcept = default;

void Kit_shape_drag::step(const std::shared_ptr<Geometry_graph_node>& node)
{
    run_outside_windows(
        m_context,
        [this, node]() {
            if (!node->is_parameter_gesture_live() || !m_edits.get_hold_reason().empty()) {
                return;
            }
            m_context.level_kits->show_value_step(
                Kit_value_drag{
                    .scene_root = nullptr,
                    .source     = node,
                    .is_lost    = [node]() { return node->take_lost_widget(); },
                    .on_cancel  = [this, node]() { revert(); node->take_back_parameters(); },
                    .run_step   = [this, node]() { return run_step(node); }
                }
            );
        }
    );
}

void Kit_shape_drag::end(const std::shared_ptr<Geometry_graph_node>& node)
{
    run_outside_windows(
        m_context,
        [this, node, parameters = node->get_committed_parameters()]() {
            static_cast<void>(m_context.level_kits->take_back_value_drag(*node));
            if (node->dump_parameters() == parameters) {
                revert();
            } // else the caller's entry follows, and what shows stays until then
        }
    );
}

void Kit_shape_drag::commit(const std::shared_ptr<Geometry_graph_node>& node, std::string&& before_parameters, std::string&& after_parameters)
{
    run_outside_windows(
        m_context,
        [this, node, before = std::move(before_parameters), after = std::move(after_parameters)]() mutable {
            static_cast<void>(m_context.level_kits->take_back_value_drag(*node));
            const Operation_outcome outcome = m_context.geometry_graph_services->record_applied(node->make_parameter_operation(std::move(before), std::move(after)));
            if (outcome != Operation_outcome::deferred) {
                revert(); // refused, or the shape is the same with it: a change has forgotten the drag
            }
        }
    );
}

void Kit_shape_drag::begin(const std::shared_ptr<Geometry_graph_node>& node)
{
    revert(); // one whose entry never came
    const std::string id = m_edits.find_edited_id(node->get_owning_graph_mesh().get());
    if (id.empty()) {
        return;
    }
    const std::shared_ptr<Group_node> group = m_edits.find_open_group(id);
    const Kit_shape_state&            state = m_edits.get_state(id);
    if (!group || !state.version) {
        return;
    }
    m_is_live          = true;
    m_id               = id;
    m_node             = node;
    m_start            = state.version;
    m_holder           = state.version->instances;
    m_start_instances  = m_holder->get_instances();
    m_start_parameters = nlohmann::json::parse(node->get_committed_parameters());
    m_good_parameters  = m_start_parameters;
    m_is_refused       = false;
    m_node_index.reset();
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = group->get_subgraph_nodes();
    const std::ptrdiff_t                                     index = std::ranges::find(nodes, node) - nodes.begin();
    const bool is_structural = std::ranges::find(c_structural_types, node->get_factory_type_name()) != std::ranges::end(c_structural_types);
    if (state.problem.empty() && !is_structural && (index < std::ssize(nodes))) { // with a problem the instances are of another graph
        m_node_index = static_cast<std::size_t>(index);
    }
    collect_pieces();
}

void Kit_shape_drag::collect_pieces()
{
    class View
    {
    public:
        const Scene_root* scene_root;
        glm::mat4         clip_from_world;
    };
    std::vector<View> views;
    for (const std::shared_ptr<Viewport_scene_view>& view : m_context.scene_views->get_viewport_scene_views()) {
        const std::shared_ptr<erhe::scene::Camera> camera = view->get_camera();
        const std::shared_ptr<Scene_root>          scene  = view->get_scene_root();
        if (camera && scene) {
            views.push_back(View{
                scene.get(),
                camera->projection_transforms(view->get_camera_viewport(), view->get_reverse_depth(), view->get_depth_range(), view->get_conventions()).clip_from_world.get_matrix()
            });
        }
    }
    m_context.level_kits->for_each_placed_piece(m_id, [this, &views](const Scene_root& scene_root, const std::shared_ptr<erhe::scene::Mesh>& mesh, const Kit_piece_data&) {
        const glm::vec4 position = glm::vec4{glm::vec3{mesh->position_in_world()}, 1.0f};
        const bool is_in_view = std::ranges::any_of(views, [&scene_root, &position](const View& view) {
            const glm::vec4 clip = view.clip_from_world * position;
            const float     edge = clip.w * 1.2f; // the origin of a piece in part in the view may be outside
            return (view.scene_root == &scene_root) && (clip.w > 0.0f) && (std::abs(clip.x) <= edge) && (std::abs(clip.y) <= edge);
        });
        const bool is_rest = is_surface_attached_to_parent(*mesh) || std::ranges::any_of(mesh->get_children(), [](const std::shared_ptr<erhe::Hierarchy>& child) {
            const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(child.get());
            return (node != nullptr) && is_surface_attached_to_parent(*node);
        });
        m_ranks[mesh->is_selected() ? 0 : (is_in_view ? 1 : 2)].pieces.push_back(Piece{.mesh = mesh, .before = {}, .is_rest = is_rest});
    });
    for (Rank& rank : m_ranks) {
        std::ranges::stable_partition(rank.pieces, &Piece::is_rest);
    }
}

auto Kit_shape_drag::run_step(const std::shared_ptr<Geometry_graph_node>& node) -> std::shared_ptr<Operation>
{
    ERHE_PROFILE_FUNCTION();
    if (!m_is_live) {
        begin(node);
        if (!m_is_live) {
            return {};
        }
    }
    if (m_is_follow_alone) {
        return m_context.level_kits->follow_shape_step(m_id);
    }
    std::string        problem;
    std::string        problem_node_key;
    const Content_step content = show_content(*node, problem, problem_node_key);
    m_is_refused = (content == Content_step::refused);
    m_edits.show_problem(m_id, problem, problem_node_key);
    if (content == Content_step::changed) {
        m_holder->set_mesh_revision(m_edits.take_mesh_revision(m_id));
        m_context.level_kits->announce_shape_change(m_start->definition, *m_start->definition);
        m_waiting_rest_count = 0;
        for (Rank& rank : m_ranks) {
            rank.waiting          = rank.pieces.size();
            m_waiting_rest_count += static_cast<std::size_t>(std::ranges::count_if(rank.pieces, &Piece::is_rest));
        }
        static_cast<void>(show_pieces()); // the follow below is of what shows now
        m_has_stepped = true;
    }
    return m_context.level_kits->follow_shape_step(m_id);
}

auto Kit_shape_drag::show_content(const Geometry_graph_node& node, std::string& out_problem, std::string& out_problem_node_key) -> Content_step
{
    nlohmann::json parameters = nlohmann::json::object();
    node.write_parameters(parameters);
    if (!m_node_index.has_value()) {
        return swap_instances(parameters, out_problem, out_problem_node_key);
    }
    if (parameters == m_good_parameters) {
        return Content_step::unchanged;
    }
    return apply_parameters(parameters, out_problem, out_problem_node_key);
}

void Kit_shape_drag::give_parameters(const nlohmann::json& parameters)
{
    m_start_instances->apply([this, &parameters](const Kit_shape_instances::Find_node& find_node) {
        if (Geometry_graph_node* const node = find_node(m_node_index.value()); node != nullptr) {
            node->read_parameters(parameters);
            node->mark_dirty();
        }
    });
}

auto Kit_shape_drag::apply_parameters(const nlohmann::json& parameters, std::string& out_problem, std::string& out_problem_node_key) -> Content_step
{
    const std::vector<std::size_t>& indices = m_start_instances->get_asset_node_indices();
    if (std::ranges::find(indices, m_node_index.value()) == indices.end()) {
        return Content_step::unchanged; // the shape does not depend on the node
    }
    give_parameters(parameters);
    const Kit_lengths          lengths;
    const Kit_parameter_values values = make_default_values(*m_start->definition, lengths.module, lengths.wall_height);
    if (const std::string refusal = values.validate(); !refusal.empty()) {
        const std::optional<std::size_t>  problem_index = m_holder->evaluate(get_kit_detail_values(values))->problem_node_index;
        const std::shared_ptr<Group_node> group         = m_edits.find_open_group(m_id);
        if (problem_index.has_value() && group && (problem_index.value() < group->get_subgraph_nodes().size())) {
            out_problem_node_key = group->get_subgraph_nodes()[problem_index.value()]->get_content_key();
        }
        out_problem = refusal;
        give_parameters(m_good_parameters);
        return Content_step::refused;
    }
    m_good_parameters = parameters;
    return Content_step::changed;
}

auto Kit_shape_drag::swap_instances(const nlohmann::json& parameters, std::string& out_problem, std::string& out_problem_node_key) -> Content_step
{
    const std::shared_ptr<Group_node> group = m_edits.find_open_group(m_id);
    // A name that is typed changes the declaration, which the release does; a connector's is kept for ever once instances have it.
    const bool is_renamed = std::ranges::any_of(c_name_keys, [this, &parameters](const char* const key) {
        return parameters.value(key, nlohmann::json{}) != m_start_parameters.value(key, nlohmann::json{});
    });
    if (!group || is_renamed) {
        return Content_step::unchanged;
    }
    Kit_graph_shape shape;
    out_problem = m_edits.read_graph(m_id, *group, shape, out_problem_node_key);
    if (!out_problem.empty()) {
        return Content_step::refused;
    }
    shape.definition.triangle_budget = m_start->definition->triangle_budget; // of the default values, which the release counts again
    if (!is_same_kit_shape_declaration(*m_start->definition, shape.definition)) {
        return Content_step::unchanged;
    }
    const std::shared_ptr<Kit_shape_instances> instances = shape.instances->get_instances();
    if (instances->make_content_key() == m_holder->get_instances()->make_content_key()) {
        return Content_step::unchanged;
    }
    m_holder->swap(instances);
    return Content_step::changed;
}

auto Kit_shape_drag::show_pieces() -> Rest_step
{
    const std::size_t                           rest_count = m_waiting_rest_count;
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    bool                                        made  = false;
    std::size_t                                 count = 0;
    for (Rank& rank : m_ranks) {
        while (rank.waiting > 0) {
            if (made && ((std::chrono::steady_clock::now() - begin) > c_step_budget)) {
                return ((rest_count > 0) && (m_waiting_rest_count == 0)) ? Rest_step::complete : Rest_step::as_followed;
            }
            Piece& piece = rank.pieces[rank.next % rank.pieces.size()];
            std::vector<erhe::scene::Mesh_primitive> before = piece.before.has_value() ? std::vector<erhe::scene::Mesh_primitive>{} : piece.mesh->get_primitives();
            if (m_context.level_kits->show_shape_step(piece.mesh) && !piece.before.has_value()) {
                piece.before = std::move(before);
            }
            made = true;
            ++count;
            ++rank.next;
            --rank.waiting;
            m_waiting_rest_count -= piece.is_rest ? 1 : 0;
        }
    }
    log_scene->trace(
        "Kit shape '{}': the last {} pieces show the step in {:.3f} ms", m_id, count,
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count()
    );
    return (rest_count > 0) ? Rest_step::complete : Rest_step::as_followed;
}

void Kit_shape_drag::update()
{
    if (std::exchange(m_has_stepped, false) || (get_waiting_piece_count() == 0)) {
        return;
    }
    if (show_pieces() == Rest_step::complete) {
        m_is_follow_alone = true;
        m_context.level_kits->repeat_value_step(*m_node); // the step followed the meshes these had then
        m_is_follow_alone = false;
    }
}

auto Kit_shape_drag::get_waiting_piece_count() const -> std::size_t
{
    std::size_t count = 0;
    for (const Rank& rank : m_ranks) {
        count += rank.waiting;
    }
    return count;
}

auto Kit_shape_drag::is_live_of(const std::string& id) const -> bool
{
    return m_is_live && (m_id == id);
}

auto Kit_shape_drag::make_last_good_version() const -> std::shared_ptr<const Kit_shape_version>
{
    const std::shared_ptr<Kit_shape_instances> instances = m_holder->get_instances();
    std::string                                key       = instances->make_content_key();
    if (!m_is_refused || (key == m_start->content_key)) {
        return {};
    }
    return std::make_shared<const Kit_shape_version>(Kit_shape_version{
        .definition         = m_start->definition,
        .instances          = m_holder,
        .group              = instances->make_current_group(),
        .asset_node_indices = instances->get_asset_node_indices(),
        .content_key        = std::move(key),
        .mesh_revision      = m_holder->get_mesh_revision()
    });
}

void Kit_shape_drag::revert()
{
    if (!m_is_live) {
        return;
    }
    if (m_holder->get_mesh_revision() != m_start->mesh_revision) {
        if (m_node_index.has_value()) {
            give_parameters(m_start_parameters);
        } else {
            m_holder->swap(m_start_instances);
        }
        m_holder->set_mesh_revision(m_start->mesh_revision);
        for (Rank& rank : m_ranks) {
            for (Piece& piece : rank.pieces) {
                if (piece.before.has_value()) {
                    m_context.level_kits->restore_piece_primitives(piece.mesh, piece.before.value());
                }
            }
        }
        m_context.level_kits->announce_shape_change(m_start->definition, *m_start->definition);
    }
    const Kit_shape_state& state = m_edits.get_state(m_id);
    m_edits.show_problem(m_id, state.problem, state.problem_node_key);
    forget();
}

void Kit_shape_drag::forget()
{
    m_is_live            = false;
    m_waiting_rest_count = 0;
    m_node.reset();
    m_start.reset();
    m_start_instances.reset();
    m_holder.reset();
    for (Rank& rank : m_ranks) {
        rank = Rank{};
    }
}

} // namespace editor
