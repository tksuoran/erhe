#pragma once

#include "renderers/sdf_raymarch_renderer.hpp"

#include "erhe_item/unique_id.hpp"
#include "erhe_property/dependency_object.hpp"
#include "erhe_scene/node_system.hpp"
#include "erhe_scene/transform_observer.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace erhe              { class Item_base; }
namespace erhe::primitive   { class Material; }
namespace erhe::scene       { class Mesh; }
namespace erhe::scene_renderer { class Material_set; }

namespace editor {

class App_message_bus;
class Graph_mesh;
class Scene_root;
class Sdf_raymarch_draw;
class Sdf_raymarch_renderer;

// The runtime state one node's geometry-graph binding implies: the products
// the graph controls on the node, and the bake revision already applied.
//
// The mesh is ADOPTED when the node already holds one (a graph dropped onto an
// existing mesh node) and created otherwise; the ghost mesh is always created
// and owned here. The bake dictates the primitives of both from then on.
// The make_sdf_raymarch_key() of one published source's materials and the change serials it was made at.
class Sdf_raymarch_material_key
{
public:
    erhe::scene_renderer::Shader_key                       key{};
    std::array<std::uint64_t, sdf_raymarch_material_count> serials{};
};

class Geometry_graph_mesh_entry
{
public:
    std::shared_ptr<erhe::scene::Mesh> mesh;
    // The graph's ghost node baked as an edge-lines-only companion mesh
    // (Houdini template flag): flags visible | render_wireframe, NOT content /
    // shadow_cast / id, so only the dedicated ghost edge-lines composition
    // pass draws it.
    std::shared_ptr<erhe::scene::Mesh> ghost_mesh;
    // True while the mesh is one the system created for the node, so
    // releasing the binding knows to take it back out of the scene. A mesh
    // adopted from the node - including the node itself, which is a Mesh prim
    // whenever it was made by a shape or a brush - is the user's, and stays
    // where it is with the geometry the last bake gave it.
    bool                               owns_mesh{false};
    // True while the bake gave the node a rigid body, so releasing the
    // binding knows to take the body's values back off the node.
    bool                               owns_rigid_body{false};
    std::uint64_t                      applied_revision{0};
    // The functions the graph's sdf_raymarch nodes publish, drawn at the node by the
    // viewport pass, and the Graph_mesh::get_sdf_raymarch_revision() they are of. A null
    // material of a source is replaced by the scene's default material. Shared with the
    // draws of a frame the render phase still records while a revision change replaces them.
    std::vector<std::shared_ptr<const Sdf_raymarch_source>> sdf_raymarch_sources;
    std::uint64_t                      applied_sdf_raymarch_revision{0};
    // Parallel to sdf_raymarch_sources: the forward Material_set slot of each material.
    std::vector<std::array<std::uint32_t, sdf_raymarch_material_count>> sdf_raymarch_material_slots;
    // Parallel to sdf_raymarch_sources: made at apply, made again when a material's change serial moves.
    std::vector<Sdf_raymarch_material_key> sdf_raymarch_material_keys;
    // The object key the sources' materials are members of the forward Material_set under; drawn
    // from the Item id counter, so it is no mesh's key.
    erhe::Unique_id<erhe::Item_base>   material_object_key;
    // While sdf_raymarch_sources is not empty: the node's world transform, visibility and (a Mesh
    // node) shadow cast changes bump the system's SDF shadow serial.
    erhe::scene::Transform_observer_token sdf_transform_observer;
    erhe::property::Observer_token        sdf_visible_observer;
    erhe::property::Observer_token        sdf_shadow_cast_observer;
};

// The per-scene owner of the `Geometry_graph_mesh` value group's runtime state
// (doc/erhe/scene.md "Node systems"). One of these is owned by
// each Scene_root and added to its scene, which drives it from the three
// change sites; it keeps one Geometry_graph_mesh_entry per node bound to a
// graph, keyed by a raw Node*, and releases the entry's products when the node
// leaves the scene, so a scene close keeps nothing of it alive.
//
// Updates are push-based: Geometry_graph_window's evaluation engine calls
// apply_for_graph() on every scene after a graph's background evaluation
// finishes, and a binding write applies the latest bake at once through
// on_values_changed, so a late binder needs no evaluation. Applying is main
// thread only.
class Geometry_graph_mesh_system : public erhe::scene::INode_system
{
public:
    // material_set: the owning Scene_root's forward set, which the SDF raymarch pass binds.
    Geometry_graph_mesh_system(App_message_bus* app_message_bus, erhe::scene_renderer::Material_set& material_set);
    ~Geometry_graph_mesh_system() noexcept override;

    // Implements INode_system
    void on_node_registered    (erhe::scene::Node& node) override;
    void on_node_unregistered  (erhe::scene::Node& node) override;
    void on_values_changed     (erhe::scene::Node& node, const erhe::property::Dependency_property& property) override;
    void on_node_active_changed(erhe::scene::Node& node) override;

    // The products the graph controls on `node`, or nullptr when this scene
    // holds no binding for it. The exporters ask, to EXCLUDE them from the
    // ordinary mesh / rigid-body passes: they are baked artifacts the graph
    // rebuilds on load, not authored content.
    [[nodiscard]] auto find_entry(erhe::scene::Node& node) const -> const Geometry_graph_mesh_entry*;

    // Applies `graph_mesh`'s current baked products to every node of this
    // scene bound to it. Main thread.
    void apply_for_graph(const std::shared_ptr<Graph_mesh>& graph_mesh);

    // The composition prepare (M2, under item_host_mutex): clears out and adds a draw for every
    // drawable published function of a visible bound node whose material records the frame's
    // Material_set::update() wrote; remakes a material key whose materials changed.
    void collect_sdf_raymarch_draws(const Sdf_raymarch_renderer& renderer, std::vector<Sdf_raymarch_draw>& out);

    // The id pass prepare (App_rendering::prepare_id(), the headset's pick pass): clears out and adds a draw,
    // with its node and no material, for every drawable published function of a visible and active bound node.
    void collect_sdf_id_draws(const Sdf_raymarch_renderer& renderer, std::vector<Sdf_raymarch_draw>& out) const;

    // The prepare phase (M2): clears out and adds a caster, with its world bounds, for every drawable
    // published function of a bound node that casts shadows (visible and, a Mesh node, shadow_cast).
    void collect_sdf_shadow_casters(const Sdf_raymarch_renderer& renderer, Sdf_shadow_caster_snapshot& out) const;

    // Moves when the SDF shadow casters do: a published function set applied or released, a bound
    // node's world transform, visibility or shadow cast. Any thread.
    [[nodiscard]] auto get_sdf_shadow_serial() const -> std::uint64_t;

    // The unit world normal of the node's raymarched surface at a world point the id pass hit, from the
    // CPU form of the source whose function is nearest zero there; none on a flat spot. Main thread.
    [[nodiscard]] auto get_sdf_hit_normal(erhe::scene::Node& node, const glm::vec3& world_position) -> std::optional<glm::vec3>;

    // Some bound node publishes a raymarched function. Main thread.
    [[nodiscard]] auto has_sdf_raymarch_entries() const -> bool { return m_sdf_raymarch_entry_count > 0; }

private:
    // Every slot is reserved or holds a material whose record the material set's last update() wrote.
    [[nodiscard]] auto are_records_written(const std::array<std::uint32_t, sdf_raymarch_material_count>& slots) const -> bool;

    // Copies the graph's published functions to the entry when their revision moved, and makes
    // their materials members of the forward Material_set under the entry's object key.
    void apply_sdf_raymarch(const Scene_root& scene_root, const Graph_mesh& graph_mesh, erhe::scene::Node& node, Geometry_graph_mesh_entry& entry);

    // Subscribes (drops) the entry's observers of the node's SDF shadow casting.
    void observe_sdf_shadow(erhe::scene::Node& node, Geometry_graph_mesh_entry& entry);
    static void release_sdf_shadow_observers(Geometry_graph_mesh_entry& entry);
    void bump_sdf_shadow_serial();

    // Materializes the node's graph's current bake on it: creates or updates
    // the controlled mesh, ghost mesh and rigid body under the scene
    // item_host_mutex. A no-op when the graph is unset / never baked or its
    // latest bake was already applied (revision check). Main thread only.
    // Announces the mesh (Mesh_geometry_changed_message) after the unlock.
    void apply(erhe::scene::Node& node, Geometry_graph_mesh_entry& entry);
    void apply_products(Scene_root& scene_root, erhe::scene::Node& node, Geometry_graph_mesh_entry& entry, const Graph_mesh& graph_mesh);

    // Takes the rigid body the bake gave the node back off it.
    void release_rigid_body(erhe::scene::Node* node, Geometry_graph_mesh_entry& entry);

    // Detaches the products from the node that holds them and drops them.
    void release(Geometry_graph_mesh_entry& entry);

    // Queues Graph_mesh_binding_changed_message (bindings may change on a load thread).
    void report_binding_changed();

    App_message_bus*                                                  m_app_message_bus{nullptr};
    erhe::scene_renderer::Material_set&                               m_material_set;
    std::vector<std::shared_ptr<erhe::primitive::Material>>           m_material_scratch; // apply_sdf_raymarch()
    std::unordered_map<erhe::scene::Node*, Geometry_graph_mesh_entry> m_entries;
    erhe::sdf::Sdf_scratch                                            m_sdf_hit_scratch; // get_sdf_hit_normal()
    std::size_t                                                       m_sdf_raymarch_entry_count{0}; // entries with a published function; kept where an entry gains or loses its inputs
    // Transform observers may run off the main thread (a load).
    mutable std::mutex                                                m_sdf_shadow_serial_mutex;
    std::uint64_t                                                     m_sdf_shadow_serial{1};
};

// The geometry-graph-mesh system of the scene holding `node`, or nullptr when
// the node is in no scene.
[[nodiscard]] auto find_geometry_graph_mesh_system(erhe::scene::Node& node) -> Geometry_graph_mesh_system*;

} // namespace editor
