#pragma once

#include "erhe_item/item.hpp"
#include "erhe_item/unique_id.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/layout_system.hpp"
#include "erhe_scene/lod_system.hpp"
#include "erhe_scene/wind_response.hpp"

#include <glm/glm.hpp>

#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace erhe { class Hierarchy; }

namespace erhe::scene {

class Camera;
class INode_system;
class Light;
class Mesh;
class Xformable; using Node = Xformable;
class Scene;
class Scene_host;
class Skin;

using Layer_id = uint64_t;

// Whether a Scene::register_skin() / Scene::unregister_skin() call changed
// the scene's skin list, or only its use count of an already registered skin.
enum class Skin_registry_change {
    changed,
    unchanged
};

class Mesh_layer
{
public:
    Mesh_layer(std::string_view name, uint64_t flags, Layer_id id);

    // Public API
    [[nodiscard]] auto get_mesh_by_id(erhe::Unique_id<Node>::id_type mesh_id) const -> std::shared_ptr<Mesh>;
    [[nodiscard]] auto get_name() const -> const std::string&;

    void add   (const std::shared_ptr<Mesh>& mesh);
    void remove(const std::shared_ptr<Mesh>& mesh);

    std::vector<std::shared_ptr<Mesh>> meshes;
    std::string                        name;
    uint64_t                           flags{0};
    Layer_id                           id;
};

class Light_layer
{
public:
    Light_layer(std::string_view name, Layer_id id);

    [[nodiscard]] auto get_light_by_id(std::size_t id) const -> std::shared_ptr<Light>;
    [[nodiscard]] auto get_name       ()               const -> const std::string&;

    void add   (const std::shared_ptr<Light>& light);
    void remove(const std::shared_ptr<Light>& light);
    // Moves a light of the layer to the front of lights[]: the light set
    // hands out the slots of each light type in lights[] order, so the front
    // light of a type gets that type's first (shadow) slot. Returns false
    // when the light is not in the layer.
    auto move_to_front(const std::shared_ptr<Light>& light) -> bool;

    std::vector<std::shared_ptr<Light>> lights;
    std::string                         name;
    Layer_id                            id;
};

class Scene : public erhe::Item<erhe::Item_base, erhe::Item_base, Scene, erhe::Item_kind::not_clonable>
{
public:
    Scene(std::string_view name, Scene_host* host = nullptr);
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    ~Scene() noexcept override;

    // Implements Item_base
    static constexpr std::string_view static_type_name{"Scene"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t { return erhe::Item_type::scene; }

    // Overrrides Item_base
    auto get_item_host() const -> erhe::Item_host* override;

    // Public API
    void sanity_check          () const;
    // Detaches all scene content from the host and its owned resources.
    // Called by the owning Scene_host (Scene_root) from its destructor,
    // because the Scene and/or its content may be co-owned elsewhere
    // (selection, undo stack, clipboard, ...) and thus outlive the host.
    // recursive_remove() runs the normal orphan path so meshes leave the
    // raytrace scene and rigid bodies leave the physics world while those are
    // still alive; the host back-pointers (Scene::m_host, node_data.host) are
    // then cleared. Without this, a Scene / Mesh / Node_physics torn down after
    // its host dereferences the freed Scene_host, raytrace scene, or physics
    // world (see node_sanity_check, Mesh::detach_rt_from_scene).
    void sever_host            ();
    void update_node_transforms();

    // Per-pass cost of update_node_transforms(), accumulated across passes
    // until sampled. Passes with an empty dirty list record nothing, so the
    // steady-state overhead is a single clock read per pass.
    class Transform_update_stats
    {
    public:
        void reset()
        {
            *this = Transform_update_stats{};
        }
        void add(const Transform_update_stats& other)
        {
            pass_count    += other.pass_count;
            dirty_count   += other.dirty_count;
            visited_count += other.visited_count;
            lock_wait_ms  += other.lock_wait_ms;
            sort_ms       += other.sort_ms;
            propagate_ms  += other.propagate_ms;
        }
        [[nodiscard]] auto total_ms() const -> double
        {
            return lock_wait_ms + sort_ms + propagate_ms;
        }

        std::size_t pass_count   {0}; // update_node_transforms() passes that had work
        std::size_t dirty_count  {0}; // dirty-list entries swapped in and sorted
        std::size_t visited_count{0}; // unique nodes recorded in the visited set (dirty roots + subtree descendants updated)
        double      lock_wait_ms {0.0};
        double      sort_ms     {0.0};
        double      propagate_ms{0.0};
    };

    // Returns the stats accumulated since the previous sample and resets the
    // accumulator. Main thread only (the same thread that runs the passes).
    [[nodiscard]] auto sample_transform_update_stats() -> Transform_update_stats
    {
        const Transform_update_stats result = m_transform_update_stats;
        m_transform_update_stats.reset();
        return result;
    }

    // Queues the node's subtree for world-transform propagation in the next
    // update_node_transforms() pass. Called by Node::handle_transform_update()
    // (every transform setter and reparent funnels through it), so any writer
    // - animation, physics, tools, undo, import - dirties the scene without
    // its own integration. The node's OWN world transform is already up to
    // date when this is called (setters update it eagerly); only descendants
    // need the pass. Callers hold the Item_host mutex per the same discipline
    // as all other hosted-item mutation.
    void mark_node_transform_dirty(const Node& node);

    // RAII bracket for transform writes made by the OWNER of
    // no_transform_update nodes' transforms (the editor's physics writeback).
    // Dirt recorded while a scope is alive keeps the propagation skip over
    // no_transform_update children; dirt from any other writer (tools, MCP,
    // undo, animation) carries them, so editing an ancestor moves its
    // body-driven subtree along. Scopes do not nest.
    class Transform_owner_writes_scope final
    {
    public:
        explicit Transform_owner_writes_scope(Scene& scene)
            : m_scene{scene}
        {
            m_scene.m_transform_owner_writes = true;
        }
        ~Transform_owner_writes_scope() noexcept
        {
            m_scene.m_transform_owner_writes = false;
        }
        Transform_owner_writes_scope(const Transform_owner_writes_scope&)            = delete;
        Transform_owner_writes_scope& operator=(const Transform_owner_writes_scope&) = delete;

    private:
        Scene& m_scene;
    };

    [[nodiscard]] auto get_mesh_by_id       (erhe::Unique_id<Node>::id_type id) const -> std::shared_ptr<Mesh>;
    [[nodiscard]] auto get_light_by_id      (erhe::Unique_id<Node>::id_type id) const -> std::shared_ptr<Light>;
    [[nodiscard]] auto get_camera_by_id     (erhe::Unique_id<Node>::id_type id) const -> std::shared_ptr<Camera>;
    [[nodiscard]] auto get_mesh_layer_by_id (Layer_id id) const -> std::shared_ptr<Mesh_layer>;
    [[nodiscard]] auto get_light_layer_by_id(Layer_id id) const -> std::shared_ptr<Light_layer>;
    [[nodiscard]] auto get_root_node        () const -> std::shared_ptr<erhe::scene::Node>;
    [[nodiscard]] auto get_cameras          () -> std::vector<std::shared_ptr<Camera>>&;
    [[nodiscard]] auto get_cameras          () const -> const std::vector<std::shared_ptr<Camera>>&;
    [[nodiscard]] auto get_skins            () -> std::vector<std::shared_ptr<Skin>>&;
    [[nodiscard]] auto get_skins            () const -> const std::vector<std::shared_ptr<Skin>>&;
    // Registered nodes are kept in two buckets keyed by the
    // Item_flags::no_transform_update flag so that update_node_transforms()
    // can skip the flagged bucket entirely. Nodes migrate between buckets
    // when the flag changes (Node::handle_flag_bits_update).
    [[nodiscard]] auto get_transform_update_nodes   () const -> const std::vector<std::shared_ptr<Node>>&;
    [[nodiscard]] auto get_no_transform_update_nodes() const -> const std::vector<std::shared_ptr<Node>>&;
    [[nodiscard]] auto get_node_count               () const -> std::size_t;

    // Visits every registered node (both buckets, no particular order).
    // The callback returns false to stop the iteration.
    template <typename Fn>
    void for_each_node(Fn&& fn) const
    {
        for (const std::shared_ptr<Node>& node : m_transform_update_nodes) {
            if (!fn(node)) {
                return;
            }
        }
        for (const std::shared_ptr<Node>& node : m_no_transform_update_nodes) {
            if (!fn(node)) {
                return;
            }
        }
    }
    [[nodiscard]] auto get_mesh_layers      () -> std::vector<std::shared_ptr<Mesh_layer>>&;
    [[nodiscard]] auto get_mesh_layers      () const -> const std::vector<std::shared_ptr<Mesh_layer>>&;
    [[nodiscard]] auto get_light_layers     () -> std::vector<std::shared_ptr<Light_layer>>&;
    [[nodiscard]] auto get_light_layers     () const -> const std::vector<std::shared_ptr<Light_layer>>&;

    void add_mesh_layer (const std::shared_ptr<Mesh_layer>& mesh_layer);
    void add_light_layer(const std::shared_ptr<Light_layer>& light_layer);

    void register_node    (const std::shared_ptr<Node>& node);
    void unregister_node  (const std::shared_ptr<Node>& node);
    // Called by Node::handle_flag_bits_update() when the
    // Item_flags::no_transform_update bit changes on a hosted node;
    // moves the node to the bucket matching the new flag value.
    void handle_node_no_transform_update_changed(Node& node);
    void register_camera  (const std::shared_ptr<Camera>& camera);
    void unregister_camera(const std::shared_ptr<Camera>& camera);
    void register_mesh    (const std::shared_ptr<Mesh>& mesh);
    void unregister_mesh  (const std::shared_ptr<Mesh>& mesh);
    // A Skin is shared by every Mesh it skins - a glTF or USD skeleton
    // commonly skins dozens of meshes - and each of those meshes registers
    // and unregisters it, so the scene counts the uses: the skin list gains
    // the skin on its first use and loses it on its last. The return value
    // says whether the list changed, so a caller that announces the change
    // (Scene_root publishes Skin_registered_message) announces it once.
    auto register_skin    (const std::shared_ptr<Skin>& skin) -> Skin_registry_change;
    auto unregister_skin  (const std::shared_ptr<Skin>& skin) -> Skin_registry_change;
    void register_light   (const std::shared_ptr<Light>& light);
    void unregister_light (const std::shared_ptr<Light>& light);

    // Node systems (node_system.hpp, doc/erhe/scene.md "Node systems"): the
    // owners of the runtime state a node value group implies. The list holds
    // non-owning pointers - a system is owned by whoever created it, the
    // editor's Scene_root for its own groups and this Scene for a group of
    // its own - and each entry is added once, before the scene holds nodes
    // the system cares about, and removed before the system is destroyed.
    void add_node_system   (INode_system& system);
    void remove_node_system(INode_system& system);
    [[nodiscard]] auto get_node_system_count() const -> std::size_t;

    // Dispatch of the three D2 change sites to every system. register_node /
    // unregister_node call the first pair themselves,
    // node_system_property_changed calls on_node_values_changed, and
    // Xformable::handle_flag_bits_update calls on_node_active_changed.
    void on_node_values_changed(Node& node, const erhe::property::Dependency_property& property);
    void on_node_active_changed(Node& node);

    // Arrange the children of the layout nodes of this scene that something
    // was changed for (doc/erhe/layout.md "When a layout solves"). Call once
    // per frame before update_node_transforms().
    void update_layouts();

    // Any thread: a layout above may measure the node (its children).
    void on_node_content_changed (const Node& node);
    void on_node_children_changed(const Node& node);

    // The scene's own node system for the `Layout` value group
    // (doc/erhe/property_system.md section 4.13): the layout nodes and their
    // effective container values, for update_layouts() and for the readers
    // that draw or report a layout.
    [[nodiscard]] auto get_layout_system() const -> const Layout_system&;

    // The scene's own node system for the `Lod` value group
    // (doc/erhe/scene.md "Level of detail control"): the effective level of
    // detail record of every mesh that resolves to a non-default one, which it
    // mirrors into the host through Scene_host::on_mesh_lod_changed.
    [[nodiscard]] auto get_lod_system() const -> const Lod_system&;

    // Scene-wide ambient light color (issues #237 / #240), a registered
    // property (doc/erhe/property_system.md section 4.20). Fed to the forward
    // renderer as the ambient term and serialized with the scene. It does not
    // inherit: a scene has no holder above it, and a Style holds the value for
    // a shared lighting preset (D30).
    static const erhe::property::Property<glm::vec3> ambient_light_property;

    // The sequence the scene plays, an Animation_sequence of its own content library or none (doc/erhe/scene.md
    // "Animation sequence"). A scene file names it by its place in the file, not by its text.
    static const erhe::property::Property<erhe::property::Weak_object_reference> sequence_property;

    // Overrides Dependency_object: refreshes the m_ambient_light mirror for
    // every source of a change - local, style, expression.
    void on_property_changed(const erhe::property::Property_changed_args& args) override;

    // The effective ambient color. Per-frame readers (the composition pass,
    // the DDGI sky radiance, the ray trace renderer) read this mirror, never
    // the property store.
    [[nodiscard]] auto get_ambient_light() const -> const glm::vec3& { return m_ambient_light; }

    // The one writer entry point: writes the local value.
    void set_ambient_light(const glm::vec3& value) { set_value(ambient_light_property, value); }

    // The wind the scene is drawn with, as the render bounds of its swaying meshes see it (Mesh::get_render_aabb_world()).
    // The host sets it where the wind changes and refreshes those meshes' bounds (doc/erhe/scene_renderer.md "Wind response").
    void set_wind_bound(const Wind_bound& wind_bound) { m_wind_bound = wind_bound; }
    [[nodiscard]] auto get_wind_bound() const -> const Wind_bound& { return m_wind_bound; }

private:
    // Recomputes the world transform of every Xformable below `prim`,
    // recursing THROUGH the prims that have no transform of their own.
    void update_subtree_transforms(erhe::Hierarchy& prim, bool carry_body_driven);

    // Mirror of the effective value of ambient_light_property, refreshed in
    // on_property_changed().
    glm::vec3                                 m_ambient_light{0.0f, 0.0f, 0.0f};
    Wind_bound                                m_wind_bound{};
    Scene_host*                               m_host       {nullptr};
    std::shared_ptr<erhe::scene::Node>        m_root_node;
    std::vector<std::shared_ptr<Node>>        m_transform_update_nodes;
    std::vector<std::shared_ptr<Node>>        m_no_transform_update_nodes;
    std::vector<std::shared_ptr<Mesh_layer>>  m_mesh_layers;
    std::vector<std::shared_ptr<Skin>>        m_skins;
    // Use count of m_skins[i]: the number of registrations (one per Mesh
    // skinned by it) the scene has seen and not yet seen unregistered. Kept
    // in lockstep with m_skins by register_skin() / unregister_skin().
    std::vector<std::size_t>                  m_skin_use_counts;
    std::vector<std::shared_ptr<Light_layer>> m_light_layers;
    std::vector<std::shared_ptr<Camera>>      m_cameras;
    // The scene's own node systems (D2): the layout nodes it hosts and the
    // level of detail records of its meshes. Added to m_node_systems in the
    // constructor and removed in the destructor.
    Layout_system                             m_layout_system;
    Lod_system                                m_lod_system;

    // Node systems and the lock taken for both mutation and dispatch. The
    // mutex is recursive because a system's callback may write another value
    // of the same scene, which routes back into the dispatch on the same
    // thread.
    mutable std::recursive_mutex              m_node_systems_mutex;
    std::vector<INode_system*>                m_node_systems;

    // Pending transform propagation (see mark_node_transform_dirty). Raw
    // pointers are safe: unregister_node() removes the node from the list,
    // and registered nodes are kept alive by the bucket vectors above.
    // Node_transforms::scene_transform_dirty mirrors list membership so a
    // node is enqueued at most once per pass. The processing / visited
    // containers are members only to keep their capacity across frames.
    std::vector<Node*>                        m_transform_dirty_nodes;
    std::vector<Node*>                        m_transform_dirty_processing;
    std::unordered_set<const Node*>           m_transform_update_visited;
    Transform_update_stats                    m_transform_update_stats;
    bool                                      m_updating_node_transforms{false};
    // See set_transform_owner_writes().
    bool                                      m_transform_owner_writes{false};
    // Set while every node leaves (sever_host(), ~Scene): the whole-tree
    // sanity check runs once before, not once per unregistered node.
    bool                                      m_removing_all_nodes{false};
};

} // namespace erhe::scene
