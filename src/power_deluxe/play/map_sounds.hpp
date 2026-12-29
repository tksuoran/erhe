#pragma once

#include "map_animation.hpp"
#include "types.hpp"
#include "view_settings_store.hpp"

#include <array>
#include <cstddef>
#include <limits>
#include <optional>
#include <string_view>

namespace power_deluxe {

class Tiles;
class Unit;
struct Unit_type;

class Sound_effect
{
public:
    int              number;     // Unit_type::audio_loop; the LoadSound lines of 8037.txt
    std::string_view name;       // res/power_deluxe/sounds/<name>.wav
    std::size_t      loop_begin; // in samples; what is before it is played once (VHDR of the Amiga files)
};

inline constexpr std::array<Sound_effect, 10> sound_effects{{
    { 0, "deep",    2},
    { 1, "march",   2},
    { 2, "gnd",     2},
    { 3, "air",     2},
    { 5, "sea",     2},
    { 7, "xpl4",    0},
    { 8, "uwd",     2},
    {10, "mechinf", 0},
    {18, "motor0",  0},
    {19, "chop1",   0}
}};

class Sound
{
public:
    std::size_t effect     {0}; // index in sound_effects
    double      sample_rate{0.0};
};

// Empty for a number without an effect
[[nodiscard]] auto get_unit_sound     (const Unit_type& unit_type) -> std::optional<Sound>;
[[nodiscard]] auto get_explosion_sound() -> Sound;

// What plays the sounds
class ISound_output
{
public:
    virtual ~ISound_output() noexcept;

    virtual void start_loop     (const Sound& sound) = 0; // in place of the one that runs
    virtual void stop_loop      () = 0;
    virtual void start_explosion(std::size_t slot, const Sound& sound) = 0; // in place of what still sounds in the slot
    virtual void set_volume     (float volume) = 0; // 0 .. 1, of all
};

enum class Listener : unsigned int {
    player = 0, // hears the selected unit
    observer    // hears the units that move
};

enum class Sound_use : unsigned int {
    loop = 0,
    explosion
};

class Played_sound
{
public:
    Sound_use use   {Sound_use::loop};
    Sound     sound;
    double    time_s{0.0};
};

// Decides what is heard, from the selection and the moments of the animation (doc/power_deluxe.md "Sound")
class Map_sounds
{
public:
    static constexpr std::size_t explosion_slot_count = 4;
    static constexpr double      explosion_distance_s = 0.05; // one that begins sooner after the last one is not heard
    static constexpr double      loop_end_s           = 0.1;  // after a move, so that the moves of one unit join
    static constexpr std::size_t history_size         = 32;

    Map_sounds(std::shared_ptr<const Tiles> tiles, ISound_output& output);

    void set_settings(const View_settings& settings);
    void start       (Listener listener); // another game: nothing is selected and nothing moves
    void set_tiles   (std::shared_ptr<const Tiles> tiles); // of that game, after start()
    void select      (const Unit* unit);  // that the player can command; nullptr when there is none

    // Once per frame: set_time() first, update() after the steps of the frame and before its moments are cleared
    void set_time(double time_s);
    void update  (const Map_animation& animation);

    [[nodiscard]] auto get_loop        () const -> std::optional<Sound>; // that runs now
    [[nodiscard]] auto get_played_count() const -> std::size_t;
    [[nodiscard]] auto get_played      (std::size_t index) const -> const Played_sound&; // one of the last history_size

private:
    class Loop
    {
    public:
        auto operator==(const Loop& other) const -> bool = default;

        unit_id_t unit{no_unit_id}; // of the player; another unit starts its sound again
        unit_t    type{0};          // 0 is silence
    };

    [[nodiscard]] auto is_audible() const -> bool;
    void update_loop    ();
    void start_explosion();
    void end_move       ();
    void add_played     (Sound_use use, const Sound& sound);

    std::shared_ptr<const Tiles> m_tiles;
    ISound_output&        m_output;
    View_settings         m_settings;
    Listener              m_listener        {Listener::player};
    double                m_time_s          {0.0};
    Loop                  m_selected;
    Loop                  m_moving;                   // for an observer: the last one that began to move
    unit_id_t             m_moving_unit     {no_unit_id};
    std::optional<double> m_move_end_s;               // when its sound ends
    bool                  m_is_exploding    {false};
    Loop                  m_loop;                     // what was given to the output
    std::optional<Sound>  m_loop_sound;
    double                m_last_explosion_s{-std::numeric_limits<double>::infinity()};
    std::size_t           m_next_slot       {0};
    std::array<Played_sound, history_size> m_played;  // a ring
    std::size_t           m_played_count    {0};
};

} // namespace power_deluxe
