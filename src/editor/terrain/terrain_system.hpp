#pragma once

#include "terrain/terrain.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_scene/mesh.hpp"
#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_chunk.hpp"
#include "erhe_terrain/terrain_walkability.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::physics   { class ICollision_shape; }
namespace erhe::primitive { class Buffer_info; class Indexed_edge_lines; class Primitive; class Triangle_soup; }

namespace editor {

class App_context;
class Scene_root;
class Terrain;
class Terrain_chunk;

// The per-scene list of terrains and the chunk build (doc/plans/terrain_design.md D6, D7).
class Terrain_system
{
public:
    explicit Terrain_system(Scene_root& scene_root);
    ~Terrain_system() noexcept;

    // Scene_root::register_node / unregister_node report every terrain entering and leaving the scene.
    void register_terrain  (Terrain& terrain);
    void unregister_terrain(Terrain& terrain);
    // Terrain::write_surface() queues; App_scenes::apply_terrain_surfaces() applies, in the prepare phase.
    void queue_written_surface (Terrain& terrain);
    void apply_written_surfaces(App_context& context);

    // A terrain container that did not read, or holds what this scene does not know, and why: no store writes to it.
    void set_unreadable_container(const std::filesystem::path& container, std::string_view reason);
    // The reason, or null when the container is not marked unreadable.
    [[nodiscard]] auto find_unreadable_reason(const std::filesystem::path& container) const -> const std::string*;
    // The storage ids of the terrains this scene loaded from or stored to the container: the items a save may remove.
    void add_known_storage_id(const std::filesystem::path& container, std::uint64_t storage_id);
    [[nodiscard]] auto get_known_storage_ids(const std::filesystem::path& container) const -> std::set<std::uint64_t>;
    // The save token this scene last wrote to or loaded from the container; empty forgets it, so the next store writes whole.
    void set_container_token(const std::filesystem::path& container, std::string_view token);
    [[nodiscard]] auto get_container_token(const std::filesystem::path& container) const -> std::string;

    // Registration order; entries are valid while registered.
    [[nodiscard]] auto get_terrains() const -> std::span<Terrain* const>;

    // Builds, rebuilds and removes the chunks the changed sample rectangles dirty, each dirty chunk once; main thread.
    // A height change marks the rebuilt chunks' collision dirty. Returns the number of chunks built.
    auto update_chunks(
        App_context&                                 context,
        Terrain&                                     terrain,
        std::span<const erhe::terrain::Sample_rectangle> changed_samples,
        Terrain_chunk_change                         change
    ) -> std::size_t;

    // Takes every chunk out of the terrain and its mesh out of the scene, its body with it; returns the chunks.
    [[nodiscard]] auto detach_chunks(App_context& context, Terrain& terrain) -> Terrain_chunk_map;
    // update_collision() after Terrain::swap_data(): a body's previous surface is that of `previous_chunks`, the detached
    // chunks of the previous sample spacing.
    auto update_swapped_collision(App_context& context, Terrain& terrain, const Terrain_chunk_map& previous_chunks, float previous_spacing) -> std::size_t;

    // Takes every chunk's surface indices of the terrain's collision level and marks its collision dirty.
    void set_collision_indices(Terrain& terrain);
    // The collision build of Terrain::update_collision(); main thread. Returns the number of bodies built.
    auto update_collision(App_context& context, Terrain& terrain) -> std::size_t;
    // A play's start: lifts the dynamic bodies below a surface onto it (doc/editor/terrain.md "Collision"); returns their count.
    auto lift_sunken_bodies() -> std::size_t;
    // A change site of the terrain's heights, walkability layer or regions (a stroke's end, undo, redo, a region
    // operation, a resample): the scene's navigation input changed; main thread, never per dab.
    void on_navigation_content_changed(const Terrain& terrain);

    // The slope limit and smoothing radius of the scene's navigation settings (their defaults without export settings):
    // the walkability class the chunks carry is of these.
    [[nodiscard]] auto get_walkability_parameters() const -> erhe::terrain::Walkability_parameters;
    // The change site of the scene's export settings: rebuilds every chunk mesh when the walkability parameters differ
    // from those of the last build (doc/editor/terrain.md "Walkability"); main thread. Returns the chunks built.
    auto on_export_settings_changed(App_context& context) -> std::size_t;

    // The views of the scene that show the Terrain Walkability debug mode, counted at their change sites
    // (doc/editor/terrain.md "Walkability"): the first rebuilds every chunk mesh with the walkability class, the last
    // one leaving rebuilds them without it, unless the scene is closing; main thread.
    void add_walkability_view   (App_context& context);
    void remove_walkability_view(App_context& context);
    [[nodiscard]] auto get_walkability_view_count() const -> std::size_t;
    // While a view shows the overlay the chunks carry the walkability class.
    [[nodiscard]] auto is_walkability_class_built() const -> bool;

private:
    // The buffer meshes only; the caller makes the raytrace before the primitive enters the scene.
    [[nodiscard]] auto make_chunk_primitive(
        App_context&                                     context,
        const Terrain&                                   terrain,
        std::shared_ptr<erhe::primitive::Triangle_soup>& out_soup
    ) -> std::shared_ptr<erhe::primitive::Primitive>;
    // The shared edge lines of a chunk shape, made on the first use of the shape (doc/editor/terrain.md "Chunks").
    [[nodiscard]] auto get_shape_edge_lines(
        const erhe::primitive::Buffer_info& buffer_info,
        const erhe::terrain::Chunk_shape&   shape
    ) -> std::shared_ptr<const erhe::primitive::Indexed_edge_lines>;
    // Rebuilds every chunk mesh of every terrain for the walkability class turning on or off.
    auto rebuild_for_walkability_class(App_context& context) -> std::size_t;
    // A chunk the height rule dirties, without the walkability reach.
    [[nodiscard]] auto is_height_dirty_chunk(glm::ivec2 chunk, std::span<const erhe::terrain::Sample_rectangle> changed_samples) const -> bool;
    // The soup's surface with the index list of the terrain's collision level, from the build buffers.
    [[nodiscard]] auto make_collision_surface(const Terrain& terrain, std::shared_ptr<erhe::primitive::Triangle_soup> soup) const -> Terrain_collision_surface;
    // The world box over changed chunk samples, at every height.
    [[nodiscard]] auto get_changed_bounds(const Terrain& terrain, const erhe::terrain::Sample_rectangle& changed) const -> erhe::math::Aabb;
    // World height of the collision surface at the position's (x, z); empty where no chunk body is.
    [[nodiscard]] auto get_collision_surface_height(const Terrain& terrain, const glm::vec3& position) const -> std::optional<float>;
    // Builds the dirty chunks' bodies and, while the scene simulates, lifts what they buried; returns the bodies built.
    // previous_height(local x, z) is the surface before, empty where none was.
    template <typename Previous_height>
    auto build_collision(App_context& context, Terrain& terrain, const Previous_height& previous_height) -> std::size_t;
    template <typename Previous_height>
    auto lift_buried_bodies(const Terrain& terrain, const Previous_height& previous_height) -> std::size_t;

    Scene_root&                              m_scene_root;
    std::vector<Terrain*>                    m_terrains;
    std::vector<Terrain*>                    m_written_surfaces; // of m_terrains
    std::map<std::filesystem::path, std::string>             m_unreadable_containers;
    std::map<std::filesystem::path, std::set<std::uint64_t>> m_known_storage_ids;
    std::map<std::filesystem::path, std::string>             m_container_tokens;
    // Scratch of update_chunks(), cleared and reused.
    erhe::terrain::Chunk_mesh_buffers        m_chunk_buffers;
    std::vector<glm::ivec2>                  m_dirty_chunks;
    // A chunk update_chunks() has built and not yet put into the scene.
    class Chunk_build
    {
    public:
        glm::ivec2                                  coordinate{0, 0};
        glm::vec3                                   origin{0.0f};
        glm::vec2                                   height_range{0.0f};
        std::size_t                                 level0_surface_index_count{0};
        Terrain_collision_surface                   surface;
        std::shared_ptr<erhe::primitive::Primitive> primitive;
    };
    std::vector<Chunk_build>                 m_chunk_builds;
    // What the chunk builds use while the class is built: taken when the first view shows the overlay, when the first
    // terrain enters and at each export settings change.
    erhe::terrain::Walkability_parameters    m_walkability_parameters{};
    std::size_t                              m_walkability_view_count{0};
    // The chunks update_collision() builds, with the surface their previous body was built from.
    class Built_chunk
    {
    public:
        glm::ivec2                coordinate{0, 0};
        Terrain_collision_surface previous_surface;
    };
    std::vector<Built_chunk>                 m_collision_built;
    // A body shape build_collision() makes, valid during the call.
    class Collision_build
    {
    public:
        glm::ivec2                                      coordinate{0, 0};
        Terrain_chunk*                                  chunk{nullptr};
        std::shared_ptr<erhe::physics::ICollision_shape> shape;
    };
    std::vector<Collision_build>             m_collision_builds;
    // Owned by the chunk meshes alone: a list lives no longer than they do, and a shape no chunk uses frees its list.
    class Shape_edge_lines
    {
    public:
        erhe::terrain::Chunk_shape                               shape;
        std::weak_ptr<const erhe::primitive::Indexed_edge_lines> lines;
    };
    std::vector<Shape_edge_lines>            m_shape_edge_lines;
    std::vector<erhe::scene::Mesh_primitive> m_mesh_primitives;
};

} // namespace editor
