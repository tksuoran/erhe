#pragma once

#include "coordinate.hpp"
#include "types.hpp"
#include "view_settings_store.hpp"
#include "view_step.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace power_deluxe {

class Tiles;

enum class Moment_kind : unsigned int {
    move_begin = 0,
    move_end,
    explosion
};

// Something that begins or ends in the picture, for the sounds; an explosion also when the animation is off
class Animation_moment
{
public:
    Moment_kind     kind    {Moment_kind::explosion};
    unit_id_t       unit    {no_unit_id};
    int             player  {no_player};
    unit_t          type    {0};
    Tile_coordinate position{0, 0}; // of a move its end, for both of its moments
};

class Unit_sprite
{
public:
    unit_id_t       unit        {no_unit_id};
    int             player      {no_player};
    unit_t          type        {0};
    Tile_coordinate position    {0, 0};
    glm::vec2       texel_offset{0.0f, 0.0f}; // from the place of the unit at the position
    Unit_mode       mode        {Unit_mode::normal};
};

class Explosion_sprite
{
public:
    auto operator==(const Explosion_sprite& other) const -> bool = default;

    Tile_coordinate position{0, 0};
    int             frame   {0};
};

// What the map shows between one view and the next at a given time (doc/power_deluxe.md "Animation"). Nothing waits for it.
class Map_animation
{
public:
    static constexpr int    explosion_frame_count = 7;
    static constexpr double own_slide_s           = 0.12; // for a hex; 8037.txt: 4 pixels in 1/50 s, which is 0.06
    static constexpr double other_slide_s         = 0.24; // for a hex; 8037.txt: 1 pixel in 1/50 s for what the others did
    static constexpr double explosion_s           = 0.28; // 8037.txt: at least 1/50 s for each of the 7 frames
    static constexpr double longest_battle_s      = 2.0;  // for the strikes of one attack, which overlap when there are many
    static constexpr double shortest_s            = 0.1;  // of a slide and of an explosion, however fast the steps come
    static constexpr double shortest_hop_s        = 0.04; // of each hex in a path of several moves
    static constexpr double step_distance_s       = 1.0 / 64.0; // steps that come at once are spread over this
    static constexpr double longest_spread_s      = 1.0;
    static constexpr double pulse_hold_s          = 0.7;
    static constexpr double pulse_ramp_s          = 0.15; // down, and up again
    static constexpr float  pulse_lowest          = 1.0f / 3.0f;

    explicit Map_animation(std::shared_ptr<const Tiles> tiles = {});

    void set_settings(const View_settings& settings);
    void clear       (); // the next step has to be a jump
    void set_tiles   (std::shared_ptr<const Tiles> tiles); // of the game of the steps, after clear() and before a step that is no jump

    // Once per frame, before the steps of the frame
    void set_time(double time_s);
    void add_step(const View_step& step, Step_kind kind);

    // All that runs is at its end at once, except the slide of the kept unit
    void finish(unit_id_t kept_unit = no_unit_id);

    void select(unit_id_t unit); // the opacity starts again for another unit

    [[nodiscard]] auto is_running           () const -> bool; // a slide or an explosion
    [[nodiscard]] auto is_exploding         () const -> bool; // an explosion is shown, not only waiting
    [[nodiscard]] auto is_sliding           (unit_id_t unit) const -> bool; // or it waits to slide: a sprite, not on its hex of the view
    [[nodiscard]] auto get_selection_opacity() const -> float;
    [[nodiscard]] auto get_time             () const -> double;

    // Until a new frame would show something else, at most one in frame_time_s while the opacity goes up and down; 0 while something runs
    static constexpr double frame_time_s = 1.0 / 30.0;
    [[nodiscard]] auto get_time_to_opacity_change() const -> double;

    // Clears and fills, from bottom to top. A unit that is destroyed stays until its explosion ends.
    void get_sprites(std::vector<Unit_sprite>& out_units, std::vector<Explosion_sprite>& out_explosions) const;

    // Since the last clear_moments()
    [[nodiscard]] auto get_moments() const -> std::span<const Animation_moment>;
    void clear_moments();

private:
    static constexpr std::size_t max_hop_count = 32;

    class Hop
    {
    public:
        Tile_coordinate from     {0, 0};
        direction_t     direction{direction_first};
    };

    class Path
    {
    public:
        Unit_place                     unit; // at its end
        std::array<Hop, max_hop_count> hops{};
        std::size_t                    hop_count{0};
    };

    // Goes from the part that is done at the start to its whole length at the end
    class Span
    {
    public:
        [[nodiscard]] auto get_done(double time_s, double length) const -> double;

        double done     {0.0};
        double start_s  {0.0};
        double end_s    {0.0};
        double min_end_s{0.0};
        bool   has_begun{false};
    };

    class Slide
    {
    public:
        Path path;
        Span span;              // in hops
        bool is_covered{false}; // by a city, until it begins
    };

    class Explosion
    {
    public:
        Unit_place unit;
        Span       span;                // in whole explosions
        bool       is_destroyed{false};
        bool       is_covered  {false}; // by a city
        bool       is_with_last{false}; // at the same time as the one before it
        double     share       {1.0};   // of the time of an explosion, until the next one begins
    };

    void find_slides    (const View_step& step);
    void find_explosions(const View_step& step);
    void find_strikes   (const Known_event& event);
    void explode_hex    (Tile_coordinate position);
    [[nodiscard]] auto make_explosion   (const Unit_place& unit) const -> Explosion;
    [[nodiscard]] auto find_last_strike (unit_id_t unit) -> Explosion*; // of the step
    void drop_slides    (const View_step& step); // of units that are elsewhere now
    void try_slide      (const View_step& step, const Unit_place& unit);
    void schedule       ();
    void shorten        (double arrival_s, double factor);
    void shorten        (Span& span, double length, double shortest_length_s, double earliest_s, double arrival_s, double factor) const;
    void start_slide    (const Path& path, double start_s, double length_s);
    void end_slide      (const Slide& slide);
    void add_moment     (Moment_kind kind, const Unit_place& unit);
    [[nodiscard]] auto find_slide(unit_id_t unit) const -> const Slide*;
    [[nodiscard]] auto has_city  (Tile_coordinate position, unit_id_t except) const -> bool; // in the last step

    std::shared_ptr<const Tiles>  m_tiles;
    View_settings                 m_settings;
    double                        m_time_s        {0.0};
    double                        m_last_arrival_s{0.0};
    int                           m_player        {no_player}; // whose view
    std::vector<Unit_place>       m_places;                    // of the last step
    std::vector<Slide>            m_slides;
    std::vector<Explosion>        m_explosions;                // in the order in which they begin
    std::vector<Path>             m_new_paths;                 // of one step, as the next one
    std::vector<Explosion>        m_new_explosions;
    std::vector<Animation_moment> m_moments;
    unit_id_t                     m_selected_unit {no_unit_id};
    double                        m_selected_s    {0.0}; // when its opacity starts
};

} // namespace power_deluxe
