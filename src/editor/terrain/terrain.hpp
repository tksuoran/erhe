#pragma once

#include "editor_item_bits.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_scene/node.hpp"
#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_raycast.hpp"
#include "erhe_terrain/terrain_surface.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::primitive { class Material; class Triangle_soup; }
namespace erhe::scene     { class Mesh; }

namespace editor {

class App_context;
class Terrain_system;
class Texture_map_job;

// The triangles of a chunk's collision surface: a chunk mesh's soup and the surface indices of one level.
class Terrain_collision_surface
{
public:
    [[nodiscard]] auto is_empty   () const -> bool;
    [[nodiscard]] auto get_indices() const -> const std::uint32_t*;
    // The height at a position relative to the chunk's first sample; empty outside the triangles.
    [[nodiscard]] auto get_height (glm::vec2 chunk_position) const -> std::optional<float>;

    // The mesh's CPU vertices; without `indices` its first index_count indices are the surface (level 0).
    std::shared_ptr<erhe::primitive::Triangle_soup>  soup;
    // The surface indices of a level above 0, without the skirts.
    std::shared_ptr<const std::vector<std::uint32_t>> indices;
    std::size_t                                       index_count{0};
};

// One chunk: its mesh, the extremes of the heights its surface draws and its collision surfaces.
class Terrain_chunk
{
public:
    std::shared_ptr<erhe::scene::Mesh> mesh;
    glm::vec2                          height_range{0.0f, 0.0f};
    // The collision surface of the current heights and collision level.
    Terrain_collision_surface          surface;
    // The surface the body was built from; empty before the first build.
    Terrain_collision_surface          body_surface;
    // The heights changed since the body was built (or it has none).
    bool                               collision_dirty{true};
    // The samples whose triangles changed since the body was built, in grid coordinates; the build wakes over them.
    erhe::terrain::Sample_rectangle    collision_changed{};
    // Level 0's surface indices: the first of surface.soup's index list, the skirts after them.
    std::size_t                        level0_surface_index_count{0};
};


// Chunk coordinate -> chunk, ordered as erhe::terrain orders regions.
using Terrain_chunk_map = std::map<glm::ivec2, Terrain_chunk, erhe::terrain::Region_coordinate_less>;

// Region -> change serial of the last height change since the terrain's last store (doc/editor/terrain.md "Storage").
using Terrain_dirty_regions = std::map<glm::ivec2, std::uint64_t, erhe::terrain::Region_coordinate_less>;

// The rows and columns the region grid of the Properties window shows: the allocated region coordinates and their
// neighbours, sorted; gap_coordinate marks a run of coordinates left out.
class Terrain_region_layout
{
public:
    static constexpr int gap_coordinate = std::numeric_limits<int>::min();

    std::vector<int> columns; // i
    std::vector<int> rows;    // j
};

// A height map terrain item (doc/plans/terrain_design.md D6, doc/editor/terrain.md).
class Terrain
    : public erhe::Item<
        erhe::Item_base,
        erhe::scene::Xformable,
        Terrain,
        erhe::Item_kind::not_clonable
    >
{
public:
    Terrain(std::string_view name, float sample_spacing, int region_size);
    ~Terrain() noexcept override;

    // Implements Item_base
    static constexpr std::string_view static_type_name{"Terrain"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t
    {
        return erhe::scene::Xformable::get_static_type() | editor::Editor_item_types::terrain;
    }

    // The checker cells per region side, by value (c_checker_cells_entries).
    enum class Checker_cells : int {};

    // The surface settings (doc/editor/terrain.md "Surface settings as properties").
    static const erhe::property::Property<float>                            snow_height_property;
    static const erhe::property::Property<Checker_cells>                    checker_cells_property;
    static const erhe::property::Property<int>                              collision_level_property;
    static const erhe::property::Property<bool>                             height_blend_property;
    static const erhe::property::Property<float>                            blend_width_property;
    static const erhe::property::Property<float>                            height_influence_property;
    static const erhe::property::Property<erhe::property::Object_reference> height_map_property;
    static const erhe::property::Property<erhe::primitive::Texture_channel> height_map_channel_property;
    static const erhe::property::Property<float>                            height_map_rotation_property;
    static const erhe::property::Property<glm::vec2>                        height_map_scale_property;
    static const erhe::property::Property<glm::vec2>                        height_map_offset_property;
    static const erhe::property::Property<erhe::primitive::Texgen_mode>     texture_source_property;
    static const erhe::property::Property<float>                            wet_roughness_property;
    static const erhe::property::Property<float>                            wet_darkening_property;
    static const erhe::property::Property<bool>                             macro_variation_property;
    static const erhe::property::Property<glm::vec3>                        macro_color_1_property;
    static const erhe::property::Property<glm::vec3>                        macro_color_2_property;
    static const erhe::property::Property<float>                            macro_scale_1_property;
    static const erhe::property::Property<float>                            macro_scale_2_property;
    static const erhe::property::Property<float>                            macro_strength_property;

    [[nodiscard]] auto get_data       () -> erhe::terrain::Terrain_data&;
    [[nodiscard]] auto get_data       () const -> const erhe::terrain::Terrain_data&;
    [[nodiscard]] auto get_snow_height() const -> float;
    // Rebuilds every chunk, since the snow height colors them, and returns how many; must pass snow_height_refusal().
    auto set_snow_height(App_context& context, float snow_height) -> std::size_t;
    [[nodiscard]] auto get_checker_cells() const -> int;
    // Sets the material's base color UV scale, which the checker reads; rebuilds nothing. Must pass checker_cells_refusal().
    void set_checker_cells(int checker_cells);
    [[nodiscard]] auto get_surface() const -> Terrain_surface;
    [[nodiscard]] auto get_collision_level() const -> int;
    // Rebuilds every collision body from the level's triangles, no chunk mesh, and returns how many; must pass
    // collision_level_refusal().
    auto set_collision_level(App_context& context, int collision_level) -> std::size_t;
    [[nodiscard]] auto get_height_blend    () const -> Terrain_height_blend;
    [[nodiscard]] auto get_blend_width     () const -> float;
    [[nodiscard]] auto get_height_influence() const -> float;
    // Writes the material's layer height blend, transition width and height influence; rebuilds nothing. The values
    // must pass blend_width_refusal() and height_influence_refusal(); the switch acts once the palette has an entry
    // and the terrain has a height map.
    void set_height_blend(Terrain_height_blend height_blend, float blend_width, float height_influence);
    [[nodiscard]] auto get_texture_source() const -> erhe::primitive::Texgen_mode;
    // Writes the material's base color texgen mode, which the palette materials sample with; rebuilds nothing.
    void set_texture_source(erhe::primitive::Texgen_mode texture_source);
    [[nodiscard]] auto get_height_map() const -> const Terrain_height_map&;
    // Writes the material's own detail blend slot, the layers' shared height map; rebuilds nothing. Must pass
    // height_map_refusal().
    void set_height_map(const Terrain_height_map& height_map);
    // The wetness settings (doc/editor/terrain.md "Color layer"), written to the material; rebuilds nothing; must pass
    // wetness_refusal(). They act under a palette, where the chunk vertex color alpha is the wetness.
    [[nodiscard]] auto get_wetness() const -> const Terrain_wetness&;
    void set_wetness(const Terrain_wetness& wetness);
    // The macro variation (doc/editor/terrain.md "Macro variation"), written to the material; rebuilds nothing; must
    // pass macro_variation_refusal().
    [[nodiscard]] auto get_macro_variation() const -> const Terrain_macro_variation&;
    void set_macro_variation(const Terrain_macro_variation& macro_variation);
    // Rebuilds the chunks only when the snow height changes, the bodies only when the collision level does.
    auto set_surface(App_context& context, const Terrain_surface& surface) -> Terrain_surface_rebuild;
    // The write of a property: stores the settings and queues the terrain at its Terrain_system, whose prepare phase
    // step runs apply_written_surface(). Any ImGui-time edit may call it.
    void write_surface(const Terrain_surface& surface);
    // Writes the material, and rebuilds what is built for another snow height or collision level.
    void apply_written_surface(App_context& context);
    [[nodiscard]] auto has_written_surface() const -> bool { return m_surface_written; }

    // The surface materials (doc/editor/terrain.md "Surface materials").
    [[nodiscard]] auto get_palette     () const -> const Terrain_palette&;
    [[nodiscard]] auto get_surface_rule() const -> const erhe::terrain::Surface_rule&;
    // Sets the palette and the rule, which must pass surface_rule_refusal(); the edit sites check a newly set entry
    // with palette_material_refusal(). The terrain material's layer materials are the palette. Rebuilds every chunk
    // (no body) when the palette turns empty or non-empty, or when the rule changes under a palette; returns how many.
    // A change of which entries hold a material rebuilds every chunk too when a sample is painted (the weights of a
    // painted share of an empty entry are the rule's).
    auto set_palette(App_context& context, const Terrain_palette& palette, const erhe::terrain::Surface_rule& rule) -> std::size_t;
    // Bit e set: palette entry e holds a material.
    [[nodiscard]] auto get_set_entries() const -> erhe::terrain::Surface_entry_mask;

    // Builds the collision bodies of the chunks whose heights changed since their last build and lifts the bodies the
    // new surface buried; called by each height change site, never per dab. Returns the number of bodies built.
    auto update_collision(App_context& context) -> std::size_t;
    // A cancelled stroke: the heights are those the bodies were built from, so nothing is rebuilt.
    void discard_collision_changes();
    [[nodiscard]] auto get_collision_body_count () const -> std::size_t;
    [[nodiscard]] auto get_collision_dirty_count() const -> std::size_t;
    // The lowest and highest height over the chunks, kept by update_chunks(); empty without chunks.
    [[nodiscard]] auto get_height_range() const -> std::optional<glm::vec2>;

    // The id the terrain store keys the terrain's items with; made at creation, kept across saves.
    [[nodiscard]] auto get_storage_id() const -> std::uint64_t;
    void set_storage_id(std::uint64_t storage_id);
    [[nodiscard]] auto get_dirty_regions   () const -> const Terrain_dirty_regions&;
    // The regions whose surface map changed since the last store, and the regions added or inserted since.
    [[nodiscard]] auto get_dirty_surface_regions() const -> const Terrain_dirty_regions&;
    // The regions whose texture displacements changed since the last store (all of them at a generate or clear).
    [[nodiscard]] auto get_dirty_texcoord_regions() const -> const Terrain_dirty_regions&;
    // The regions whose walkability layer changed since the last store, and the regions added or inserted since.
    [[nodiscard]] auto get_dirty_walkability_regions() const -> const Terrain_dirty_regions&;
    // The regions whose color layer changed since the last store, and the regions added or inserted since.
    [[nodiscard]] auto get_dirty_color_regions() const -> const Terrain_dirty_regions&;
    // The container the terrain was last stored to or loaded from; empty when it holds none of it.
    [[nodiscard]] auto get_stored_container() const -> const std::filesystem::path&;
    // After a store to (or a load from) `container`: the regions whose serial is still the stored one are clean.
    void set_stored(
        const std::filesystem::path& container,
        const Terrain_dirty_regions& stored_heights,
        const Terrain_dirty_regions& stored_surfaces,
        const Terrain_dirty_regions& stored_texcoords,
        const Terrain_dirty_regions& stored_walkability,
        const Terrain_dirty_regions& stored_color
    );
    // The terrain left its scene: a save deletes its items, so the next store writes it whole.
    void forget_stored();
    // The regions the terrain container listed that did not read when the scene opened; empty for a complete terrain.
    [[nodiscard]] auto get_unread_regions() const -> const std::vector<glm::ivec2>&;
    void set_unread_regions(std::vector<glm::ivec2> unread_regions);

    // Swaps the terrain's data with `data` (a resample, doc/editor/terrain.md "Operations"): every chunk and body is made
    // anew as for a terrain made with the new data, the bodies the new surface buried rise, and every region is marked
    // dirty in every stored set. Returns the chunks and bodies built.
    auto swap_data(App_context& context, std::unique_ptr<erhe::terrain::Terrain_data>& data) -> Terrain_surface_rebuild;

    // Exchanges the texture displacements with `displacements` (erhe::terrain::Terrain_data::swap_texture_displacements()),
    // marks every region's texture coordinates dirty and rebuilds every chunk; returns the chunks built.
    auto swap_texture_displacements(App_context& context, erhe::terrain::Texture_displacements& displacements) -> std::size_t;
    // A height change site: coordinates the terrain has become out of date. Returns the freshness replaced, empty
    // without coordinates; the change's undo hands it to restore_texture_map_freshness().
    [[nodiscard]] auto mark_texture_map_out_of_date() -> std::optional<erhe::terrain::Texture_map_freshness>;
    void restore_texture_map_freshness(std::optional<erhe::terrain::Texture_map_freshness> freshness);
    // Counts the changes of the heights and of the region set; a texture coordinate job applies only at the serial it
    // was solved from (doc/editor/terrain.md "Texture coordinates").
    [[nodiscard]] auto get_height_serial() const -> std::uint64_t;
    // The terrain's texture coordinate job, running or the last one; null before the first. Main thread.
    [[nodiscard]] auto get_texture_map_job() const -> const std::shared_ptr<Texture_map_job>&;
    void set_texture_map_job(const std::shared_ptr<Texture_map_job>& job);

    // Adds or removes a region of the data and updates the region layout; the caller then calls update_chunks().
    void add_region   (glm::ivec2 region, const erhe::terrain::Region_fill& fill);
    void insert_region(glm::ivec2 region, std::unique_ptr<erhe::terrain::Region> heights);
    [[nodiscard]] auto remove_region(glm::ivec2 region) -> std::unique_ptr<erhe::terrain::Region>;
    [[nodiscard]] auto get_region_layout() const -> const Terrain_region_layout&;
    [[nodiscard]] auto get_material   () const -> const std::shared_ptr<erhe::primitive::Material>&;
    [[nodiscard]] auto get_chunks     () const -> const Terrain_chunk_map&;
    // The chunk whose mesh `mesh` is, or nullptr; main thread.
    [[nodiscard]] auto find_chunk     (const erhe::scene::Mesh& mesh) const -> const Terrain_chunk*;
    // The child that holds the chunk meshes, so the terrain itself has no mesh child.
    [[nodiscard]] auto get_chunk_root () const -> const std::shared_ptr<erhe::scene::Node>&;

    // The heights of the changed sample rectangles changed: marks their regions dirty and rebuilds the chunks they
    // dirty (D7), each once; called by the change site. Returns the number of chunks built.
    auto update_chunks    (App_context& context, std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t;
    // The surface maps of the changed sample rectangles changed: marks their regions' surface dirty and rebuilds the
    // chunk meshes that hold a changed sample, each once, and no collision body. Returns the number of chunks built.
    auto update_surface_chunks(App_context& context, std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t;
    // The walkability layer of the changed sample rectangles changed: marks their regions' walkability dirty and, while
    // the chunks carry the walkability class, rebuilds the chunk meshes holding the samples; no body depends on the layer.
    auto update_walkability(App_context& context, std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t;
    // The color layer of the changed sample rectangles changed: marks their regions' color dirty and rebuilds the chunk
    // meshes that hold a changed sample, each once, and no collision body. Returns the number of chunks built.
    auto update_color_chunks(App_context& context, std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t;
    // update_chunks(), update_surface_chunks(), update_walkability() or update_color_chunks() by the layer that changed;
    // the chunks built.
    auto update_layer_chunks(App_context& context, Terrain_layer layer, std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t;
    // Rebuilds every chunk with no height change (a new terrain, the snow height); returns the number built.
    auto update_all_chunks(App_context& context) -> std::size_t;
    // Samples whose surface map is painted, over every region (a pass over the samples).
    [[nodiscard]] auto get_painted_sample_count() const -> std::size_t;
    // Samples of the walkability layer that hold `value`, over every region (a pass over the samples).
    [[nodiscard]] auto get_walkability_sample_count(erhe::terrain::Walkability value) const -> std::size_t;
    // Samples of the color layer that are not neutral, over every region (a pass over the samples).
    [[nodiscard]] auto get_color_painted_sample_count() const -> std::size_t;

    // World (x, z) to the terrain's local (x, z).
    [[nodiscard]] auto get_local_position(glm::vec3 world_position) const -> glm::vec2;
    // World height and world normal at world (x, z); empty where no quad exists.
    [[nodiscard]] auto get_world_height  (glm::vec3 world_position) const -> std::optional<float>;
    [[nodiscard]] auto get_world_normal  (glm::vec3 world_position) const -> std::optional<glm::vec3>;
    // erhe::terrain::intersect_ray() of a world ray, the hit in world space; the terrain keeps unit scale, so the
    // distance is in world metres.
    [[nodiscard]] auto intersect_world_ray(glm::vec3 world_origin, glm::vec3 world_direction, float max_distance) const -> std::optional<erhe::terrain::Ray_hit>;

private:
    friend class Terrain_system;
    friend auto make_terrain(std::string_view name, float sample_spacing, int region_size) -> std::shared_ptr<Terrain>;

    void update_region_layout();
    // The material's terrain UV scale: metres per region, which a resample keeps.
    void write_terrain_uv_scale();
    void mark_region_dirty(glm::ivec2 region);
    void mark_surface_dirty(glm::ivec2 region);
    void mark_texcoord_dirty(glm::ivec2 region);
    void mark_walkability_dirty(glm::ivec2 region);
    void mark_color_dirty(glm::ivec2 region);
    auto rebuild_chunks(App_context& context, std::span<const erhe::terrain::Sample_rectangle> changed_samples, Terrain_chunk_change change) -> std::size_t;

    std::unique_ptr<erhe::terrain::Terrain_data> m_data;
    float                                        m_snow_height{default_snow_height};
    int                                          m_checker_cells{default_checker_cells};
    int                                          m_collision_level{default_collision_level};
    float                                        m_built_snow_height{default_snow_height};         // the chunks'
    int                                          m_built_collision_level{default_collision_level}; // the bodies'
    bool                                         m_surface_written{false}; // not applied yet
    Terrain_height_blend                         m_height_blend{default_height_blend};
    float                                        m_blend_width{default_blend_width};
    float                                        m_height_influence{default_height_influence};
    erhe::primitive::Texgen_mode                 m_texture_source{default_texture_source};
    Terrain_height_map                           m_height_map{};
    Terrain_wetness                              m_wetness{};
    Terrain_macro_variation                      m_macro_variation{};
    Terrain_palette                              m_palette{};
    erhe::terrain::Surface_rule                  m_surface_rule{};
    std::optional<glm::vec2>                     m_height_range;
    Terrain_region_layout                        m_region_layout;
    std::shared_ptr<erhe::primitive::Material>   m_material;
    std::shared_ptr<erhe::scene::Node>           m_chunk_root;
    Terrain_chunk_map                            m_chunks;
    std::uint64_t                                m_storage_id{0};
    Terrain_dirty_regions                        m_dirty_regions;
    Terrain_dirty_regions                        m_dirty_surface_regions;
    Terrain_dirty_regions                        m_dirty_texcoord_regions;
    Terrain_dirty_regions                        m_dirty_walkability_regions;
    Terrain_dirty_regions                        m_dirty_color_regions;
    std::uint64_t                                m_change_serial{0};
    std::uint64_t                                m_height_serial{0};
    std::shared_ptr<Texture_map_job>             m_texture_map_job;
    std::filesystem::path                        m_stored_container;
    std::vector<glm::ivec2>                      m_unread_regions;
    std::vector<glm::ivec2>                      m_overlap_scratch;
};

// A new terrain item with its shared material as its child prim.
[[nodiscard]] auto make_terrain(std::string_view name, float sample_spacing, int region_size) -> std::shared_ptr<Terrain>;

// Seals a part once it is made: lock_edit and the transform channel locks.
void seal_terrain_part(erhe::Item_base& part);

// The terrain whose part `item` is, or nullptr: a part is any descendant of a terrain item.
[[nodiscard]] auto find_part_terrain(const erhe::Item_base& item) -> Terrain*;
// The terrain whose chunk mesh `mesh` is (a child of its chunk root), or nullptr; reads the mesh's parent and its parent.
[[nodiscard]] auto find_chunk_terrain(const erhe::scene::Mesh& mesh) -> Terrain*;
// The structure rule of a terrain (doc/editor/terrain.md "Structure"): a part is neither removed nor moved on its own,
// and nothing is added under a terrain or a part.
[[nodiscard]] auto terrain_part_refusal (const erhe::Item_base& item) -> std::optional<std::string>;
[[nodiscard]] auto terrain_child_refusal(const erhe::Hierarchy& parent) -> std::optional<std::string>;
[[nodiscard]] auto refuses_terrain_child(const erhe::Hierarchy& parent) -> bool;

// The terrain system of the scene holding `terrain`, or nullptr when it is in no scene.
[[nodiscard]] auto find_terrain_system(const Terrain& terrain) -> Terrain_system*;

} // namespace editor
