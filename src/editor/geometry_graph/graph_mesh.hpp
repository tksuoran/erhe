#pragma once

#include "geometry_graph/geometry_graph.hpp"
#include "editor_item_bits.hpp"
// Complete type needed: Graph_asset::set_item_host (a virtual, instantiated
// with the class) forwards the host to the nodes.
#include "geometry_graph/geometry_graph_node.hpp"
#include "graph_editor/graph_asset.hpp"

#include "erhe_item/item.hpp"
#include "erhe_physics/irigid_body.hpp"

#include <memory>
#include <string_view>
#include <vector>

namespace erhe::geometry  { class Geometry; }
namespace erhe::physics   { class ICollision_shape; }
namespace erhe::primitive {
    class Material;
    class Primitive;
}

namespace editor {

class Sdf_raymarch_input;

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

    // Published by the asset-owned Geometry_output_node from
    // apply_evaluated_to_scene() (main thread); consumed by the bound
    // nodes. Every publish advances the revision so late binders can apply
    // the latest bake immediately.
    void set_baked_products(const Graph_mesh_baked_products& products);
    [[nodiscard]] auto get_baked_products() const -> const Graph_mesh_baked_products&;
    [[nodiscard]] auto get_baked_revision() const -> uint64_t;

    // Out-of-band request to re-push the current baked products to the bound
    // nodes (set when a bound node re-enters a scene after missing a push,
    // or when the output node leaves the graph). Consumed by
    // Geometry_graph_window::update_evaluation() each frame.
    void request_node_push();
    [[nodiscard]] auto consume_node_push_request() -> bool;

    // The functions the graph's sdf_raymarch nodes publish (doc/editor/geometry_nodes.md
    // "Viewport preview"), one per node id; a null input withdraws the node's. Main thread.
    // A change advances the revision, which the bound nodes' system applies.
    void set_sdf_raymarch_input(std::size_t node_id, const std::shared_ptr<const Sdf_raymarch_input>& input);
    [[nodiscard]] auto get_sdf_raymarch_inputs  () const -> const std::vector<std::shared_ptr<const Sdf_raymarch_input>>&;
    [[nodiscard]] auto get_sdf_raymarch_revision() const -> uint64_t;

    // Per-node mesh preview thumbnails are an editor-global setting now
    // (Editor_settings_config::graph_node_previews); see
    // Geometry_graph_window::set_node_previews_enabled.

private:
    Graph_mesh_baked_products                         m_baked_products;
    uint64_t                                          m_baked_revision{0};
    bool                                              m_node_push_requested{false};
    std::vector<std::size_t>                          m_sdf_raymarch_node_ids; // parallel to m_sdf_raymarch_inputs
    std::vector<std::shared_ptr<const Sdf_raymarch_input>> m_sdf_raymarch_inputs;
    uint64_t                                          m_sdf_raymarch_revision{0};
};

} // namespace editor
