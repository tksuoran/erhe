#pragma once

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/graph_mesh_bake_item.hpp"
#include "editor_item_bits.hpp"
// Complete type needed: Graph_asset::set_item_host (a virtual, instantiated
// with the class) forwards the host to the nodes.
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_owner.hpp"
#include "graph_editor/embedded_group.hpp"
#include "graph_editor/graph_asset.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"

#include "erhe_asset_store/key.hpp"
#include "erhe_item/item.hpp"
#include "erhe_physics/irigid_body.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::geometry  { class Geometry; }
namespace erhe::physics   { class ICollision_shape; }
namespace erhe::sdf       { class Sdf_function; }
namespace erhe::primitive {
    class Material;
    class Primitive;
}

namespace editor {

class App_message_bus;
class Group_definitions;

enum class Restore_request : unsigned int { none = 0, requested };

class Graph_mesh_bake_geometry;

// What one sdf_function_output node publishes (doc/editor/geometry_nodes.md "SDF").
class Graph_mesh_sdf_function_output
{
public:
    std::size_t                                    node_id{0};
    std::string                                    name;
    std::shared_ptr<const erhe::sdf::Sdf_function> function; // immutable, shared with its readers
};

// The products of the most recent evaluation of a Graph_mesh's output
// node: everything a bound node needs to materialize the graph's result.
// All heavy members are shared - N nodes bound to the same asset share
// one GPU primitive. A set revision with a null geometry means the graph
// evaluated to "empty / disconnected" (bound nodes clear their mesh).
class Graph_mesh_baked_products
{
public:
    std::shared_ptr<erhe::geometry::Geometry>        geometry;
    std::shared_ptr<erhe::primitive::Primitive>      primitive;
    std::shared_ptr<erhe::primitive::Material>       material;
    std::shared_ptr<erhe::physics::ICollision_shape> collision_shape;
    bool                                             physics_enabled{false};
    erhe::physics::Motion_mode                       physics_motion_mode{erhe::physics::Motion_mode::e_static};
    // The graph's ghost node (Houdini template flag), baked as an
    // edge-lines-only companion mesh: no raytrace / picking, no shadow,
    // no physics. Null when no ghost node is designated (bound nodes
    // then clear their ghost mesh).
    std::shared_ptr<erhe::geometry::Geometry>        ghost_geometry;
    std::shared_ptr<erhe::primitive::Primitive>      ghost_primitive;
};

// What a stored bake holds of the products.
[[nodiscard]] auto make_graph_mesh_bake_geometry(const Graph_mesh_baked_products& products) -> Graph_mesh_bake_geometry;

// A procedural mesh asset backed by a geometry node graph.
//
// Graph_mesh is the content-library home of a geometry node graph: it owns
// the Geometry_graph (links + evaluation state) and the node objects, plus
// the baked products its output node publishes after each (background)
// evaluation. Scene nodes consume the asset through their own
// Geometry_graph_mesh.graph_mesh value, whose per-scene system swaps the
// primitives whenever the baked revision advances - the scene-side analogue
// of Graph_texture + Material::texture_reference.
//
// The graph is EDITED by Geometry_graph_window (the window follows the
// selected Graph_mesh); this class only owns the state. It is intentionally
// not_clonable (like Graph_texture) - a deep copy would need the node
// factory's App_context; graph duplication goes through serialization.
class Graph_mesh
    : public Graph_asset<Graph_mesh, Geometry_graph, Geometry_graph_node>
    , public IGeometry_graph_owner
{
public:
    Graph_mesh();
    explicit Graph_mesh(std::string_view name);
    ~Graph_mesh() noexcept override;

    // Implements erhe::Item_base
    static constexpr std::string_view static_type_name{"Graph_mesh"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t { return erhe::Typed::get_static_type() | editor::Editor_item_types::graph_mesh; }

    // Overrides erhe::Typed: the class fixes the token. USD has no prim type
    // for this kind, so the token is the erhe class name, written as a custom
    // typeName (doc/erhe/usd_compatibility.md).
    [[nodiscard]] auto get_class_type_name() const -> std::string_view override { return "Graph_mesh"; }

    // Implements IGeometry_graph_owner
    [[nodiscard]] auto get_owner_item() const -> const erhe::Item_base& override;
    [[nodiscard]] auto make_parameter_operation(
        const std::shared_ptr<Geometry_graph_node>& node,
        std::string&&                               before_parameters,
        std::string&&                               after_parameters
    ) -> std::shared_ptr<Operation> override;
    [[nodiscard]] auto get_parameter_preview() -> IParameter_preview* override;

    // What shows a parameter drag beyond the graph; it outlives the asset, or takes itself back with null.
    void set_parameter_preview(IParameter_preview* parameter_preview);

    // Published by the asset-owned Geometry_output_node from
    // apply_evaluated_to_scene() (main thread); consumed by the bound
    // nodes. Every publish advances the revision so late binders can apply
    // the latest bake immediately.
    void set_baked_products(
        const Graph_mesh_baked_products& products,
        std::optional<erhe::asset_store::Key> input_key = {},
        Mesh_bake_publication publication = Mesh_bake_publication::evaluated
    );
    [[nodiscard]] auto get_baked_input_key() const -> const std::optional<erhe::asset_store::Key>&;
    [[nodiscard]] auto is_restored_from_bake() const -> bool;

    void request_bake_lookup(const std::shared_ptr<const erhe::asset_store::Asset_store>& store);
    [[nodiscard]] auto take_bake_lookup() -> std::shared_ptr<const erhe::asset_store::Asset_store>;
    [[nodiscard]] auto get_baked_products() const -> const Graph_mesh_baked_products&;
    [[nodiscard]] auto get_baked_revision() const -> uint64_t;
    // Bytes of the distinct geometries alive in the live and the shadow graph when the last run ended (doc/editor/geometry_nodes.md "Profile").
    void set_run_peak_bytes(std::size_t byte_count) { m_run_peak_bytes = byte_count; }
    [[nodiscard]] auto get_run_peak_bytes() const -> std::size_t { return m_run_peak_bytes; }

    // Residency (doc/editor/geometry_nodes.md "Residency"), main thread. The release keeps the published products.
    void release_intermediates();
    [[nodiscard]] auto is_missing_intermediates(Geometry_graph_previews previews) const -> bool;
    // The next run evaluates what the nodes miss.
    void set_restore_requested(Restore_request request);
    [[nodiscard]] auto is_restore_requested() const -> bool;

    // Out-of-band request to re-push the current baked products to the bound
    // nodes (set when a bound node re-enters a scene after missing a push,
    // or when the output node leaves the graph). Consumed by
    // Geometry_graph_window::update_evaluation() each frame.
    void request_node_push();
    [[nodiscard]] auto consume_node_push_request() -> bool;

    // The functions the graph's sdf_raymarch nodes publish (doc/editor/geometry_nodes.md
    // "Viewport preview"), one per node id; a null input withdraws the node's. Main thread.
    // A change advances the revision, which the bound nodes' system applies.
    void set_sdf_raymarch_source(std::size_t node_id, const Sdf_raymarch_source& source);
    [[nodiscard]] auto get_sdf_raymarch_sources () const -> const std::vector<Sdf_raymarch_source>&;
    [[nodiscard]] auto get_sdf_raymarch_revision() const -> uint64_t;

    // The functions the graph's sdf_function_output nodes publish by name, one per node id; a null
    // function withdraws the node's. Main thread. Queues Graph_mesh_sdf_function_message for each
    // name whose tree (get_sdf_function_output()) becomes another object.
    void set_sdf_function_output(App_message_bus& message_bus, std::size_t node_id, std::string_view name, const std::shared_ptr<const erhe::sdf::Sdf_function>& function);
    // Main thread: the tree published under the name (the first such node when several share it), or null.
    [[nodiscard]] auto get_sdf_function_output (std::string_view name) const -> std::shared_ptr<const erhe::sdf::Sdf_function>;
    [[nodiscard]] auto get_sdf_function_outputs() const -> const std::vector<Graph_mesh_sdf_function_output>&;
    // Advances with every message set_sdf_function_output() queues.
    [[nodiscard]] auto get_sdf_function_output_revision() const -> uint64_t;

    // Overrides Graph_asset: a Graph Mesh entering a host (an undone deletion) queues the
    // message for each name it publishes, so a renderer that dropped it on removal resolves it again.
    void set_item_host(erhe::Item_host* item_host) override;

    // The group assets this graph owns (doc/editor/geometry_nodes.md "Groups"); the factory resolves a node type in them first.
    [[nodiscard]] auto get_embedded_groups() const -> const Embedded_group_table&;
    void set_embedded_groups(Embedded_group_table&& table);
    // What the instances of each group share while undo entries of entered groups change it; null until one was entered.
    [[nodiscard]] auto get_group_definitions() const -> const std::shared_ptr<Group_definitions>&;
    void set_group_definitions(const std::shared_ptr<Group_definitions>& definitions);

    // Main thread: queues the message for each name it publishes; on entering a host and on a
    // committed rename (App_context::on_item_property_changed()), so a renderer waiting for the name resolves it.
    void announce_sdf_function_outputs();

    // Per-node mesh preview thumbnails are an editor-global setting now
    // (Editor_settings_config::graph_node_previews); see
    // Geometry_graph_window::set_node_previews_enabled.

private:
    Graph_mesh_baked_products                         m_baked_products;
    uint64_t                                          m_baked_revision{0};
    std::size_t                                       m_run_peak_bytes{0};
    std::optional<erhe::asset_store::Key>              m_baked_input_key;
    Mesh_bake_publication                             m_bake_publication{Mesh_bake_publication::evaluated};
    std::shared_ptr<const erhe::asset_store::Asset_store> m_bake_lookup_store;
    bool                                              m_node_push_requested{false};
    bool                                              m_restore_requested{false};
    std::vector<std::size_t>                          m_sdf_raymarch_node_ids; // parallel to m_sdf_raymarch_sources
    std::vector<Sdf_raymarch_source>                  m_sdf_raymarch_sources;
    uint64_t                                          m_sdf_raymarch_revision{0};
    std::vector<Graph_mesh_sdf_function_output>       m_sdf_function_outputs;
    App_message_bus*                                  m_sdf_function_message_bus{nullptr}; // the bus the publications are announced on
    uint64_t                                          m_sdf_function_output_revision{0};
    Embedded_group_table                              m_embedded_groups;
    std::shared_ptr<Group_definitions>                m_group_definitions;
    IParameter_preview*                               m_parameter_preview{nullptr};
};

} // namespace editor
