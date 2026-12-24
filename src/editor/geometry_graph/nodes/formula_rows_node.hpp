#pragma once

#include "geometry_graph/nodes/formula_inputs.hpp"
#include "geometry_graph/nodes/shown_text_node.hpp"

#include "erhe_property/formula.hpp"

#include <glm/glm.hpp>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class Kit_field_reader;
class Kit_profile;

enum class Formula_rows_slot : unsigned int {
    none = 0,
    after, // a row may state a slot after the coordinates
    before // "slot formula:" before them, behind a condition
};

// A word that may stand before the formulas of a row, and the fewest formulas of a row with it.
class Formula_row_word
{
public:
    std::string_view name;
    std::size_t      least_count;
};

// What the rows of a node of formula rows give, and its pins before the named inputs.
class Formula_rows_form
{
public:
    const char*                title;
    std::string_view           list;             // "a profile"
    std::string_view           item{"points"};   // what a row that is no named one gives
    std::string_view           row_form;         // of such a row: "'x; y' or 'x; y; slot'"
    std::array<const char*, 2> new_rows;         // of a new node
    std::size_t                coordinate_count; // 2 or 3; else the fewest formulas of a row
    std::size_t                most_formulas{0}; // of a row whose length is free; 0: the coordinates, and the slot
    Formula_rows_slot          slot;
    std::size_t                max_points;       // of a run, and of its counts
    std::span<const Formula_row_word> words{};
    std::span<const Named_pin> own_inputs;
    std::span<const Named_pin> indices;          // the variables of Formula_rows_node::Index, in that order
    Named_pin                  output;
};

// Rows of formulas over named inputs that run for i from 0 to the count n and make a list of points, with rows of named
// values between them (doc/editor/geometry_nodes.md "Formula profile", "Formula points").
class Formula_rows_node : public Shown_text_node
{
public:
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    [[nodiscard]] auto makes_draws() const -> bool override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
    [[nodiscard]] auto takes_results_of(const Geometry_graph_node& shadow_node) const -> bool override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

    [[nodiscard]] auto get_input_value(std::size_t slot) const -> nlohmann::json; // of an input without a link; null: none

protected:
    // The first of m_values. A form may end after n.
    enum Index : std::size_t {
        c_i = 0,
        c_n,
        c_j,
        c_m,
        c_p // three
    };

    explicit Formula_rows_node(const Formula_rows_form& form);

    // What a row that is no named one gives at an index.
    class Row_result
    {
    public:
        std::size_t             row  {0};
        std::size_t             word {0}; // 1 for the first of the form; 0: none
        std::size_t             i    {0};
        std::size_t             j    {0};
        std::optional<double>   slot;       // where the form has it before the formulas
        std::span<const double> values;
    };

    // Runs the rows count times and around times for each index; p is the point i of over, which may be null. Nothing runs
    // where the last run had the same values. Returns why there is no result, else empty.
    [[nodiscard]] auto run_rows(int count, int around, const std::shared_ptr<const Kit_profile>& over) -> std::string;
    // Before the rows run, at most total results.
    virtual void begin_rows(std::size_t total);
    // Returns the problem, else empty. These two make m_points and m_slots.
    [[nodiscard]] virtual auto take_row(const Row_result& result) -> std::string;
    // The slot of a part nearest the value, or its own one (-1); else the problem.
    [[nodiscard]] static auto read_slot(std::size_t row, double value, int& out_slot) -> std::string;
    // The fields a node has beside the lists and counts: read into copies, or taken.
    virtual void check_own_fields(Kit_field_reader& reader) const;
    virtual void take_own_fields (Kit_field_reader& reader);
    [[nodiscard]] virtual auto get_own_field(std::size_t slot) const -> nlohmann::json; // of an input before the named ones; null: none
    void count_imgui (std::size_t slot, const char* label, int& constant, int used, const char* tooltip);
    void lists_imgui ();
    void result_imgui();

    std::vector<glm::vec3> m_points; // of the last run; the coordinates of the form
    std::vector<int>       m_slots;  // empty when no row states one
    int                    m_count  {1};
    int                    m_around {1};
    std::string            m_problem; // of the last evaluation

private:
    // The coordinates of a point, or "name = formula".
    class Row
    {
    public:
        // Whether it reads one of the count values from first on.
        [[nodiscard]] auto uses(std::size_t first, std::size_t count) const -> bool;

        std::string                                             text;
        std::string                                             name;             // empty: a point
        std::size_t                                             key{0};           // of a named row
        std::size_t                                             first_value{0};   // of a named row, in m_values
        std::vector<std::unique_ptr<erhe::property::Formula>>   formulas;
        std::size_t                                             word{0};          // of the form, from 1; 0: none
        std::unique_ptr<erhe::property::Formula>                slot;             // before the formulas; null: the part's
        std::unique_ptr<erhe::property::Formula>                condition;        // null: always
        bool                                                    is_around{false}; // a named row whose value depends on j
        std::vector<std::size_t>                                around_rows;      // of a point: those of them that it needs
        std::string                                             edit;             // the text field
        std::string                                             refusal;          // of a text that was not taken; the row goes on with text
    };
    // The formulas of a row, as parts of its text.
    class Row_parts
    {
    public:
        std::string_view              condition; // empty: none
        std::string_view              slot;      // likewise
        std::vector<std::string_view> formulas;
    };
    class State
    {
    public:
        std::vector<Formula_input> inputs;
        std::vector<Row>           rows;
        int                        count      {1};
        int                        around     {1};
        std::size_t                value_count{0};
    };

    // Return the refusal, else empty.
    [[nodiscard]] auto parse_row       (const std::string& text, Row& out_row, Row_parts& out_parts) const -> std::string;
    [[nodiscard]] auto compile         (const std::vector<std::string>& texts, State& io_state) const -> std::string;
    [[nodiscard]] auto find_around_rows(std::vector<Row>& io_rows) const -> std::string;
    [[nodiscard]] auto make_state      (const nlohmann::json& in, State& out) const -> std::string;
    // Takes the state or, with the refusal, nothing.
    [[nodiscard]] auto adopt           (State&& state) -> std::string;
    void make_pins();
    [[nodiscard]] auto has_around() const -> bool; // the form has j, m and p
    [[nodiscard]] auto get_texts () const -> std::vector<std::string>;
    // Of a widget: the lists with one change made.
    [[nodiscard]] auto edit_lists       (const std::vector<Formula_input>& inputs, const std::vector<std::string>& texts) -> std::string;
    [[nodiscard]] auto change_input_text(std::size_t index, const std::string& text) -> std::string;
    void change_input(const List_change& change);
    void rows_imgui  ();
    // Return the problem, else empty.
    [[nodiscard]] auto set_values   (int count, int around, const Kit_profile* over) -> std::string;
    [[nodiscard]] auto run_named_row(Row& row) -> std::string;
    [[nodiscard]] auto run_row      (std::size_t row_index, std::size_t i, std::size_t j) -> std::string;

    const Formula_rows_form&   m_form;
    std::vector<Formula_input> m_inputs;
    std::vector<Row>           m_rows;
    std::size_t                m_value_count{0};
    std::vector<double>        m_values;       // of the indices, the inputs and the named rows, while they run
    std::vector<double>        m_row_values;   // of the formulas of one row
    std::vector<double>        m_run_values;   // m_values before the last run, where that gave its results
    std::shared_ptr<const Kit_profile> m_run_over; // of that run
    bool                       m_is_run{false};
    std::string                m_list_refusal; // of a move, an add or a removal
};

}
