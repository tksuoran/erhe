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
    none = 0, // the node takes parts
    own
};

class Block_table
{
public:
    std::span<const Block_input>  inputs;
    std::span<const Block_choice> choices{};
    Block_draws                   draws{Block_draws::none};
    Block_slot                    slot {Block_slot::own};
};

// A part node whose pins, rows and JSON fields are those of a table (doc/editor/geometry_nodes.md "Trees, leaves, rocks and wind").
// Its outputs are the part and, with draws, the number of the first draw after its own.
class Block_part_node : public Shown_text_node
{
public:
    Block_part_node(const char* label, const Block_table& table);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto makes_draws() const -> bool override;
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
        std::string                           refusal;
        int                                   draw_count{0};
    };
    [[nodiscard]] virtual auto make() const -> Made = 0;

    // By the row of the table: the linked value, else the constant.
    [[nodiscard]] auto get_number(std::size_t row) const -> float;
    [[nodiscard]] auto get_count (std::size_t row) const -> int;
    [[nodiscard]] auto get_vector(std::size_t row) const -> glm::vec3;
    template <typename T>
    [[nodiscard]] auto get_choice(const std::size_t row) const -> T { return static_cast<T>(m_fields.choices[row]); }
    // At the first draw of the node.
    [[nodiscard]] auto get_random() const -> Kit_random;

private:
    class Fields
    {
    public:
        std::vector<glm::vec3> values;  // the constants by the row of the input
        std::vector<int>       counts;  // those of the counts, as a float does not hold all of them
        std::vector<int>       choices;
        std::string            stream;  // empty: the stream of the seed alone
        int                    slot{0};
    };
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in, Fields& out_fields) const -> std::string;
    // Why the inputs have no value to use, else empty.
    [[nodiscard]] auto check_inputs() const -> std::string;
    void make_shown(Shown& out) const override;

    const Block_table m_table;
    Fields            m_fields;
};

} // namespace editor
