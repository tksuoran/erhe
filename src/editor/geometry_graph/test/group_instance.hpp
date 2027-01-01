#pragma once

#include "geometry_graph/geometry_graph.hpp"

#include "erhe_geometry/region_2d.hpp"
#include "erhe_graph/link.hpp" // Geometry_graph owns links

#include <geogram/basic/numeric.h>
#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::geometry { class Geometry; }

namespace spdlog { class logger; }

namespace editor {

class App_context;
class Embedded_group;
class Geometry_graph_node;
class Group_node;

namespace test {

// Every member is null: no part of the editor exists.
[[nodiscard]] auto get_empty_context() -> App_context&;

// Writes the asset of a group: what a graph JSON saves.
class Group_builder
{
public:
    auto add_node  (std::string_view type, const nlohmann::json& parameters = nlohmann::json::object()) -> std::size_t; // the node index
    auto add_input (std::string_view name, float default_value) -> std::size_t;
    auto add_output(std::string_view name, std::string_view type, std::size_t source_node) -> std::size_t;
    auto add_math  (int operation, std::size_t a_node, std::size_t b_node) -> std::size_t;
    void add_link  (std::size_t source_node, std::size_t sink_node, std::size_t sink_slot, std::size_t source_slot = 0);
    // From the group_input of the name; nothing without one.
    void add_link_from_input(std::string_view name, std::size_t sink_node, std::size_t sink_slot);
    // From the input 'seed' to each input with a seed range.
    void add_seed_links();
    [[nodiscard]] auto make(std::string_view name, const std::vector<std::shared_ptr<const Embedded_group>>& nested = {}) const -> std::shared_ptr<const Embedded_group>;

private:
    nlohmann::json m_nodes = nlohmann::json::array(); // braces would nest it
    nlohmann::json m_links = nlohmann::json::array();
    int            m_pin_order{0};
};

using Values = std::map<std::string, float>; // by input name

// The parts of a mesh that must be equal for equal values.
class Mesh_content
{
public:
    [[nodiscard]] auto operator==(const Mesh_content& rhs) const -> bool = default;

    std::vector<float>         positions;
    std::vector<GEO::index_t>  facet_sizes;
    std::vector<GEO::index_t>  corner_vertices;
    std::vector<GEO::index_t>  edge_vertices;
    std::vector<float>         corner_texcoords;
};

[[nodiscard]] auto get_mesh_content(const erhe::geometry::Geometry& geometry) -> Mesh_content;
// The corner positions of each facet, sorted, and the facets sorted: in positions and facet_sizes alone.
[[nodiscard]] auto get_facet_set   (const erhe::geometry::Geometry& geometry) -> Mesh_content;

// Geogram's repair numbers the elements of one solid differently on each run.
enum class Mesh_comparison : unsigned int
{
    exact = 0,
    facets // the facets as an unordered set of corner positions
};

// What one evaluation gave, per output of the group.
class Result
{
public:
    [[nodiscard]] auto operator==(const Result& rhs) const -> bool = default;

    std::vector<float>        numbers;
    std::vector<Mesh_content> meshes;
    std::vector<erhe::geometry::Region_2d> regions;
};

// A group node that is in no graph and has no Graph Mesh.
class Group_instance
{
public:
    explicit Group_instance(const std::shared_ptr<const Embedded_group>& definition);

    void set_values(const Values& values);
    void evaluate  ();
    [[nodiscard]] auto get_result     (Mesh_comparison comparison = Mesh_comparison::exact) const -> Result;
    // By node index of the definition; each advances when its node runs.
    [[nodiscard]] auto get_revisions  () const -> std::vector<std::uint64_t>;
    [[nodiscard]] auto get_node       () const -> Group_node&;
    [[nodiscard]] auto get_inner_nodes() const -> const std::vector<std::shared_ptr<Geometry_graph_node>>&;

private:
    Geometry_graph              m_run; // the scope the node reads; holds no nodes
    std::shared_ptr<Group_node> m_node;
};

// Indices of the nodes that depend on the input of that name, that input's node included, sorted.
[[nodiscard]] auto find_dependents(const Embedded_group& definition, std::string_view input_name) -> std::vector<std::size_t>;

// 30 nodes with inputs a, b, c, d.
[[nodiscard]] auto make_math_definition() -> std::shared_ptr<const Embedded_group>;
// 30 nodes with inputs width, height, depth, post: value, math, source and join nodes.
[[nodiscard]] auto make_geometry_definition() -> std::shared_ptr<const Embedded_group>;
// One node of each geometry operation without booleans, and a nested group; inputs size, offset.
[[nodiscard]] auto make_operator_definition() -> std::shared_ptr<const Embedded_group>;
// The bool, compare, switch, random, frame and repeat nodes and the transform's matrix; inputs size, offset.
[[nodiscard]] auto make_general_definition() -> std::shared_ptr<const Embedded_group>;
// The part nodes: 31 nodes, two posts and repeated rungs that lean, and a plate, on one mesh; inputs width, height, depth, lean.
[[nodiscard]] auto make_part_definition() -> std::shared_ptr<const Embedded_group>;
// Every region node but region_from_curve, with outputs of regions, and a mesh of solids made of them; inputs size, offset.
[[nodiscard]] auto make_region_definition() -> std::shared_ptr<const Embedded_group>;
// The boolean operations and repair, which run geogram algorithms; inputs size, offset and size.
[[nodiscard]] auto make_boolean_definition() -> std::shared_ptr<const Embedded_group>;
[[nodiscard]] auto make_repair_definition () -> std::shared_ptr<const Embedded_group>;

[[nodiscard]] auto get_log() -> spdlog::logger&; // measured times

} // namespace test

} // namespace editor
