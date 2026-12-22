#pragma once

#include "texture_graph/nodes/texture_target_size.hpp"
#include "texture_graph/texture_graph_node.hpp"

namespace editor {

class App_context;

// Whether a buffer renders its input to a texture (doc/editor/texture_graph.md "Faster and exact evaluation").
enum class Buffer_evaluation : unsigned int
{
    buffer        = 0, // always
    scene_default = 1, // Scene_settings::graph_evaluation
    faster        = 2, // unless the input is a texture already
    exact         = 3  // never: the input composes into each reader
};

// Buffer node: an explicit render-to-texture cut point
// (doc/editor/texture_graph.md; Material Maker's gen_buffer.gd). It renders its
// connected input subtree ONCE into a persistent square texture at an absolute
// power-of-two resolution or a scale of its consumers' (Target_size), then exposes that texture as a sampler2D source
// downstream - so a filter that samples its input many times (blur, warp) reads
// cheap texture taps instead of the whole upstream subtree being inlined per
// tap.
//
// It carries three typed input pins (f / rgb / rgba) and three matching output
// pins so any value type can pass through (pin keys are per-type). The
// highest-channel connected input is rendered; each output slot samples the one
// rendered rgba texture (format, filter and mipmap are parameters), converted to that slot's value type at compose time
// (the compose DAG walk stops here - build_texture_compose_dag emits a
// sampler-source Compose_node for this node instead of recursing into its
// input).
//
// The buffer is itself a small sink for its input subtree: its render_products()
// composes + renders its input each dirty pass (buffers are rendered in
// topological order, before their downstream consumers, so a buffer feeding
// another buffer works). "Pause" skips re-rendering, freezing the last texture.
class Texture_buffer_node : public Texture_graph_node
{
public:
    // format and size_mode are the new-node defaults, or what a saved graph without the keys reads as.
    Texture_buffer_node(App_context& context, Texture_target_format format, Target_size_mode size_mode);

    // Implements Texture_graph_node
    void evaluate           (Texture_graph& graph) override;
    void imgui              () override;
    [[nodiscard]] auto make_sampled_key(Bake_key_builder& builder) const -> std::optional<erhe::hash::Content_hash> override;
    void render_products    (App_context& context, Texture_renderer& renderer) override;
    void write_parameters   (nlohmann::json& out) const override;
    void read_parameters    (const nlohmann::json& in) override;
    void on_removed_from_graph() override;
    [[nodiscard]] auto request_programs     (Texture_renderer& renderer) -> Texture_program_state override;
    [[nodiscard]] auto is_sampler_source    () const -> bool  override;
    // Null while the node holds a preview only, whose size follows the zoom.
    [[nodiscard]] auto get_sampled_texture  () const -> const erhe::graphics::Texture* override;
    [[nodiscard]] auto get_target_options   () const -> Texture_target_options override;
    [[nodiscard]] auto preview_output_index () const -> int   override;
    [[nodiscard]] auto render_target_size   () const -> int   override;
    [[nodiscard]] auto get_target_size      () -> Target_size* override;
    void collect_bake_pass_sources(std::size_t pass, std::vector<Texture_graph_node*>& out) override;
    void collect_bake_pass_shapes (const Texture_renderer& renderer, std::size_t pass, std::vector<Texture_target_shape>& out) override;
    [[nodiscard]] auto get_sampled_byte_count(const Texture_renderer& renderer) -> std::size_t override;
    // The buffer's texture is sampled by downstream compositions at its
    // own resolution - never display-scaled.
    [[nodiscard]] auto uses_display_scaled_preview() const -> bool override { return passes_input(); }
    [[nodiscard]] auto follows_scene_evaluation() const -> bool override;
    // Of a buffer that passes its input.
    [[nodiscard]] auto descriptor         () const -> const erhe::texgen::Node_descriptor* override;
    [[nodiscard]] auto compose_input_count() const -> std::size_t override;
    [[nodiscard]] auto compose_input      (std::size_t i) const -> Texture_payload override;

private:
    // Index (0..2) of the connected input pin to render, preferring the highest
    // channel count (rgba > rgb > f); -1 when nothing is connected.
    [[nodiscard]] auto connected_input_index() const -> int;
    [[nodiscard]] auto is_exact             () const -> bool;
    [[nodiscard]] auto passes_input         () const -> bool;
    // Whether the node's texture is one the buffer rendered, not its preview while it passed its input.
    [[nodiscard]] auto has_buffered_image   () const -> bool;

    Target_size           m_target_size;
    bool                  m_pause     {false};
    Buffer_evaluation     m_evaluation{Buffer_evaluation::buffer};
    bool                  m_input_is_texture{false}; // at the last evaluation
    Texture_target_format m_format    {Texture_target_format::float16};
    Texture_target_filter m_filter    {Texture_target_filter::linear};
    Texture_target_mipmap m_mipmap    {Texture_target_mipmap::none};
};

} // namespace editor
