#pragma once

#include "texture_graph/nodes/texture_target_size.hpp"
#include "texture_graph/texture_graph_node.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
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
    // The zone's run, whose last input the begin publishes.
    [[nodiscard]] auto has_run_in_progress        () const -> bool override;
    [[nodiscard]] auto make_sampled_key           (Bake_key_builder& builder) const -> std::optional<erhe::hash::Content_hash> override;
    [[nodiscard]] auto is_sampler_source          () const -> bool override;
    [[nodiscard]] auto get_target_options         () const -> Texture_target_options override;
    [[nodiscard]] auto preview_output_index       () const -> int override;
    [[nodiscard]] auto uses_display_scaled_preview() const -> bool override;

    [[nodiscard]] auto get_sampled_byte_count(const Texture_renderer& renderer) -> std::size_t override;
    void recycle_targets(Texture_target_pool& pool) override; // the zone's input image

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

// A zone's run state, as the MCP node listing reports it.
class Texture_iteration_run_status
{
public:
    bool          active          {false};
    int           next_iteration  {0}; // of the run in progress; 0 before init
    std::uint64_t runs_started    {0};
    std::uint64_t runs_completed  {0};
    std::uint64_t last_run_renders{0}; // renders (frames, unless an outer zone renders it) the last completed run took
};

// How much of a zone's run one render records.
enum class Texture_iteration_budget : unsigned int
{
    per_frame = 0, // c_iteration_texel_budget; the rest of the run continues on later frames
    whole_run = 1, // every iteration: a zone inside another zone's loop
    bake_pass = 2  // as per_frame; the Bake_run renders the consumers, so none is requested
};

// End of an iteration zone: renders `init`, then `iterations` times the `loop` subtree,
// spread across frames (doc/editor/texture_graph.md "Iteration").
class Texture_iterate_end_node : public Texture_graph_node
{
public:
    // size_mode is the new-node default, or what a saved graph without the key reads as.
    explicit Texture_iterate_end_node(Target_size_mode size_mode);

    // Implements Texture_graph_node
    void evaluate        (Texture_graph& graph) override;
    void imgui           () override;
    // Records the next part of the run; requests its own render for the next frame until the run completes.
    void render_products (App_context& context, Texture_renderer& renderer) override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    void release_intermediates() override;
    void collect_textures     (Texture_graph_textures& out) const override;
    void on_removed_from_graph() override;
    // Abandons a run in progress: the next render starts from init (a sampled texture changed).
    void request_preview_render() override;
    [[nodiscard]] auto has_run_in_progress        () const -> bool override;
    // Init, loop and every interior target's program.
    [[nodiscard]] auto request_programs           (Texture_renderer& renderer) -> Texture_program_state override;
    [[nodiscard]] auto make_sampled_key           (Bake_key_builder& builder) const -> std::optional<erhe::hash::Content_hash> override;
    [[nodiscard]] auto is_sampler_source          () const -> bool override;
    [[nodiscard]] auto get_target_options         () const -> Texture_target_options override;
    [[nodiscard]] auto preview_output_index       () const -> int override;
    [[nodiscard]] auto render_target_size         () const -> int override;
    [[nodiscard]] auto get_target_size            () -> Target_size* override;
    [[nodiscard]] auto uses_display_scaled_preview() const -> bool override;
    [[nodiscard]] auto exports_input              () const -> bool override;

    // The zone's pass renders the targets inside its loop too, at every depth.
    void collect_bake_pass_sources(std::size_t pass, std::vector<Texture_graph_node*>& out) override;
    void collect_bake_pass_shapes (const Texture_renderer& renderer, std::size_t pass, std::vector<Texture_target_shape>& out) override;
    [[nodiscard]] auto get_bake_pass_texels  (std::size_t pass) -> std::uint64_t override;
    [[nodiscard]] auto get_sampled_byte_count(const Texture_renderer& renderer) -> std::size_t override;
    void render_bake_pass(App_context& context, Texture_renderer& renderer, std::size_t pass) override;
    void recycle_targets (Texture_target_pool& pool) override; // the result
    // Appends the buffers and zones inside the loop, at every depth, without this zone.
    void collect_bake_interior(std::vector<Texture_graph_node*>& out);
    // The image the begin shows after the last iteration.
    [[nodiscard]] auto get_input_byte_count(const Texture_renderer& renderer) const -> std::size_t;
    void recycle_input(Texture_target_pool& pool);

    void set_begin(const std::shared_ptr<Texture_iterate_begin_node>& begin);
    [[nodiscard]] auto get_begin() const -> std::shared_ptr<Texture_iterate_begin_node>;
    [[nodiscard]] auto get_saved_zone() const -> std::size_t;

    [[nodiscard]] auto get_run_status() const -> Texture_iteration_run_status;

    // Renders every iteration now, abandoning a run in progress (an outer zone's interior render).
    void render_whole_run(App_context& context, Texture_renderer& renderer);

    // Texels one whole run renders: init and each iteration with its interior targets (from the last collected interior).
    [[nodiscard]] auto get_run_texels() const -> std::uint64_t;

protected:
    // Abandons a run in progress: the next render starts from init.
    void on_dirty() override;

private:
    void render_run(App_context& context, Texture_renderer& renderer, Texture_iteration_budget budget);
    // Clears the ping-pong slots that hold texture.
    void clear_target(const erhe::graphics::Texture* texture);
    // Texels one iteration of index (1-based) renders, its interior targets included.
    [[nodiscard]] auto get_iteration_texels(int iteration) const -> std::uint64_t;
    // Ends the run: its targets become the published result and the begin's image.
    void publish_run(Texture_iterate_begin_node* begin, int iterations, Texture_iteration_budget budget);
    // Adds the buffers and zones upstream of node that depend on begin to m_interior, dependencies first; returns whether node depends on begin.
    auto collect_interior(Texture_graph_node& node, Texture_iterate_begin_node& begin) -> bool;
    // Consumers of start, inside the groups it feeds and outside the groups it leaves too, re-render with the final images.
    void request_consumer_previews(Texture_graph_node& start);
    // Adds the interior of zone and of the zones nested in it to m_walk_skip.
    void add_walk_skip(const Texture_iterate_end_node& zone);
    // request_consumer_previews() of each zone nested in zone's loop, at any depth, and of its begin.
    void request_nested_consumer_previews(const Texture_iterate_end_node& zone);
    // Requests one more render of node (none for an interior node) and walks its consumers.
    void visit_consumer(Texture_graph_node* node);
    // Fills m_interior for the zone's loop input.
    void collect_zone_interior(Texture_iterate_begin_node* begin, const Texture_input& loop);

    std::weak_ptr<Texture_iterate_begin_node>             m_begin;
    bool                                                  m_begin_in_graph{false};
    std::size_t                                           m_saved_zone    {0};
    Target_size                                           m_target_size;
    int                                                   m_iterations    {5};
    bool                                                  m_shrink        {false};
    Texture_target_format                                 m_format        {Texture_target_format::float16};
    Texture_target_filter                                 m_filter        {Texture_target_filter::linear};
    Texture_target_mipmap                                 m_mipmap        {Texture_target_mipmap::none};
    // Two pairs of ping-pong targets: a run that spans frames renders into the pair that is not published.
    std::array<std::shared_ptr<erhe::graphics::Texture>, 4> m_targets;
    std::size_t                                           m_published_pair{0};
    // The begin's image of the published run (its last iteration's input); m_preview_texture is its result.
    std::shared_ptr<erhe::graphics::Texture>              m_published_input;
    // The run in progress: the pair it renders into, the target of its current image, the next iteration (0: init).
    bool                                                  m_run_active    {false};
    std::size_t                                           m_run_pair      {0};
    std::size_t                                           m_run_current   {0};
    int                                                   m_run_next      {0};
    bool                                                  m_run_init_reads_time{false}; // the init renders on the run's first frame only
    std::uint64_t                                         m_run_renders   {0};
    std::uint64_t                                         m_runs_started  {0};
    std::uint64_t                                         m_runs_completed{0};
    std::uint64_t                                         m_last_run_renders{0};
    // Scratch of the dirty pass, cleared at use.
    std::vector<Texture_sample_binding>                   m_sample_bindings;
    std::vector<Texture_graph_node*>                      m_interior;
    std::vector<Texture_graph_node*>                      m_walk_skip; // interiors at every depth, not requested at publish
    std::unordered_set<Texture_graph_node*>               m_visited;
    std::unordered_set<Texture_graph_node*>               m_depends_on_begin;
    std::vector<Texture_graph_node*>                      m_pending;
};

// Pairs each iterate_end of nodes with the iterate_begin of the same saved zone (graph load, paste).
void pair_texture_iteration_zones(std::span<const std::shared_ptr<Texture_graph_node>> nodes);

// The other node of a zone node's zone, or null.
[[nodiscard]] auto get_texture_iteration_partner(Texture_graph_node& node) -> std::shared_ptr<Texture_graph_node>;

} // namespace editor
