#include "texture_graph/nodes/texture_iterate_node.hpp"
#include "texture_graph/bake_key_builder.hpp"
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

// Texels one frame records of a zone's run: one iteration at the largest size, and a 256 x 50 zone whole.
// Counting texels, not time, keeps a frame's command buffer bounded (a GPU command timeout) and the result the same everywhere.
constexpr std::uint64_t c_iteration_texel_budget = 2048u * 2048u;

constexpr std::size_t c_init_input = 0;
constexpr std::size_t c_loop_input = 1;

[[nodiscard]] auto square_texels(const int size) -> std::uint64_t
{
    return static_cast<std::uint64_t>(size) * static_cast<std::uint64_t>(size);
}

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
    graph_text_line();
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

auto Texture_iterate_begin_node::has_run_in_progress() const -> bool
{
    const std::shared_ptr<Texture_graph_node> end = m_end.lock();
    return end && end->has_run_in_progress();
}

auto Texture_iterate_begin_node::make_sampled_key(Bake_key_builder& builder) const -> std::optional<erhe::hash::Content_hash>
{
    const Zone_walk walk = builder.read_zone_walk(*this);
    if (walk == Zone_walk::init) {
        return {}; // no image before the first iteration
    }
    if (walk == Zone_walk::loop) {
        return Bake_key_hasher{"iteration input"}.add_uint(builder.get_zone_number(*this)).finish();
    }
    const std::shared_ptr<Texture_graph_node>     end     = m_end.lock();
    const std::optional<erhe::hash::Content_hash> end_key = end ? builder.get_source_key(*end) : std::optional<erhe::hash::Content_hash>{};
    if (!end_key.has_value()) {
        return {};
    }
    return Bake_key_hasher{"last iteration input"}.add_key(end_key.value()).finish();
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
    graph_parameter_row("Resolution");
    if (imgui_enum_combo("size", m_size_index, c_size_names, c_size_count, content_scale())) {
        mark_dirty();
    }
    graph_parameter_row("Iterations");
    if (ImGui::SliderInt("##iterations", &m_iterations, c_min_iterations, c_max_iterations)) {
        m_iterations = std::clamp(m_iterations, c_min_iterations, c_max_iterations);
        mark_dirty();
    }
    graph_parameter_row("Shrink");
    if (ImGui::Checkbox("##shrink", &m_shrink)) {
        mark_dirty();
    }
    graph_parameter_row("Format");
    int format_index = static_cast<int>(m_format);
    if (imgui_enum_combo("format", format_index, c_format_labels, c_format_count, content_scale())) {
        m_format = static_cast<Texture_target_format>(format_index);
        mark_dirty();
    }
    graph_parameter_row("Filter");
    int filter_index = static_cast<int>(m_filter);
    if (imgui_enum_combo("filter", filter_index, c_filter_labels, c_filter_count, content_scale())) {
        m_filter = static_cast<Texture_target_filter>(filter_index);
        mark_dirty();
    }
    bool mipmap = (m_mipmap == Texture_target_mipmap::generated);
    graph_parameter_row("Mipmap");
    if (ImGui::Checkbox("##mipmap", &mipmap)) {
        m_mipmap = mipmap ? Texture_target_mipmap::generated : Texture_target_mipmap::none;
        mark_dirty();
    }
    if (m_run_active) {
        graph_text_line();
        ImGui::Text("Iteration %d / %d", std::max(0, m_run_next - 1), m_iterations);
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
    if (std::any_of(m_targets.begin(), m_targets.end(), [](const std::shared_ptr<erhe::graphics::Texture>& target) { return static_cast<bool>(target); })) {
        log_graph_editor->info("Texture graph: iteration zone '{}' released its targets", get_name());
    }
    for (std::shared_ptr<erhe::graphics::Texture>& target : m_targets) {
        target.reset();
    }
    m_published_input.reset();
    m_published_pair = 0;
    m_preview_texture.reset();
    mark_dirty(); // also ends a run in progress
}

void Texture_iterate_end_node::release_intermediates()
{
    for (std::shared_ptr<erhe::graphics::Texture>& target : m_targets) {
        target.reset();
    }
    m_published_input.reset();
    m_published_pair = 0;
    m_run_active     = false;
    Texture_graph_node::release_intermediates();
}

void Texture_iterate_end_node::collect_textures(Texture_graph_textures& out) const
{
    for (const std::shared_ptr<erhe::graphics::Texture>& target : m_targets) {
        out.intermediates.push_back(target.get());
    }
    out.intermediates.push_back(m_published_input.get());
    Texture_graph_node::collect_textures(out);
}

void Texture_iterate_end_node::on_dirty()
{
    Texture_graph_node::on_dirty();
    m_run_active = false;
}

void Texture_iterate_end_node::request_preview_render()
{
    Texture_graph_node::request_preview_render();
    m_run_active = false;
}

auto Texture_iterate_end_node::has_run_in_progress() const -> bool
{
    return m_run_active;
}

auto Texture_iterate_end_node::make_sampled_key(Bake_key_builder& builder) const -> std::optional<erhe::hash::Content_hash>
{
    const std::shared_ptr<Texture_iterate_begin_node> begin = m_begin_in_graph ? m_begin.lock() : nullptr;
    const Texture_input                               loop  = typed_input_from_links(c_loop_input);
    std::optional<erhe::hash::Content_hash> init_key;
    std::optional<erhe::hash::Content_hash> loop_key;
    {
        const Bake_key_builder::Zone_scope scope{builder, begin.get(), Zone_walk::init};
        init_key = builder.get_input_key(typed_input_from_links(c_init_input));
    }
    {
        const Bake_key_builder::Zone_scope scope{builder, begin.get(), Zone_walk::loop};
        loop_key = builder.get_input_key(loop);
    }
    if (!init_key.has_value() || !loop_key.has_value()) {
        return {};
    }
    const bool has_loop = (loop.source.source_node != nullptr); // without one the zone holds its init
    Bake_key_hasher hasher{"iteration zone"};
    hasher.add_key (init_key.value());
    hasher.add_key (loop_key.value());
    hasher.add_uint(has_loop ? static_cast<std::uint64_t>(m_iterations) : 0u);
    hasher.add_uint((has_loop && m_shrink) ? 1u : 0u);
    hasher.add_uint(static_cast<std::uint64_t>(render_target_size()));
    hasher.add_target_options(get_target_options());
    return hasher.finish();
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

void Texture_iterate_end_node::visit_consumer(Texture_graph_node* const node)
{
    if ((node == nullptr) || (node == this) || !m_visited.insert(node).second) {
        return;
    }
    // The interior, at every depth, rendered from the last iteration's input already.
    if (std::find(m_walk_skip.begin(), m_walk_skip.end(), node) == m_walk_skip.end()) {
        node->request_preview_render();
    }
    m_pending.push_back(node);
}

void Texture_iterate_end_node::add_walk_skip(const Texture_iterate_end_node& zone)
{
    for (Texture_graph_node* node : zone.m_interior) {
        m_walk_skip.push_back(node);
        if (const Texture_iterate_end_node* nested = dynamic_cast<const Texture_iterate_end_node*>(node); nested != nullptr) {
            add_walk_skip(*nested);
        }
    }
}

void Texture_iterate_end_node::request_nested_consumer_previews(const Texture_iterate_end_node& zone)
{
    for (Texture_graph_node* node : zone.m_interior) {
        Texture_iterate_end_node* nested = dynamic_cast<Texture_iterate_end_node*>(node);
        if (nested == nullptr) {
            continue;
        }
        const std::shared_ptr<Texture_iterate_begin_node> nested_begin = nested->m_begin_in_graph ? nested->m_begin.lock() : nullptr;
        if (nested_begin) {
            request_consumer_previews(*nested_begin);
        }
        request_consumer_previews(*nested);
        request_nested_consumer_previews(*nested);
    }
}

void Texture_iterate_end_node::request_consumer_previews(Texture_graph_node& start)
{
    m_visited.clear();
    m_pending.clear();
    m_pending.push_back(&start);
    while (!m_pending.empty()) {
        Texture_graph_node* node = m_pending.back();
        m_pending.pop_back();
        // A group's consumers read its inner output through its group_output.
        if (dynamic_cast<const Texture_group_output_node*>(node) != nullptr) {
            visit_consumer(node->get_enclosing_group());
        }
        for (erhe::graph::Pin& pin : node->get_output_pins()) {
            for (erhe::graph::Link* link : pin.get_links()) {
                Texture_graph_node* sink = dynamic_cast<Texture_graph_node*>(link->get_sink()->get_owner_node());
                // A group's inner nodes read the input through its group_input.
                if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(sink); group != nullptr) {
                    const std::vector<Texture_group_input_node*>& input_nodes = group->get_input_nodes();
                    const std::size_t                             slot        = link->get_sink()->get_slot();
                    if (slot < input_nodes.size()) {
                        visit_consumer(input_nodes[slot]);
                    }
                }
                visit_consumer(sink);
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
    render_run(context, renderer, Texture_iteration_budget::per_frame);
}

void Texture_iterate_end_node::render_whole_run(App_context& context, Texture_renderer& renderer)
{
    // This render replaces the run in progress and its request for the next frame.
    m_run_active = false;
    clear_preview_needs_render();
    render_run(context, renderer, Texture_iteration_budget::whole_run);
}

auto Texture_iterate_end_node::get_run_status() const -> Texture_iteration_run_status
{
    return Texture_iteration_run_status{
        .active           = m_run_active,
        .next_iteration   = m_run_next,
        .runs_started     = m_runs_started,
        .runs_completed   = m_runs_completed,
        .last_run_renders = m_last_run_renders
    };
}

auto Texture_iterate_end_node::get_iteration_texels(const int iteration) const -> std::uint64_t
{
    const int size = render_target_size();
    std::uint64_t texels = square_texels(m_shrink ? std::max(1, size >> iteration) : size);
    for (const Texture_graph_node* node : m_interior) {
        if (const Texture_iterate_end_node* zone = dynamic_cast<const Texture_iterate_end_node*>(node); zone != nullptr) {
            texels += zone->get_run_texels();
        } else {
            texels += square_texels(node->render_target_size());
        }
    }
    return texels;
}

auto Texture_iterate_end_node::get_run_texels() const -> std::uint64_t
{
    std::uint64_t texels = square_texels(render_target_size());
    for (int i = 1; i <= m_iterations; ++i) {
        texels += get_iteration_texels(i);
    }
    return texels;
}

void Texture_iterate_end_node::publish_run(Texture_iterate_begin_node* const begin, const int iterations, const Texture_iteration_budget budget)
{
    const std::size_t base = 2 * m_run_pair;
    m_run_active      = false;
    m_published_pair  = m_run_pair;
    // Four targets live only during a run that spans frames; the backend frees them when the frames using them complete.
    const std::size_t other = 2 * (1 - m_run_pair);
    m_targets[other].reset();
    m_targets[other + 1].reset();
    m_last_run_renders = m_run_renders;
    ++m_runs_completed;
    m_preview_texture = m_targets[base + m_run_current];
    // The input of the last iteration; init when none ran.
    m_published_input = (iterations > 0) ? m_targets[base + (1 - m_run_current)] : m_targets[base];
    if (begin != nullptr) {
        begin->set_loop_texture(m_published_input, get_target_options());
    }
    // Inside an outer zone's step a request could reach the outer zone and abandon its run:
    // the outermost zone requests the consumers of every nested zone once it publishes.
    if (budget == Texture_iteration_budget::per_frame) {
        m_walk_skip.clear();
        add_walk_skip(*this);
        if (begin != nullptr) {
            request_consumer_previews(*begin);
        }
        request_consumer_previews(*this);
        request_nested_consumer_previews(*this);
    }
    log_graph_editor->trace(
        "Texture graph: '{}' ran {} iterations, result {} x {}",
        get_name(), iterations, m_preview_texture->get_width(), m_preview_texture->get_height()
    );
}

void Texture_iterate_end_node::render_run(App_context& context, Texture_renderer& renderer, const Texture_iteration_budget budget)
{
    if (context.current_command_buffer == nullptr) {
        return;
    }
    // Every iteration renders with ready programs, or none does (the previous images stay; the run waits).
    if (request_programs(renderer) == Texture_program_state::pending) {
        return;
    }
    const std::shared_ptr<Texture_iterate_begin_node> begin = m_begin_in_graph ? m_begin.lock() : nullptr;
    const Texture_target_options options = get_target_options();
    const int                    size    = render_target_size();

    if (!m_run_active) {
        // A run that spans frames keeps the published pair for the consumers until it completes.
        const bool fits_one_render = (budget == Texture_iteration_budget::whole_run) || (get_run_texels() <= c_iteration_texel_budget);
        m_run_pair    = fits_one_render ? m_published_pair : (1 - m_published_pair);
        m_run_current = 0;
        m_run_next    = 0;
        m_run_renders = 0;
        m_run_active  = true;
    }
    ++m_run_renders;
    const std::size_t base   = 2 * m_run_pair;
    std::uint64_t     texels = 0;

    if (m_run_next == 0) {
        // The begin node has no image before the first iteration, so an init subtree that samples it does not render.
        if (begin) {
            begin->set_loop_texture({}, options);
        }
        const Texture_input init = typed_input_from_links(c_init_input);
        const bool init_rendered = (init.source.source_node == nullptr)
            ? render_unsourced(context, renderer, m_targets[base], size, options)
            : render_dag(context, renderer, build_texture_input_dag(init), m_targets[base], size, options);
        if (!init_rendered) {
            m_run_active = false;
            if (begin) {
                begin->set_loop_texture(m_published_input, options); // keep the previous images
            }
            return;
        }
        texels     = square_texels(size);
        m_run_next = 1;
        ++m_runs_started;
        // Each render request cleared the flag; until here this render noted only the init's read.
        m_run_init_reads_time = reads_time();
    } else if (m_run_init_reads_time) {
        note_time_read();
    }

    const Texture_input       loop     = typed_input_from_links(c_loop_input);
    const Texture_compose_dag loop_dag = build_texture_input_dag(loop);
    bool loop_renders = loop_dag.ok && (loop_dag.sink != nullptr);
    if (loop_renders) {
        const erhe::texgen::Composer    composer{texture_graph_compose_options(loop_dag)};
        const erhe::texgen::Shader_code shader_code = composer.compose(*loop_dag.sink, loop_dag.sink_output_index);
        const std::string               fragment    = composer.assemble_fragment(shader_code);
        if (shader_code.reads_time()) {
            note_time_read();
        }
        loop_renders = (fragment.find("(error:") == std::string::npos);
        if (loop_renders) {
            collect_zone_interior(begin.get(), loop);
            while (m_run_next <= m_iterations) {
                const std::uint64_t iteration_texels = get_iteration_texels(m_run_next);
                // At least one step per render, so a run always advances.
                if ((budget == Texture_iteration_budget::per_frame) && (texels != 0) && ((texels + iteration_texels) > c_iteration_texel_budget)) {
                    break;
                }
                const int iteration_size = m_shrink ? std::max(1, size >> m_run_next) : size;
                if (begin) {
                    begin->set_loop_texture(m_targets[base + m_run_current], options);
                }
                for (Texture_graph_node* node : m_interior) {
                    if (Texture_iterate_end_node* zone = dynamic_cast<Texture_iterate_end_node*>(node); zone != nullptr) {
                        zone->render_whole_run(context, renderer);
                    } else {
                        node->render_products(context, renderer);
                    }
                }
                make_texture_sample_bindings(loop_dag, m_sample_bindings);
                const bool rendered = renderer.render_into(
                    *context.current_command_buffer,
                    m_targets[base + (1 - m_run_current)],
                    iteration_size,
                    iteration_size,
                    fragment,
                    shader_code.get_uniforms(),
                    shader_code.get_samplers(),
                    m_sample_bindings,
                    options
                );
                if (!rendered) {
                    loop_renders = false;
                    break;
                }
                m_shows_held_image = m_shows_held_image || texture_dag_samples_held_image(loop_dag);
                m_run_current = 1 - m_run_current;
                ++m_run_next;
                texels += iteration_texels;
            }
        }
    }

    if (!loop_renders || (m_run_next > m_iterations)) {
        publish_run(begin.get(), m_run_next - 1, budget);
        return;
    }
    // Until the run completes the begin shows the published image, and the run renders again next frame.
    if (begin) {
        begin->set_loop_texture(m_published_input, options);
    }
    // Only this request continues the run; a request from outside restarts it.
    Texture_graph_node::request_preview_render();
    renderer.note_continuing_iteration_run();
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
