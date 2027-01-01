#pragma once

#include "geometry_graph/nodes/shown_text_node.hpp"
#include "level/kit_random.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace editor {

class Kit_part_block;
class Kit_part_list;

enum class Block_input_type : unsigned int {
    frame = 0,
    part,
    profile,
    points,
    arc,
    region,
    regions,  // several links, united
    selections, // likewise
    number,   // from here on an input has a constant
    count,
    vector
};

// A row of the table of a block node: an input pin.
class Block_input
{
public:
    const char*      name;    // of the pin
    const char*      key;     // of the constant in the JSON; null without one
    Block_input_type type;
    const char*      tooltip;
    glm::vec3        value{0.0f}; // the default; x of a number or a count
    float            drag_speed{0.01f};   // of a number
    const char*      format    {nullptr}; // of a number; null: as ImGui shows it
};

// A named choice, which has no pin.
class Block_choice
{
public:
    const char*                  key;
    const char*                  label;
    const char*                  tooltip;
    std::span<const char* const> names;    // in the JSON and on the canvas, by the value of the enum
    int                          value{0}; // the default
};

// What the draws of a node are of: the inputs `seed` and `first draw` and the field `stream`.
enum class Block_draws : unsigned int {
    none = 0,
    of_a_seed
};

enum class Block_slot : unsigned int {
    none = 0, // the node takes parts, or makes none
    own
};

// A stream of the seed beside that of Block_draws, which starts at its first draw.
class Block_stream
{
public:
    const char* key;   // in the JSON
    const char* label;
    const char* tooltip;
};

// A text of the node, which has no pin.
class Block_text
{
public:
    const char* key;   // in the JSON
    const char* label;
    const char* tooltip;
    const char* value{""}; // the default
};

// A material slot beside that of the node, for a part of its faces: c_kit_part_own_slot is the node's own.
class Block_part_slot
{
public:
    const char* key;   // in the JSON
    const char* label;
    const char* tooltip;
};

class Block_output
{
public:
    const char* name;
    std::size_t key;  // of the pin
};
inline constexpr Block_output c_block_part_output[] = {{.name = "part", .key = Geometry_pin_key::part}};

class Block_table
{
public:
    std::span<const Block_input>  inputs;
    std::span<const Block_choice> choices{};
    Block_draws                   draws{Block_draws::none};
    Block_slot                    slot {Block_slot::own};
    std::span<const Block_stream> streams{};
    std::span<const Block_output> outputs{c_block_part_output}; // the part first, or without a part any
    std::span<const Block_text>   texts{};
    std::span<const Block_part_slot> part_slots{};
};

// What a node shows of the region it gives.
[[nodiscard]] auto describe_region(const erhe::geometry::Region_2d& region) -> std::string;
// Why the links of a region input give no region; empty for an input without links.
[[nodiscard]] auto check_region_input(const erhe::graph::Pin& pin, const Geometry_payload& payload) -> std::string;

// A node whose pins, rows and JSON fields are those of a table (doc/editor/geometry_nodes.md "Trees, leaves, rocks and wind").
// Its outputs are those of the table and, with draws, the number of the first draw after its own.
class Block_part_node : public Shown_text_node
{
public:
    Block_part_node(const char* label, const Block_table& table);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto makes_draws() const -> bool override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override; // of a node without a part, which tells of its own
    void take_evaluation_state(const Geometry_graph_node& from) override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

protected:
    // What the inputs make: a block in the frame of the first input, or parts, or a refusal.
    class Made
    {
    public:
        std::shared_ptr<const Kit_part_block> block;
        std::shared_ptr<const Kit_part_list>  parts;
        std::vector<Geometry_payload>         values; // of the outputs besides the part
        std::string                           refusal;
        std::vector<std::string>              warnings; // of a value that is there
        int                                   draw_count{0};
    };
    [[nodiscard]] virtual auto make() const -> Made = 0;

    // By the row of the table: the linked value, else the constant.
    [[nodiscard]] auto get_number(std::size_t row) const -> float;
    [[nodiscard]] auto get_count (std::size_t row) const -> int;
    [[nodiscard]] auto get_vector(std::size_t row) const -> glm::vec3;
    [[nodiscard]] auto get_text  (std::size_t row) const -> const std::string&; // of the texts
    [[nodiscard]] auto get_part_slot(std::size_t row) const -> int;             // of the part slots
    template <typename T>
    [[nodiscard]] auto get_choice(const std::size_t row) const -> T { return static_cast<T>(m_fields.choices[row]); }
    // At the first draw of the node.
    [[nodiscard]] auto get_random() const -> Kit_random;
    // At the start of a stream of the table.
    [[nodiscard]] auto get_random(std::size_t stream) const -> Kit_random;

private:
    class Fields
    {
    public:
        std::vector<glm::vec3>   values;  // the constants by the row of the input
        std::vector<int>         counts;  // those of the counts, as a float does not hold all of them
        std::vector<int>         choices;
        std::string              stream;  // empty: the stream of the seed alone
        std::vector<std::string> streams; // those of the table, likewise
        std::vector<std::string> texts;
        std::vector<int>         part_slots;
        int                      slot{0};
    };
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in, Fields& out_fields) const -> std::string;
    // Why the inputs have no value to use, else empty.
    [[nodiscard]] auto check_inputs() const -> std::string;
    void make_shown(Shown& out) const override;
    [[nodiscard]] auto has_part_output() const -> bool;
    [[nodiscard]] auto make_random(const std::string& stream) const -> Kit_random;

    const Block_table m_table;
    Fields            m_fields;
    std::string       m_problem; // of the last evaluation of a node without a part
    std::vector<std::string> m_warnings; // of the last evaluation
};

} // namespace editor
