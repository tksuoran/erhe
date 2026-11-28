#pragma once

#include "editor_item_bits.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_scene/node.hpp"
#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <glm/glm.hpp>

#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::primitive { class Material; }
namespace erhe::scene     { class Mesh; }

namespace editor {

class App_context;
class Terrain_system;

// One chunk: its mesh and the extremes of the heights its surface draws.
class Terrain_chunk
{
public:
    std::shared_ptr<erhe::scene::Mesh> mesh;
    glm::vec2                          height_range{0.0f, 0.0f};
};

// Chunk coordinate -> chunk, ordered as erhe::terrain orders regions.
using Terrain_chunk_map = std::map<glm::ivec2, Terrain_chunk, erhe::terrain::Region_coordinate_less>;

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

    [[nodiscard]] auto get_data       () -> erhe::terrain::Terrain_data&;
    [[nodiscard]] auto get_data       () const -> const erhe::terrain::Terrain_data&;
    [[nodiscard]] auto get_snow_height() const -> float;
    // Rebuilds every chunk, since the snow height colors them; the height must pass snow_height_refusal().
    void set_snow_height(App_context& context, float snow_height);
    // The lowest and highest height over the chunks, kept by update_chunks(); empty without chunks.
    [[nodiscard]] auto get_height_range() const -> std::optional<glm::vec2>;

    // Adds or removes a region of the data and updates the region layout; the caller then calls update_chunks().
    void add_region   (glm::ivec2 region, const erhe::terrain::Region_fill& fill);
    void insert_region(glm::ivec2 region, std::unique_ptr<erhe::terrain::Region> heights);
    [[nodiscard]] auto remove_region(glm::ivec2 region) -> std::unique_ptr<erhe::terrain::Region>;
    [[nodiscard]] auto get_region_layout() const -> const Terrain_region_layout&;
    [[nodiscard]] auto get_material   () const -> const std::shared_ptr<erhe::primitive::Material>&;
    [[nodiscard]] auto get_chunks     () const -> const Terrain_chunk_map&;
    // The child that holds the chunk meshes, so the terrain itself has no mesh child.
    [[nodiscard]] auto get_chunk_root () const -> const std::shared_ptr<erhe::scene::Node>&;

    // Rebuilds the chunks the changed sample rectangles dirty (D7), each once; called by the change site.
    // Returns the number of chunks built.
    auto update_chunks    (App_context& context, std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t;
    void update_all_chunks(App_context& context);

    // World (x, z) to the terrain's local (x, z).
    [[nodiscard]] auto get_local_position(glm::vec3 world_position) const -> glm::vec2;
    // World height and world normal at world (x, z); empty where no quad exists.
    [[nodiscard]] auto get_world_height  (glm::vec3 world_position) const -> std::optional<float>;
    [[nodiscard]] auto get_world_normal  (glm::vec3 world_position) const -> std::optional<glm::vec3>;

private:
    friend class Terrain_system;
    friend auto make_terrain(std::string_view name, float sample_spacing, int region_size) -> std::shared_ptr<Terrain>;

    void update_region_layout();

    std::unique_ptr<erhe::terrain::Terrain_data> m_data;
    float                                        m_snow_height{default_snow_height};
    std::optional<glm::vec2>                     m_height_range;
    Terrain_region_layout                        m_region_layout;
    std::shared_ptr<erhe::primitive::Material>   m_material;
    std::shared_ptr<erhe::scene::Node>           m_chunk_root;
    Terrain_chunk_map                            m_chunks;
};

// A new terrain item with its shared material as its child prim.
[[nodiscard]] auto make_terrain(std::string_view name, float sample_spacing, int region_size) -> std::shared_ptr<Terrain>;

// Seals a part once it is made: lock_edit and the transform channel locks.
void seal_terrain_part(erhe::Item_base& part);

// The terrain whose part `item` is, or nullptr: a part is any descendant of a terrain item.
[[nodiscard]] auto find_part_terrain(const erhe::Item_base& item) -> Terrain*;
// The structure rule of a terrain (doc/editor/terrain.md "Structure"): a part is neither removed nor moved on its own,
// and nothing is added under a terrain or a part.
[[nodiscard]] auto terrain_part_refusal (const erhe::Item_base& item) -> std::optional<std::string>;
[[nodiscard]] auto terrain_child_refusal(const erhe::Hierarchy& parent) -> std::optional<std::string>;
[[nodiscard]] auto refuses_terrain_child(const erhe::Hierarchy& parent) -> bool;

// The terrain system of the scene holding `terrain`, or nullptr when it is in no scene.
[[nodiscard]] auto find_terrain_system(const Terrain& terrain) -> Terrain_system*;

} // namespace editor
