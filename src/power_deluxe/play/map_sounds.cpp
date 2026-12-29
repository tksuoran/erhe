#include "map_sounds.hpp"

#include "game_state.hpp"
#include "tiles.hpp"
#include "unit_type.hpp"

#include <algorithm>
#include <span>

namespace power_deluxe {

namespace {

constexpr double amiga_clock_hz   = 3546895.0; // of Paula, PAL
constexpr int    shortest_period  = 124;       // that its DMA can do
constexpr int    period_offset    = 125;       // 8037.txt, Interface: 125 + Frequ * 20
constexpr int    period_factor    = 20;
constexpr int    explosion_number = 7;         // 8037.txt, Explo
constexpr int    explosion_period = 1000;

[[nodiscard]] auto make_sound(const int number, const int period) -> std::optional<Sound>
{
    for (std::size_t i = 0; i < sound_effects.size(); ++i) {
        if (sound_effects[i].number == number) {
            return Sound{.effect = i, .sample_rate = amiga_clock_hz / static_cast<double>(std::max(period, shortest_period))};
        }
    }
    return std::nullopt;
}

}

ISound_output::~ISound_output() noexcept = default;

auto get_unit_sound(const Unit_type& unit_type) -> std::optional<Sound>
{
    return make_sound(unit_type.audio_loop, period_offset + (period_factor * unit_type.audio_frequency));
}

auto get_explosion_sound() -> Sound
{
    return make_sound(explosion_number, explosion_period).value();
}

Map_sounds::Map_sounds(std::shared_ptr<const Tiles> tiles, ISound_output& output)
    : m_tiles {std::move(tiles)}
    , m_output{output}
{
}

void Map_sounds::set_tiles(std::shared_ptr<const Tiles> tiles)
{
    m_tiles = std::move(tiles);
}

auto Map_sounds::is_audible() const -> bool
{
    return (m_settings.sound == Sound_mode::on) && (m_settings.volume > 0);
}

void Map_sounds::set_settings(const View_settings& settings)
{
    m_settings = settings;
    m_output.set_volume(is_audible() ? (static_cast<float>(settings.volume) / 100.0f) : 0.0f);
    update_loop();
}

void Map_sounds::start(const Listener listener)
{
    m_listener     = listener;
    m_selected     = Loop{};
    m_is_exploding = false;
    end_move();
    update_loop();
}

void Map_sounds::select(const Unit* const unit)
{
    m_selected = ((unit != nullptr) && (m_listener == Listener::player)) ? Loop{.unit = unit->id, .type = unit->type} : Loop{};
    update_loop();
}

void Map_sounds::set_time(const double time_s)
{
    m_time_s = time_s;
}

void Map_sounds::update(const Map_animation& animation)
{
    const std::span<const Animation_moment> moments = animation.get_moments();
    if (moments.empty() && !m_is_exploding && !m_move_end_s.has_value()) {
        return;
    }
    for (const Animation_moment& moment : moments) {
        switch (moment.kind) {
            case Moment_kind::explosion: {
                start_explosion();
                break;
            }
            case Moment_kind::move_begin: {
                if (m_listener == Listener::observer) {
                    m_moving      = Loop{.type = moment.type};
                    m_moving_unit = moment.unit;
                    m_move_end_s.reset();
                }
                break;
            }
            case Moment_kind::move_end: {
                if (moment.unit == m_moving_unit) {
                    m_move_end_s = m_time_s + loop_end_s;
                }
                break;
            }
        }
    }
    if (m_move_end_s.has_value() && (m_time_s >= m_move_end_s.value())) {
        end_move();
    }
    m_is_exploding = animation.is_exploding();
    update_loop();
}

void Map_sounds::end_move()
{
    m_moving      = Loop{};
    m_moving_unit = no_unit_id;
    m_move_end_s.reset();
}

void Map_sounds::update_loop()
{
    const bool is_silent = !is_audible() || m_is_exploding;
    const Loop loop      = is_silent ? Loop{} : ((m_listener == Listener::player) ? m_selected : m_moving);
    if (loop == m_loop) {
        return;
    }
    m_loop       = loop;
    m_loop_sound = (loop.type != Unit_none) ? get_unit_sound(m_tiles->get_unit_type(loop.type)) : std::nullopt;
    if (m_loop_sound.has_value()) {
        m_output.start_loop(m_loop_sound.value());
        add_played(Sound_use::loop, m_loop_sound.value());
    } else {
        m_output.stop_loop();
    }
}

void Map_sounds::start_explosion()
{
    if (!is_audible() || ((m_time_s - m_last_explosion_s) < explosion_distance_s)) {
        return;
    }
    const Sound sound = get_explosion_sound();
    m_output.start_explosion(m_next_slot, sound); // the oldest of them gives way
    m_next_slot        = (m_next_slot + 1) % explosion_slot_count;
    m_last_explosion_s = m_time_s;
    add_played(Sound_use::explosion, sound);
}

void Map_sounds::add_played(const Sound_use use, const Sound& sound)
{
    m_played[m_played_count % history_size] = Played_sound{.use = use, .sound = sound, .time_s = m_time_s};
    ++m_played_count;
}

auto Map_sounds::get_loop() const -> std::optional<Sound>
{
    return m_loop_sound;
}

auto Map_sounds::get_played_count() const -> std::size_t
{
    return m_played_count;
}

auto Map_sounds::get_played(const std::size_t index) const -> const Played_sound&
{
    return m_played[index % history_size];
}

} // namespace power_deluxe
