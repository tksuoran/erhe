#pragma once

#include "level/kit_graph_shape.hpp"
#include "level/kit_shape.hpp"

#include <glm/glm.hpp>

#include <functional>
#include <map>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class Kit_definition
{
public:
    std::string  name;
    std::string  display_name;
    unsigned int triangle_ceiling{0}; // per shape at default parameters (R2.6)
};

// A flat-color material of the kits' palette (R2.9, D3.4).
class Kit_palette_material
{
public:
    std::string name;
    glm::vec3   base_color{1.0f};
    float       roughness {0.8f};
    float       metallic  {0.0f};
    glm::vec3   emissive  {0.0f}; // linear, added to the shaded color; non-zero for a glowing material (P3)
    // A leaf (doc/erhe/leaf_material.md) when above 0: the diffuse transmission, its color and the
    // thickness of the shapes' closed leaves.
    float       transmission      {0.0f};
    glm::vec3   transmission_color{1.0f};
    float       thickness         {0.0f};
};

// The palette materials of one slot name: its default and its alternatives, by palette material name.
class Kit_slot_palette
{
public:
    std::string              slot;
    std::string              default_material;
    std::vector<std::string> alternatives;
};

// A shape whose file gives no definition. Pieces of it keep their record and their mesh.
class Kit_failed_shape
{
public:
    std::string id;
    std::string file;
    std::string failure;
};

class Kit_shape_dereference
{
public:
    [[nodiscard]] auto operator()(const Kit_shape_definition* const shape) const -> const Kit_shape_definition& { return *shape; }
};
using Kit_shape_range = std::ranges::transform_view<std::span<const Kit_shape_definition* const>, Kit_shape_dereference>;

// The kits and their shapes: the C++ ones, built once (D1.5), and the graph shapes added later. A definition keeps its
// address until the library ends, also when another takes its place: values, brushes and undo entries point at it.
class Kit_shape_library
{
public:
    Kit_shape_library();
    Kit_shape_library(const Kit_shape_library&) = delete;
    auto operator=(const Kit_shape_library&) -> Kit_shape_library& = delete;

    // The kits of the C++ shapes, then by name those the graph shapes of the table state beyond them.
    [[nodiscard]] auto get_kits  () const -> const std::vector<Kit_definition>&;
    // Good until a shape is added.
    [[nodiscard]] auto get_shapes() const -> Kit_shape_range;
    // The shape of the id; null for an unknown id and for a failed shape.
    [[nodiscard]] auto find      (std::string_view id) const -> const Kit_shape_definition*;
    [[nodiscard]] auto find_kit  (std::string_view name) const -> const Kit_definition*;
    // The shapes that state a foliage radius, in library order.
    [[nodiscard]] auto get_foliage_shapes() const -> const std::vector<const Kit_shape_definition*>&;
    // The most triangles the shape may have at the values: its kit's ceiling times the shape's scale (a long run of repeats).
    [[nodiscard]] auto get_triangle_ceiling(const Kit_parameter_values& values) const -> unsigned int;
    [[nodiscard]] auto get_palette          () const -> const std::vector<Kit_palette_material>&;
    [[nodiscard]] auto find_palette_material(std::string_view name) const -> const Kit_palette_material*;
    [[nodiscard]] auto get_slot_palettes    () const -> const std::vector<Kit_slot_palette>&;
    [[nodiscard]] auto find_slot_palette    (std::string_view slot) const -> const Kit_slot_palette*;
    // The default palette material of the slot name; null for a slot without a palette.
    [[nodiscard]] auto find_slot_default    (std::string_view slot) const -> const Kit_palette_material*;

    // Main thread. A graph shape: it takes the place in the table of the shape or failed shape that has its id, else a new
    // one at the end.
    void               add_graph_shape      (Kit_graph_shape&& shape);
    // The same in two steps: a definition that is kept, and the place in the table, which one that had it before may take
    // again.
    [[nodiscard]] auto store_graph_shape    (Kit_graph_shape&& shape) -> const Kit_shape_definition*;
    void               put_graph_shape      (const Kit_shape_definition& shape, const std::shared_ptr<Kit_shape_instances_holder>& instances);
    // What the callbacks of the graph shape in the table run on; null for another id.
    [[nodiscard]] auto find_instances       (std::string_view id) const -> std::shared_ptr<Kit_shape_instances_holder>;
    // Main thread. No shape and no failed shape has the id then.
    void               remove_shape         (std::string_view id);
    // Main thread. A file whose id is not one of its directory: what has the id stays as it is.
    void               add_refused_file     (Kit_failed_shape&& refused);
    [[nodiscard]] auto get_refused_files    () const -> const std::vector<Kit_failed_shape>&;
    // Main thread. No shape has the id then: a C++ shape does not stand in for its file.
    // The count of the shape's default mesh; its definition stays the one the pieces' values point at.
    void               set_triangle_budget  (const Kit_shape_definition& shape, unsigned int triangle_budget);
    void               add_failed_shape     (Kit_failed_shape&& failed);
    [[nodiscard]] auto get_failed_shapes    () const -> const std::vector<Kit_failed_shape>&;
    [[nodiscard]] auto find_failed_shape    (std::string_view id) const -> const Kit_failed_shape*;
    // The C++ shape a file has taken the id of, for their comparison; null: there is none.
    [[nodiscard]] auto get_reference_shape  (std::string_view id) const -> const Kit_shape_definition*;
    // Why find() is null for the id.
    [[nodiscard]] auto explain_missing_shape(std::string_view id) const -> std::string;

private:
    void on_table_changed();
    void collect_foliage_shapes();
    void collect_kits();

    std::vector<Kit_definition>       m_kits;
    std::size_t                       m_code_kit_count{0}; // the first ones of m_kits
    std::vector<std::unique_ptr<Kit_shape_definition>> m_definitions; // each one ever added
    std::vector<const Kit_shape_definition*> m_shapes; // the table
    std::map<std::string, std::shared_ptr<Kit_shape_instances_holder>, std::less<>> m_instances; // by id
    std::vector<Kit_failed_shape>     m_failed_shapes;
    std::vector<Kit_failed_shape>     m_refused_files;
    std::vector<const Kit_shape_definition*> m_foliage_shapes;
    std::vector<Kit_palette_material> m_palette;
    std::vector<Kit_slot_palette>     m_slot_palettes;
};

// The values of a parameter text of the shape. Returns the reason it does not read, empty on success.
[[nodiscard]] auto read_kit_parameters_text(const Kit_shape_definition& shape, std::string_view parameters, Kit_parameter_values& out_values) -> std::string;

// The values of a saved piece record: its shape id and its parameter text. Returns the reason the
// record does not read (an unknown shape, a text parse_canonical_text() refuses, a value out of range), empty on success.
[[nodiscard]] auto read_kit_piece_record(
    const Kit_shape_library& library,
    std::string_view         shape_id,
    std::string_view         parameters,
    Kit_parameter_values&    out_values
) -> std::string;

} // namespace editor
