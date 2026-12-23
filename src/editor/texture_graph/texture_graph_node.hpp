#pragma once

#include "texture_graph/block_family.hpp"
#include "texture_graph/texture_payload.hpp"
#include "texture_graph/texture_renderer.hpp"
#include "graph_editor/graph_editor_node.hpp"
#include "graph_editor/preview_texture_size.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct ImDrawList;

enum class Graph_evaluation : unsigned int; // scene/generated/graph_evaluation.hpp
enum class Graph_bake_encoder : unsigned int; // scene/generated/graph_bake_encoder.hpp

namespace ax::NodeEditor { class EditorContext; }
namespace erhe::graphics { class Texture; }
namespace erhe::hash     { class Content_hash; }
namespace erhe::texgen {
    class Node_descriptor;
    class Compose_node;
}

namespace editor {

class App_context;
class Bake_compressor;
class Bake_key_builder;
class Graph_texture;
class Installed_bake;
class Node_bake;
class Stored_bake;
class Target_size;
class Texture_compose_dag;
class Texture_graph;

// Base class for all texture graph nodes.
//
// Mirrors Geometry_graph_node: payload storage per pin slot, input pulling
// from links, and ax::NodeEditor rendering with input pins on the left edge
// and output pins on the right edge. Texture payloads reference the producing
// node output rather than carrying a texture (see Texture_payload); the actual
// GLSL composition happens at the sink nodes (preview / output), added in a
// later step.
//
// Nodes are born dirty; parameter edits in imgui() must call mark_dirty().
// Texture_graph::evaluate_if_dirty() re-runs dirty nodes and everything
// downstream of them (dirtiness propagates along links in topological order);
// clean nodes keep their cached output payloads.
//
// Evaluation is synchronous (composition is cheap - decision 8 in
// doc/editor/texture_graph.md), so unlike the geometry graph there is no async
// shadow-clone machinery here.
// The textures a graph holds, by how long they live (doc/editor/graph_texture.md "Residency").
class Texture_graph_textures
{
public:
    std::vector<const erhe::graphics::Texture*> final_bakes;
    std::vector<const erhe::graphics::Texture*> intermediates;
};

class Texture_graph_node : public Graph_editor_node
{
public:
    explicit Texture_graph_node(const char* label);

    // Payload of the single source connected to input pin slot i (empty when
    // unconnected). Multi-link inputs are not used by the MVP node set; if a
    // later node needs fan-in it accumulates here.
    [[nodiscard]] auto input_from_links(std::size_t i) const -> Texture_payload;

    // The payload a link from output slot i carries; a group and its input node resolve it through the group's boundary.
    [[nodiscard]] virtual auto get_linked_output(std::size_t i) const -> Texture_payload;

    // The upstream sources a composition and an iteration zone walk: the linked inputs, or across a group boundary.
    [[nodiscard]] virtual auto compose_input_count() const -> std::size_t;
    [[nodiscard]] virtual auto compose_input(std::size_t i) const -> Texture_payload;

    // True for a node whose outputs are the outputs of other nodes (a group): composing it composes them.
    [[nodiscard]] virtual auto forwards_outputs() const -> bool;

    // Whether the node leaves the choice between faster and exact to the scene.
    [[nodiscard]] virtual auto follows_scene_evaluation() const -> bool;

    // The group whose subgraph holds this node; mark_dirty() reports to it.
    void set_enclosing_group(Texture_graph_node* group);
    [[nodiscard]] auto get_enclosing_group() const -> Texture_graph_node*;

    // A change inside this node's subgraph (groups only).
    virtual void on_inner_change();

    // Expression references (doc/editor/texture_graph.md "Parameter expressions"): ".." is the enclosing group.
    [[nodiscard]] auto resolve_expression_object(std::string_view path) const -> erhe::property::Dependency_object* override;

    // Whether an expression drives the parameter; a group does not write a linked value to such a target.
    [[nodiscard]] virtual auto has_parameter_expression(std::string_view name) const -> bool;

    // Why applying these parameters would break the node's links, or empty when they can be applied.
    [[nodiscard]] virtual auto refuse_parameters(const nlohmann::json& in) const -> std::string;

    // input_from_links(i) together with the value type of input pin slot i.
    [[nodiscard]] auto typed_input_from_links(std::size_t i) const -> Texture_input;

    // Stores input_from_links() into every input payload slot. Call at the
    // start of evaluate() so imgui() and downstream sinks can read the inputs
    // via get_input() without re-walking the links.
    void pull_inputs();

    [[nodiscard]] auto get_input (std::size_t i) const -> const Texture_payload&;
    [[nodiscard]] auto get_output(std::size_t i) const -> const Texture_payload&;
    void set_input      (std::size_t i, const Texture_payload& payload);
    void set_output     (std::size_t i, const Texture_payload& payload);
    void make_input_pin (std::size_t key, std::string_view name);
    void make_output_pin(std::size_t key, std::string_view name);


    // Preview / sink rendering (Phase 3 Step 3). The window drives a per-frame
    // refresh: a node whose composition changed (mark_dirty() set the flag)
    // recomposes and re-renders its preview / bakes its output once, then the
    // result is cached. See Texture_graph_baker::update().
    [[nodiscard]] auto preview_needs_render() const -> bool;
    void clear_preview_needs_render(); // before the render, which notes again whether it reads $time
    void drop_render_request();        // after it
    // Re-renders the products once without re-evaluating (a sampled texture changed, the composition did not).
    virtual void request_preview_render();

    // The window marks a node whose render found a program pending; the mark holds
    // off its re-render until a program arrives or the node is marked dirty.
    void mark_program_wait();
    // Whether this node's texture, or its enclosing group's, waits for a program.
    [[nodiscard]] virtual auto is_waiting_for_program() const -> bool;
    // Whether this node's texture is the published result of an iteration run that continues on later frames.
    [[nodiscard]] virtual auto has_run_in_progress() const -> bool;
    // The programs a render of this node as a group's or zone's inner target needs,
    // requested; ready for a node that renders none there.
    [[nodiscard]] virtual auto request_programs(Texture_renderer& renderer) -> Texture_program_state;

    // Index of the output slot shown as this node's preview thumbnail, or a
    // negative value when the node has no previewable output (e.g. the output
    // node, which renders its own baked result instead). Default: output 0 when
    // the node has any output pins.
    [[nodiscard]] virtual auto preview_output_index() const -> int;

    // The texture drawn as this node's thumbnail (preview or bake result). The
    // window's render helper (re)creates it; the base draws it in node_editor().
    [[nodiscard]] auto get_preview_texture() const -> const std::shared_ptr<erhe::graphics::Texture>&;
    [[nodiscard]] auto get_preview_texture_ref() -> std::shared_ptr<erhe::graphics::Texture>&;

    // Resolution of the rendered preview / bake texture (square).
    [[nodiscard]] virtual auto render_target_size() const -> int;

    // The size choice of a node that owns an intermediate target (buffer, iteration end), else null.
    [[nodiscard]] virtual auto get_target_size() -> Target_size*;

    // A change the target sizes depend on that is no node or link change of the graph: the next
    // evaluation of the outermost graph holding this node resolves them.
    void request_target_sizes();

    // Whether the preview texture follows the thumbnail's on-canvas display size and
    // comes from Preview_texture_pool (doc/editor/texture_graph.md "Preview textures").
    // True for plain thumbnail previews; overridden false where the
    // texture is content with a configured resolution (buffer / output /
    // material output nodes, whose "size" is a serialized parameter).
    [[nodiscard]] virtual auto uses_display_scaled_preview() const -> bool;

    // The texture size that fits the draws of the last frame that drew the node.
    [[nodiscard]] auto get_preview_desired_texture_size() const -> int;
    [[nodiscard]] auto get_preview_draw() const -> const Preview_draw&; // sizes 0 before the first draw

    // Whether only the size of a display-scaled preview is out of date: its picture is current.
    [[nodiscard]] auto preview_size_pending() const -> bool;
    // A render at the desired size failed: the old picture stays until another size is desired or the composition changes.
    void refuse_preview_size();

    // Recomposes this node's subtree and (re)renders its products: the base
    // renders the primary output into the preview thumbnail; sink nodes (the
    // output node) override this to bake and assign a Content_library texture.
    // Called by Texture_graph_baker::update() for nodes whose composition
    // changed. Uses context.current_command_buffer; a no-op when it is null or
    // not recording, when the node has no descriptor, or when the composition
    // contains an error marker (the previous good texture is kept).
    virtual void render_products(App_context& context, Texture_renderer& renderer);

    // render_products() of a node of which only preview_size_pending(): what it renders for others is current.
    virtual void render_preview_size(App_context& context, Texture_renderer& renderer);

    virtual void evaluate(Texture_graph& graph);

    // Node <-> texgen bridge (doc/editor/texture_graph.md, decision 4).
    //
    // descriptor() returns this node's immutable texgen Node_descriptor (the
    // GLSL snippet table shared by every instance of the type), or nullptr for
    // a sink node that has no descriptor of its own (e.g. the output node
    // arriving in Step 3). configure() pushes this node's live parameter values
    // into a Compose_node built from that descriptor (set_float / set_color /
    // set_enum_index / set_bool / set_size_exponent / set_seed).
    //
    // The editor node's pins are built FROM the descriptor
    // (build_pins_from_descriptor), so the pin count / order / types can never
    // drift from the descriptor's inputs and outputs. Step 3 walks the graph to
    // assemble a Compose_node DAG mirroring the editor graph and composes one
    // fragment shader; this step only establishes the descriptor, the
    // parameter values and the pins.
    [[nodiscard]] virtual auto descriptor() const -> const erhe::texgen::Node_descriptor*;
    virtual void configure(erhe::texgen::Compose_node& compose_node) const;

    // True for a node whose outputs are a texture sampled downstream rather than
    // inlined GLSL: the buffer node (its own render of its input subtree) and the
    // image node (a content library texture). The compose DAG walk stops there.
    [[nodiscard]] virtual auto is_sampler_source() const -> bool;

    // The texture a sampler source binds; null while it has none (a buffer that has not rendered yet).
    [[nodiscard]] virtual auto get_sampled_texture() const -> const erhe::graphics::Texture*;

    // The format of a sampler source's target and the filter and mipmap of the
    // sampler that reads it downstream; the default is the preview target's.
    [[nodiscard]] virtual auto get_target_options() const -> Texture_target_options;

    // Whether texture_graph_export_png renders the subtree linked to an input
    // instead of this node's output: true for a node without a descriptor that has inputs.
    [[nodiscard]] virtual auto exports_input() const -> bool;

    // Called when the node leaves the graph (deletion, undo of add, graph
    // clear / load). Side effects outside the graph (e.g. a sink node's
    // preview / output textures) must be released here rather than in the
    // destructor, since the node object may stay alive in the undo stack.
    virtual void on_removed_from_graph();

    // Drops every texture but a final bake; the next render makes them again (doc/editor/graph_texture.md "Residency").
    virtual void release_intermediates();
    // Appends the textures this node holds; a texture may be listed more than once.
    virtual void collect_textures(Texture_graph_textures& out) const;
    // Whether the node's texture is a final bake (the Output and Material output nodes).
    [[nodiscard]] virtual auto is_bake_output() const -> bool;

    // The content key of a sampler source's texture (doc/editor/graph_texture.md "Bake keys"); nullopt without one.
    [[nodiscard]] virtual auto make_sampled_key(Bake_key_builder& builder) const -> std::optional<erhe::hash::Content_hash>;
    // Appends each bake this node makes, with its key (the Output and Material output nodes). The graph is evaluated.
    virtual void collect_bakes(std::vector<Node_bake>& out) const;
    // Resolves the references collect_bakes() reads the material slots through. Main thread.
    virtual void resolve_bake_references();
    // Renders the products with stored bakes in the place of rendered ones; one per collect_bakes() entry.
    virtual void install_bakes(App_context& context, Texture_renderer& renderer, std::span<const Installed_bake> bakes);

    // The block-compressed versions of an output node's bakes (doc/editor/graph_texture.md "Compressed bakes"). Main thread.
    // Binds them once none is pending; those already bound are reported alone.
    virtual void compress(Bake_compressor& compressor);
    [[nodiscard]] virtual auto has_compression() const -> bool;
    // Of the compressed versions; nullopt without one.
    [[nodiscard]] virtual auto get_compressed_family() const -> std::optional<Block_family>;
    // The choice the compressed versions were made with; nullopt without one.
    [[nodiscard]] virtual auto get_compressed_encoder() const -> std::optional<Graph_bake_encoder>;
    // Binds the uncompressed bakes again and restores the materials' layout settings; a released bake leaves its slot empty.
    virtual void drop_compression();

    // The uncompressed bakes that left the GPU, by Node_bake::index; null for a resident one.
    [[nodiscard]] virtual auto get_released_bakes() const -> std::span<const std::shared_ptr<const Stored_bake>>;
    // Drops the uncompressed bake from the GPU when every slot that samples it samples a compressed version.
    virtual void release_bake(std::size_t index, const std::shared_ptr<const Stored_bake>& stored);
    // texture is the released bake again; what the slots sample does not change.
    virtual void restore_bake(std::size_t index, const std::shared_ptr<erhe::graphics::Texture>& texture);
    // The serial of an output node's last bakes; 0 for any other node.
    [[nodiscard]] virtual auto get_bake_serial() const -> std::uint64_t;
    // Whether something the node reads arrives on a later frame: its key and its bake change then.
    [[nodiscard]] virtual auto is_waiting_for_source() const -> bool;
    // Whether the last render of the node's texture shows, or samples, an image a paused buffer holds.
    [[nodiscard]] auto shows_held_image() const -> bool;

    // The passes a Bake_run renders of this node (doc/editor/graph_texture.md "Bake schedule"): one of a sampler source,
    // one per bake of an output node. The graph is evaluated. Main thread.
    [[nodiscard]] virtual auto get_bake_pass_count() const -> std::size_t;
    // Appends the sampler sources the pass reads; one may be listed more than once.
    virtual void collect_bake_pass_sources(std::size_t pass, std::vector<Texture_graph_node*>& out);
    // Appends the targets the pass takes; none for a bake whose texture is there already.
    virtual void collect_bake_pass_shapes(const Texture_renderer& renderer, std::size_t pass, std::vector<Texture_target_shape>& out);
    [[nodiscard]] virtual auto get_bake_pass_texels(std::size_t pass) -> std::uint64_t;
    [[nodiscard]] virtual auto request_bake_pass_programs(Texture_renderer& renderer, std::size_t pass) -> Texture_program_state;
    virtual void render_bake_pass(App_context& context, Texture_renderer& renderer, std::size_t pass);
    // Around the passes of an output node.
    virtual void begin_bake();
    virtual void end_bake();
    // The size of the texture a sampler source shows once its pass is done.
    [[nodiscard]] virtual auto get_sampled_byte_count(const Texture_renderer& renderer) -> std::size_t;
    // Gives a sampler source's texture back; a later render makes it again.
    virtual void recycle_targets(Texture_target_pool& pool);

    // Why an input's link cannot compose (an input read as $in.texture fed by a non-buffer), or empty.
    [[nodiscard]] auto get_link_error() const -> const std::string&;

    // Why the last render_dag() of this node rendered nothing (composition or compile failure,
    // or a sampled texture that did not render); empty after a render or while a program is pending.
    [[nodiscard]] auto get_render_error() const -> const std::string&;

    // The Graph_texture asset this node belongs to (set when the node is added
    // to a graph). A sink node uses it so an in-window "assign to material" binds
    // the material to the owning asset (a live, persisted texture_reference) rather
    // than pushing a one-off baked texture. Graphs only live in the content
    // library, so this is always set for a node in a graph.
    void set_owning_graph_texture(const std::weak_ptr<Graph_texture>& graph_texture);
    [[nodiscard]] auto get_owning_graph_texture() const -> std::shared_ptr<Graph_texture>;
    // Graph_texture::get_bake_encoder(), the default without an owner.
    [[nodiscard]] auto get_bake_encoder() const -> Graph_bake_encoder;
    // Graph_texture::get_evaluation() of the outermost graph, the default without an owner.
    [[nodiscard]] auto get_scene_evaluation() const -> Graph_evaluation;

    // The time of the outermost Graph Texture holding this node, through enclosing groups ($time).
    [[nodiscard]] auto get_graph_time() const -> float;
    // A composition this node rendered since its last render request read $time.
    void note_time_read();
    [[nodiscard]] auto reads_time() const -> bool;

protected:
    // Implements Graph_editor_node - also invalidates this node's preview cache.
    void on_dirty() override;

    // A bake is a child prim of the owning Graph Texture, so it enters and leaves the content library with it
    // (insert, remove, undo, redo). False when the node has no owning asset.
    [[nodiscard]] auto attach_bake(const std::shared_ptr<erhe::graphics::Texture>& bake) const -> bool;
    static void detach_bake(const std::shared_ptr<erhe::graphics::Texture>& bake);
    // Whether the parameters in name another material or scene than an output node has.
    [[nodiscard]] static auto names_other_target(const Texture_graph_node& node, const nlohmann::json& in) -> bool;

    // Composes `dag` (its sink), binds every sampler-source texture the
    // composition samples (from dag.sampler_sources), and renders the result
    // into `target` at `size`. Returns render_into's success. Shared by the
    // base preview, the output/material bake and the buffer and image nodes'
    // renders, so sampler binding is wired in exactly one place. A no-op (returns false, keeping the
    // previous texture) when the DAG is empty, the composition errors, or a
    // sampled buffer has not produced its texture yet.
    [[nodiscard]] auto render_dag(
        App_context&                              context,
        Texture_renderer&                         renderer,
        const Texture_compose_dag&                dag,
        std::shared_ptr<erhe::graphics::Texture>& target,
        int                                       size,
        const Texture_target_options&             target_options = {},
        Texture_target_owner                      target_owner = Texture_target_owner::node
    ) -> bool;

    // render_dag() into the display-scaled preview, at the size its draws ask for.
    void render_preview_dag(App_context& context, Texture_renderer& renderer, const Texture_compose_dag& dag);

    // What render_dag() notes of a composition (its $time, a held image it samples), for one that is not rendered.
    void note_dag_inputs(const Texture_compose_dag& dag);

    // The program of render_dag() into target with target_options, requested; pending also
    // while a texture it samples waits for a program.
    [[nodiscard]] auto request_dag_program(
        Texture_renderer&                               renderer,
        const Texture_compose_dag&                      dag,
        const std::shared_ptr<erhe::graphics::Texture>& target,
        const Texture_target_options&                   target_options = {}
    ) -> Texture_program_state;
    // The program of render_unsourced() into target, requested.
    [[nodiscard]] auto request_unsourced_program(
        Texture_renderer&                               renderer,
        const std::shared_ptr<erhe::graphics::Texture>& target,
        const Texture_target_options&                   target_options = {}
    ) -> Texture_program_state;

    // Renders transparent black into `target`: what a target holds when its input has no source
    // (Material Maker's default generated shader).
    [[nodiscard]] auto render_unsourced(
        App_context&                              context,
        Texture_renderer&                         renderer,
        std::shared_ptr<erhe::graphics::Texture>& target,
        int                                       size,
        const Texture_target_options&             target_options = {}
    ) -> bool;

    // Creates one input pin per descriptor input and one output pin per
    // descriptor output, keyed by each endpoint's Value_type. Keeps the editor
    // node's pins in lockstep with the descriptor.
    void build_pins_from_descriptor(const erhe::texgen::Node_descriptor& descriptor);

    // Sets the link error from the inputs the descriptor reads as a sampler; logs when it changes. Call in evaluate().
    void update_sampler_input_error(const erhe::texgen::Node_descriptor& descriptor);

    // Sets the link error; logs a new non-empty one once.
    void set_link_error(std::string&& error);

    // Removes every pin and payload slot; the pins must have no links.
    void clear_pins();

    // Whether any input or output pin has a link.
    [[nodiscard]] auto has_links() const -> bool;

    // Implements Graph_editor_node
    [[nodiscard]] auto pin_key_color(std::size_t key) const -> ImU32 override;
    void commit_parameter_operation(App_context& context, std::string&& before_parameters, std::string&& after_parameters) override;
    // Draws the node's preview thumbnail after its content widgets.
    void after_node_content(App_context& context) override;

    std::vector<Texture_payload>             m_input_payloads;
    std::vector<Texture_payload>             m_output_payloads;
    std::weak_ptr<Graph_texture>             m_owning_graph_texture;
    std::shared_ptr<erhe::graphics::Texture> m_preview_texture;
    bool                                     m_preview_needs_render{true};
    bool                                     m_program_wait{false};
    int                                      m_refused_preview_size{0}; // 0 = none
    bool                                     m_reads_time{false};
    bool                                     m_shows_held_image{false};
    Preview_draw_state                       m_preview_draw_state; // of display-scaled previews
    Texture_graph_node*                      m_enclosing_group{nullptr};
    std::string                              m_link_error;
    std::string                              m_render_error;

private:
    void draw_preview(App_context& context);
};

// Resolves each sampler source of dag to its rendered texture and sampler options (clears out first).
void make_texture_sample_bindings(const Texture_compose_dag& dag, std::vector<Texture_sample_binding>& out);

// Names the first sampler source of dag without a texture and its render error; empty when every one has a texture.
[[nodiscard]] auto describe_missing_sampled_texture(const Texture_compose_dag& dag) -> std::string;

// Whether a texture dag samples shows an image a paused buffer holds.
[[nodiscard]] auto texture_dag_samples_held_image(const Texture_compose_dag& dag) -> bool;

// Whether a texture dag samples waits for a program.
[[nodiscard]] auto texture_dag_waits_for_program(const Texture_compose_dag& dag) -> bool;

// Whether a texture dag samples is not current: it waits for a program, it or its enclosing
// group waits for a requested render, it or a node upstream of it has an iteration run in
// progress, or a node upstream of it changed and is not evaluated.
[[nodiscard]] auto texture_dag_samples_pending_texture(const Texture_compose_dag& dag) -> bool;

// Appends the sampler sources a composition of node samples, node itself when it is one.
void collect_sampled_sources(Texture_graph_node* node, std::vector<Texture_graph_node*>& out);

// By Texture_pin_key.
[[nodiscard]] auto get_texture_pin_kind_name(std::size_t key) -> const char*;
[[nodiscard]] auto get_texture_pin_color    (std::size_t key) -> ImU32;

} // namespace editor
