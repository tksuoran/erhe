#pragma once

#include "oracle_explorer.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <imgui/imgui.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

class Game;
class Menu_window;
class Tile_renderer;
class Tiles;

// Shows what the battle oracle predicts for every unit type against every other one (doc/power_deluxe.md "Battle oracle window")
class Oracle_window : public erhe::imgui::Imgui_window
{
public:
    Oracle_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        const Game&                  game,
        Menu_window&                 menu_window,
        Tile_renderer&               tile_renderer,
        const Tiles&                 tiles // of the editors, shown while no game is open
    );

    // Implements Imgui_window
    void imgui () override;
    void hidden() override;
    auto flags () -> ImGuiWindowFlags override;

    void open();
    void open(const Duel& duel); // with this pair; the caller decides what to assume of a unit it does not know

    void on_game_changed(); // another game is open, or none

    [[nodiscard]] auto get_explorer() const -> const Oracle_explorer&;
    [[nodiscard]] auto get_tiles   () const -> const Tiles&; // that are shown

private:
    enum class Detail : unsigned int {
        none = 0,
        pair,
        type
    };

    enum class Side : unsigned int {
        attacker = 0,
        defender
    };

    // Whether a side can be on the open terrain of each type
    enum class Open_choice : unsigned int {
        none = 0,
        listed
    };

    // One place of the matrix, by row and column
    class Place
    {
    public:
        int row   {-1};
        int column{-1};
    };

    void update_definitions();

    // Above the matrix
    void header_imgui    ();
    void kind_imgui      ();
    void setup_imgui     ();
    void side_setup_imgui(Side side, Side_setup& setup, uint32_t& battle_types);
    void view_imgui      ();
    void legend_imgui    ();

    void matrix_imgui       (float width);
    void matrix_header_imgui(ImVec2 cell_size);
    void matrix_row_imgui   (int row, ImVec2 cell_size);
    void cell_imgui         (const Shown_cell& cell, Place place, ImVec2 cell_size);
    void cell_tooltip       (const Shown_cell& cell);

    void details_imgui    ();
    void pair_imgui       ();
    auto unit_imgui       (Side side, Battle_unit& unit, terrain_t& terrain) -> bool; // true: changed
    void attack_imgui     (const Pair_attack& attack);
    void hit_points_imgui (const Duel_side_state& side, unit_t type, Side side_of_unit);
    void rounds_imgui     (const Pair_attack& attack);
    auto is_ranged        () const -> bool;
    void strikes_imgui    ();
    void type_imgui       ();
    void opponents_imgui  (const char* title, const char* empty_text, std::span<const Opponent_result> opponents);

    auto terrain_combo(const char* name, std::optional<terrain_t>& terrain, float width, Open_choice open_choice) -> bool; // true: changed
    void terrain_row  (terrain_t terrain, std::optional<terrain_t>& selected, bool& is_changed);
    void unit_image   (unit_t type, Side side);
    auto get_name     (unit_t type) const -> const char*;
    void show_type    (unit_t type);
    void show_pair    (unit_t attacker, unit_t defender);

    Menu_window&    m_menu_window;
    Tile_renderer&  m_tile_renderer;
    const Game&     m_game;
    const Tiles&    m_program_tiles;
    std::shared_ptr<const Tiles>     m_game_tiles; // nullptr: those of the program are shown
    std::unique_ptr<Oracle_explorer> m_explorer;   // of the tiles that are shown
    bool            m_is_shown        {false};
    Detail          m_requested_detail{Detail::none}; // the tab to select in this frame
    Place           m_pointed;                        // in the last frame
    Place           m_next_pointed;
};

} // namespace power_deluxe
