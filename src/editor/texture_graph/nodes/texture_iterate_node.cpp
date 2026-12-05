#include "texture_graph/nodes/texture_iterate_node.hpp"
#include "texture_graph/nodes/texture_buffer_node.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_target_tables.hpp"

#include "graph_editor/graph_editor_widgets.hpp"

#include "texture_graph/texture_graph.hpp"
#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_payload.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/shader_code.hpp"
#include "erhe_texgen/value_type.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>

namespace editor {

namespace {

using namespace texture_target_tables;

constexpr int c_min_iterations = 1;
constexpr int c_max_iterations = 50;

constexpr std::size_t c_init_input = 0;
constexpr std::size_t c_loop_input = 1;

[[nodiscard]] auto read_zone(const nlohmann::json& in, const std::size_t current) -> std::size_t
{
    if (in.contains("zone") && in["zone"].is_number_unsigned()) {
        return in["zone"].get<std::size_t>();
    }
    return current;
}

void set_rgba_output(Texture_graph_node& node)
{
    Texture_payload payload{};
    payload.source_node  = &node;
    payload.output_index = 0;
    payload.value_type   = erhe::texgen::Value_type::rgba;
    node.set_output(0, payload);
}

} // namespace

Texture_iterate_begin_node::Texture_iterate_begin_node()
    : Texture_graph_node{"Iterate Begin"}
{
    make_output_pin(Texture_pin_key::rgba, "rgba");
}

void Texture_iterate_begin_node::evaluate(Texture_graph&)
{
    set_rgba_output(*this);
}

void Texture_iterate_begin_node::imgui()
{
    ImGui::TextUnformatted("Previous iteration");
}

void Texture_iterate_begin_node::render_products(App_context&, Texture_renderer&)
{
    // The zone's iterate_end renders and hands over the image (set_loop_texture()).
}

void Texture_iterate_begin_node::write_parameters(nlohmann::json& out) const
{
    out["zone"] = get_id();
}

void Texture_iterate_begin_node::read_parameters(const nlohmann::json& in)
{
    m_saved_zone = read_zone(in, m_saved_zone);
}

void Texture_iterate_begin_node::on_removed_from_graph()
{
    // The image is the end's target; an undo re-inserts the zone dirty and the end renders it again.
    m_preview_texture.reset();
    mark_dirty();
}

auto Texture_iterate_begin_node::is_waiting_for_program() const -> bool
{
    if (Texture_graph_node::is_waiting_for_program()) {
        return true;
    }
    const std::shared_ptr<Texture_graph_node> end = m_end.lock();
    return end && end->is_waiting_for_program();
}

auto Texture_iterate_begin_node::is_sampler_source() const -> bool
{
    return true;
}

auto Texture_iterate_begin_node::get_target_options() const -> Texture_target_options
{
    return m_target_options;
}

auto Texture_iterate_begin_node::preview_output_index() const -> int
{
    return -1;
}

auto Texture_iterate_begin_node::uses_display_scaled_preview() const -> bool
{
    return false;
}

void Texture_iterate_begin_node::set_loop_texture(const std::shared_ptr<erhe::graphics::Texture>& texture, const Texture_target_options& options)
{
    m_preview_texture = texture;
    m_target_options  = options;
}

auto Texture_iterate_begin_node::get_saved_zone() const -> std::size_t
{
    return m_saved_zone;
}

void Texture_iterate_begin_node::set_end(const std::shared_ptr<Texture_graph_node>& end)
{
    m_end = end;
}

auto Texture_iterate_begin_node::get_end() const -> std::shared_ptr<Texture_graph_node>
{
    return m_end.lock();
}

Texture_iterate_end_node::Texture_iterate_end_node()
    : Texture_graph_node{"Iterate End"}
{
    make_input_pin (Texture_pin_key::rgba, "init");
    make_input_pin (Texture_pin_key::rgba, "loop");
    make_output_pin(Texture_pin_key::rgba, "rgba");
}

void Texture_iterate_end_node::set_begin(const std::shared_ptr<Texture_iterate_begin_node>& begin)
{
    m_begin = begin;
    if (begin) {
        begin->set_end(std::dynamic_pointer_cast<Texture_graph_node>(node_from_this()));
    }
    mark_dirty();
}

auto Texture_iterate_end_node::get_begin() const -> std::shared_ptr<Texture_iterate_begin_node>
{
    return m_begin.lock();
}

auto Texture_iterate_end_node::get_saved_zone() const -> std::size_t
{
    return m_saved_zone;
}

void Texture_iterate_end_node::evaluate(Texture_graph& graph)
{
    pull_inputs();
    set_rgba_output(*this);
    const std::shared_ptr<Texture_iterate_begin_node> begin = m_begin.lock();
    const std::vector<erhe::graph::Node*>& nodes = graph.get_nodes();
    m_begin_in_graph = begin && (std::find(nodes.begin(), nodes.end(), begin.get()) != nodes.end());
}

void Texture_iterate_end_node::imgui()
{
    ImGui::TextUnformatted("Resolution");
    if (imgui_enum_combo("size", m_size_index, c_size_names, c_size_count, content_scale())) {
        mark_dirty();
    }
    ImGui::TextUnformatted("Iterations");
    ImGui::SetNextItemWidth(140.0f * content_scale());
    if (ImGui::SliderInt("##iterations", &m_iterations, c_min_iterations, c_max_iterations)) {
        m_iterations = std::clamp(m_iterations, c_min_iterations, c_max_iterations);
        mark_dirty();
    }
    if (ImGui::Checkbox("Shrink", &m_shrink)) {
        mark_dirty();
    }
    ImGui::TextUnformatted("Format");
    int format_index = static_cast<int>(m_format);
    if (imgui_enum_combo("format", format_index, c_format_labels, c_format_count, content_scale())) {
        m_format = static_cast<Texture_target_format>(format_index);
        mark_dirty();
    }
    ImGui::TextUnformatted("Filter");
    int filter_index = static_cast<int>(m_filter);
    if (imgui_enum_combo("filter", filter_index, c_filter_labels, c_filter_count, content_scale())) {
        m_filter = static_cast<Texture_target_filter>(filter_index);
        mark_dirty();
    }
    bool mipmap = (m_mipmap == Texture_target_mipmap::generated);
    if (ImGui::Checkbox("Mipmap", &mipmap)) {
        m_mipmap = mipmap ? Texture_target_mipmap::generated : Texture_target_mipmap::none;
        mark_dirty();
    }
}

void Texture_iterate_end_node::write_parameters(nlohmann::json& out) const
{
    const std::shared_ptr<Texture_iterate_begin_node> begin = m_begin.lock();
    out["zone"]       = begin ? begin->get_id() : std::size_t{0};
    out["size"]       = render_target_size();
    out["iterations"] = m_iterations;
    out["shrink"]     = m_shrink;
    out["format"]     = c_format_keys[static_cast<int>(m_format)];
    out["filter"]     = c_filter_keys[static_cast<int>(m_filter)];
    out["mipmap"]     = (m_mipmap == Texture_target_mipmap::generated);
}

void Texture_iterate_end_node::read_parameters(const nlohmann::json& in)
{
    // An absent or unknown key keeps the current value (partial updates of texture_graph_set_parameter).
    m_saved_zone = read_zone(in, m_saved_zone);
    if (in.contains("size") && in["size"].is_number_integer()) {
        const int size = in["size"].get<int>();
        for (int i = 0; i < c_size_count; ++i) {
            if (c_size_values[i] == size) {
                m_size_index = i;
                break;
            }
        }
    }
    if (in.contains("iterations") && in["iterations"].is_number()) {
        m_iterations = std::clamp(in["iterations"].get<int>(), c_min_iterations, c_max_iterations);
    }
    if (in.contains("shrink") && in["shrink"].is_boolean()) {
        m_shrink = in["shrink"].get<bool>();
    }
    if (in.contains("format") && in["format"].is_string()) {
        const int index = find_key(in["format"].get<std::string>(), c_format_keys, c_format_count);
        if (index >= 0) {
            m_format = static_cast<Texture_target_format>(index);
        }
    }
    if (in.contains("filter") && in["filter"].is_string()) {
        const int index = find_key(in["filter"].get<std::string>(), c_filter_keys, c_filter_count);
        if (index >= 0) {
            m_filter = static_cast<Texture_target_filter>(index);
        }
    }
    if (in.contains("mipmap") && in["mipmap"].is_boolean()) {
        m_mipmap = in["mipmap"].get<bool>() ? Texture_target_mipmap::generated : Texture_target_mipmap::none;
    }
    mark_dirty();
}

void Texture_iterate_end_node::on_removed_from_graph()
{
    // The undo stack may keep this node; an undo re-inserts it dirty, so it renders again.
    if (m_targets[0] || m_targets[1]) {
        log_graph_editor->info("Texture graph: iteration zone '{}' released its targets", get_name());
    }
    m_targets[0].reset();
    m_targets[1].reset();
    m_preview_texture.reset();
    mark_dirty();
}

auto Texture_iterate_end_node::is_sampler_source() const -> bool
{
    return true;
}

auto Texture_iterate_end_node::get_target_options() const -> Texture_target_options
{
    return Texture_target_options{
        .format = m_format,
        .filter = m_filter,
        .mipmap = m_mipmap
    };
}

auto Texture_iterate_end_node::preview_output_index() const -> int
{
    return -1;
}

auto Texture_iterate_end_node::render_target_size() const -> int
{
    const int index = std::clamp(m_size_index, 0, c_size_count - 1);
    return c_size_values[index];
}

auto Texture_iterate_end_node::uses_display_scaled_preview() const -> bool
{
    return false;
}

auto Texture_iterate_end_node::exports_input() const -> bool
{
    return false;
}

auto Texture_iterate_end_node::collect_interior(Texture_graph_node& node, Texture_iterate_begin_node& begin) -> bool
{
    if (&node == &begin) {
        return true;
    }
    if (!m_visited.insert(&node).second) {
        return m_depends_on_begin.contains(&node);
    }
    bool depends = false;
    // The compose inputs cross group boundaries, so a buffer inside a group on the loop path is found.
    for (std::size_t i = 0, end = node.compose_input_count(); i < end; ++i) {
        Texture_graph_node* source = node.compose_input(i).source_node;
        if ((source != nullptr) && collect_interior(*source, begin)) {
            depends = true;
        }
    }
    if (depends) {
        m_depends_on_begin.insert(&node);
        // Post-order: the dependencies of a node are already in the list.
        const bool renders_own_target =
            (dynamic_cast<Texture_buffer_node*>(&node) != nullptr) ||
            (dynamic_cast<Texture_iterate_end_node*>(&node) != nullptr);
        if (renders_own_target) {
            m_interior.push_back(&node);
        }
    }
    return depends;
}

void Texture_iterate_end_node::visit_begin_consumer(Texture_graph_node* const node)
{
    if ((node == nullptr) || (node == this) || !m_visited.insert(node).second) {
        return;
    }
    // The interior rendered from the last iteration's input already.
    if (std::find(m_interior.begin(), m_interior.end(), node) == m_interior.end()) {
        node->request_preview_render();
    }
    m_pending.push_back(node);
}

void Texture_iterate_end_node::request_begin_consumer_previews(Texture_iterate_begin_node& begin)
{
    m_visited.clear();
    m_pending.clear();
    m_pending.push_back(&begin);
    while (!m_pending.empty()) {
        Texture_graph_node* node = m_pending.back();
        m_pending.pop_back();
        for (erhe::graph::Pin& pin : node->get_output_pins()) {
            for (erhe::graph::Link* link : pin.get_links()) {
                Texture_graph_node* sink = dynamic_cast<Texture_graph_node*>(link->get_sink()->get_owner_node());
                // A group's inner nodes read the input through its group_input.
                if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(sink); group != nullptr) {
                    const std::vector<Texture_group_input_node*>& input_nodes = group->get_input_nodes();
                    const std::size_t                             slot        = link->get_sink()->get_slot();
                    if (slot < input_nodes.size()) {
                        visit_begin_consumer(input_nodes[slot]);
                    }
                }
                visit_begin_consumer(sink);
            }
        }
    }
}

void Texture_iterate_end_node::collect_zone_interior(Texture_iterate_begin_node* const begin, const Texture_input& loop)
{
    m_interior.clear();
    m_visited.clear();
    m_depends_on_begin.clear();
    if ((begin != nullptr) && (loop.source.source_node != nullptr)) {
        static_cast<void>(collect_interior(*loop.source.source_node, *begin));
    }
}

auto Texture_iterate_end_node::request_programs(Texture_renderer& renderer) -> Texture_program_state
{
    const std::shared_ptr<Texture_iterate_begin_node> begin = m_begin_in_graph ? m_begin.lock() : nullptr;
    const Texture_target_options options = get_target_options();
    const Texture_input init = typed_input_from_links(c_init_input);
    Texture_program_state state = (init.source.source_node == nullptr)
        ? request_unsourced_program(renderer, m_targets[0], options)
        : request_dag_program(renderer, build_texture_input_dag(init), m_targets[0], options);
    const Texture_input loop = typed_input_from_links(c_loop_input);
    if (loop.source.source_node != nullptr) {
        state = combine_program_states(state, request_dag_program(renderer, build_texture_input_dag(loop), m_targets[1], options));
    }
    collect_zone_interior(begin.get(), loop);
    for (Texture_graph_node* node : m_interior) {
        state = combine_program_states(state, node->request_programs(renderer));
    }
    return state;
}

void Texture_iterate_end_node::render_products(App_context& context, Texture_renderer& renderer)
{
    if (context.current_command_buffer == nullptr) {
        return;
    }
    // Every iteration renders with ready programs, or none does (the previous images stay).
    if (request_programs(renderer) == Texture_program_state::pending) {
        return;
    }
    const std::shared_ptr<Texture_iterate_begin_node> begin = m_begin_in_graph ? m_begin.lock() : nullptr;
    const Texture_target_options options = get_target_options();
    const std::shared_ptr<erhe::graphics::Texture> previous_loop_texture = begin ? begin->get_preview_texture() : nullptr;

    // The begin node has no image before the first iteration, so an init subtree that samples it does not render.
    if (begin) {
        begin->set_loop_texture({}, options);
    }
    const Texture_input       init     = typed_input_from_links(c_init_input);
    const Texture_compose_dag init_dag = build_texture_input_dag(init);
    const int                 size     = render_target_size();
    const bool init_rendered = (init.source.source_node == nullptr)
        ? render_unsourced(context, renderer, m_targets[0], size, options)
        : render_dag(context, renderer, init_dag, m_targets[0], size, options);
    if (!init_rendered) {
        if (begin) {
            begin->set_loop_texture(previous_loop_texture, options); // keep the previous images
        }
        return;
    }

    std::size_t current    = 0;
    int         iterations = 0;
    std::shared_ptr<erhe::graphics::Texture> last_input = m_targets[0];
    const Texture_input       loop     = typed_input_from_links(c_loop_input);
    const Texture_compose_dag loop_dag = build_texture_input_dag(loop);
    if (loop_dag.ok && (loop_dag.sink != nullptr)) {
        const erhe::texgen::Composer    composer{texture_graph_compose_options()};
        const erhe::texgen::Shader_code shader_code = composer.compose(*loop_dag.sink, loop_dag.sink_output_index);
        const std::string               fragment    = composer.assemble_fragment(shader_code);
        if (fragment.find("(error:") == std::string::npos) {
            collect_zone_interior(begin.get(), loop);
            for (int i = 1; i <= m_iterations; ++i) {
                const int iteration_size = m_shrink ? std::max(1, size >> i) : size;
                if (begin) {
                    begin->set_loop_texture(m_targets[current], options);
                }
                for (Texture_graph_node* node : m_interior) {
                    node->render_products(context, renderer);
                }
                make_texture_sample_bindings(loop_dag, m_sample_bindings);
                const bool rendered = renderer.render_into(
                    *context.current_command_buffer,
                    m_targets[1 - current],
                    iteration_size,
                    iteration_size,
                    fragment,
                    shader_code.get_uniforms(),
                    shader_code.get_samplers(),
                    m_sample_bindings,
                    options
                );
                if (!rendered) {
                    break;
                }
                last_input = m_targets[current];
                current    = 1 - current;
                ++iterations;
            }
        }
    }

    m_preview_texture = m_targets[current];
    if (begin) {
        begin->set_loop_texture(last_input, options);
        request_begin_consumer_previews(*begin);
    }
    log_graph_editor->trace(
        "Texture graph: '{}' ran {} iterations, result {} x {}",
        get_name(), iterations, m_preview_texture->get_width(), m_preview_texture->get_height()
    );
}

void pair_texture_iteration_zones(const std::span<const std::shared_ptr<Texture_graph_node>> nodes)
{
    for (const std::shared_ptr<Texture_graph_node>& node : nodes) {
        const std::shared_ptr<Texture_iterate_end_node> end = std::dynamic_pointer_cast<Texture_iterate_end_node>(node);
        if (!end || (end->get_saved_zone() == 0)) {
            continue;
        }
        for (const std::shared_ptr<Texture_graph_node>& candidate : nodes) {
            const std::shared_ptr<Texture_iterate_begin_node> begin = std::dynamic_pointer_cast<Texture_iterate_begin_node>(candidate);
            if (begin && (begin->get_saved_zone() == end->get_saved_zone()) && !begin->get_end()) {
                end->set_begin(begin);
                break;
            }
        }
    }
}

auto get_texture_iteration_partner(Texture_graph_node& node) -> std::shared_ptr<Texture_graph_node>
{
    if (const Texture_iterate_end_node* end = dynamic_cast<const Texture_iterate_end_node*>(&node); end != nullptr) {
        return end->get_begin();
    }
    if (const Texture_iterate_begin_node* begin = dynamic_cast<const Texture_iterate_begin_node*>(&node); begin != nullptr) {
        const std::shared_ptr<Texture_iterate_end_node> end = std::dynamic_pointer_cast<Texture_iterate_end_node>(begin->get_end());
        if (end && (end->get_begin().get() == begin)) {
            return end;
        }
    }
    return {};
}

} // namespace editor
