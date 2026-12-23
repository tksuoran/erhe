#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/node_bake.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_graph_expressions.hpp"
#include "texture_graph/texture_graph_operations.hpp"
#include "texture_graph/texture_graph_window.hpp"
#include "texture_graph/texture_renderer.hpp"
#include "texture_graph/texture_target_pool.hpp"
#include "app_context.hpp"
#include "editor_log.hpp"
#include "time.hpp"
#include "operations/operation_stack.hpp"
#include "scene/generated/graph_bake_encoder.hpp"
#include "scene/generated/graph_evaluation.hpp"
#include "tools/selection_tool.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/shader_code.hpp"

#include "erhe_defer/defer.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_node_editor.h"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace editor {

// Pin fill colors are the type colors of Material Maker's io_types.mmt.
auto Texture_graph_node::pin_key_color(const std::size_t key) const -> ImU32
{
    return get_texture_pin_color(key);
}

auto get_texture_pin_kind_name(const std::size_t key) -> const char*
{
    switch (key) {
        case Texture_pin_key::grayscale: return "grayscale";
        case Texture_pin_key::rgb:       return "rgb";
        case Texture_pin_key::rgba:      return "rgba";
        case Texture_pin_key::sdf2d:     return "sdf2d";
        case Texture_pin_key::fill:      return "fill";
        default:                         return "other";
    }
}

auto get_texture_pin_color(const std::size_t key) -> ImU32
{
    switch (key) {
        case Texture_pin_key::grayscale: return IM_COL32(0x8D, 0x8D, 0x8D, 255);
        case Texture_pin_key::rgb:       return IM_COL32(0x33, 0xA3, 0xC7, 255);
        case Texture_pin_key::rgba:      return IM_COL32(0x33, 0x5D, 0xC7, 255);
        case Texture_pin_key::sdf2d:     return IM_COL32(0xE8, 0xA3, 0x1D, 255);
        case Texture_pin_key::fill:      return IM_COL32(0x2D, 0xB7, 0x6C, 255);
        default:                         return IM_COL32(  68,   68,   68, 255);
    }
}

void Texture_graph_node::commit_parameter_operation(App_context& app_context, std::string&& before_parameters, std::string&& after_parameters)
{
    const std::shared_ptr<Operation> operation = std::make_shared<Texture_graph_parameter_operation>(
        std::dynamic_pointer_cast<Texture_graph_node>(node_from_this()),
        std::move(before_parameters),
        std::move(after_parameters)
    );
    // The values are live already; a refused record (a live edit is open) applies the committed ones back (its undo).
    if (app_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        operation->undo(app_context);
    }
}

void Texture_graph_node::after_node_content(App_context& app_context)
{
    if (!m_link_error.empty()) {
        graph_text_line();
        ImGui::TextColored(ImVec4{1.0f, 0.4f, 0.3f, 1.0f}, "%s", m_link_error.c_str());
    }
    draw_preview(app_context);
}

auto Texture_graph_node::get_link_error() const -> const std::string&
{
    return m_link_error;
}

auto Texture_graph_node::get_render_error() const -> const std::string&
{
    return m_render_error;
}

void Texture_graph_node::set_link_error(std::string&& error)
{
    if (error == m_link_error) {
        return;
    }
    m_link_error = std::move(error);
    if (!m_link_error.empty()) {
        log_graph_editor->warn("Texture graph: node '{}': {}", get_name(), m_link_error);
    }
}

void Texture_graph_node::update_sampler_input_error(const erhe::texgen::Node_descriptor& descriptor)
{
    std::string error;
    const std::size_t input_count = std::min(descriptor.inputs.size(), compose_input_count());
    for (std::size_t i = 0; i < input_count; ++i) {
        if (!descriptor.input_needs_sampler_source(i)) {
            continue;
        }
        // The compose walk binds a sampler only to a sampler source; any other source composes an error.
        const Texture_payload source = compose_input(i);
        if ((source.source_node != nullptr) && !source.source_node->is_sampler_source()) {
            error = fmt::format("input '{}' needs a buffer linked, not '{}'", descriptor.inputs[i].name, source.source_node->get_name());
            break;
        }
    }
    set_link_error(std::move(error));
}

Texture_graph_node::Texture_graph_node(const char* label)
    : Graph_editor_node{label}
{
}

auto Texture_graph_node::input_from_links(const std::size_t i) const -> Texture_payload
{
    const erhe::graph::Pin& input_pin = get_input_pins().at(i);
    Texture_payload result{};
    for (erhe::graph::Link* link : input_pin.get_links()) {
        erhe::graph::Pin*   source_pin  = link->get_source();
        const std::size_t   slot        = source_pin->get_slot();
        erhe::graph::Node*  source_node = source_pin->get_owner_node();
        Texture_graph_node* source_texture_graph_node = dynamic_cast<Texture_graph_node*>(source_node);
        if (source_texture_graph_node != nullptr) {
            // MVP inputs take a single link; the last connected source wins.
            result = source_texture_graph_node->get_linked_output(slot);
        }
    }
    return result;
}

auto Texture_graph_node::get_linked_output(const std::size_t i) const -> Texture_payload
{
    return get_output(i);
}

auto Texture_graph_node::compose_input_count() const -> std::size_t
{
    return get_input_pins().size();
}

auto Texture_graph_node::compose_input(const std::size_t i) const -> Texture_payload
{
    return input_from_links(i);
}

auto Texture_graph_node::forwards_outputs() const -> bool
{
    return false;
}

void Texture_graph_node::set_enclosing_group(Texture_graph_node* const group)
{
    m_enclosing_group = group;
}

auto Texture_graph_node::get_enclosing_group() const -> Texture_graph_node*
{
    return m_enclosing_group;
}

void Texture_graph_node::on_inner_change()
{
}

auto Texture_graph_node::resolve_expression_object(const std::string_view path) const -> erhe::property::Dependency_object*
{
    if (path == texture_enclosing_group_path) {
        return m_enclosing_group;
    }
    return Graph_editor_node::resolve_expression_object(path);
}

auto Texture_graph_node::has_parameter_expression(const std::string_view) const -> bool
{
    return false;
}

auto Texture_graph_node::refuse_parameters(const nlohmann::json&) const -> std::string
{
    return {};
}

void Texture_graph_node::clear_pins()
{
    ERHE_VERIFY(!has_links());
    base_clear_input_pins();
    base_clear_output_pins();
    m_input_payloads.clear();
    m_output_payloads.clear();
}

auto Texture_graph_node::has_links() const -> bool
{
    for (const erhe::graph::Pin& pin : get_input_pins()) {
        if (!pin.get_links().empty()) {
            return true;
        }
    }
    for (const erhe::graph::Pin& pin : get_output_pins()) {
        if (!pin.get_links().empty()) {
            return true;
        }
    }
    return false;
}

auto Texture_graph_node::typed_input_from_links(const std::size_t i) const -> Texture_input
{
    return Texture_input{
        .source = input_from_links(i),
        .type   = pin_key_to_value_type(get_input_pins().at(i).get_key())
    };
}

void Texture_graph_node::pull_inputs()
{
    for (std::size_t i = 0, end = m_input_payloads.size(); i < end; ++i) {
        m_input_payloads[i] = input_from_links(i);
    }
}

auto Texture_graph_node::get_input(const std::size_t i) const -> const Texture_payload&
{
    return m_input_payloads.at(i);
}

auto Texture_graph_node::get_output(const std::size_t i) const -> const Texture_payload&
{
    return m_output_payloads.at(i);
}

void Texture_graph_node::set_input(const std::size_t i, const Texture_payload& payload)
{
    m_input_payloads.at(i) = payload;
}

void Texture_graph_node::set_output(const std::size_t i, const Texture_payload& payload)
{
    m_output_payloads.at(i) = payload;
}

void Texture_graph_node::make_input_pin(const std::size_t key, const std::string_view name)
{
    m_input_payloads.emplace_back();
    base_make_input_pin(key, name);
}

void Texture_graph_node::make_output_pin(const std::size_t key, const std::string_view name)
{
    m_output_payloads.emplace_back();
    base_make_output_pin(key, name);
}

void Texture_graph_node::on_dirty()
{
    Graph_editor_node::on_dirty();
    m_preview_needs_render = true;
    m_program_wait         = false;
    if (m_enclosing_group != nullptr) {
        m_enclosing_group->on_inner_change();
    }
}

auto Texture_graph_node::preview_needs_render() const -> bool
{
    return m_preview_needs_render;
}

void Texture_graph_node::clear_preview_needs_render()
{
    m_preview_needs_render = false;
    m_refused_preview_size = 0;
    m_reads_time           = false; // the render that follows notes it again
}

void Texture_graph_node::drop_render_request()
{
    m_preview_needs_render = false;
}

auto Texture_graph_node::get_graph_time() const -> float
{
    const Texture_graph_node* outermost = this;
    while (outermost->m_enclosing_group != nullptr) {
        outermost = outermost->m_enclosing_group;
    }
    const std::shared_ptr<Graph_texture> graph_texture = outermost->get_owning_graph_texture();
    return graph_texture ? graph_texture->get_time() : 0.0f;
}

void Texture_graph_node::note_time_read()
{
    m_reads_time = true;
}

auto Texture_graph_node::reads_time() const -> bool
{
    return m_reads_time;
}

void Texture_graph_node::request_preview_render()
{
    m_preview_needs_render = true;
    m_program_wait         = false;
    if (m_enclosing_group != nullptr) {
        m_enclosing_group->request_preview_render();
    }
}

void Texture_graph_node::mark_program_wait()
{
    m_program_wait = true;
}

auto Texture_graph_node::is_waiting_for_program() const -> bool
{
    if (m_program_wait) {
        return true;
    }
    return (m_enclosing_group != nullptr) && m_enclosing_group->is_waiting_for_program();
}

auto Texture_graph_node::has_run_in_progress() const -> bool
{
    return false;
}

auto Texture_graph_node::request_programs(Texture_renderer&) -> Texture_program_state
{
    return Texture_program_state::ready;
}

auto Texture_graph_node::make_sampled_key(Bake_key_builder&) const -> std::optional<erhe::hash::Content_hash>
{
    return {};
}

void Texture_graph_node::collect_bakes(std::vector<Node_bake>&) const
{
}

void Texture_graph_node::resolve_bake_references()
{
}

void Texture_graph_node::install_bakes(App_context&, Texture_renderer&, std::span<const Installed_bake>)
{
}

void Texture_graph_node::compress(Bake_compressor&)
{
}

auto Texture_graph_node::has_compression() const -> bool
{
    return false;
}

auto Texture_graph_node::get_compressed_family() const -> std::optional<Block_family>
{
    return std::nullopt;
}

auto Texture_graph_node::get_compressed_encoder() const -> std::optional<Graph_bake_encoder>
{
    return std::nullopt;
}

void Texture_graph_node::drop_compression()
{
}

auto Texture_graph_node::get_released_bakes() const -> std::span<const std::shared_ptr<const Stored_bake>>
{
    return {};
}

void Texture_graph_node::release_bake(std::size_t, const std::shared_ptr<const Stored_bake>&)
{
}

void Texture_graph_node::restore_bake(std::size_t, const std::shared_ptr<erhe::graphics::Texture>&)
{
}

auto Texture_graph_node::get_bake_serial() const -> std::uint64_t
{
    return 0;
}

auto Texture_graph_node::is_waiting_for_source() const -> bool
{
    return false;
}

auto Texture_graph_node::shows_held_image() const -> bool
{
    return m_shows_held_image;
}

auto texture_dag_samples_held_image(const Texture_compose_dag& dag) -> bool
{
    return std::any_of(
        dag.sampler_sources.begin(), dag.sampler_sources.end(),
        [](const Texture_sampler_source& sampler_source) -> bool {
            return (sampler_source.source_node != nullptr) && sampler_source.source_node->shows_held_image();
        }
    );
}

auto texture_dag_waits_for_program(const Texture_compose_dag& dag) -> bool
{
    for (const Texture_sampler_source& sampler_source : dag.sampler_sources) {
        if ((sampler_source.source_node != nullptr) && sampler_source.source_node->is_waiting_for_program()) {
            return true;
        }
    }
    return false;
}

namespace {

[[nodiscard]] auto upstream_changed(const Texture_graph_node& node, std::vector<const Texture_graph_node*>& visited) -> bool
{
    if (std::find(visited.begin(), visited.end(), &node) != visited.end()) {
        return false;
    }
    visited.push_back(&node);
    if (node.is_dirty() || node.has_run_in_progress()) {
        return true;
    }
    // The compose inputs cross group boundaries.
    for (std::size_t i = 0, end = node.compose_input_count(); i < end; ++i) {
        const Texture_graph_node* source = node.compose_input(i).source_node;
        if ((source != nullptr) && upstream_changed(*source, visited)) {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

auto texture_dag_samples_pending_texture(const Texture_compose_dag& dag) -> bool
{
    if (texture_dag_waits_for_program(dag)) {
        return true;
    }
    // Export path only: the walk allocates.
    std::vector<const Texture_graph_node*> visited;
    for (const Texture_sampler_source& sampler_source : dag.sampler_sources) {
        if (sampler_source.source_node == nullptr) {
            continue;
        }
        for (const Texture_graph_node* node = sampler_source.source_node; node != nullptr; node = node->get_enclosing_group()) {
            if (node->preview_needs_render() || node->is_dirty()) {
                return true;
            }
        }
        if (upstream_changed(*sampler_source.source_node, visited)) {
            return true;
        }
    }
    return false;
}

auto Texture_graph_node::preview_output_index() const -> int
{
    return get_output_pins().empty() ? -1 : 0;
}

auto Texture_graph_node::get_preview_texture() const -> const std::shared_ptr<erhe::graphics::Texture>&
{
    return m_preview_texture;
}

auto Texture_graph_node::get_preview_texture_ref() -> std::shared_ptr<erhe::graphics::Texture>&
{
    return m_preview_texture;
}

auto Texture_graph_node::render_target_size() const -> int
{
    return 128;
}

auto Texture_graph_node::get_target_size() -> Target_size*
{
    return nullptr;
}

void Texture_graph_node::request_target_sizes()
{
    const Texture_graph_node* outermost = this;
    while (outermost->m_enclosing_group != nullptr) {
        outermost = outermost->m_enclosing_group;
    }
    // A node outside a graph needs no request: entering one is a node change.
    if (const std::shared_ptr<Graph_texture> graph_texture = outermost->get_owning_graph_texture(); graph_texture) {
        graph_texture->graph().request_target_sizes();
    }
}

auto Texture_graph_node::uses_display_scaled_preview() const -> bool
{
    return true;
}

auto Texture_graph_node::get_preview_desired_texture_size() const -> int
{
    return m_preview_draw_state.choose_texture_size(m_preview_texture ? m_preview_texture->get_width() : 0);
}

auto Texture_graph_node::get_preview_draw() const -> const Preview_draw&
{
    return m_preview_draw_state.get_draw();
}

auto Texture_graph_node::preview_size_pending() const -> bool
{
    if (m_preview_needs_render || m_program_wait || !m_preview_texture || !uses_display_scaled_preview()) {
        return false; // the baker wakes a node that waits for a program with a render request
    }
    const int desired_size = get_preview_desired_texture_size();
    return (m_preview_texture->get_width() != desired_size) && (m_refused_preview_size != desired_size);
}

void Texture_graph_node::refuse_preview_size()
{
    m_refused_preview_size = get_preview_desired_texture_size();
}

auto Texture_graph_node::render_dag(
    App_context&                              context,
    Texture_renderer&                         renderer,
    const Texture_compose_dag&                dag,
    std::shared_ptr<erhe::graphics::Texture>& target,
    const int                                 size,
    const Texture_target_options&             target_options,
    const Texture_target_owner                target_owner
) -> bool
{
    if (!dag.ok || (dag.sink == nullptr) || (context.current_command_buffer == nullptr)) {
        return false;
    }
    const erhe::texgen::Composer    composer{texture_graph_compose_options(dag)};
    const erhe::texgen::Shader_code shader_code = composer.compose(*dag.sink, dag.sink_output_index);
    const std::string               fragment    = composer.assemble_fragment(shader_code);
    if (shader_code.reads_time()) {
        note_time_read();
    }
    const std::size_t error_position = fragment.find("(error:");
    if (error_position != std::string::npos) {
        // Composition failed (an unresolved name, a cycle, the depth limit): keep the previous texture.
        const std::size_t error_end = fragment.find(')', error_position);
        m_render_error = "composition failed: " + fragment.substr(error_position, (error_end == std::string::npos) ? std::string::npos : (error_end + 1 - error_position));
        return false;
    }
    if (texture_dag_waits_for_program(dag)) {
        // Starts the compile; the render follows the sampled texture's.
        static_cast<void>(renderer.request_program(fragment, shader_code.get_uniforms(), shader_code.get_samplers(), target_options, target));
        renderer.note_deferred_render();
        m_render_error.clear();
        return false;
    }
    // Resolve each sampler source to its texture. This only allocates
    // when the composition samples textures (not steady state, and only on dirty
    // nodes), so it stays off the hot path.
    std::vector<Texture_sample_binding> sampler_bindings;
    make_texture_sample_bindings(dag, sampler_bindings);
    const bool rendered = renderer.render_into(
        *context.current_command_buffer,
        target,
        size,
        size,
        fragment,
        shader_code.get_uniforms(),
        shader_code.get_samplers(),
        sampler_bindings,
        target_options,
        target_owner
    );
    if (rendered) {
        m_render_error.clear();
        m_shows_held_image = texture_dag_samples_held_image(dag);
        return true;
    }
    // Not rendered: a failed compile, a sampled texture without an image, or a pending program (no error).
    const std::string compile_error = renderer.get_compile_error(fragment, shader_code.get_uniforms(), shader_code.get_samplers());
    m_render_error = compile_error.empty() ? describe_missing_sampled_texture(dag) : ("shader compile failed: " + compile_error);
    return false;
}

void Texture_graph_node::render_preview_dag(App_context& context, Texture_renderer& renderer, const Texture_compose_dag& dag)
{
    constexpr Texture_target_options preview_options{.mipmap = Texture_target_mipmap::generated};
    static_cast<void>(
        render_dag(context, renderer, dag, m_preview_texture, get_preview_desired_texture_size(), preview_options, Texture_target_owner::preview_pool)
    );
}

void Texture_graph_node::note_dag_inputs(const Texture_compose_dag& dag)
{
    m_render_error.clear();
    m_shows_held_image = texture_dag_samples_held_image(dag);
    if (dag.ok && (dag.sink != nullptr)) {
        const erhe::texgen::Composer composer{texture_graph_compose_options(dag)};
        if (composer.compose(*dag.sink, dag.sink_output_index).reads_time()) {
            note_time_read();
        }
    }
}

auto describe_missing_sampled_texture(const Texture_compose_dag& dag) -> std::string
{
    for (const Texture_sampler_source& sampler_source : dag.sampler_sources) {
        const Texture_graph_node* node = sampler_source.source_node;
        if ((node == nullptr) || (node->get_sampled_texture() != nullptr)) {
            continue;
        }
        const Texture_graph_node* group      = node->get_enclosing_group();
        const std::string         group_text = (group != nullptr) ? fmt::format(" in group '{}'", group->get_name()) : std::string{};
        const std::string&        error      = node->get_render_error();
        return error.empty()
            ? fmt::format("sampled '{}'{} has no image", node->get_name(), group_text)
            : fmt::format("sampled '{}'{} did not render: {}", node->get_name(), group_text, error);
    }
    return {};
}

namespace {

[[nodiscard]] auto unsourced_descriptor() -> const erhe::texgen::Node_descriptor&
{
    static const erhe::texgen::Node_descriptor descriptor = []() {
        erhe::texgen::Node_descriptor d{};
        d.name     = "unsourced";
        d.label    = "Unsourced";
        d.category = "Internal";
        erhe::texgen::Output_descriptor output{};
        output.type       = erhe::texgen::Value_type::rgba;
        output.expression = "vec4(0.0)";
        d.outputs.push_back(output);
        return d;
    }();
    return descriptor;
}

[[nodiscard]] auto make_unsourced_dag() -> Texture_compose_dag
{
    Texture_compose_dag dag{};
    dag.nodes.push_back(std::make_unique<erhe::texgen::Compose_node>(unsourced_descriptor(), 0));
    dag.sink              = dag.nodes.back().get();
    dag.sink_output_index = 0;
    dag.ok                = true;
    return dag;
}

} // anonymous namespace

auto Texture_graph_node::render_unsourced(
    App_context&                              context,
    Texture_renderer&                         renderer,
    std::shared_ptr<erhe::graphics::Texture>& target,
    const int                                 size,
    const Texture_target_options&             target_options
) -> bool
{
    const Texture_compose_dag dag = make_unsourced_dag();
    return render_dag(context, renderer, dag, target, size, target_options);
}

auto Texture_graph_node::request_unsourced_program(
    Texture_renderer&                               renderer,
    const std::shared_ptr<erhe::graphics::Texture>& target,
    const Texture_target_options&                   target_options
) -> Texture_program_state
{
    const Texture_compose_dag dag = make_unsourced_dag();
    return request_dag_program(renderer, dag, target, target_options);
}

auto Texture_graph_node::request_dag_program(
    Texture_renderer&                               renderer,
    const Texture_compose_dag&                      dag,
    const std::shared_ptr<erhe::graphics::Texture>& target,
    const Texture_target_options&                   target_options
) -> Texture_program_state
{
    if (!dag.ok || (dag.sink == nullptr)) {
        return Texture_program_state::failed; // render_dag() renders nothing
    }
    const erhe::texgen::Composer    composer{texture_graph_compose_options(dag)};
    const erhe::texgen::Shader_code shader_code = composer.compose(*dag.sink, dag.sink_output_index);
    const std::string               fragment    = composer.assemble_fragment(shader_code);
    if (fragment.find("(error:") != std::string::npos) {
        return Texture_program_state::failed;
    }
    const Texture_program_state state = renderer.request_program(fragment, shader_code.get_uniforms(), shader_code.get_samplers(), target_options, target);
    if ((state == Texture_program_state::ready) && texture_dag_waits_for_program(dag)) {
        renderer.note_deferred_render();
        return Texture_program_state::pending;
    }
    return state;
}

void make_texture_sample_bindings(const Texture_compose_dag& dag, std::vector<Texture_sample_binding>& out)
{
    out.clear();
    out.reserve(dag.sampler_sources.size());
    for (const Texture_sampler_source& sampler_source : dag.sampler_sources) {
        Texture_sample_binding binding{};
        binding.binding = sampler_source.binding;
        binding.name    = std::string{"tex_"} + std::to_string(sampler_source.binding);
        binding.texture = sampler_source.source_node->get_sampled_texture();
        binding.options = sampler_source.source_node->get_target_options();
        out.push_back(binding);
    }
}

void Texture_graph_node::render_products(App_context& context, Texture_renderer& renderer)
{
    const int output_index = preview_output_index();
    if ((descriptor() == nullptr) || (output_index < 0)) {
        return;
    }
    const Texture_compose_dag dag = build_texture_compose_dag(*this, static_cast<std::size_t>(output_index));
    if (uses_display_scaled_preview()) {
        render_preview_dag(context, renderer, dag);
    } else {
        static_cast<void>(render_dag(context, renderer, dag, m_preview_texture, render_target_size()));
    }
}

void Texture_graph_node::render_preview_size(App_context& context, Texture_renderer& renderer)
{
    render_products(context, renderer);
}

auto Texture_graph_node::is_sampler_source() const -> bool
{
    return false;
}

auto Texture_graph_node::get_sampled_texture() const -> const erhe::graphics::Texture*
{
    return m_preview_texture.get();
}

auto Texture_graph_node::get_target_options() const -> Texture_target_options
{
    return Texture_target_options{};
}

auto Texture_graph_node::exports_input() const -> bool
{
    return (descriptor() == nullptr) && !get_input_pins().empty();
}

void Texture_graph_node::evaluate(Texture_graph&)
{
    // Overridden in derived classes.
}

auto Texture_graph_node::descriptor() const -> const erhe::texgen::Node_descriptor*
{
    return nullptr;
}

void Texture_graph_node::configure(erhe::texgen::Compose_node&) const
{
}

void Texture_graph_node::build_pins_from_descriptor(const erhe::texgen::Node_descriptor& descriptor)
{
    for (const erhe::texgen::Input_descriptor& input : descriptor.inputs) {
        make_input_pin(value_type_to_pin_key(input.type), input.name);
    }
    for (const erhe::texgen::Output_descriptor& output : descriptor.outputs) {
        make_output_pin(value_type_to_pin_key(output.type), erhe::texgen::value_type_name(output.type));
    }
}

void Texture_graph_node::on_removed_from_graph()
{
    // A removed node waits in the undo history; an undo re-inserts it dirty, so it renders again.
    m_preview_texture.reset();
}

void Texture_graph_node::release_intermediates()
{
    m_preview_texture.reset();
    m_preview_needs_render = true;
    m_program_wait         = false;
}

void Texture_graph_node::collect_textures(Texture_graph_textures& out) const
{
    out.intermediates.push_back(m_preview_texture.get());
}

auto Texture_graph_node::is_bake_output() const -> bool
{
    return false;
}

namespace {

void collect_sampled_sources(Texture_graph_node* const node, std::vector<Texture_graph_node*>& out, std::unordered_set<const Texture_graph_node*>& visited)
{
    if ((node == nullptr) || !visited.insert(node).second) {
        return;
    }
    if (node->is_sampler_source()) {
        out.push_back(node);
        return;
    }
    // The compose inputs cross group boundaries.
    for (std::size_t i = 0, end = node->compose_input_count(); i < end; ++i) {
        collect_sampled_sources(node->compose_input(i).source_node, out, visited);
    }
    if (node->forwards_outputs()) {
        for (std::size_t i = 0, end = node->get_output_pins().size(); i < end; ++i) {
            collect_sampled_sources(node->get_linked_output(i).source_node, out, visited);
        }
    }
}

} // anonymous namespace

void collect_sampled_sources(Texture_graph_node* const node, std::vector<Texture_graph_node*>& out)
{
    std::unordered_set<const Texture_graph_node*> visited;
    collect_sampled_sources(node, out, visited);
}

auto Texture_graph_node::get_bake_pass_count() const -> std::size_t
{
    return 1;
}

void Texture_graph_node::collect_bake_pass_sources(std::size_t, std::vector<Texture_graph_node*>&)
{
}

void Texture_graph_node::collect_bake_pass_shapes(const Texture_renderer&, std::size_t, std::vector<Texture_target_shape>&)
{
}

auto Texture_graph_node::get_bake_pass_texels(std::size_t) -> std::uint64_t
{
    return static_cast<std::uint64_t>(render_target_size()) * static_cast<std::uint64_t>(render_target_size());
}

auto Texture_graph_node::request_bake_pass_programs(Texture_renderer& renderer, std::size_t) -> Texture_program_state
{
    return request_programs(renderer);
}

void Texture_graph_node::render_bake_pass(App_context& context, Texture_renderer& renderer, std::size_t)
{
    render_products(context, renderer);
}

void Texture_graph_node::begin_bake()
{
}

void Texture_graph_node::end_bake()
{
}

auto Texture_graph_node::get_sampled_byte_count(const Texture_renderer&) -> std::size_t
{
    return 0;
}

void Texture_graph_node::recycle_targets(Texture_target_pool& pool)
{
    pool.recycle(std::move(m_preview_texture));
    m_preview_needs_render = true;
    m_program_wait         = false;
}

void Texture_graph_node::set_owning_graph_texture(const std::weak_ptr<Graph_texture>& graph_texture)
{
    m_owning_graph_texture = graph_texture;
    // The node shares the asset's host (see Graph_asset::set_item_host);
    // this covers a node added after the asset was hosted.
    const std::shared_ptr<Graph_texture> locked = graph_texture.lock();
    set_item_host(locked ? locked->get_item_host() : nullptr);
}

auto Texture_graph_node::get_owning_graph_texture() const -> std::shared_ptr<Graph_texture>
{
    return m_owning_graph_texture.lock();
}

auto Texture_graph_node::get_scene_evaluation() const -> Graph_evaluation
{
    const Texture_graph_node* outermost = this;
    while (outermost->m_enclosing_group != nullptr) {
        outermost = outermost->m_enclosing_group;
    }
    const std::shared_ptr<Graph_texture> owning = outermost->get_owning_graph_texture();
    return owning ? owning->get_evaluation() : Graph_evaluation::faster;
}

auto Texture_graph_node::follows_scene_evaluation() const -> bool
{
    return false;
}

auto Texture_graph_node::get_bake_encoder() const -> Graph_bake_encoder
{
    const std::shared_ptr<Graph_texture> owning = get_owning_graph_texture();
    return owning ? owning->get_bake_encoder() : Graph_bake_encoder::gpu;
}

auto Texture_graph_node::attach_bake(const std::shared_ptr<erhe::graphics::Texture>& bake) const -> bool
{
    const std::shared_ptr<Graph_texture> owning = get_owning_graph_texture();
    if (!bake || !owning) {
        return false;
    }
    if (bake->get_parent().lock() != owning) {
        bake->set_parent(std::static_pointer_cast<erhe::Hierarchy>(owning));
    }
    return true;
}

void Texture_graph_node::detach_bake(const std::shared_ptr<erhe::graphics::Texture>& bake)
{
    if (bake && bake->get_parent().lock()) {
        bake->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    }
}

auto Texture_graph_node::names_other_target(const Texture_graph_node& node, const nlohmann::json& in) -> bool
{
    nlohmann::json current = nlohmann::json::object();
    node.write_parameters(current);
    for (const char* const key : {"material", "scene"}) {
        if (in.contains(key) && (in.value(key, std::string{}) != current.value(key, std::string{}))) {
            return true;
        }
    }
    return false;
}

void Texture_graph_node::draw_preview(App_context& app_context)
{
    // Issue #251: the preview thumbnail is display geometry (an ImGui image
    // widget) laid out in the zoomed node content, so its on-screen size scales
    // with the view, fitted to the node's available content space
    // (center-column width, remaining height when the node has a requested
    // Size). The texture of a display-scaled preview follows the draw noted here
    // (preview_size_pending()); bake / buffer textures keep their configured
    // resolution.
    const float  canvas_size = graph_fit_square();
    const ImRect box         = graph_box(ImVec2{canvas_size, canvas_size});
    const float  size        = box.GetWidth();
    if (uses_display_scaled_preview()) {
        m_preview_draw_state.note_draw(
            app_context.time->get_frame_number(),
            graph_make_preview_draw(box, canvas_size),
            (app_context.graphics_device != nullptr) ? app_context.graphics_device->get_info().max_texture_size : preview_max_texture_size
        );
    }

    if (!m_preview_texture || (app_context.imgui_renderer == nullptr)) {
        ImGui::Dummy(box.GetSize()); // the reserved preview area is an item even before the first render
        return;
    }
    app_context.imgui_renderer->image(
        erhe::imgui::Draw_texture_parameters{
            .texture_reference = m_preview_texture,
            .width             = static_cast<int>(size),
            .height            = static_cast<int>(size),
            .uv0               = app_context.imgui_renderer->get_rtt_uv0(),
            .uv1               = app_context.imgui_renderer->get_rtt_uv1(),
            .filter            = erhe::graphics::Filter::linear,
            .mipmap_mode       = (m_preview_texture->get_level_count() > 1) ? erhe::graphics::Sampler_mipmap_mode::linear : erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .texel_transfer    = erhe::imgui::Texel_transfer::srgb, // graph values are display-encoded, as in Material Maker
            .texel_channels    = (erhe::dataformat::get_component_count(m_preview_texture->get_pixelformat()) == 1) ? erhe::imgui::Texel_channels::red : erhe::imgui::Texel_channels::rgba,
            .debug_label       = "Texture_graph_node preview"
        }
    );
}

} // namespace editor
