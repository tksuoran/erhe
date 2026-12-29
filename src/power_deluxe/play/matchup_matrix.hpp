#pragma once

#include "battle_oracle.hpp"
#include "battle_terrain.hpp"
#include "combat.hpp"
#include "duel_details.hpp"
#include "exchange.hpp"
#include "game_state.hpp"
#include "types.hpp"
#include "unit_type.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace power_deluxe {

class Tiles;

// How all units of one side are
class Side_setup
{
public:
    std::optional<terrain_t> terrain;                        // nothing: each type on open terrain that it can enter
    int                      experience        {initial_experience};
    int                      hit_points_percent{100};

    auto operator==(const Side_setup& other) const -> bool = default;
};

class Matrix_setup
{
public:
    Side_setup  attacker;
    Side_setup  defender;
    Attack_kind kind{Attack_kind::close}; // ranged: all shots of one turn

    auto operator==(const Matrix_setup& other) const -> bool = default;
};

enum class Matrix_measure : unsigned int {
    defender_destroyed = 0, // chance
    attacker_destroyed,
    production_won,         // production time destroyed less lost
    production_return       // the same for each production time that the attacker costs
};
constexpr std::size_t matrix_measure_count = 4;

enum class Matrix_order : unsigned int {
    battle_type = 0,
    technology,
    production_time,
    result // the best attackers and the weakest defenders first
};
constexpr std::size_t matrix_order_count = 4;

[[nodiscard]] auto c_str(Matrix_measure measure) -> const char*;
[[nodiscard]] auto c_str(Matrix_order order) -> const char*;

class Matrix_filter
{
public:
    static constexpr uint32_t unit_bits =
        (1u << Battle_type::bit_air) | (1u << Battle_type::bit_ground) | (1u << Battle_type::bit_sea) | (1u << Battle_type::bit_underwater);

    uint32_t attacker_battle_types{unit_bits}; // a bit for each Battle_type
    uint32_t defender_battle_types{unit_bits}; // cities too
    int      technology_limit     {std::numeric_limits<int>::max()};

    auto operator==(const Matrix_filter& other) const -> bool = default;
};

class Matrix_cell
{
public:
    unit_t          attacker           {0};
    unit_t          defender           {0};
    double          attacker_destroyed {0.0}; // probability
    double          defender_destroyed {0.0};
    double          attacker_hit_points{0.0}; // what is left, 0 when destroyed
    double          defender_hit_points{0.0};
    Production_loss attacker_loss;
    Production_loss defender_loss;
    double          attacker_cost      {0.0}; // production time
    Duel_issues     issues;
};

[[nodiscard]] auto get_value(const Matrix_cell& cell, Matrix_measure measure) -> double;

// Otherwise it is production time
[[nodiscard]] auto is_chance(Matrix_measure measure) -> bool;

// Whether a higher value is better for the attacker
[[nodiscard]] auto is_good_for_attacker(Matrix_measure measure) -> bool;

// -1 is worst and 1 is best for the attacker, 0 is nothing; scale_end is the value with the full color
[[nodiscard]] auto get_color_position(Matrix_measure measure, double value, double scale_end) -> double;

// A value of the matrix for one cell, empty for nothing
class Cell_text
{
public:
    [[nodiscard]] auto get() const -> std::string_view;

    std::array<char, 8> characters{};
};
[[nodiscard]] auto make_cell_text(Matrix_measure measure, double value) -> Cell_text;

// Every unit type attacks every unit type and city
class Matchup_matrix
{
public:
    explicit Matchup_matrix(const Tiles& tiles);

    // After the definitions changed. False: there is no open land, defensive land, city or open water to fight on.
    [[nodiscard]] auto read_types() -> bool;

    void compute(const Matrix_setup& setup);
    // Of ranged attacks only the attackers that have one are shown
    void arrange(const Matrix_filter& filter, Matrix_order order, Matrix_measure measure);

    [[nodiscard]] auto make_duel         (const Matrix_setup& setup, unit_t attacker, unit_t defender) const -> Duel;
    [[nodiscard]] auto get_types         () const -> const Battle_types&;
    [[nodiscard]] auto get_rows          () const -> std::span<const unit_t>; // attackers
    [[nodiscard]] auto get_columns       () const -> std::span<const unit_t>; // defenders
    [[nodiscard]] auto contains          (unit_t attacker, unit_t defender) const -> bool;
    [[nodiscard]] auto get_cell          (unit_t attacker, unit_t defender) const -> const Matrix_cell&;
    [[nodiscard]] auto get_last_technology() const -> int;
    [[nodiscard]] auto get_scale_end     (Matrix_measure measure) const -> double; // for get_color_position()
    [[nodiscard]] auto get_row_average   (std::size_t row) const -> double; // of the measure, over the columns
    [[nodiscard]] auto get_column_average(std::size_t column) const -> double;

    // Close attacks of new units on open terrain, whatever the setup is
    void fill_exchanges(Exchange_table& out_table);

private:
    [[nodiscard]] auto get_terrain    (const Side_setup& side, unit_t type) const -> terrain_t;
    [[nodiscard]] auto make_unit      (const Side_setup& side, unit_t type) const -> Battle_unit;
    [[nodiscard]] auto get_average    (std::span<const unit_t> attackers, std::span<const unit_t> defenders, Matrix_measure measure) const -> double;
    void               sort           (std::vector<unit_t>& types, std::vector<double>& averages, Matrix_order order);

    const Tiles&             m_tiles;
    Battle_oracle            m_oracle;
    Duel_checker             m_checker;
    Duel_prediction          m_prediction;
    Battle_terrains          m_terrains{};
    Battle_types             m_types;
    double                   m_average_production_time{0.0};
    std::vector<int>         m_row_indices;    // of the cells, for each unit type; -1 when it has none
    std::vector<int>         m_column_indices;
    std::vector<Matrix_cell> m_cells;
    Attack_kind              m_kind{Attack_kind::close}; // of the cells
    std::vector<unit_t>      m_rows;
    std::vector<unit_t>      m_columns;
    std::vector<double>      m_row_averages;
    std::vector<double>      m_column_averages;

    class Sort_entry
    {
    public:
        std::array<double, 3> key{};
        unit_t                type{0};
        double                average{0.0};
    };
    std::vector<Sort_entry>  m_sort_entries;
};

// Terrains that make no difference in a battle and have the same name are listed once
[[nodiscard]] auto list_battle_terrains(const Tiles& tiles) -> std::vector<terrain_t>;

} // namespace power_deluxe
