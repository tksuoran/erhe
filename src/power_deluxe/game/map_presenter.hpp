#pragma once

#include "game/unit_marks.hpp"
#include "coordinate.hpp"
#include "fuel_range.hpp"
#include "map_animation.hpp"
#include "map_sounds.hpp"
#include "types.hpp"
#include "unit_tile_layer.hpp"
#include "view_step.hpp"

#include <glm/glm.hpp>

#include <optional>
#include <span>
#include <vector>

namespace power_deluxe {

class Fuel_risk;
class Map_label;
class Map_marker;
class Map_sprite;
class Map_window;
class Map_view_source;
class Player_control;
class Tile_renderer;
class Tiles;
class Unit;

// What a city makes
class City_product
{
public:
    unit_id_t       city    {no_unit_id};
    Tile_coordinate location{0, 0};
    int             player  {0};
    unit_t          type    {0};
    int             percent {0}; // done; 100 while the product waits for room
};

// What the map shows of the units of a hex
class Hex_units
{
public:
    unit_tile_t  unit_tile{0}; // of a city, of the only unit or of a stack
    Unit_opacity opacity  {Unit_opacity::full};
    int          player   {0}; // whose they are
    bool         is_city  {false};
};

enum class Hex_info_layout : unsigned int {
    columns = 0, // the Hex Info window
    card         // one under another, without hints of the mouse and the keys
};

// Turns the view of the player into the tiles, the markers and the sprites of the map window, when they change
class Map_presenter
{
public:
    Map_presenter(Map_window& map_window, Player_control& control, Tile_renderer& tile_renderer, ISound_output& sound_output);

    // The control is nullptr when nobody commands. Followed by start() when the source has a view.
    void set_source      (Map_view_source& source, const Player_control* control);
    void set_settings    (const View_settings& settings);
    void start           (); // gives the map of a new view to the map window
    void update_view     ();
    void update_selection();

    void set_time        (double time_s); // once per frame, before the views of the frame
    void add_step        (const View_step& step, Step_kind kind);
    void update_sprites  (); // once per frame, after them

    // Seconds until the sprites change without a new view; empty when they do not. After update_sprites().
    [[nodiscard]] auto get_time_to_change() const -> std::optional<double>;

    [[nodiscard]] auto get_animation() -> Map_animation&;
    [[nodiscard]] auto get_sounds   () const -> const Map_sounds&;
    [[nodiscard]] auto get_unit_marks() const -> const Unit_marks&;
    [[nodiscard]] auto get_fuel_range() const -> const Fuel_range&; // of the selected unit of a player, while it is shown

    [[nodiscard]] auto get_products() const -> std::span<const City_product>; // those that the map shows

    void hover_imgui(std::optional<Tile_coordinate> position, Hex_info_layout layout) const; // the hex, its units, the odds and their notes

    [[nodiscard]] auto find_units(Tile_coordinate position) const -> std::optional<Hex_units>; // also one that slides there; empty without a unit in sight

    [[nodiscard]] auto get_distance(Tile_coordinate position) const -> std::optional<int>; // from the selected unit; empty for its own hex

private:
    enum class Unit_choice : unsigned int {
        all = 0,
        no_sprites // without the selected unit and those that slide
    };
    [[nodiscard]] auto find_units(Tile_coordinate position, Unit_choice choice) const -> std::optional<Hex_units>;
    void set_unit_tile(Tile_coordinate position); // into m_unit_tiles
    [[nodiscard]] auto is_standing  (const Unit& unit) const -> bool; // and its carrier does not slide

    void terrain_text      (Tile_coordinate position) const;
    void fuel_risk_text    (const Unit& unit, const Fuel_risk& risk) const;
    void units_text        (Tile_coordinate position) const; // each with its player
    void odds_text         () const; // the numbers of an attack or a shot at the pointed hex
    void odds_notes_text   (Hex_info_layout layout) const;
    void update_markers    ();
    void add_range_markers ();
    void add_demolition_markers(); // rule R25, while Shift aims a unit that demolishes
    void add_aim_markers   (); // the target of an order that waits for its second tap
    void add_fuel_markers  ();
    void add_move_markers  ();
    void update_fuel_range ();
    void update_unit_marks ();
    void update_products   (); // into m_products
    void update_city_names ();
    void add_product_image (const City_product& product, float opacity, std::vector<Map_sprite>& out_sprites) const;
    void point_to_selection(); // after m_unit_sprites
    void update_unit_tile  (Tile_coordinate position);
    void follow_selection  ();
    void add_unit_sprite   (int player, unit_t type, Unit_mode mode, Tile_coordinate position, glm::vec2 texel_offset, float opacity);

    Map_window&                    m_map_window;
    Map_view_source*               m_source;
    const Player_control*          m_control;
    Tile_renderer&                 m_tile_renderer;
    Map_animation                  m_animation;
    Map_sounds                     m_sounds;
    Unit_tile_layer                m_unit_tiles;
    View_settings                  m_settings;
    Unit_marks                     m_unit_marks;
    Fuel_range                     m_fuel_range;
    std::vector<Map_marker>        m_markers;
    std::vector<Tinted_hex>        m_tinted_hexes;
    std::vector<Map_sprite>        m_sprites;
    std::vector<City_product>      m_products;
    std::vector<Map_sprite>        m_mark_sprites; // scratch
    std::vector<Map_label>         m_labels;       // scratch
    std::vector<Unit_sprite>       m_unit_sprites;
    std::vector<Explosion_sprite>  m_explosion_sprites;
    unit_id_t                      m_selected_unit    {no_unit_id};  // a sprite too, so that its opacity can change
    Tile_coordinate                m_selected_position{0, 0};
    float                          m_shown_opacity    {1.0f};        // of the selected unit in m_sprites
    bool                           m_are_sprites_old  {false};
    bool                           m_is_fuel_range_old{false};
};

} // namespace power_deluxe
