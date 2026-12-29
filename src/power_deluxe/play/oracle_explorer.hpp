#pragma once

#include "battle_oracle.hpp"
#include "duel_details.hpp"
#include "exchange.hpp"
#include "matchup_matrix.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

class Tiles;

// What the matrix shows in one cell
class Shown_cell
{
public:
    unit_t    attacker      {0};
    unit_t    defender      {0};
    double    color_position{0.0}; // get_color_position()
    Cell_text text;
    bool      is_possible   {true};
};

// One attack of a pair; of ranged attacks all shots of a turn
class Pair_attack
{
public:
    Duel                     duel;
    Duel_prediction          prediction;
    Duel_issues              issues;
    std::vector<std::string> issue_texts;
};

// What the oracle window shows; each change computes what depends on it (doc/power_deluxe.md "Battle oracle window")
class Oracle_explorer
{
public:
    explicit Oracle_explorer(const Tiles& tiles);

    // Before anything else, and again when the types can have changed; computes only when they have
    void update_definitions();

    // False when the types have nothing to fight or nowhere to fight
    [[nodiscard]] auto is_ready() const -> bool;

    void set_setup  (const Matrix_setup& setup);   // the pair gets it too
    void set_kind   (Attack_kind kind);            // of the matrix and of the pair, that stays the same otherwise
    void set_filter (const Matrix_filter& filter);
    void set_order  (Matrix_order order);
    void set_measure(Matrix_measure measure);

    void exchange_sides    (); // of the matrix and of the pair
    void reset_to_new_units();

    void open_pair  (unit_t attacker, unit_t defender); // with the setup of the matrix
    void open_pair  (const Duel& duel); // the matrix gets its kind of attack
    void select_type(unit_t type);

    [[nodiscard]] auto get_setup          () const -> const Matrix_setup&;
    [[nodiscard]] auto get_filter         () const -> const Matrix_filter&;
    [[nodiscard]] auto get_order          () const -> Matrix_order;
    [[nodiscard]] auto get_measure        () const -> Matrix_measure;
    [[nodiscard]] auto get_matrix         () const -> const Matchup_matrix&;
    [[nodiscard]] auto get_shown_cells    () const -> std::span<const Shown_cell>; // row after row
    [[nodiscard]] auto get_terrains       () const -> std::span<const terrain_t>;  // to choose from
    [[nodiscard]] auto has_pair           () const -> bool;
    [[nodiscard]] auto get_attack         () const -> const Pair_attack&;          // the pair
    [[nodiscard]] auto get_counter_attack () const -> const Pair_attack&;          // the other way round
    [[nodiscard]] auto get_attacker_strike() const -> const Strike_explanation&;   // the same both ways round
    [[nodiscard]] auto get_defender_strike() const -> const Strike_explanation&;
    [[nodiscard]] auto get_selected_type  () const -> unit_t;                      // Unit_none: no type
    [[nodiscard]] auto get_type_report    () const -> const Type_report&;          // types up to the technology limit

private:
    [[nodiscard]] auto is_battle_type(unit_t type) const -> bool;
    void compute_matrix  ();
    void arrange_matrix  ();
    void predict         (const Duel& duel, Pair_attack& out_attack);
    void make_type_report();

    const Tiles&            m_tiles;
    Battle_oracle           m_oracle;
    Duel_checker            m_checker;
    bool                    m_has_definitions{false};
    uint64_t                m_definition_hash{0};
    bool                    m_is_ready       {false};

    Matrix_setup            m_setup;
    Matrix_filter           m_filter;
    Matrix_order            m_order  {Matrix_order::battle_type};
    Matrix_measure          m_measure{Matrix_measure::defender_destroyed};
    Matchup_matrix          m_matrix;
    std::vector<Shown_cell> m_shown_cells;
    std::vector<terrain_t>  m_terrains;

    bool                    m_has_pair{false};
    Pair_attack             m_attack;
    Pair_attack             m_counter_attack;
    Strike_explanation      m_attacker_strike;
    Strike_explanation      m_defender_strike;

    Exchange_table          m_exchanges;
    std::vector<unit_t>     m_opponents;
    unit_t                  m_selected_type{0};
    Type_report             m_type_report;
};

} // namespace power_deluxe
