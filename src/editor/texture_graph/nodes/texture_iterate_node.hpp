#pragma once

#include "texture_graph/texture_graph_node.hpp"

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace editor {

class App_context;

// The palette entry that creates an iteration zone (doc/editor/texture_graph.md "Iteration").
inline constexpr std::string_view texture_iterate_palette_type{"iterate"};
inline constexpr std::string_view texture_iterate_begin_type  {"iterate_begin"};
inline constexpr std::string_view texture_iterate_end_type    {"iterate_end"};

// Start of an iteration zone: its output samples the image of the previous iteration.
class Texture_iterate_begin_node : public Texture_graph_node
{
public:
    Texture_iterate_begin_node();

    // Implements Texture_graph_node
    void evaluate        (Texture_graph& graph) override;
    void imgui           () override;
    void render_products (App_context& context, Texture_renderer& renderer) override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    void on_removed_from_graph() override;
    // Also while the zone's iterate_end waits: the begin's image is the end's.
    [[nodiscard]] auto is_waiting_for_program     () const -> bool override;
    [[nodiscard]] auto is_sampler_source          () const -> bool override;
    [[nodiscard]] auto get_target_options         () const -> Texture_target_options override;
    [[nodiscard]] auto preview_output_index       () const -> int override;
    [[nodiscard]] auto uses_display_scaled_preview() const -> bool override;

    // Called by the zone's iterate_end; null while no iteration has an image.
    void set_loop_texture(const std::shared_ptr<erhe::graphics::Texture>& texture, const Texture_target_options& options);

    // The zone id read from a saved graph or clipboard, matched by pair_texture_iteration_zones().
    [[nodiscard]] auto get_saved_zone() const -> std::size_t;

    // Set by Texture_iterate_end_node::set_begin().
    void set_end(const std::shared_ptr<Texture_graph_node>& end);
    [[nodiscard]] auto get_end() const -> std::shared_ptr<Texture_graph_node>;

private:
    std::weak_ptr<Texture_graph_node> m_end;
    Texture_target_options            m_target_options{};
    std::size_t                       m_saved_zone    {0};
};

// End of an iteration zone: renders `init`, then `iterations` times the `loop` subtree.
class Texture_iterate_end_node : public Texture_graph_node
{
public:
    Texture_iterate_end_node();

    // Implements Texture_graph_node
    void evaluate        (Texture_graph& graph) override;
    void imgui           () override;
    void render_products (App_context& context, Texture_renderer& renderer) override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    void on_removed_from_graph() override;
    // Init, loop and every interior target's program.
    [[nodiscard]] auto request_programs           (Texture_renderer& renderer) -> Texture_program_state override;
    [[nodiscard]] auto is_sampler_source          () const -> bool override;
    [[nodiscard]] auto get_target_options         () const -> Texture_target_options override;
    [[nodiscard]] auto preview_output_index       () const -> int override;
    [[nodiscard]] auto render_target_size         () const -> int override;
    [[nodiscard]] auto uses_display_scaled_preview() const -> bool override;
    [[nodiscard]] auto exports_input              () const -> bool override;

    void set_begin(const std::shared_ptr<Texture_iterate_begin_node>& begin);
    [[nodiscard]] auto get_begin() const -> std::shared_ptr<Texture_iterate_begin_node>;
    [[nodiscard]] auto get_saved_zone() const -> std::size_t;

private:
    // Adds the buffers and zones upstream of node that depend on begin to m_interior, dependencies first; returns whether node depends on begin.
    auto collect_interior(Texture_graph_node& node, Texture_iterate_begin_node& begin) -> bool;
    // Consumers of the begin node, inside the groups it feeds too, re-render with the final images.
    void request_begin_consumer_previews(Texture_iterate_begin_node& begin);
    // Requests one more render of node (none for an interior node) and walks its consumers.
    void visit_begin_consumer(Texture_graph_node* node);
    // Fills m_interior for the zone's loop input.
    void collect_zone_interior(Texture_iterate_begin_node* begin, const Texture_input& loop);

    std::weak_ptr<Texture_iterate_begin_node>             m_begin;
    bool                                                  m_begin_in_graph{false};
    std::size_t                                           m_saved_zone    {0};
    int                                                   m_size_index    {2};    // 0:128 1:256 2:512 3:1024 4:2048
    int                                                   m_iterations    {5};
    bool                                                  m_shrink        {false};
    Texture_target_format                                 m_format        {Texture_target_format::float16};
    Texture_target_filter                                 m_filter        {Texture_target_filter::linear};
    Texture_target_mipmap                                 m_mipmap        {Texture_target_mipmap::none};
    std::array<std::shared_ptr<erhe::graphics::Texture>, 2> m_targets;
    // Scratch of the dirty pass, cleared at use.
    std::vector<Texture_sample_binding>                   m_sample_bindings;
    std::vector<Texture_graph_node*>                      m_interior;
    std::unordered_set<Texture_graph_node*>               m_visited;
    std::unordered_set<Texture_graph_node*>               m_depends_on_begin;
    std::vector<Texture_graph_node*>                      m_pending;
};

// Pairs each iterate_end of nodes with the iterate_begin of the same saved zone (graph load, paste).
void pair_texture_iteration_zones(std::span<const std::shared_ptr<Texture_graph_node>> nodes);

// The other node of a zone node's zone, or null.
[[nodiscard]] auto get_texture_iteration_partner(Texture_graph_node& node) -> std::shared_ptr<Texture_graph_node>;

} // namespace editor
