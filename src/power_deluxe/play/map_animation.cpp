#include "map_animation.hpp"

#include "map.hpp"
#include "map_projection.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <cmath>

namespace power_deluxe {

namespace {

constexpr double blinks_per_second = 1.5; // the unit is shown for a part of each
constexpr double blink_shown_part  = 0.6;

[[nodiscard]] auto get_texel_distance(const Tile_coordinate from, const direction_t direction) -> glm::vec2
{
    return glm::vec2{Map_projection::get_tile_corner(from.neighbor(direction)) - Map_projection::get_tile_corner(from)};
}

[[nodiscard]] auto get_shortest_slide(const double hops) -> double
{
    return std::max(Map_animation::shortest_s, hops * Map_animation::shortest_hop_s);
}

}

auto Map_animation::Span::get_done(const double time_s, const double length) const -> double
{
    if (time_s <= start_s) {
        return done;
    }
    return (time_s >= end_s) ? length : (done + ((length - done) * ((time_s - start_s) / (end_s - start_s))));
}

Map_animation::Map_animation(std::shared_ptr<const Tiles> tiles)
    : m_tiles{std::move(tiles)}
{
}

void Map_animation::set_tiles(std::shared_ptr<const Tiles> tiles)
{
    m_tiles = std::move(tiles);
}

void Map_animation::set_settings(const View_settings& settings)
{
    if (settings.animation == Animation_mode::off) {
        finish();
    }
    m_settings = settings;
}

void Map_animation::clear()
{
    m_slides    .clear();
    m_explosions.clear();
    m_moments   .clear();
    m_places    .clear();
    m_selected_unit = no_unit_id;
}

void Map_animation::set_time(const double time_s)
{
    m_time_s = time_s;
    for (Slide& slide : m_slides) {
        if (!slide.span.has_begun && (slide.span.start_s <= m_time_s)) {
            slide.span.has_begun = true;
            add_moment(Moment_kind::move_begin, slide.path.unit);
        }
    }
    for (Explosion& explosion : m_explosions) {
        if (!explosion.span.has_begun && (explosion.span.start_s <= m_time_s)) {
            explosion.span.has_begun = true;
            add_moment(Moment_kind::explosion, explosion.unit);
        }
    }
    for (const Slide& slide : m_slides) {
        if (slide.span.end_s <= m_time_s) {
            end_slide(slide);
        }
    }
    std::erase_if(m_slides,     [this](const Slide&     slide    ) -> bool { return slide    .span.end_s <= m_time_s; });
    std::erase_if(m_explosions, [this](const Explosion& explosion) -> bool { return explosion.span.end_s <= m_time_s; });
}

void Map_animation::add_moment(const Moment_kind kind, const Unit_place& unit)
{
    m_moments.push_back(Animation_moment{.kind = kind, .unit = unit.id, .player = unit.player, .type = unit.type, .position = unit.location});
}

void Map_animation::end_slide(const Slide& slide)
{
    add_moment(Moment_kind::move_end, slide.path.unit);
    if (slide.path.unit.id == m_selected_unit) {
        m_selected_s = m_time_s;
    }
}

void Map_animation::finish(const unit_id_t kept_unit)
{
    m_explosions.clear();
    for (const Slide& slide : m_slides) {
        if (slide.path.unit.id != kept_unit) {
            end_slide(slide);
        }
    }
    std::erase_if(m_slides, [kept_unit](const Slide& slide) -> bool { return slide.path.unit.id != kept_unit; });
}

void Map_animation::add_step(const View_step& step, const Step_kind kind)
{
    m_player = step.player;
    if (kind == Step_kind::jump) {
        finish();
        m_last_arrival_s = m_time_s;
    } else if (m_settings.animation == Animation_mode::on) {
        m_new_paths     .clear();
        m_new_explosions.clear();
        find_slides    (step);
        find_explosions(step);
        drop_slides    (step);
        schedule();
    } else {
        m_new_explosions.clear();
        find_explosions(step);
        for (const Explosion& explosion : m_new_explosions) {
            add_moment(Moment_kind::explosion, explosion.unit);
        }
    }
    m_places = step.units;
}

void Map_animation::find_slides(const View_step& step)
{
    for (const Unit_place& unit : step.units) {
        // A unit that is made, unloaded or comes into sight has no place before, and a city has the place of the unit it was
        const Unit_place* const before = find_place(m_places, unit.id);
        if ((before != nullptr) && (before->location != unit.location)) {
            try_slide(step, unit);
        }
    }
    // A unit that its move destroyed is in no view, but its event has the hex it went to
    for (const Known_event& event : step.events) {
        if ((event.type == Event_type::unit_destroyed) && event.location.has_value()) {
            const Unit_place* const before = find_place(m_places, event.unit);
            if ((before != nullptr) && (before->location != event.location.value())) {
                try_slide(step, Unit_place{.id = event.unit, .player = event.player, .type = event.unit_type, .location = event.location.value(), .mode = before->mode});
            }
        }
    }
}

// To a neighbor, or along a straight line of hexes that are all in sight
void Map_animation::try_slide(const View_step& step, const Unit_place& unit)
{
    const Map&              map      = *step.terrain;
    const Unit_place* const before   = find_place(m_places, unit.id);
    const std::size_t       distance = static_cast<std::size_t>(map.distance(before->location, unit.location));
    if ((before->type != unit.type) || (distance > max_hop_count) || ((distance > 1) && !step.is_visible(before->location))) {
        return;
    }
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        Path            path    {.unit = unit};
        Tile_coordinate position{before->location};
        while (path.hop_count < distance) {
            path.hops[path.hop_count++] = Hop{.from = position, .direction = direction};
            position = map.neighbor(position, direction);
            if ((path.hop_count < distance) && !step.is_visible(position)) {
                break;
            }
        }
        if ((path.hop_count == distance) && (position == unit.location)) {
            m_new_paths.push_back(path);
            return;
        }
    }
}

auto Map_animation::make_explosion(const Unit_place& unit) const -> Explosion
{
    const bool is_city = m_tiles->get_unit_type(unit.type).city_size > 0;
    // An event tells no mode; the unit had it in the last step
    const Unit_place* const before = find_place(m_places, unit.id);
    Explosion               explosion{.unit = unit, .is_covered = !is_city && has_city(unit.location, unit.id)};
    explosion.unit.mode = (before != nullptr) ? before->mode : unit.mode;
    return explosion;
}

auto Map_animation::find_last_strike(const unit_id_t unit) -> Explosion*
{
    const std::vector<Explosion>::reverse_iterator i = std::find_if(
        m_new_explosions.rbegin(),
        m_new_explosions.rend(),
        [unit](const Explosion& explosion) -> bool { return explosion.unit.id == unit; }
    );
    return (i != m_new_explosions.rend()) ? &*i : nullptr;
}

// For a shot that shows no strike: the same when a unit that the viewer does not see was struck as when nobody is there
void Map_animation::explode_hex(const Tile_coordinate position)
{
    m_new_explosions.push_back(Explosion{.unit = Unit_place{.location = position}});
}

// Each strike is an explosion on the unit that it strikes
void Map_animation::find_strikes(const Known_event& event)
{
    if (event.strikes.empty() && (event.type == Event_type::ranged_attack) && event.other_location.has_value()) {
        explode_hex(event.other_location.value());
        return;
    }
    const double share = std::min(1.0, longest_battle_s / (explosion_s * static_cast<double>(std::max<std::size_t>(1, event.strikes.size()))));
    for (const Strike& strike : event.strikes) {
        const Battle_participant& target      = event.participants[static_cast<std::size_t>(strike.target)];
        const bool                is_attacker = target.side == Battle_side_index::attacker;
        Explosion explosion = make_explosion(
            Unit_place{
                .id       = target.unit,
                .player   = is_attacker ? event.player : event.other_player,
                .type     = target.unit_type,
                .location = (is_attacker ? event.location : event.other_location).value()
            }
        );
        explosion.share = share;
        m_new_explosions.push_back(explosion);
    }
}

void Map_animation::find_explosions(const View_step& step)
{
    bool is_after_resignation = false;
    for (const Known_event& event : step.events) {
        if (is_battle(event.type)) {
            find_strikes(event);
            continue;
        }
        if (event.type == Event_type::terrain_damaged) {
            const bool has_exploded = std::any_of(
                m_new_explosions.begin(),
                m_new_explosions.end(),
                [&event](const Explosion& explosion) -> bool { return explosion.unit.location == event.location.value(); }
            );
            if (!has_exploded) { // for who does not know of the shot
                explode_hex(event.location.value());
            }
            continue;
        }
        const bool is_destroyed = event.type == Event_type::unit_destroyed;
        const bool is_damaged   = event.type == Event_type::unit_damaged;
        if ((!is_destroyed && !is_damaged) || (event.cause == Event_cause::carrier_destroyed) || (event.cause == Event_cause::disbanded) || !event.location.has_value()) {
            continue;
        }
        // The strikes of the battle have exploded already; the last one takes the unit with it
        const bool       is_by_strikes = (event.cause == Event_cause::combat) || (event.cause == Event_cause::ranged_attack);
        Explosion* const last_strike   = is_by_strikes ? find_last_strike(event.unit) : nullptr;
        if (last_strike != nullptr) {
            last_strike->is_destroyed = is_destroyed;
            continue;
        }
        const bool is_resignation = event.cause == Event_cause::resigned;
        Explosion  explosion      = make_explosion(
            Unit_place{.id = event.unit, .player = event.player, .type = event.unit_type, .location = event.location.value()}
        );
        explosion.is_destroyed = is_destroyed;
        explosion.is_with_last = is_resignation && is_after_resignation;
        m_new_explosions.push_back(explosion);
        is_after_resignation = is_resignation;
    }
}

void Map_animation::drop_slides(const View_step& step)
{
    const auto is_elsewhere = [this, &step](const Slide& slide) -> bool {
        const unit_id_t         id    = slide.path.unit.id;
        const Unit_place* const place = step.find_unit(id);
        return
            (place != nullptr) &&
            (place->location != slide.path.unit.location) &&
            std::none_of(m_new_paths.begin(), m_new_paths.end(), [id](const Path& path) -> bool { return path.unit.id == id; });
    };
    for (const Slide& slide : m_slides) {
        if (is_elsewhere(slide)) {
            end_slide(slide);
        }
    }
    std::erase_if(m_slides, is_elsewhere);
}

// The faster the steps come, the less time each gets, and what is left of the earlier ones shares it
void Map_animation::schedule()
{
    const double arrival_s = std::min(std::max(m_time_s, m_last_arrival_s + step_distance_s), m_time_s + longest_spread_s);
    const double pace_s    = arrival_s - m_last_arrival_s;
    m_last_arrival_s = arrival_s;
    if (m_new_paths.empty() && m_new_explosions.empty()) {
        return;
    }

    std::size_t hop_count      = 0;
    double      slide_length_s = 0.0; // the slides of one step run at the same time
    for (const Path& path : m_new_paths) {
        const double hop_s = ((m_player != no_player) && (path.unit.player == m_player)) ? own_slide_s : other_slide_s;
        hop_count      = std::max(hop_count, path.hop_count);
        slide_length_s = std::max(slide_length_s, hop_s * static_cast<double>(path.hop_count));
    }
    double place_count = 0.0;
    for (const Explosion& explosion : m_new_explosions) {
        place_count += explosion.is_with_last ? 0.0 : explosion.share;
    }

    double last_end_s = arrival_s;
    for (const Slide&     slide     : m_slides    ) { last_end_s = std::max(last_end_s, slide    .span.end_s); }
    for (const Explosion& explosion : m_explosions) { last_end_s = std::max(last_end_s, explosion.span.end_s); }
    const double left_s   = last_end_s - arrival_s;
    const double needed_s = left_s + slide_length_s + (explosion_s * place_count);
    const double factor   = std::min(1.0, std::max(shortest_s, pace_s) / needed_s);
    if (factor < 1.0) {
        shorten(arrival_s, factor);
    }

    // Behind what is left, or earlier when a shortest length is more than the share
    const double slides_s     = m_new_paths     .empty() ? 0.0 : std::max(get_shortest_slide(static_cast<double>(hop_count)), slide_length_s * factor);
    const double explosions_s = m_new_explosions.empty() ? 0.0 : std::max(shortest_s, explosion_s * place_count * factor);
    const double latest_s     = arrival_s + (needed_s * factor) - slides_s - explosions_s;
    const double start_s      = std::max(arrival_s, std::min(arrival_s + (left_s * factor), latest_s));
    for (const Path& path : m_new_paths) {
        start_slide(path, start_s, slides_s);
    }
    const double length_s   = (place_count > 0.0) ? std::max(shortest_s, explosions_s / place_count) : 0.0;
    const double last_share = m_new_explosions.empty() ? 0.0 : m_new_explosions.back().share; // nothing follows it
    const double distance_s = (m_new_explosions.size() > 1) ? ((explosions_s - length_s) / std::max(1.0e-6, place_count - last_share)) : 0.0;
    double       place_s    = start_s + slides_s;
    double       share      = 0.0;
    for (Explosion& explosion : m_new_explosions) {
        place_s += explosion.is_with_last ? 0.0 : (distance_s * share);
        share    = explosion.share;
        const Slide* const slide   = find_slide(explosion.unit.id); // the unit is there first
        const double       begin_s = (slide != nullptr) ? std::max(place_s, slide->span.end_s) : place_s;
        explosion.span = Span{.start_s = begin_s, .end_s = begin_s + length_s, .min_end_s = begin_s + shortest_s};
        m_explosions.push_back(explosion);
    }
    set_time(m_time_s); // what begins now
}

void Map_animation::start_slide(const Path& path, const double start_s, const double length_s)
{
    std::vector<Slide>::iterator slide = std::find_if(m_slides.begin(), m_slides.end(), [&path](const Slide& other) -> bool { return other.path.unit.id == path.unit.id; });
    if (slide == m_slides.end()) {
        slide = m_slides.insert(m_slides.end(), Slide{});
        slide->span.start_s = start_s;
        slide->is_covered   = has_city(path.hops.front().from, path.unit.id);
    } else {
        // The moves join into one path, from where the unit is now
        Path&             old      = slide->path;
        const double      done     = slide->span.get_done(m_time_s, static_cast<double>(old.hop_count));
        const std::size_t count    = old.hop_count + path.hop_count;
        const std::size_t overflow = (count > max_hop_count) ? (count - max_hop_count) : 0;
        const std::size_t passed   = std::min(old.hop_count, std::max(static_cast<std::size_t>(done), overflow));
        std::copy(old.hops.begin() + static_cast<std::ptrdiff_t>(passed), old.hops.begin() + static_cast<std::ptrdiff_t>(old.hop_count), old.hops.begin());
        old.hop_count -= passed;
        slide->span.done    = std::max(0.0, done - static_cast<double>(passed));
        slide->span.start_s = std::max(slide->span.start_s, m_time_s);
    }
    Path& joined = slide->path;
    std::copy_n(path.hops.begin(), path.hop_count, joined.hops.begin() + static_cast<std::ptrdiff_t>(joined.hop_count));
    joined.hop_count += path.hop_count;
    joined.unit       = path.unit;
    Span& span = slide->span;
    span.min_end_s = std::max(span.min_end_s, span.start_s + get_shortest_slide(static_cast<double>(joined.hop_count) - span.done));
    span.end_s     = std::max(span.min_end_s, start_s + length_s);
}

void Map_animation::shorten(const double arrival_s, const double factor)
{
    for (Slide& slide : m_slides) {
        const double length = static_cast<double>(slide.path.hop_count);
        shorten(slide.span, length, get_shortest_slide(length), 0.0, arrival_s, factor);
    }
    for (Explosion& explosion : m_explosions) {
        const Slide* const slide = find_slide(explosion.unit.id);
        shorten(explosion.span, 1.0, shortest_s, (slide != nullptr) ? slide->span.end_s : 0.0, arrival_s, factor);
    }
}

// What comes after the arrival gets its part of the time, but nothing becomes shorter than its shortest length
void Map_animation::shorten(
    Span&        span,
    const double length,
    const double shortest_length_s,
    const double earliest_s,
    const double arrival_s,
    const double factor
) const
{
    const auto shorten_time = [arrival_s, factor](const double time_s) -> double {
        return (time_s > arrival_s) ? (arrival_s + ((time_s - arrival_s) * factor)) : time_s;
    };
    if (span.has_begun) {
        span.done    = span.get_done(m_time_s, length);
        span.start_s = m_time_s;
    } else {
        span.start_s   = std::max(earliest_s, shorten_time(span.start_s));
        span.min_end_s = span.start_s + shortest_length_s;
    }
    span.end_s = std::max(span.min_end_s, shorten_time(span.end_s));
}

void Map_animation::select(const unit_id_t unit)
{
    if (unit != m_selected_unit) {
        m_selected_unit = unit;
        m_selected_s    = m_time_s;
    }
}

auto Map_animation::is_running() const -> bool
{
    return !m_slides.empty() || !m_explosions.empty();
}

auto Map_animation::is_exploding() const -> bool
{
    return std::any_of(m_explosions.begin(), m_explosions.end(), [](const Explosion& explosion) -> bool { return explosion.span.has_begun; });
}

auto Map_animation::is_sliding(const unit_id_t unit) const -> bool
{
    return find_slide(unit) != nullptr;
}

auto Map_animation::get_selection_opacity() const -> float
{
    if (is_sliding(m_selected_unit)) {
        return 1.0f;
    }
    const double elapsed_s = std::max(0.0, m_time_s - m_selected_s);
    if (m_settings.selection == Selection_style::blink) {
        return (std::fmod(elapsed_s * blinks_per_second, 1.0) < blink_shown_part) ? 1.0f : 0.0f;
    }
    const double phase_s = std::fmod(elapsed_s, pulse_hold_s + (2.0 * pulse_ramp_s));
    if (phase_s < pulse_hold_s) {
        return 1.0f;
    }
    const double from_lowest = std::abs(phase_s - (pulse_hold_s + pulse_ramp_s)) / pulse_ramp_s; // 1 at both ends
    return pulse_lowest + ((1.0f - pulse_lowest) * static_cast<float>(std::min(from_lowest, 1.0)));
}

auto Map_animation::get_time_to_opacity_change() const -> double
{
    if (is_sliding(m_selected_unit)) {
        return 0.0;
    }
    const double elapsed_s = std::max(0.0, m_time_s - m_selected_s);
    if (m_settings.selection == Selection_style::blink) {
        const double phase = std::fmod(elapsed_s * blinks_per_second, 1.0);
        return (((phase < blink_shown_part) ? blink_shown_part : 1.0) - phase) / blinks_per_second;
    }
    const double phase_s = std::fmod(elapsed_s, pulse_hold_s + (2.0 * pulse_ramp_s));
    return std::max(pulse_hold_s - phase_s, frame_time_s);
}

auto Map_animation::get_time() const -> double
{
    return m_time_s;
}

void Map_animation::get_sprites(std::vector<Unit_sprite>& out_units, std::vector<Explosion_sprite>& out_explosions) const
{
    out_units     .clear();
    out_explosions.clear();
    // Of several in a hex the next one to explode is on top
    for (std::vector<Explosion>::const_reverse_iterator i = m_explosions.rbegin(); i != m_explosions.rend(); ++i) {
        if (i->is_destroyed && !i->is_covered && !is_sliding(i->unit.id)) {
            out_units.push_back(Unit_sprite{.unit = i->unit.id, .player = i->unit.player, .type = i->unit.type, .position = i->unit.location, .mode = i->unit.mode});
        }
    }
    for (const Slide& slide : m_slides) {
        if (!slide.span.has_begun && slide.is_covered) {
            continue;
        }
        const double      done  = slide.span.get_done(m_time_s, static_cast<double>(slide.path.hop_count));
        const std::size_t index = std::min(static_cast<std::size_t>(done), slide.path.hop_count - 1);
        const Hop&        hop   = slide.path.hops[index];
        out_units.push_back(
            Unit_sprite{
                .unit         = slide.path.unit.id,
                .player       = slide.path.unit.player,
                .type         = slide.path.unit.type,
                .position     = hop.from,
                .texel_offset = static_cast<float>(done - static_cast<double>(index)) * get_texel_distance(hop.from, hop.direction),
                .mode         = slide.path.unit.mode
            }
        );
    }
    for (const Explosion& explosion : m_explosions) {
        if (explosion.span.has_begun) {
            const int frame = static_cast<int>(explosion.span.get_done(m_time_s, 1.0) * static_cast<double>(explosion_frame_count));
            const Explosion_sprite sprite{.position = explosion.unit.location, .frame = std::min(frame, explosion_frame_count - 1)};
            if (std::find(out_explosions.begin(), out_explosions.end(), sprite) == out_explosions.end()) { // a large battle has many at once
                out_explosions.push_back(sprite);
            }
        }
    }
}

auto Map_animation::get_moments() const -> std::span<const Animation_moment>
{
    return m_moments;
}

void Map_animation::clear_moments()
{
    m_moments.clear();
}

auto Map_animation::find_slide(const unit_id_t unit) const -> const Slide*
{
    const std::vector<Slide>::const_iterator i = std::find_if(m_slides.begin(), m_slides.end(), [unit](const Slide& slide) -> bool { return slide.path.unit.id == unit; });
    return (i != m_slides.end()) ? &*i : nullptr;
}

auto Map_animation::has_city(const Tile_coordinate position, const unit_id_t except) const -> bool
{
    return std::any_of(
        m_places.begin(),
        m_places.end(),
        [this, position, except](const Unit_place& unit) -> bool {
            return (unit.location == position) && (unit.id != except) && (m_tiles->get_unit_type(unit.type).city_size > 0);
        }
    );
}

} // namespace power_deluxe
