#include "texture_graph/nodes/texture_buffer_node.hpp"
#include "texture_graph/nodes/texture_target_tables.hpp"

#include "graph_editor/graph_editor_widgets.hpp"

#include "texture_graph/bake_key_builder.hpp"
#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_graph_widgets.hpp"
#include "texture_graph/texture_payload.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "app_context.hpp"
#include "preview/preview_texture_pool.hpp"
#include "editor_log.hpp"
#include "scene/generated/graph_evaluation.hpp"

#include "erhe_texgen/value_type.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <string>

namespace editor {

using namespace texture_target_tables;

Texture_buffer_node::Texture_buffer_node(App_context& context, const Texture_target_format format, const Target_size_mode size_mode)
    : Texture_graph_node{"Buffer"}
    , m_target_size     {size_mode}
    , m_format          {format}
{
    // context is unused during construction (the part-ctor rule forbids reading
    // App_context here); render_products() receives it as an argument instead.
    static_cast<void>(context);
    // Typed pass-through pins: one input + one output per value type, so a
    // grayscale / rgb / rgba source can each feed the buffer and be sampled back
    // at the matching type. (Pin keys are per-type; a single-type pin would
    // reject the others.)
    make_input_pin (Texture_pin_key::grayscale, "f");
    make_input_pin (Texture_pin_key::rgb,       "rgb");
    make_input_pin (Texture_pin_key::rgba,      "rgba");
    make_output_pin(Texture_pin_key::grayscale, "f");
    make_output_pin(Texture_pin_key::rgb,       "rgb");
    make_output_pin(Texture_pin_key::rgba,      "rgba");
}

void Texture_buffer_node::on_removed_from_graph()
{
    // The undo stack may keep this node; an undo re-inserts it dirty, so it renders again.
    if (m_preview_texture) {
        log_graph_editor->info("Texture graph: buffer '{}' released its target", get_name());
        m_preview_texture.reset();
    }
    mark_dirty();
}

auto Texture_buffer_node::is_exact() const -> bool
{
    return
        (m_evaluation == Buffer_evaluation::exact) ||
        ((m_evaluation == Buffer_evaluation::scene_default) && (get_scene_evaluation() == Graph_evaluation::exact));
}

auto Texture_buffer_node::passes_input() const -> bool
{
    return is_exact() || m_input_is_texture;
}

auto Texture_buffer_node::follows_scene_evaluation() const -> bool
{
    return m_evaluation == Buffer_evaluation::scene_default;
}

auto Texture_buffer_node::is_sampler_source() const -> bool
{
    return !passes_input();
}

auto Texture_buffer_node::descriptor() const -> const erhe::texgen::Node_descriptor*
{
    if (!passes_input()) {
        return nullptr;
    }
    const int input_index = connected_input_index();
    return &texture_pass_through_descriptor(
        (input_index == 0) ? erhe::texgen::Value_type::grayscale :
        (input_index == 1) ? erhe::texgen::Value_type::rgb       : erhe::texgen::Value_type::rgba
    );
}

auto Texture_buffer_node::compose_input_count() const -> std::size_t
{
    return passes_input() ? 1 : Texture_graph_node::compose_input_count();
}

auto Texture_buffer_node::compose_input(const std::size_t i) const -> Texture_payload
{
    if (!passes_input()) {
        return Texture_graph_node::compose_input(i);
    }
    const int input_index = connected_input_index();
    return (input_index >= 0) ? input_from_links(static_cast<std::size_t>(input_index)) : Texture_payload{};
}

auto Texture_buffer_node::get_target_options() const -> Texture_target_options
{
    if (passes_input()) {
        return Texture_graph_node::get_target_options(); // of the preview
    }
    // A grayscale source renders into one channel, as Material Maker's buffer does (doc/editor/texture_graph.md "Buffer node").
    return Texture_target_options{
        .format = (connected_input_index() == 0) ? red_target_format(m_format) : m_format,
        .filter = m_filter,
        .mipmap = m_mipmap
    };
}

auto Texture_buffer_node::preview_output_index() const -> int
{
    // Buffering, render_products() renders the buffer's own input, so the base preview path is not used.
    const int input_index = connected_input_index();
    return passes_input() ? ((input_index >= 0) ? input_index : 2) : -1;
}

auto Texture_buffer_node::has_buffered_image() const -> bool
{
    return m_preview_texture && !Preview_texture_pool::is_pool_texture(m_preview_texture);
}

auto Texture_buffer_node::get_sampled_texture() const -> const erhe::graphics::Texture*
{
    return has_buffered_image() ? m_preview_texture.get() : nullptr;
}

auto Texture_buffer_node::render_target_size() const -> int
{
    return m_target_size.get_size();
}

auto Texture_buffer_node::get_target_size() -> Target_size*
{
    return passes_input() ? nullptr : &m_target_size; // nothing upstream renders for it
}

auto Texture_buffer_node::connected_input_index() const -> int
{
    // Prefer the highest channel count when several inputs are connected.
    for (int i = 2; i >= 0; --i) {
        if (input_from_links(static_cast<std::size_t>(i)).source_node != nullptr) {
            return i;
        }
    }
    return -1;
}

void Texture_buffer_node::evaluate(Texture_graph&)
{
    pull_inputs();
    const int  input_index      = connected_input_index();
    const bool input_is_texture =
        (m_evaluation != Buffer_evaluation::buffer) && (input_index >= 0) &&
        input_from_links(static_cast<std::size_t>(input_index)).source_node->is_sampler_source();
    if (input_is_texture != m_input_is_texture) {
        m_input_is_texture = input_is_texture;
        if (!is_exact()) {
            request_target_sizes(); // a buffer that passes its input is no consumer
        }
    }
    // Each output slot advertises this live node as its producer with its slot's
    // value type; the compose DAG turns that into a sampler-source reading this
    // buffer's rendered texture (converted to the slot type).
    const erhe::texgen::Value_type output_types[3] = {
        erhe::texgen::Value_type::grayscale,
        erhe::texgen::Value_type::rgb,
        erhe::texgen::Value_type::rgba
    };
    for (std::size_t i = 0; i < 3; ++i) {
        Texture_payload payload{};
        payload.source_node  = this;
        payload.output_index = i;
        payload.value_type   = output_types[i];
        set_output(i, payload);
    }
}

void Texture_buffer_node::render_products(App_context& context, Texture_renderer& renderer)
{
    if (context.current_command_buffer == nullptr) {
        return;
    }
    if (passes_input()) {
        m_shows_held_image = false;
        Texture_graph_node::render_products(context, renderer);
        return;
    }
    if (m_pause && has_buffered_image()) {
        m_shows_held_image = true;
        return; // paused - keep the last rendered texture
    }
    const int           input_index = connected_input_index();
    const Texture_input input       = (input_index >= 0) ? typed_input_from_links(static_cast<std::size_t>(input_index)) : Texture_input{};
    m_shows_held_image = false;
    if (input.source.source_node == nullptr) {
        // No source, directly or through an unconnected group input: transparent black (Material Maker's gen_buffer).
        static_cast<void>(render_unsourced(context, renderer, get_preview_texture_ref(), render_target_size(), get_target_options()));
        return;
    }
    // Render the input subtree (never this buffer itself) into our own texture.
    const Texture_compose_dag dag = build_texture_input_dag(input);
    static_cast<void>(render_dag(context, renderer, dag, get_preview_texture_ref(), render_target_size(), get_target_options()));
}

auto Texture_buffer_node::make_sampled_key(Bake_key_builder& builder) const -> std::optional<erhe::hash::Content_hash>
{
    const int           input_index = connected_input_index();
    const Texture_input input       = (input_index >= 0) ? typed_input_from_links(static_cast<std::size_t>(input_index)) : Texture_input{};
    const std::optional<erhe::hash::Content_hash> input_key = builder.get_input_key(input);
    if (!input_key.has_value()) {
        return {};
    }
    return make_target_key(input_key.value(), render_target_size(), get_target_options());
}

auto Texture_buffer_node::request_programs(Texture_renderer& renderer) -> Texture_program_state
{
    if (passes_input() || (m_pause && has_buffered_image())) {
        return Texture_program_state::ready; // renders nothing that is sampled
    }
    const int           input_index = connected_input_index();
    const Texture_input input       = (input_index >= 0) ? typed_input_from_links(static_cast<std::size_t>(input_index)) : Texture_input{};
    if (input.source.source_node == nullptr) {
        return request_unsourced_program(renderer, get_preview_texture_ref(), get_target_options());
    }
    const Texture_compose_dag dag = build_texture_input_dag(input);
    return request_dag_program(renderer, dag, get_preview_texture_ref(), get_target_options());
}

void Texture_buffer_node::collect_bake_pass_sources(std::size_t, std::vector<Texture_graph_node*>& out)
{
    if (const int input_index = connected_input_index(); input_index >= 0) {
        collect_sampled_sources(input_from_links(static_cast<std::size_t>(input_index)).source_node, out);
    }
}

void Texture_buffer_node::collect_bake_pass_shapes(const Texture_renderer& renderer, std::size_t, std::vector<Texture_target_shape>& out)
{
    out.push_back(renderer.get_target_shape(render_target_size(), render_target_size(), get_target_options()));
}

auto Texture_buffer_node::get_sampled_byte_count(const Texture_renderer& renderer) -> std::size_t
{
    return renderer.get_target_shape(render_target_size(), render_target_size(), get_target_options()).get_byte_count();
}

void Texture_buffer_node::imgui()
{
    graph_parameter_row("Evaluation");
    int evaluation_index = static_cast<int>(m_evaluation);
    if (imgui_enum_combo("evaluation", evaluation_index, c_evaluation_labels, c_evaluation_count, content_scale())) {
        m_evaluation = static_cast<Buffer_evaluation>(evaluation_index);
        request_target_sizes();
        mark_dirty();
    }
    if (imgui_target_size_rows(m_target_size, content_scale())) {
        request_target_sizes();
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
    graph_parameter_row("Pause");
    if (ImGui::Checkbox("##pause", &m_pause)) {
        mark_dirty();
    }
}

void Texture_buffer_node::write_parameters(nlohmann::json& out) const
{
    m_target_size.write(out);
    out["evaluation"] = c_evaluation_keys[static_cast<int>(m_evaluation)];
    out["pause"]  = m_pause;
    out["format"] = c_format_keys[static_cast<int>(m_format)];
    out["filter"] = c_filter_keys[static_cast<int>(m_filter)];
    out["mipmap"] = (m_mipmap == Texture_target_mipmap::generated);
}

void Texture_buffer_node::read_parameters(const nlohmann::json& in)
{
    if (m_target_size.read(in)) {
        request_target_sizes();
    }
    m_pause = in.value("pause", m_pause);
    // An absent or unknown key keeps the current value (partial updates of texture_graph_set_parameter).
    if (in.contains("evaluation") && in["evaluation"].is_string()) {
        const int index = find_key(in["evaluation"].get<std::string>(), c_evaluation_keys, c_evaluation_count);
        if (index >= 0) {
            m_evaluation = static_cast<Buffer_evaluation>(index);
            request_target_sizes();
        }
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

} // namespace editor
