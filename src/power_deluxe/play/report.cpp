#include "report.hpp"

#include "building.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <string_view>
#include <utility>

namespace power_deluxe {

namespace {

constexpr std::size_t max_report_count  = 600;
constexpr std::size_t kept_report_count = 400; // after the oldest were dropped

class Sentence_parts
{
public:
    [[nodiscard]] auto is_own() const -> bool
    {
        return event.player == view.player;
    }

    // Whom a sentence is about, at its beginning
    [[nodiscard]] auto player_subject(const int player) const -> std::string
    {
        return (player == view.player) ? "You" : get_name(player);
    }

    // Whom a sentence is about, elsewhere
    [[nodiscard]] auto player_object(const int player) const -> std::string
    {
        return (player == view.player) ? "you" : get_name(player);
    }

    [[nodiscard]] auto unit() const -> std::string
    {
        if (event.unit_type == Unit_none) {
            if (event.player == no_player) {
                return "An unseen unit";
            }
            return is_own() ? "Your unit" : fmt::format("An unseen unit of {}", get_name(event.player));
        }
        const Unit_type&  unit_type = tiles.get_unit_type(event.unit_type);
        const std::string type_name = fmt::format("{}{}", get_id_text(), (unit_type.city_size > 0) ? "city" : unit_type.name);
        return is_own() ? fmt::format("Your {}", type_name) : fmt::format("{}'s {}", get_name(event.player), type_name);
    }

    // With a space in front of it; empty when the player does not know the place
    [[nodiscard]] auto place(const std::optional<Tile_coordinate>& location) const -> std::string
    {
        if (!location.has_value()) {
            return {};
        }
        if (wording == Report_wording::ids) {
            return fmt::format(" at {},{}", location.value().x, location.value().y);
        }
        const std::string city_name = find_city_name(location.value());
        return city_name.empty() ? fmt::format(" at ({}, {})", location.value().x, location.value().y) : fmt::format(" in {}", city_name);
    }

    // Empty when the player knows no name for the place, and when names are not wanted
    [[nodiscard]] auto find_city_name(const Tile_coordinate location) const -> std::string
    {
        return (wording == Report_wording::ids) ? std::string{} : view.get_city_name(location);
    }

    [[nodiscard]] auto combat() const -> std::string
    {
        return (event.other_player == no_player) ? " in combat" : fmt::format(" in combat with {}", player_object(event.other_player));
    }

    // The owner of a unit that fired from out of sight is not known
    [[nodiscard]] auto fire() const -> std::string
    {
        return (event.other_player == no_player) ? "a ranged attack" : fmt::format("a ranged attack by {}", player_object(event.other_player));
    }

    const Tiles&       tiles;
    const Player_view& view;
    const Known_event& event;
    Report_wording     wording;

private:
    [[nodiscard]] auto get_name(const int player) const -> std::string
    {
        return (wording == Report_wording::ids) ? fmt::format("P{}", player + 1) : view.players.at(player).name;
    }

    // With a space behind it
    [[nodiscard]] auto get_id_text() const -> std::string
    {
        return ((wording == Report_wording::ids) && (event.unit != no_unit_id)) ? fmt::format("u{} ", event.unit) : std::string{};
    }
};

[[nodiscard]] auto describe_damage(const Sentence_parts& parts) -> std::string
{
    const Known_event& event = parts.event;
    const std::string  cause =
        (event.cause == Event_cause::terrain)       ? " to the terrain" :
        (event.cause == Event_cause::ranged_attack) ? " to " + parts.fire() : parts.combat();
    return fmt::format("{}{} lost {} hit point{}{}.", parts.unit(), parts.place(event.location), event.amount, (event.amount == 1) ? "" : "s", cause);
}

[[nodiscard]] auto describe_loss(const Sentence_parts& parts) -> std::string
{
    const std::string unit  = parts.unit();
    const std::string place = parts.place(parts.event.location);
    switch (parts.event.cause) {
        case Event_cause::combat:            return fmt::format("{}{} was destroyed{}.",          unit, place, parts.combat());
        case Event_cause::terrain:           return fmt::format("{}{} was lost to the terrain.",  unit, place);
        case Event_cause::out_of_fuel:       return fmt::format("{}{} ran out of fuel and crashed.", unit, place);
        case Event_cause::carrier_destroyed: return fmt::format("{}{} was lost with its carrier.", unit, place);
        case Event_cause::city_undefended:   return fmt::format("{}{} fell when its last defender left.", unit, place);
        case Event_cause::resigned:          return fmt::format("{}{} was given up.", unit, place);
        case Event_cause::disbanded:         return fmt::format("{}{} was disbanded.", unit, place);
        case Event_cause::ranged_attack:     return fmt::format("{}{} was destroyed by {}.", unit, place, parts.fire());
        default:                             return fmt::format("{}{} was lost.", unit, place);
    }
}

// "a broken road"; the event was checked by apply_view_update() or by the replay
[[nodiscard]] auto get_terrain_text(const Tiles& tiles, const Known_event& event) -> std::string
{
    const std::string terrain = describe_terrain(tiles.get_terrain_type(event.amount));
    if (terrain.empty()) {
        return "something else";
    }
    return fmt::format("{} {}", (std::string_view{"aeiou"}.find(terrain.front()) != std::string_view::npos) ? "an" : "a", terrain);
}

// The amount can come from another computer
[[nodiscard]] auto get_building_text(const Known_event& event) -> std::string
{
    const bool is_valid = (event.amount > 0) && (event.amount <= building_count);
    return is_valid ? fmt::format("a {}", get_building_info(static_cast<Building>(event.amount)).name) : std::string{"something"};
}

[[nodiscard]] auto get_end_reason(const Event_cause cause) -> const char*
{
    switch (cause) {
        case Event_cause::new_order:           return "it got another order";
        case Event_cause::no_bridge_end:       return "no road, city, fortress or bridge is next to the hex any more";
        case Event_cause::unit_could_not_stay: return "another unit in the hex could not stay there";
        default:                               return "the terrain does not allow it any more";
    }
}

}

auto describe_win_reason(const Win_reason reason) -> const char*
{
    switch (reason) {
        case Win_reason::last_player: return "as the last player left";
        case Win_reason::turn_limit:  return "by the turn limit";
        default:                      return "";
    }
}

auto describe_player_counts(const Player_view& view, const Report_wording wording) -> std::string
{
    std::string text;
    for (std::size_t player = 0; player < view.player_counts.size(); ++player) {
        const Player_count& count = view.player_counts[player];
        text += fmt::format(
            "{}{} {} cit{} {} unit{}", text.empty() ? "" : ", ", (wording == Report_wording::ids) ? fmt::format("P{}", player + 1) : view.players.at(player).name,
            count.cities, (count.cities == 1) ? "y" : "ies", count.units, (count.units == 1) ? "" : "s"
        );
    }
    return text;
}

auto make_report(const Tiles& tiles, const Player_view& view, const Known_event& event, const Report_wording wording) -> Report
{
    const Sentence_parts parts{.tiles = tiles, .view = view, .event = event, .wording = wording};
    const bool           is_own = parts.is_own();
    Report               report{
        .turn     = view.turn,
        .player   = view.current_player,
        .location = event.location.has_value() ? event.location : event.other_location,
        .event    = event.type
    };
    switch (event.type) {
        case Event_type::attack:
        case Event_type::ranged_attack: {
            // A third player can see only one of the two hexes
            const char* const verb   = (event.type == Event_type::attack) ? "attacked" : "fired at";
            const std::string target =
                (event.other_player != no_player)  ? parts.player_object(event.other_player) :
                (event.type == Event_type::attack) ? std::string{"another player"} :
                event.other_location.has_value()   ? std::string{"the terrain"} : std::string{"something that you do not see"};
            report.text = fmt::format("{}{} {} {}{}.", parts.unit(), parts.place(event.location), verb, target, parts.place(event.other_location));
            report.tone = (event.other_player == view.player) ? Report_tone::bad : Report_tone::neutral;
            if (event.other_location.has_value()) {
                report.location = event.other_location;
            }
            break;
        }
        case Event_type::unit_damaged: {
            report.text = describe_damage(parts);
            report.tone = is_own ? Report_tone::bad : Report_tone::good;
            break;
        }
        case Event_type::unit_destroyed: {
            report.text = describe_loss(parts);
            report.tone = !is_own ? Report_tone::good : (event.cause == Event_cause::disbanded) ? Report_tone::neutral : Report_tone::bad;
            break;
        }
        case Event_type::city_captured: {
            const std::string city_name = event.location.has_value() ? parts.find_city_name(event.location.value()) : std::string{};
            report.text = city_name.empty()
                ? fmt::format("{} captured the city{}.", parts.player_subject(event.player), parts.place(event.location))
                : fmt::format("{} captured the city {}.", parts.player_subject(event.player), city_name);
            report.tone = is_own ? Report_tone::good : Report_tone::bad;
            break;
        }
        case Event_type::production_finished: {
            report.text = fmt::format("{}{} is ready.", parts.unit(), parts.place(event.location));
            report.tone = is_own ? Report_tone::good : Report_tone::neutral;
            break;
        }
        case Event_type::building_finished: {
            report.text = fmt::format("{}{} has built {}.", parts.unit(), parts.place(event.location), get_building_text(event));
            report.tone = Report_tone::good;
            break;
        }
        case Event_type::building_ended: {
            report.text = fmt::format("{}{} no longer builds {}: {}.", parts.unit(), parts.place(event.location), get_building_text(event), get_end_reason(event.cause));
            report.tone = (event.cause == Event_cause::new_order) ? Report_tone::neutral : Report_tone::bad;
            break;
        }
        case Event_type::terrain_damaged: {
            const std::string who = (event.player == no_player) ? std::string{"a shot from out of sight"} : is_own ? std::string{"your shot"} : fmt::format("a shot of {}", parts.player_subject(event.player));
            report.text = fmt::format("The terrain{} was damaged by {} and is {} now.", parts.place(event.location), who, get_terrain_text(tiles, event));
            report.tone = is_own ? Report_tone::good : Report_tone::neutral;
            break;
        }
        case Event_type::player_eliminated: {
            report.text = fmt::format("{} out of the game.", is_own ? std::string{"You are"} : parts.player_subject(event.player) + " is");
            report.tone = is_own ? Report_tone::bad : Report_tone::good;
            break;
        }
        case Event_type::game_won: {
            const Win_reason  reason = (event.cause == Event_cause::turn_limit) ? Win_reason::turn_limit : Win_reason::last_player;
            const std::string counts = describe_player_counts(view, wording);
            report.text = fmt::format(
                "{} won the game {}!{}{}", is_own ? std::string{"You have"} : parts.player_subject(event.player) + " has", describe_win_reason(reason), counts.empty() ? "" : " ", counts
            );
            report.tone = is_own ? Report_tone::good : Report_tone::bad;
            break;
        }
        default: {
            break;
        }
    }
    if (view.player == no_player) {
        report.tone = Report_tone::neutral; // nothing is good or bad for an observer
    }
    return report;
}

void Report_log::clear()
{
    m_reports.clear();
    m_player_turns.clear();
    m_new_count = 0;
}

void Report_log::add(Report report)
{
    m_reports.push_back(std::move(report));
    if (m_reports.size() > max_report_count) {
        m_reports.erase(m_reports.begin(), m_reports.end() - static_cast<std::ptrdiff_t>(kept_report_count));
    }

    m_player_turns.clear();
    m_new_count = 0;
    for (std::size_t i = m_reports.size(); i > 0; --i) {
        const Report& entry = m_reports[i - 1];
        m_new_count += entry.is_new ? 1 : 0;
        const bool is_same_player_turn =
            !m_player_turns.empty() &&
            (m_player_turns.back().turn   == entry.turn) &&
            (m_player_turns.back().player == entry.player);
        if (is_same_player_turn) {
            m_player_turns.back().begin = i - 1;
        } else {
            m_player_turns.push_back(Player_turn{.turn = entry.turn, .player = entry.player, .begin = i - 1, .end = i});
        }
    }
}

void Report_log::mark_all_read()
{
    for (Report& report : m_reports) {
        report.is_new = false;
    }
    m_new_count = 0;
}

auto Report_log::get_reports() const -> std::span<const Report>
{
    return m_reports;
}

auto Report_log::get_player_turns() const -> std::span<const Player_turn>
{
    return m_player_turns;
}

auto Report_log::get_new_count() const -> int
{
    return m_new_count;
}

namespace {

void add_unique(std::vector<unit_id_t>& units, const unit_id_t unit)
{
    if (std::find(units.begin(), units.end(), unit) == units.end()) {
        units.push_back(unit);
    }
}

}

void Turn_summary::clear()
{
    m_attacked.clear();
    for (std::vector<unit_id_t>& units : m_seen) {
        units.clear();
    }
    m_lost_count     = 0;
    m_produced_count = 0;
}

void Turn_summary::add(const Player_view& view)
{
    if (m_seen.size() < view.players.size()) {
        m_seen.resize(view.players.size());
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        if ((unit.player >= 0) && (static_cast<std::size_t>(unit.player) < m_seen.size())) {
            add_unique(m_seen[static_cast<std::size_t>(unit.player)], unit.id);
        }
    }
    for (const Known_event& event : view.events) {
        const bool is_own = event.player == view.player;
        switch (event.type) {
            case Event_type::attack:
            case Event_type::ranged_attack: {
                if (event.other_player == view.player) {
                    for (const Battle_participant& participant : event.participants) {
                        if (participant.side == Battle_side_index::defender) {
                            add_unique(m_attacked, participant.unit);
                        }
                    }
                }
                break;
            }
            case Event_type::unit_damaged:
            case Event_type::unit_destroyed: {
                const bool is_combat = (event.cause == Event_cause::combat) || (event.cause == Event_cause::ranged_attack);
                if (is_own && is_combat) {
                    add_unique(m_attacked, event.unit);
                }
                const bool is_given_up = (event.cause == Event_cause::disbanded) || (event.cause == Event_cause::new_order);
                if (is_own && (event.type == Event_type::unit_destroyed) && !is_given_up) {
                    ++m_lost_count;
                }
                break;
            }
            case Event_type::production_finished: {
                m_produced_count += is_own ? 1 : 0;
                break;
            }
            default: break;
        }
    }
}

auto Turn_summary::get_attacked_count() const -> int
{
    return static_cast<int>(m_attacked.size());
}

auto Turn_summary::get_lost_count() const -> int
{
    return m_lost_count;
}

auto Turn_summary::get_produced_count() const -> int
{
    return m_produced_count;
}

auto Turn_summary::get_seen_count(const int player) const -> int
{
    return ((player >= 0) && (static_cast<std::size_t>(player) < m_seen.size())) ? static_cast<int>(m_seen[static_cast<std::size_t>(player)].size()) : 0;
}

} // namespace power_deluxe
