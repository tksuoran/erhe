#pragma once

#include "erhe_primitive/enums.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <memory>
#include <variant>
#include <vector>

namespace erhe::geometry {
    class Geometry;
    class Region_2d;
    class Selection_rule;
    enum class Region_status : unsigned int;
}
namespace erhe::primitive { class Material; }
namespace erhe::sdf       { class Sdf_function; }
namespace erhe::voxel     { class Grid; }

namespace editor {

class Kit_leaf_arc;
class Kit_part_list;
class Kit_profile;

// Pin keys used by the geometry graph, one per payload type. Geometry_graph
// refuses a link whose types are_geometry_pin_keys_compatible() does not take.
class Geometry_pin_key
{
public:
    static constexpr std::size_t geometry    = 1;
    static constexpr std::size_t float_value = 2;
    static constexpr std::size_t int_value   = 3;
    static constexpr std::size_t bool_value  = 4;
    static constexpr std::size_t vec3_value  = 5;
    static constexpr std::size_t vec4_value  = 6;
    static constexpr std::size_t mat4_value  = 7;
    static constexpr std::size_t material    = 8;
    static constexpr std::size_t points      = 9;
    static constexpr std::size_t instances   = 10;
    static constexpr std::size_t sdf         = 11;
    static constexpr std::size_t sdf_function = 12;
    static constexpr std::size_t part         = 13;
    static constexpr std::size_t profile      = 14;
    static constexpr std::size_t leaf_arc     = 15;
    // The members of a kit shape: the link alone counts, no value flows.
    static constexpr std::size_t kit_connector    = 16;
    static constexpr std::size_t kit_handle       = 17;
    static constexpr std::size_t kit_supply       = 18;
    static constexpr std::size_t kit_property     = 19;
    static constexpr std::size_t kit_detail_count = 20;
    // Of a group_input with a seed rule: an int, on a kind of its own so that a canvas can hide the seed links alone.
    static constexpr std::size_t kit_seed         = 21;
    static constexpr std::size_t kit_check        = 22; // members of a kit shape, as 16 to 20
    static constexpr std::size_t kit_light_frame  = 23;
    static constexpr std::size_t region           = 24; // a value again, as 1 to 15
    static constexpr std::size_t selection        = 25; // likewise
};

// Points on "points" pins, scattered on a surface or by formulas; normals are parallel to them, or empty.
class Point_cloud
{
public:
    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
};

// Instanced geometry flowing through "instances" pins: source geometries
// with per-instance world transforms (Instance_on_points_node output).
// The referenced geometries are shared with upstream nodes and must not
// be mutated; Realize_instances_node flattens instances into real
// geometry.
class Geometry_instances
{
public:
    class Entry
    {
    public:
        std::shared_ptr<erhe::geometry::Geometry> geometry;
        std::vector<glm::mat4>                    transforms;
        erhe::primitive::Normal_style             normal_style{erhe::primitive::Normal_style::point_normals};
    };

    [[nodiscard]] auto instance_count() const -> std::size_t;

    std::vector<Entry> entries;
};

// Value carried through geometry graph pins.
class Geometry_payload
{
public:
    using Variant = std::variant<
        std::monostate,
        std::shared_ptr<erhe::geometry::Geometry>,
        float,
        int,
        bool,
        glm::vec3,
        glm::vec4,
        glm::mat4,
        std::shared_ptr<erhe::primitive::Material>,
        std::shared_ptr<Point_cloud>,
        std::shared_ptr<Geometry_instances>,
        std::shared_ptr<erhe::voxel::Grid>,
        std::shared_ptr<const erhe::sdf::Sdf_function>,
        std::shared_ptr<const Kit_part_list>,
        std::shared_ptr<const Kit_profile>,
        std::shared_ptr<const Kit_leaf_arc>,
        std::shared_ptr<const erhe::geometry::Region_2d>,
        std::shared_ptr<const erhe::geometry::Selection_rule>
    >;

    [[nodiscard]] auto has_value    () const -> bool;
    // Holds a mesh, points, instances, a grid or a region: what a graph no window shows releases.
    [[nodiscard]] auto is_intermediate() const -> bool;
    [[nodiscard]] auto get_geometry () const -> std::shared_ptr<erhe::geometry::Geometry>;
    [[nodiscard]] auto get_float    (float fallback = 0.0f) const -> float;
    [[nodiscard]] auto get_int      (int fallback = 0) const -> int;
    [[nodiscard]] auto get_bool     (bool fallback = false) const -> bool;
    [[nodiscard]] auto get_vec3     (const glm::vec3& fallback = glm::vec3{0.0f}) const -> glm::vec3;
    [[nodiscard]] auto get_vec4     (const glm::vec4& fallback = glm::vec4{0.0f}) const -> glm::vec4;
    [[nodiscard]] auto get_mat4     (const glm::mat4& fallback = glm::mat4{1.0f}) const -> glm::mat4;
    [[nodiscard]] auto get_material () const -> std::shared_ptr<erhe::primitive::Material>;
    [[nodiscard]] auto get_points   () const -> std::shared_ptr<Point_cloud>;
    [[nodiscard]] auto get_instances() const -> std::shared_ptr<Geometry_instances>;
    [[nodiscard]] auto get_sdf      () const -> std::shared_ptr<erhe::voxel::Grid>;
    [[nodiscard]] auto get_sdf_function() const -> std::shared_ptr<const erhe::sdf::Sdf_function>;
    [[nodiscard]] auto get_part     () const -> std::shared_ptr<const Kit_part_list>;
    [[nodiscard]] auto get_profile  () const -> std::shared_ptr<const Kit_profile>;
    [[nodiscard]] auto get_leaf_arc () const -> std::shared_ptr<const Kit_leaf_arc>;
    [[nodiscard]] auto get_region   () const -> std::shared_ptr<const erhe::geometry::Region_2d>; // null too for a failed union
    [[nodiscard]] auto get_selection() const -> std::shared_ptr<const erhe::geometry::Selection_rule>;

    // Accumulation used when multiple links feed one input pin:
    // - empty += x adopts x
    // - numeric and vector types add
    // - geometries merge into a newly allocated combined geometry
    // - point clouds and instances concatenate into newly allocated sets
    // - SDF grids union into a newly allocated grid (matching voxel sizes only)
    // - SDF functions union into a new tree node referencing both trees
    // - part lists join in link order, sharing both lists
    // - regions union into a new region; a failed union leaves no region and its region_status, which later links keep
    // - selections give a rule that takes what either of them takes
    // - materials, profiles and leaf arcs keep the first connected value
    auto operator+=(const Geometry_payload& rhs) -> Geometry_payload&;

    // Meshes, points, instances, grids, functions, part lists, profiles, leaf arcs, regions, selections and materials are equal when they are the same object.
    [[nodiscard]] auto operator==(const Geometry_payload& rhs) const -> bool = default;

    Variant value{};
    // Of a geometry: corner_normals only where its corner normals fit its surface, as those of the level kit's parts do. A
    // node that makes another surface leaves it at point_normals: the operators interpolate or copy the corner normals.
    erhe::primitive::Normal_style normal_style{erhe::primitive::Normal_style::point_normals};
    // Of a region: why operator+=() could not unite the links. The node that reads the pin refuses its input with it.
    erhe::geometry::Region_status region_status{};
};

// Whether an output of the one type feeds an input of the other: the same type, int to float, and bool to int.
[[nodiscard]] auto are_geometry_pin_keys_compatible(std::size_t source_key, std::size_t sink_key) -> bool;

// What an input pin of the type reads from a linked output of a compatible type (Geometry_graph_node::accumulate_input_from_links()).
[[nodiscard]] auto convert_geometry_payload(const Geometry_payload& payload, std::size_t sink_key) -> Geometry_payload;

}
