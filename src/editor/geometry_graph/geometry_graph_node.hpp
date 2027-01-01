#pragma once

#include "geometry_graph/geometry_payload.hpp"
#include "editor_item_bits.hpp"
#include "graph_editor/graph_editor_node.hpp"
#include "graph_editor/preview_texture_size.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace ax::NodeEditor { class EditorContext; }
namespace erhe::asset_store { class Key_builder; }
namespace erhe::graphics { class Texture; }
namespace erhe::primitive { class Primitive; }
namespace erhe::scene { class Xformable; using Node = Xformable; }
namespace erhe::scene_renderer { class Mesh_memory; }

namespace editor {

class App_context;
class Geometry_graph;
class Geometry_graph_node;
class Graph_mesh;
class Graph_mesh_bake_inputs;
class IGeometry_graph_owner;
class Operation;
class Render_geometries;
class Scene_root;
class Preview_highlight;
class Taken_elements;

// Applies the Geometry::process() flags every generator / operation node
// needs on its output geometry, so downstream operation nodes find
// connectivity and edges present. Final render oriented processing
// (normals, tangents, texture coordinates) happens in the scene output
// node.
void process_for_graph(erhe::geometry::Geometry& geometry);

// The mesh the part list makes, processed for the graph; null for a list of no parts or more than c_max_kit_part_count.
[[nodiscard]] auto make_part_geometry(const Kit_part_list& part, float hard_edge_degrees) -> std::shared_ptr<erhe::geometry::Geometry>;
// The region as a flat mesh in the xy plane, with a front and a back.
[[nodiscard]] auto make_region_geometry(const erhe::geometry::Region_2d& region, std::shared_ptr<erhe::geometry::Geometry>& out_geometry) -> erhe::geometry::Region_status;
// Adds the reason of a refused part, of this node or of one before it.
void add_part_refusal(const std::shared_ptr<const Kit_part_list>& part, std::vector<std::string>& out_warnings);

// Draws Geometry_graph_node::get_warnings() at the end of a node's content.
void graph_show_warnings(const Geometry_graph_node& node);
void graph_show_warnings(std::span<const std::string> warnings);

// By Geometry_pin_key.
[[nodiscard]] auto get_geometry_pin_color(std::size_t key) -> ImU32;

// JSON helpers for node parameter (de)serialization.
void write_vec3 (nlohmann::json& out, const char* key, const glm::vec3& value);
void write_vec4 (nlohmann::json& out, const char* key, const glm::vec4& value);
void write_ivec3(nlohmann::json& out, const char* key, const glm::ivec3& value);
[[nodiscard]] auto read_vec3 (const nlohmann::json& in, const char* key, const glm::vec3& fallback) -> glm::vec3;
[[nodiscard]] auto read_vec4 (const nlohmann::json& in, const char* key, const glm::vec4& fallback) -> glm::vec4;
[[nodiscard]] auto read_ivec3(const nlohmann::json& in, const char* key, const glm::ivec3& fallback) -> glm::ivec3;

// The number from 0 to last the key has; the fallback where it has none or another number.
[[nodiscard]] auto read_index(const nlohmann::json& in, const char* key, int fallback, int last) -> int;
template <typename T>
[[nodiscard]] auto read_enum_index(const nlohmann::json& in, const char* const key, const T fallback, const T last) -> T
{
    return static_cast<T>(read_index(in, key, static_cast<int>(fallback), static_cast<int>(last)));
}

// Identifies one group subgraph (doc/editor/geometry_nodes.md "Entered groups").
class Group_edit_scope
{
};

// Base class for all geometry graph nodes.
//
// Follows the Shader_graph_node pattern: payload storage per pin slot,
// accumulate-from-links input pulling, and ax::NodeEditor rendering with
// input pins on the left edge and output pins on the right edge.
//
// Nodes are born dirty; parameter edits in imgui() must call mark_dirty().
// Geometry_graph::evaluate() re-runs dirty nodes and everything downstream
// of them (dirtiness propagates along links in topological order); clean
// nodes keep their cached output payloads.
class Geometry_graph_node : public Graph_editor_node
{
public:
    explicit Geometry_graph_node(const char* label);

    // Pulls and combines payloads from all links connected to input pin slot i.
    // See Geometry_payload::operator+=() for multi-link semantics.
    [[nodiscard]] auto accumulate_input_from_links(std::size_t i) const -> Geometry_payload;

    // Stores accumulate_input_from_links() into every input payload slot.
    // Call at the start of evaluate() so imgui() can display input values
    // via get_input() without re-pulling (geometry accumulation allocates).
    void pull_inputs();

    [[nodiscard]] auto get_input (std::size_t i) const -> const Geometry_payload&;
    [[nodiscard]] auto get_output(std::size_t i) const -> const Geometry_payload&;
    void set_input      (std::size_t i, const Geometry_payload& payload);
    void set_output     (std::size_t i, const Geometry_payload& payload);
    // multi_link marks a Blender-style multi-input socket: the pin accepts
    // multiple simultaneous links and accumulate_input_from_links() merges
    // their payloads (Join, Instance points, Realize instances). Single-link
    // pins (the default) are replace-on-connect in the graph editors.
    void make_input_pin (std::size_t key, std::string_view name, bool multi_link = false);
    void make_output_pin(std::size_t key, std::string_view name);

    virtual void evaluate(Geometry_graph& graph);

    // Residency (doc/editor/geometry_nodes.md "Residency"). Releasing drops the preview and the payloads
    // that hold meshes, points, instances, grids or regions; numbers, materials, functions and selections stay.
    virtual void release_intermediates();
    virtual void start_with_released_intermediates();
    [[nodiscard]] auto has_released_input () const -> bool;
    [[nodiscard]] auto has_released_output() const -> bool;
    // A node of the subgraph the node owns misses payloads.
    [[nodiscard]] virtual auto has_released_inner() const -> bool { return false; }
    [[nodiscard]] auto is_preview_missing () const -> bool;
    // A run evaluated the node without building its preview: the old one goes.
    void mark_preview_missing();
    void copy_residency(const Geometry_graph_node& from); // the output revision included
    // Set by Geometry_graph::evaluate() on a clean node it evaluates for its released output alone.
    void set_restoring(bool restoring);
    [[nodiscard]] auto is_restoring() const -> bool;
    // Advances when the node is evaluated for an edit, not when its released output is restored.
    [[nodiscard]] auto get_output_revision() const -> std::uint64_t;
    // The node and the subgraph it owns run again whole.
    virtual void mark_all_dirty();

    // True for terminal nodes that publish scene products (the output
    // node). Geometry_graph::evaluate() runs these in a final phase so a
    // display / ghost designation can read any other node's payload
    // regardless of topological order, and Geometry_graph's designation
    // setters mark them dirty. Group_output_node is a subgraph pin, not a
    // scene output.
    [[nodiscard]] virtual auto is_scene_output() const -> bool;

    // Whether equal inputs must give equal meshes to the bit in the node's graph and the groups in it: that of a kit shape.
    [[nodiscard]] virtual auto needs_repeatable_meshes() const -> bool { return false; }

    // The warnings the node shows, for the MCP node summary. Derived from
    // payloads, parameters and evaluation state; cold path. The base
    // reports the raymarched thumbnail status; overrides append to it.
    [[nodiscard]] virtual auto get_warnings() const -> std::vector<std::string>;
    // Why what the graph is for cannot use it, when that is of this node; it shows below the content. Empty: nothing.
    void set_use_problem(const std::string& problem);
    [[nodiscard]] auto get_use_problem() const -> const std::string&;

    // Logs why read_parameters() took nothing, and shows it below the content until the node changes: after an undo or a load.
    void note_refused_parameters(const std::string& refusal);
    [[nodiscard]] auto get_refused_parameters() const -> const std::string&; // the shown text; empty: none

    // Why no mesh is drawn of an output of the node, or of what the Output node gets; it shows below the content. Empty: none.
    void find_mesh_problem(); // on the evaluation worker, after evaluate()
    [[nodiscard]] auto get_mesh_problem() const -> const std::string&;

    // Why the last evaluation gave no value although the node makes one: a kit shape is refused for it. Empty: none.
    [[nodiscard]] virtual auto get_evaluation_problem() const -> std::string { return {}; }

    // Whether the outputs follow draws of a seed.
    [[nodiscard]] virtual auto makes_draws() const -> bool { return false; }

    // Why a parameter edit (Geometry_graph_window::set_node_parameters()) is refused; empty accepts it.
    [[nodiscard]] virtual auto refuse_parameters(const nlohmann::json&) const -> std::string { return {}; }

    // Called when the node leaves the graph (deletion, undo of add,
    // graph clear / load). The node object may stay alive in the undo
    // stack, so side effects outside the graph - like the scene mesh
    // owned by the output node - must be released here rather than in
    // the destructor.
    virtual void on_removed_from_graph();

    // Once-per-frame main-thread hook on LIVE nodes (called from
    // Geometry_graph_window::update_evaluation for every Graph_mesh asset),
    // for nodes that track external mutable state - e.g. the lattice node
    // re-captures its transform-driver scene node's transform and marks
    // itself dirty when the node moved. Must be cheap; default no-op.
    virtual void update_live() {}
    // Whether update_live() does anything; a group ticks such inner nodes alone.
    [[nodiscard]] virtual auto is_updated_live() const -> bool { return false; }

    // The scene node this graph node references, if any (a resolved
    // transform driver - Transform_from_node, Lattice_node). Main thread,
    // live nodes only; used by the graph editor's hover -> scene highlight
    // (editor::Editor_item_flags::hovered_in_graph and friends).
    [[nodiscard]] virtual auto get_referenced_scene_node() const -> std::shared_ptr<erhe::scene::Node> { return {}; }

    // Evaluation-snapshot hooks (Geometry_graph_window::launch_evaluation).
    // prepare_for_evaluation() runs on the LIVE node on the main thread just
    // before its parameters are snapshotted: the place to resolve deferred
    // asset references and capture worker-safe state (R4 - resolution is
    // deferred past read_parameters, which also runs on shadow clones).
    virtual void prepare_for_evaluation() {}
    // capture_evaluation_state() runs on the SHADOW clone right after its
    // read_parameters during the snapshot: copy evaluation state that does
    // not travel through JSON (captured source geometries). Shadows must not
    // resolve assets or register asset userships - a shadow clone can be
    // destroyed off the main thread. By default what take_evaluation_state()
    // copies, so a clean shadow tells the last result (its problem) as well.
    virtual void capture_evaluation_state(const Geometry_graph_node& live_node) { take_evaluation_state(live_node); }

    // Main thread after prepare_for_evaluation(); false means the inputs cannot be keyed.
    [[nodiscard]] virtual auto append_external_bake_inputs(Graph_mesh_bake_inputs&) const -> bool { return false; }
    // Runs on the LIVE node when the run finishes, after the payloads, only for a shadow that evaluated
    // (adopt_evaluation_state()): copy state evaluate() derived on the shadow from inputs and parameters.
    virtual void take_evaluation_state(const Geometry_graph_node&) {}
    // Geometry_graph::evaluate() marks the node it evaluated; adopt_evaluation_state() consumes the mark.
    void mark_evaluated();
    void adopt_evaluation_state(Geometry_graph_node& from);
    // Milliseconds of the last evaluate() and build_preview_primitive() of this node; empty when it never ran (doc/editor/geometry_nodes.md "Profile").
    void set_evaluate_ms(double milliseconds);
    void set_preview_ms (double milliseconds);
    // Adds the geometries of the input and output payloads that are not in `counted` yet, and their bytes (Geometry::get_byte_count()).
    void add_payload_bytes(std::unordered_set<const erhe::geometry::Geometry*>& counted, std::size_t& byte_count) const;
    [[nodiscard]] auto get_evaluate_ms() const -> const std::optional<double>&;
    [[nodiscard]] auto get_preview_ms () const -> const std::optional<double>&;
    // Runs on the LIVE node when the run did not evaluate its shadow, which still holds the dirty state the snapshot took.
    virtual void take_back_dirty_state(const Geometry_graph_node&) {}
    // False when the live node's pins or subgraph are no longer those the shadow was made from.
    [[nodiscard]] virtual auto takes_results_of(const Geometry_graph_node&) const -> bool { return true; }

    // Shadow clones evaluated in the background log under the id of the
    // live node they mirror, so trace logs stay correlated with the ids
    // the UI and the MCP tools report. Unset (0) means "this node's own
    // id" (the normal case for live nodes).
    [[nodiscard]] auto get_log_id() const -> std::size_t;
    void set_log_source_id(std::size_t id);

    // The asset that holds the node's graph; null for shadow clones. The live nodes of a group have that of the group.
    [[nodiscard]] auto get_owner() const -> std::shared_ptr<IGeometry_graph_owner>;
    virtual void set_owner(const std::shared_ptr<IGeometry_graph_owner>& owner);
    // The owner when it is a Graph Mesh, whose products the output nodes publish; null for another owner.
    [[nodiscard]] auto get_owning_graph_mesh() const -> std::shared_ptr<Graph_mesh>;
    // The scene of the owner; null while neither is there.
    [[nodiscard]] auto get_owning_scene_root() const -> std::shared_ptr<Scene_root>;
    // The undo entry, made by the owner, of a parameter change the live node has already.
    [[nodiscard]] auto make_parameter_operation(std::string&& before_parameters, std::string&& after_parameters) -> std::shared_ptr<Operation>;
    // The live group node whose subgraph holds this live node; null at top level and for shadow clones.
    [[nodiscard]] auto get_enclosing_group() const -> Geometry_graph_node*;
    void set_enclosing_group(Geometry_graph_node* group);
    // The subgraph the node is or, once erased, was in; null at top level. Tells what an edit changed in an entered group.
    [[nodiscard]] auto get_edit_scope() const -> const std::shared_ptr<Group_edit_scope>&;
    void set_edit_scope(const std::shared_ptr<Group_edit_scope>& scope);
    // Names the node in the contents of its group, also when an undo makes it anew; empty at top level.
    [[nodiscard]] auto get_content_key() const -> const std::string&;
    void set_content_key(const std::string& key);
    void note_layout_changed() override;
    void note_layout_built  () override;
    // A node in the subgraph this node owns became dirty, its layout changed, and: the canvas placed it.
    virtual void on_inner_node_dirty(const Geometry_graph_node&) {}
    virtual void on_inner_layout_changed() {}
    virtual void on_inner_layout_built(const Geometry_graph_node&) {}

    // Per-node mesh preview thumbnails (texture-graph-style; enabled per
    // asset via Graph_mesh::set_node_previews_enabled). Split like the
    // output node's bake: build_preview_primitive() runs on the evaluation
    // worker (shadow nodes) right after evaluate(); take_preview() moves
    // the built primitive onto the live node on the main thread and arms
    // m_preview_needs_render; Geometry_graph_window::update_node_previews()
    // then renders it into m_preview_texture with a per-frame budget, and
    // after_node_content() draws the texture on the canvas. An sdf_function
    // preview builds its thumbnail program here when a renderer is given.
    // Nodes with the same payload geometry share one primitive.
    void build_preview_primitive(erhe::scene_renderer::Mesh_memory& mesh_memory, Render_geometries& render_geometries, Sdf_raymarch_renderer* renderer);
    void take_preview(Geometry_graph_node& from);
    [[nodiscard]] auto get_preview_primitive() const -> const std::shared_ptr<erhe::primitive::Primitive>&;
    // The edges of the highlight, drawn beside the preview primitive; null without.
    [[nodiscard]] auto get_preview_highlight_primitive() const -> const std::shared_ptr<erhe::primitive::Primitive>&;
    // How many elements of a selection the preview highlights.
    [[nodiscard]] auto get_preview_highlight_count() const -> std::size_t;
    // What a node with a selection input took of its mesh, while it has a preview; null for the other nodes.
    [[nodiscard]] auto get_preview_elements() const -> const std::shared_ptr<const Taken_elements>&;
    // The raymarched thumbnail of an sdf_function on output 0 (Sdf_raymarch_renderer);
    // the status is pending from take_preview() until finish_evaluation() looks its program up.
    [[nodiscard]] auto get_preview_sdf() const -> const Sdf_raymarch_source&;
    [[nodiscard]] auto get_preview_sdf_status() const -> Sdf_raymarch_status;
    void prepare_preview_sdf(Sdf_raymarch_renderer& renderer);
    [[nodiscard]] auto has_preview() const -> bool;
    // The picture is outdated: new content, orientation or edge line width.
    [[nodiscard]] auto preview_needs_render() const -> bool;
    // Arms a re-render of the existing preview (e.g. after the preview
    // edge-line settings change); harmless on nodes without a preview
    // primitive (update_node_previews skips those).
    void mark_preview_needs_render();
    [[nodiscard]] auto get_preview_texture() const -> const std::shared_ptr<erhe::graphics::Texture>&;
    // The preview was rendered into the texture as it is now.
    void take_rendered_preview(const std::shared_ptr<erhe::graphics::Texture>& texture);
    // Current preview orientation. Left-drag on the preview image tumbles it
    // arcball-style (world-Y yaw + camera-right pitch); when auto-rotation is
    // enabled (graph_node_previews.auto_rotate) hovering the node spins it
    // around Y - paused while dragging. Persists so the model stops in place
    // when the interaction ends.
    [[nodiscard]] auto get_preview_orientation() const -> const glm::quat&;
    [[nodiscard]] auto get_preview_desired_texture_size() const -> int;
    [[nodiscard]] auto get_preview_draw() const -> const Preview_draw&; // the one of a frame that the texture fits
    // Displayed size at which edge lines have their configured width: they shrink with the zoom below 1 and do not grow above it.
    [[nodiscard]] auto get_preview_line_reference_size() const -> float;
    // No window shows the level of the node any more.
    void note_preview_hidden();
    // Frames update_node_previews() has passed over a preview that needs a render.
    [[nodiscard]] auto get_preview_wait_frame_count() const -> int;
    void set_preview_wait_frame_count(int frame_count);

protected:
    // Whether one pin gives the value of a property, or one each of its components.
    enum class Property_pins : unsigned int {
        one = 0,
        per_component
    };
    class Property_input
    {
    public:
        const erhe::property::Dependency_property& property;
        std::size_t                                slot; // of the pin, or of that of the first component
        erhe::property::Property_value             used; // by the evaluation
        Property_pins                              pins{Property_pins::one};
    };
    // For get_linked_property_value(): what the pins of the property give.
    [[nodiscard]] auto find_linked_property_value(
        const erhe::property::Dependency_property& property,
        std::initializer_list<Property_input>      inputs
    ) const -> std::optional<Linked_property_value>;

    // Removes every pin and payload slot; the pins must have no links.
    void clear_pins();
    void clear_input_pins(); // that have no links
    // Makes the pins anew. By old slot, the slot of the new pin that takes the links; a pin that has links needs one.
    using New_slots = std::vector<std::optional<std::size_t>>;
    void remake_pins(const New_slots& input_slots, const New_slots& output_slots, const std::function<void()>& make_pins);
    [[nodiscard]] auto has_links() const -> bool;

    static void append_bake_transform(erhe::asset_store::Key_builder& builder, const glm::mat4& transform);

    // Implements Graph_editor_node
    [[nodiscard]] auto pin_key_color(std::size_t key) const -> ImU32 override;
    void on_dirty() override; // also marks the enclosing groups, or tells the owner
    void commit_parameter_operation(App_context& context, std::string&& before_parameters, std::string&& after_parameters) override;
    void on_parameter_step         (App_context& app_context) override; // to the owner's preview
    void on_parameter_gesture_end  (App_context& app_context) override;
    // Draws the display ("D") / ghost ("G") designation badges under the
    // node content (Houdini display / template flags). Runs after the
    // parameter-undo dirty-delta bracket in Graph_editor_node::node_editor,
    // so the toggle cannot fabricate a spurious parameter operation; the
    // click executes an undoable Geometry_graph_display_designation_operation
    // instead.
    void after_node_content(App_context& context) override;

    // What the preview shows: the first geometry, part or region output, the last two as a mesh. On the evaluation worker.
    [[nodiscard]] virtual auto make_preview_payload() -> Geometry_payload;
    // What the preview highlights, called after make_preview_payload() when it gave a mesh.
    [[nodiscard]] virtual auto make_preview_highlight() const -> Preview_highlight;

    // Whether a mesh can be drawn; if not, sets the mesh problem.
    [[nodiscard]] auto check_drawable(const Geometry_payload& payload) -> bool;

    // Whether a warning the node shows says the use problem too.
    [[nodiscard]] virtual auto tells_use_problem() -> bool;

    // Draws the preview thumbnail (see the preview block above); called
    // from after_node_content() when the owning asset has previews on.
    void draw_preview(App_context& context);

    std::vector<Geometry_payload> m_input_payloads;
    std::vector<Geometry_payload> m_output_payloads;
    std::weak_ptr<IGeometry_graph_owner> m_owner;
    Geometry_graph_node*          m_enclosing_group{nullptr}; // owns this node
    std::shared_ptr<Group_edit_scope> m_edit_scope;
    std::string                   m_content_key;
    std::string                   m_use_problem;
    std::string                   m_refused_parameters;
    std::string                   m_mesh_problem; // goes with the output payloads
    std::size_t                   m_log_source_id{0};
    std::uint64_t                 m_output_revision{0};
    std::optional<double>         m_evaluate_ms; // shadow side until adopt_evaluation_state()
    std::optional<double>         m_preview_ms;
    std::shared_ptr<erhe::primitive::Primitive> m_preview_primitive;
    std::shared_ptr<erhe::primitive::Primitive> m_preview_highlight_primitive;
    std::size_t                                 m_preview_highlight_count{0};
    std::shared_ptr<const Taken_elements>       m_preview_elements; // for a node with a selection input; kept and dropped as the preview is
    std::shared_ptr<erhe::graphics::Texture>    m_preview_texture;
    Sdf_raymarch_source                         m_preview_sdf;
    Sdf_raymarch_status                         m_preview_sdf_status{};
    // Shadow-node side: build_preview_primitive() ran since the last
    // take_preview(), so its (possibly null) primitive is the fresh truth -
    // as opposed to a clean shadow that never evaluated, whose null
    // primitive must NOT wipe the live node's cached preview.
    bool                                        m_preview_built{false};
    bool                                        m_evaluated_in_run{false}; // shadow side, as m_preview_built
    bool                                        m_input_released{false};
    bool                                        m_output_released{false};
    bool                                        m_preview_missing{false};
    bool                                        m_restoring{false};        // shadow side, within one evaluate()
    bool                                        m_preview_needs_render{false};
    glm::quat                                   m_preview_orientation{1.0f, 0.0f, 0.0f, 0.0f};
    Preview_draw_state                          m_preview_draw_state;
    float                                       m_preview_rendered_line_size{0.0f}; // get_preview_line_reference_size() of the last render
    int                                         m_preview_wait_frame_count{0};
};

}
