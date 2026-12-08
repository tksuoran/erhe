#pragma once

#include "navigation/navigation_build_settings.hpp"
#include "navigation/navigation_mesh.hpp"
#include "navigation/navigation_mesh_io.hpp"

#include "erhe_scene/transform_observer.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct Scene_export_settings; // generated into the global namespace by erhe_codegen

namespace erhe::primitive { class Primitive_render_shape; }
namespace erhe::terrain   { class Terrain_data; }
namespace erhe::scene {
    class Mesh;
    class Xformable;
    using Node = Xformable;
}

namespace editor {

class App_context;
class Scene_root;
class Terrain;

// One polygon's area before and after a paint (doc/editor/navigation.md "Painting").
class Navigation_area_change
{
public:
    uint32_t        polygon{0};
    Navigation_area before {Navigation_area::walkable};
    Navigation_area after  {Navigation_area::walkable};
};

enum class Navigation_paint_side : unsigned int
{
    before = 0,
    after
};

// One input entry of a build, a mesh or a terrain: what the build read of it (doc/editor/navigation.md "Input").
class Navigation_input_entry
{
public:
    // Identities that are never reused: the item id (Unique_id, monotonic) and owned shapes, so a
    // freed address taken by a new item or shape never compares as the built one.
    std::size_t                                                            item_id{0}; // the mesh or terrain; 0: a saved entry the opened scene lacks
    Navigation_input_kind                                                  kind{Navigation_input_kind::mesh};
    std::string                                                            uid;        // a mesh's glTF uid, a terrain's storage id: names it in the saved item
    glm::mat4                                                              root_from_node{1.0f};
    std::vector<std::shared_ptr<const erhe::primitive::Primitive_render_shape>> shapes{}; // a mesh: parallel to its primitives
    std::vector<Navigation_shape_hash>                                     shape_hashes{}; // parallel to shapes: their content hashes at the build
    bool                                                                   shapes_known{true}; // false: the opened shapes' hashes differ from the saved ones
    Navigation_shape_hash                                                  content_hash{}; // a terrain: hash_terrain_navigation_content() at the build
};

// One seed of a build: its node and its point in the scene root's space.
class Navigation_seed
{
public:
    std::weak_ptr<erhe::scene::Node> node;
    std::size_t                      node_id{0}; // the node's item id: identity, never reused
    std::string                      name;
    std::string                      uid;
    glm::vec3                        point{0.0f};
};

class Navigation_build_statistics
{
public:
    std::size_t              tile_count        {0};
    std::size_t              skipped_mesh_count{0};
    std::vector<std::string> skipped_meshes;           // names of the input meshes that yielded no triangles
    std::size_t              input_mesh_count    {0};
    std::size_t              input_shape_count   {0}; // distinct primitive shapes: a shape several nodes share counts once
    std::size_t              input_triangle_count{0};
    double                   build_ms          {0.0};  // input triangles and tiles
    double                   flood_ms          {0.0};
};

// Why the installed navigation mesh no longer matches the scene (doc/editor/navigation.md "Staleness").
class Navigation_staleness
{
public:
    bool geometry_changed{false};
    bool settings_changed{false};
    bool seeds_changed   {false};

    [[nodiscard]] auto is_stale() const -> bool { return geometry_changed || settings_changed || seeds_changed; }
};

// The navigation mesh item last stored in, or read from, the editor asset (doc/editor/navigation.md "Saving").
class Navigation_item_state
{
public:
    std::string   key;          // 32 hex digits
    bool          made {false}; // false: the editor asset held this item already
    std::uint64_t bytes{0};
};

// The span tops of the installed mesh (doc/editor/navigation.md "Span tops").
class Navigation_span_top_summary
{
public:
    bool                                                  kept      {false};
    std::size_t                                           span_count{0};
    std::array<std::size_t, c_navigation_span_area_count> area_counts{};
    std::size_t                                           tile_count{0};
    std::size_t                                           bytes     {0};
};

class Navigation_status
{
public:
    bool                        available  {false};
    Navigation_staleness        staleness;
    Navigation_totals           totals;
    Navigation_build_statistics statistics;
    std::size_t                 build_count{0}; // full builds installed since the scene opened
    std::size_t                 flood_count{0}; // floods installed, a build's included
    std::optional<Navigation_item_state> item;
    Navigation_span_top_summary span_tops;
};

// The terrain content its navigation triangles read: sample spacing, region size, heights (with the allocated regions)
// and walkability layer (doc/editor/navigation.md "Staleness").
[[nodiscard]] auto hash_terrain_navigation_content(const erhe::terrain::Terrain_data& data) -> Navigation_shape_hash;
// The uid that names a terrain in the saved build record: its storage id in 16 hex digits.
[[nodiscard]] auto make_terrain_navigation_uid(const Terrain& terrain) -> std::string;
// The terrain is navigation input: one of its chunk meshes is admitted (they share the terrain's visibility).
[[nodiscard]] auto is_terrain_navigation_input(const Terrain& terrain) -> bool;

// The flag bits of a mesh admit it as navigation input: content, visible (the effective visibility), no proxy, not session-only, not pass_through.
[[nodiscard]] auto is_navigation_input_flag_admitted(uint64_t flag_bits) -> bool;
// A session_only mesh that is navigation input all the same: a terrain's chunk (doc/editor/navigation.md "Input").
[[nodiscard]] auto is_navigation_input_despite_session_only(const erhe::scene::Mesh& mesh) -> bool;
// is_navigation_input_flag_admitted() of the mesh's flag bits, session_only waived where the predicate above holds.
[[nodiscard]] auto is_navigation_input_admitted(const erhe::scene::Mesh& mesh, uint64_t flag_bits) -> bool;
// The mesh is navigation input (doc/editor/navigation.md "Input"); animated_nodes from collect_animated_nodes().
[[nodiscard]] auto is_navigation_input_mesh(const erhe::scene::Mesh& mesh, const std::unordered_set<const erhe::scene::Node*>& animated_nodes) -> bool;
// The build settings without the seed search extents, which a flood alone reads.
[[nodiscard]] auto are_navigation_build_settings_equal(const Navigation_build_settings& lhs, const Navigation_build_settings& rhs) -> bool;
// Same meshes and terrains, transforms (bit for bit), render shapes and terrain content, in any order; an entry with
// unknown shapes or no item equals none.
[[nodiscard]] auto are_navigation_inputs_equal(std::span<const Navigation_input_entry> lhs, std::span<const Navigation_input_entry> rhs) -> bool;
// Same nodes at the same points (bit for bit), in any order.
[[nodiscard]] auto are_navigation_seeds_equal(std::span<const Navigation_seed> lhs, std::span<const Navigation_seed> rhs) -> bool;

// The scene's navigation mesh and what it was built from (doc/editor/navigation.md "Scene state").
// The Scene_host hooks call it from any thread; install() and clear() run on the main thread.
class Scene_navigation
{
public:
    explicit Scene_navigation(Scene_root& scene_root);
    ~Scene_navigation() noexcept;
    Scene_navigation(const Scene_navigation&) = delete;
    auto operator=(const Scene_navigation&) -> Scene_navigation& = delete;

    // Replaces the mesh, everything built with it and its visualization node within one call; span_tops_mesh (null
    // without span tops) stays with the mesh under each of its visualization nodes.
    void install(
        std::shared_ptr<Navigation_mesh>      mesh,
        std::vector<Navigation_seed_result>&& seed_results,
        const Navigation_build_settings&      settings,
        std::vector<Navigation_seed>&&        seeds,
        std::vector<Navigation_input_entry>&& input,
        Navigation_build_statistics&&         statistics,
        std::shared_ptr<erhe::scene::Mesh>    span_tops_mesh,
        std::shared_ptr<erhe::scene::Node>    visualization
    );
    // A flood of the installed mesh; false (nothing changed) when `mesh` is no longer the installed one.
    [[nodiscard]] auto install_flood(
        const std::shared_ptr<Navigation_mesh>& mesh,
        std::span<const uint8_t>                reachable,
        std::vector<Navigation_seed_result>&&   seed_results,
        const Navigation_build_settings&        settings,
        std::vector<Navigation_seed>&&          seeds,
        double                                  flood_ms,
        std::shared_ptr<erhe::scene::Node>      visualization
    ) -> bool;
    // A mesh read from the saved item at the open: input_nodes (parallel to input: the mesh or terrain, null where the
    // scene lacks it) and added_items (input the build did not read) give the staleness against the opened scene.
    void install_loaded(
        std::shared_ptr<Navigation_mesh>                        mesh,
        std::vector<Navigation_seed_result>&&                   seed_results,
        const Navigation_build_settings&                        settings,
        std::vector<Navigation_seed>&&                          seeds,
        std::vector<Navigation_input_entry>&&                   input,
        std::span<const std::shared_ptr<erhe::scene::Node>>     input_nodes,
        std::unordered_set<std::size_t>&&                       added_items,
        Navigation_build_statistics&&                           statistics,
        const Navigation_item_state&                            item,
        std::shared_ptr<erhe::scene::Node>                      visualization
    );
    // Removes the mesh and its visualization node; main thread, outside the ImGui phase. The saved item stays.
    void clear();

    // Painting (doc/editor/navigation.md "Painting"), main thread. Gives the polygons of the installed `mesh` the area,
    // appending one change per polygon that lacked it; when one changed, the islands, the flood from the installed seeds
    // and the status text follow. Returns the count changed: 0 also when `mesh` is not the installed one.
    [[nodiscard]] auto paint_polygons(
        const std::shared_ptr<Navigation_mesh>& mesh,
        std::span<const uint32_t>               polygons,
        Navigation_area                         area,
        std::vector<Navigation_area_change>&    out_changes
    ) -> std::size_t;
    // Writes one side of the changes as paint_polygons() does; false when `mesh` is not the installed one.
    [[nodiscard]] auto apply_area_changes(
        const std::shared_ptr<Navigation_mesh>&     mesh,
        std::span<const Navigation_area_change>     changes,
        Navigation_paint_side                       side
    ) -> bool;
    // Makes the visualization node of the installed mesh again (after a paint); main thread, prepare phase.
    void rebuild_visualization(App_context& context);

    void set_item  (const Navigation_item_state& item);
    void clear_item();

    // Scene_host hooks of Scene_root (change-driven staleness); a terrain chunk mesh's are its terrain's.
    void on_mesh_transform_changed (const erhe::scene::Mesh& mesh);
    void on_mesh_primitives_changed(const erhe::scene::Mesh& mesh);
    void on_mesh_registered        (const erhe::scene::Mesh& mesh);
    void on_mesh_unregistered      (const erhe::scene::Mesh& mesh);
    // A change of the flag bits the input admission reads (visible, content, proxy, session-only) admits or drops the mesh.
    void on_mesh_flags_changed     (const erhe::scene::Mesh& mesh, uint64_t old_flag_bits, uint64_t new_flag_bits);
    // The scene's export settings changed (Scene_root::on_export_settings_changed()).
    void on_export_settings_changed(const std::optional<Scene_export_settings>& export_settings);
    // The scene's seed list changed (Scene_root::on_navigation_seed_changed(), unregister_node()).
    void on_seeds_changed();
    // A terrain entered or left the scene (Scene_root::register_node(), unregister_node()).
    void on_terrain_registered  (const Terrain& terrain);
    void on_terrain_unregistered(const Terrain& terrain);
    // The navigation content of a terrain changed (heights, walkability, regions, resample); "geometry changed" while
    // its hash differs from the built one. Called at the change sites, never per frame.
    void on_terrain_content_changed(const Terrain& terrain);

    [[nodiscard]] auto get_mesh        () const -> std::shared_ptr<Navigation_mesh>;
    // A mesh is installed, not stale, and flooded with the seed search extents of `settings`.
    [[nodiscard]] auto is_current      (const Navigation_build_settings& settings) const -> bool;
    [[nodiscard]] auto get_visualization() const -> std::shared_ptr<erhe::scene::Node>;
    [[nodiscard]] auto get_status      () const -> Navigation_status;
    [[nodiscard]] auto get_status_text () const -> std::string;
    [[nodiscard]] auto get_settings    () const -> Navigation_build_settings;
    void get_seeds       (std::vector<Navigation_seed>& out_seeds) const;
    void get_seed_results(std::vector<Navigation_seed_result>& out_results) const;
    void get_input       (std::vector<Navigation_input_entry>& out_input) const;
    [[nodiscard]] auto get_statistics() const -> Navigation_build_statistics;
    [[nodiscard]] auto get_item      () const -> std::optional<Navigation_item_state>;

    // The scene's seed nodes and their points now (Scene_root's list order).
    void collect_current_seeds(std::vector<Navigation_seed>& out_seeds) const;

private:
    class Input_state
    {
    public:
        glm::mat4                                                              root_from_node{1.0f};
        std::vector<std::shared_ptr<const erhe::primitive::Primitive_render_shape>> shapes;
        Navigation_shape_hash content_hash{}; // a terrain
        bool shapes_known       {true};
        bool transform_matches  {true};
        bool shapes_match       {true};
        bool registered         {true};
        bool admitted           {true}; // the flag bits still admit it
        bool content_matches    {true}; // a terrain
        [[nodiscard]] auto is_valid() const -> bool { return transform_matches && shapes_match && registered && admitted && content_matches; }
    };

    // Applies one change to the state of an input entry, keeping m_invalid_count; m_mutex held.
    template <typename F>
    void change_input_locked(std::size_t item_id, F&& change);
    void update_geometry_changed_locked();
    [[nodiscard]] auto root_relative(const erhe::scene::Node& node) const -> glm::mat4;
    void observe_seeds_locked();
    void update_seeds_changed(std::span<const Navigation_seed> current);
    void update_status_text_locked();
    // The islands and the flood from the installed seeds after a paint; m_mutex held.
    void reflood_locked();
    // Detaches the previous node and attaches `visualization`, with the span tops mesh under it, under the scene root;
    // m_mutex not held (the mesh hooks take it).
    void replace_visualization(std::shared_ptr<erhe::scene::Node> visualization);

    Scene_root&                                                 m_scene_root;
    mutable std::mutex                                          m_mutex;
    std::shared_ptr<Navigation_mesh>                            m_mesh;
    std::shared_ptr<erhe::scene::Node>                          m_visualization; // "Navigation Mesh" (doc/editor/navigation.md "Visualization")
    std::shared_ptr<erhe::scene::Mesh>                          m_span_tops_mesh; // of m_mesh: a flood or paint moves it to the new node
    std::vector<Navigation_seed_result>                         m_seed_results;
    Navigation_build_settings                                   m_settings;
    std::vector<Navigation_seed>                                m_seeds;
    std::vector<Navigation_input_entry>                         m_input;
    Navigation_build_statistics                                 m_statistics;
    std::unordered_map<std::size_t, Input_state>                m_input_states; // by mesh or terrain item id
    std::size_t                                                 m_invalid_count{0};
    std::size_t                                                 m_missing_input_count{0}; // saved input entries the opened scene lacks
    std::unordered_set<std::size_t>                             m_added_items; // item ids of admitted meshes and terrains the build did not read
    std::vector<erhe::scene::Transform_observer_token>          m_seed_observers;
    Navigation_staleness                                        m_staleness;
    std::size_t                                                 m_build_count{0};
    std::size_t                                                 m_flood_count{0};
    std::string                                                 m_status_text;
    std::optional<Navigation_item_state>                        m_item;
    std::vector<glm::vec3>                                      m_seed_point_scratch;
};

}
