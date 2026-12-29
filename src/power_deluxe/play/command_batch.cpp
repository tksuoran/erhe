#include "command_batch.hpp"

#include "agent_format.hpp"
#include "agent_orders.hpp"
#include "building.hpp"
#include "game_state.hpp"
#include "name_text.hpp"
#include "player_control.hpp"
#include "path_search.hpp"
#include "player_view.hpp"
#include "protocol.hpp"
#include "rule_helpers.hpp"
#include "session.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <type_traits>
#include <utility>

namespace power_deluxe {

namespace {

constexpr std::string_view c_blanks{" \t\r\n"};

[[nodiscard]] auto trim(std::string_view text) -> std::string_view
{
    const std::size_t first = text.find_first_not_of(c_blanks);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, (text.find_last_not_of(c_blanks) + 1) - first);
}

[[nodiscard]] auto split(std::string_view text) -> std::vector<std::string_view>
{
    std::vector<std::string_view> words;
    for (text = trim(text); !text.empty(); text = trim(text)) {
        const std::size_t length = std::min(text.find_first_of(c_blanks), text.size());
        words.push_back(text.substr(0, length));
        text.remove_prefix(length);
    }
    return words;
}

// What is left of the text behind a number of words
[[nodiscard]] auto get_rest(std::string_view text, const std::size_t word_count) -> std::string_view
{
    text = trim(text);
    for (std::size_t i = 0; i < word_count; ++i) {
        text = trim(text.substr(std::min(text.find_first_of(c_blanks), text.size())));
    }
    return text;
}

enum class Keyword : unsigned int {
    move = 0,
    go_to,
    go_to_for_good,
    capture,
    produce,
    fire,
    load,
    unload,
    hide,
    surface,
    disband,
    build,
    skip,
    sentry,
    rename,
    cancel,
    tell,
    end_round,
    resign
};

class Command_form
{
public:
    Keyword          keyword;
    std::string_view word;
    std::size_t      min_word_count;
    std::size_t      max_word_count; // the rest of the line is one argument when it can have blanks
    const char*      form;
};

constexpr std::size_t any_count = 1000;

constexpr Command_form c_forms[]{
    {Keyword::move,      "move",      3, any_count, "move <unit> <direction> [more directions]"},
    {Keyword::go_to,     "goto",      3, any_count, "goto <unit> [more units] <x,y>"},
    {Keyword::go_to_for_good, "goto!", 3, any_count, "goto! <unit> [more units] <x,y>"},
    {Keyword::capture,   "capture",   2, any_count, "capture <unit> [name]"},
    {Keyword::produce,   "produce",   3, any_count, "produce <city> <type>"},
    {Keyword::fire,      "fire",      3, 3,         "fire <unit> <x,y>"},
    {Keyword::load,      "load",      3, 3,         "load <carrier> <unit>"},
    {Keyword::unload,    "unload",    3, any_count, "unload <unit> <direction> [more directions]"},
    {Keyword::hide,      "hide",      2, any_count, "hide <unit> [more units]"},
    {Keyword::surface,   "surface",   2, any_count, "surface <unit> [more units]"},
    {Keyword::disband,   "disband",   2, any_count, "disband <unit> [more units]"},
    {Keyword::build,     "build",     3, 4,         "build <unit> <plain, road, field, fortress, bridge or demolition> [direction of a demolition]"},
    {Keyword::skip,      "skip",      2, any_count, "skip <unit> [more units]"},
    {Keyword::sentry,    "sentry",    2, any_count, "sentry <unit> [more units]"},
    {Keyword::rename,    "rename",    3, any_count, "rename <city> <name>"},
    {Keyword::cancel,    "cancel",    2, 2,         "cancel <unit>"},
    {Keyword::tell,      "tell",      3, any_count, "tell <player or all> <text>"},
    {Keyword::end_round, "end_round", 1, 1,         "end_round"},
    {Keyword::resign,    "resign",    1, 1,         "resign"}
};

// After the steps of this turn
[[nodiscard]] auto count_turns_left(const Tiles& tiles, const Game_state& state, const Unit& unit, const std::vector<Tile_coordinate>& path) -> int
{
    return std::max(1, count_turns(tiles, state, unit, path) - 1);
}

// "plain and road at once, field 1 turn (3 on rough terrain), ..."
[[nodiscard]] auto describe_building_times() -> std::string
{
    std::string text;
    for (const Building_info& info : get_buildings()) {
        text += fmt::format("{}{}", text.empty() ? "" : ", ", info.name);
        if (info.turns > 0) {
            text += fmt::format(" {} turn{}", info.turns, (info.turns == 1) ? "" : "s");
        } else {
            text += " at once";
        }
        if (info.turns != info.rough_turns) {
            text += fmt::format(" ({} on rough terrain)", info.rough_turns);
        }
    }
    return text;
}

// For an explored hex that the unit can not enter and where nobody is: the nearest one that it can reach, or where it is
[[nodiscard]] auto find_nearest_to_closed(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target) -> std::optional<Tile_coordinate>
{
    const bool is_closed =
        state.known_terrain[static_cast<std::size_t>(unit.player)].is_known(target) && !can_enter_terrain(tiles, state, unit, target) && !is_taken(tiles, state, unit, target);
    return is_closed ? std::optional<Tile_coordinate>{find_nearest_reachable(tiles, state, unit, target, Path_mode::avoid_terrain_damage)} : std::nullopt;
}

[[nodiscard]] auto find_form(const std::string_view word) -> const Command_form*
{
    for (const Command_form& form : c_forms) {
        if (form.word == word) {
            return &form;
        }
    }
    return nullptr;
}

}

void Command_batch::Refused_units::add(const std::string& unit, const std::string& reason)
{
    const std::vector<Group>::iterator group = std::find_if(
        m_groups.begin(), m_groups.end(), [&reason](const Group& entry) -> bool { return entry.reason == reason; }
    );
    ((group != m_groups.end()) ? *group : m_groups.emplace_back(Group{.reason = reason, .units = {}})).units += " " + unit;
    ++m_count;
}

auto Command_batch::Refused_units::get_count() const -> int
{
    return m_count;
}

auto Command_batch::Refused_units::get_text() const -> std::string
{
    std::string text;
    for (const Group& group : m_groups) {
        text += fmt::format("{} ({})", group.units, group.reason);
    }
    return text;
}

Command_batch::Command_batch(const Tiles& tiles, const Agent_names& names, Player_control& control, Agent_orders& agent_orders)
    : m_tiles       {tiles}
    , m_names       {names}
    , m_control     {control}
    , m_agent_orders{agent_orders}
    , m_routes      {tiles}
{
}

auto Command_batch::get_command_formats() -> std::string
{
    return fmt::format(
        "move u7 N NE: steps to neighbor hexes. A step into a hex with an enemy, also an unseen one, attacks; the attacker stays where it is\n"
        "goto u7 34,12, or goto u7 u9 u12 34,12 for many: walks there around other units and never attacks; goes on by itself at the start of your next turns. "
            "When the hex is taken it ends on the nearest free one, so units sent to one hex stand around it; when the unit cannot enter it, on the nearest one it can. "
            "It goes around terrain that takes hp when that is not much longer, and waits up to {} turns for own units in its way that have a goto. "
            "It stops when an enemy comes next to it, the way is blocked or the terrain of the next hex could destroy it, and the news tell why; move still goes there. "
            "The hex can be far and not explored: the unit explores on its way and stops when it can come no nearer. No aircraft goes where it has no fuel to come back; goto! sends it\n"
        "capture u7 [name]: on city terrain without a city u7 becomes the city and is gone as a unit; without a name it keeps the one it has\n"
        "produce u3 Panzer: the city builds this type again and again; another type replaces it\n"
        "fire u7 34,12: one shot at an explored hex in range, also where you see no enemy\n"
        "load u9 u7: carrier u9 takes u7 from its hex or a neighbor hex\n"
        "unload u7 SE: u7 leaves its carrier; further directions are moves\n"
        "hide u7 u9: a type marked h hides, or dives, on terrain marked h, for no mp. Then the values in its h(...) count, so enemies see it from 1 or 2 hexes only. "
            "It stays hidden, also on sentry, until surface, or until it comes to terrain without h, is loaded or captures a city\n"
        "surface u7: comes up again; mp that hiding took stay lost in this turn\n"
        "disband u7 u9: gives up units for good, with their cargo; frees places at the unit limit\n"
        "build u7 road: a type marked b builds in the hex where it stands, for no mp: {}. "
            "It needs no other order until it is done; move, fire, load or another build ends the work; build u7 demolition SE demolishes the SE neighbor hex\n"
        "skip u7 u9 u12: these do nothing more in this turn; one skipped in two turns in a row goes on sentry; not for cities\n"
        "sentry u7 u9: these stay, also in the next turns, until one wakes: when an enemy comes into sight within "
            "{} hexes, when it is damaged, or by cancel. The news tell it, and it needs an order again\n"
        "cancel u7: forgets its goto or sentry; it needs an order again\n"
        "rename u3 Rome\n"
        "tell P2 <text>, tell all <text>: a message of up to 200 characters, also outside your turn\n"
        "end_round: ends your turn\n"
        "resign: gives up the game, also outside your turn\n",
        max_blocked_count, describe_building_times(), sentry_wake_distance
    );
}

void Command_batch::start(const std::span<const std::string> commands)
{
    const Player_view* const view = m_control.get_view();
    m_commands.assign(commands.begin(), commands.end());
    m_index   = 0;
    m_running = true;
    m_turn    = (view != nullptr) ? view->turn : 0;
    m_began_in_turn = m_control.is_own_turn();
    m_is_telling    = false;
    m_request = no_request;
    m_text.clear();
    m_steps.reset();
    m_goto .reset();
    m_unit_list.reset();
    update();
}

void Command_batch::abort()
{
    if (m_running && (m_index < m_commands.size())) {
        end(describe_error(Tool_error::connection_lost));
    }
    m_running = false;
}

auto Command_batch::is_running() const -> bool
{
    return m_running;
}

auto Command_batch::get_text() const -> const std::string&
{
    return m_text;
}

auto Command_batch::find_end() const -> std::optional<Tool_error>
{
    const Player_view* const view = m_control.get_view();
    if (view == nullptr) {
        return Tool_error::not_in_game;
    }
    if (!m_control.is_connected()) {
        return Tool_error::not_connected;
    }
    if (view->winner != no_player) {
        return Tool_error::the_game_is_over;
    }
    if (!m_control.is_playing()) {
        return Tool_error::you_are_out;
    }
    return std::nullopt;
}

void Command_batch::update()
{
    while (m_running) {
        if (m_control.is_busy()) {
            return; // also while orders take their steps
        }
        const bool is_waiting = (m_request != no_request) || m_goto.has_value() || m_unit_list.has_value() || m_is_telling;
        if (is_waiting && !m_control.is_connected()) {
            end(describe_error(Tool_error::connection_lost));
            return;
        }
        if (m_request != no_request) {
            m_request = no_request;
            on_answer(m_control.get_last_answer().result);
            continue;
        }
        if (m_is_telling) {
            if (m_control.is_message_pending()) {
                return;
            }
            on_told();
            continue;
        }
        if (m_goto.has_value()) {
            go_on_goto();
            continue;
        }
        if (m_unit_list.has_value()) {
            go_on_unit_list();
            continue;
        }
        if (m_index >= m_commands.size()) {
            m_running = false;
            return;
        }
        if (begin() == Progress::wait) {
            return;
        }
    }
}

// A later own turn can have begun since
auto Command_batch::is_turn() const -> bool
{
    return m_control.is_own_turn() && (m_control.get_view()->turn == m_turn);
}

auto Command_batch::begin() -> Progress
{
    const std::vector<std::string_view> words   = split(m_commands[m_index]);
    const bool                          is_tell = !words.empty() && (words[0] == "tell");
    if (is_tell && m_control.is_connected()) { // also outside the turn, for a player who is out, and after the game
        const Parsed_command parsed = parse(m_commands[m_index]);
        if (const Tell_order* const order = std::get_if<Tell_order>(&parsed)) {
            tell(*order);
        } else {
            const Parse_error& parse_error = std::get<Parse_error>(parsed);
            refuse(describe_error(parse_error.error, parse_error.values));
        }
        return Progress::go_on;
    }
    const std::optional<Tool_error> end_error = find_end();
    if (end_error.has_value()) {
        end(describe_error(end_error.value()));
        return Progress::go_on;
    }
    const bool is_resign = words == std::vector<std::string_view>{"resign"};
    if (!is_turn() && !is_resign) {
        end(describe_error(!m_began_in_turn ? Tool_error::not_your_turn : Tool_error::turn_over));
        return Progress::go_on;
    }
    if (m_steps.has_value()) {
        return send_step();
    }

    Parsed_command parsed = parse(m_commands[m_index]);
    if (const Parse_error* const parse_error = std::get_if<Parse_error>(&parsed)) {
        refuse(describe_error(parse_error->error, parse_error->values));
        return Progress::go_on;
    }
    if (const Cancel_order* const cancel = std::get_if<Cancel_order>(&parsed)) {
        m_control.cancel_orders(cancel->unit);
        m_agent_orders.remove_order(cancel->unit);
        succeed();
        return Progress::go_on;
    }
    if (Goto_order* const order = std::get_if<Goto_order>(&parsed)) {
        m_goto = std::move(*order);
        return Progress::go_on;
    }
    if (Unit_list_order* const order = std::get_if<Unit_list_order>(&parsed)) {
        m_unit_list = std::move(*order);
        return Progress::go_on;
    }
    if (const Pause_order* const pause = std::get_if<Pause_order>(&parsed)) {
        std::string sentries;
        std::size_t sentry_count = 0;
        for (const unit_id_t unit : pause->units) {
            if (pause->kind == Pause_kind::sentry) {
                m_agent_orders.set_sentry(unit);
            } else if (m_agent_orders.skip(unit) == Skip_result::on_sentry) {
                sentries += " " + to_unit_text(unit);
                ++sentry_count;
            }
        }
        const std::string refused = pause->refused.get_text();
        std::string       detail  = refused.empty() ? std::string{} : "but not for" + refused;
        if (sentry_count > 0) {
            detail += fmt::format(
                "{}skipped in two turns in a row, so now on sentry: {}; cancel <unit> undoes it",
                detail.empty() ? "" : "; ", (sentry_count == pause->units.size()) ? std::string{"all"} : sentries.substr(1)
            );
        }
        succeed(detail);
        return Progress::go_on;
    }
    if (Steps* const steps = std::get_if<Steps>(&parsed)) {
        m_steps = std::move(*steps);
        return send_step();
    }
    const Game_command& command = std::get<Game_command>(parsed);
    if (std::holds_alternative<End_round_command>(command)) {
        const std::string missing = find_missing_orders();
        if (!missing.empty()) {
            refuse(describe_error(Tool_error::orders_missing, missing));
            return Progress::go_on;
        }
    }
    return send(command);
}

void Command_batch::refuse_goto(Goto_order& order, const unit_id_t unit, const std::string& name, std::string&& reason) const
{
    order.refused.add(echo_text(to_unit_text(unit)), name);
    if (order.first_refusal.empty()) {
        order.first_refusal = std::move(reason);
    }
}

void Command_batch::refuse_blocked_goto(Goto_order& order, const Goto_order::Blocked& blocked) const
{
    const Game_state& state       = m_control.get_known_state();
    const Unit&       unit        = *state.find_unit(blocked.unit);
    const std::string description = fmt::format("{} to {}", to_unit_text(blocked.unit), to_text(order.target));
    const bool        has_cause   = (blocked.error == Tool_error::no_way) || (blocked.error == Tool_error::hex_not_explored);
    const std::optional<No_way_cause> cause = has_cause
        ? find_no_way_cause(m_tiles, state, unit, order.target, Path_mode::avoid_terrain_damage) // as goto goes
        : std::nullopt;
    if (!cause.has_value()) {
        refuse_goto(order, blocked.unit, get_name(blocked.error), describe_error(blocked.error, description));
        return;
    }
    const Tool_error  error = get_error(cause.value().obstacle);
    const std::string name  = (cause.value().unit != no_unit_id)
        ? fmt::format("{} {} at {}", get_name(error), to_unit_text(cause.value().unit), to_text(cause.value().hex))
        : std::string{get_name(error)};
    refuse_goto(order, blocked.unit, name, describe_error(error, fmt::format("{}, {}", description, describe_cause(cause.value(), unit, m_control.get_orders()))));
}

auto Command_batch::Goto_order::find_nearest(const unit_id_t id) const -> std::optional<Tile_coordinate>
{
    for (const Nearest& entry : nearest) {
        if (entry.unit == id) {
            return entry.hex;
        }
    }
    return std::nullopt;
}

auto Command_batch::describe_no_way_back(const unit_id_t unit_id, Tile_coordinate target) -> std::string
{
    const Game_state& state = m_control.get_known_state();
    const Unit&       unit  = *state.find_unit(unit_id);
    if (!is_aircraft(m_tiles.get_unit_type(unit.type))) {
        return {};
    }
    const std::string target_text = to_text(target);
    m_routes.start(state, unit, Path_mode::avoid_terrain_damage, Refuel_place::own_city_or_carrier);
    m_routes.find_route(target, m_route);
    if ((m_route.path.size() > 1) && is_taken(m_tiles, state, unit, target)) { // it ends beside it
        target = m_route.path[m_route.path.size() - 2];
        m_routes.find_route(target, m_route);
    }
    const std::optional<Way_back> way_back_now = m_routes.find_way_back(unit.location);
    const bool                    can_now      = way_back_now.has_value() && (way_back_now.value().steps <= unit.fuel);
    if ((m_route.result != Path_result::ok) || m_route.can_return || (!can_now && !m_route.progress.dry_hex.has_value())) {
        return {};
    }
    return fmt::format(
        "{} to {}, {}; the farthest hex on the way from where it can come back {}", to_unit_text(unit_id), target_text, describe_fuel(m_tiles, unit, m_route),
        m_route.return_hex.has_value() ? "is " + to_text(m_route.return_hex.value()) : std::string{"is the one where it is"}
    );
}

auto Command_batch::start_goto(Goto_order& order, const unit_id_t unit) -> bool
{
    const Unit* const own = m_control.get_view()->find_own_unit(unit);
    if (!is_turn() || find_end().has_value() || (own == nullptr)) {
        const Tool_error error = (own == nullptr) ? Tool_error::unknown_unit : Tool_error::turn_over;
        refuse_goto(order, unit, get_name(error), describe_error(error, to_unit_text(unit)));
        return false;
    }
    if (is_city(m_tiles, *own) || (own->carrier != no_unit_id)) {
        const Command_result result = is_city(m_tiles, *own) ? Command_result::city_can_not_move : Command_result::unit_is_carried;
        const Move_command   command{.unit = unit, .target = order.target};
        refuse_goto(order, unit, get_name(result), describe_refusal(m_tiles, m_names, m_control.get_known_state(), own->player, command, result));
        return false;
    }
    const Game_state&                    state    = m_control.get_known_state();
    const Unit&                          known    = *state.find_unit(unit);
    const std::optional<Tile_coordinate> nearest  = find_nearest_to_closed(m_tiles, state, known, order.target);
    const Tile_coordinate                target   = nearest.value_or(order.target);
    if (nearest == known.location) {
        order.blocked.push_back({.unit = unit, .error = Tool_error::no_way});
        return false;
    }
    const std::string no_way_back = (order.fuel_rule == Fuel_rule::keep_way_back) ? describe_no_way_back(unit, target) : std::string{};
    if (!no_way_back.empty()) {
        refuse_goto(order, unit, get_name(Tool_error::no_way_back), describe_error(Tool_error::no_way_back, no_way_back));
        return false;
    }
    const Path_result result = m_control.order_move_toward(unit, target, order.fuel_rule);
    if (result != Path_result::ok) {
        order.blocked.push_back({.unit = unit, .error = get_error(result)});
        return false;
    }
    if (nearest.has_value()) {
        order.nearest.push_back({.unit = unit, .hex = target});
    }
    order.moving = unit;
    return true;
}

void Command_batch::go_on_goto()
{
    Goto_order& order = m_goto.value();
    if (order.moving != no_unit_id) {
        m_agent_orders.add_order(order.moving);
        order.ordered.push_back(order.moving);
        note_way(order, order.moving);
        order.moving = no_unit_id;
    }
    for (;;) {
        while (order.next < order.units.size()) {
            if (start_goto(order, order.units[order.next++])) {
                return; // until its first steps are done
            }
        }
        if (order.blocked.empty() || (order.ordered.size() == order.pass_begin)) {
            break;
        }
        // In a dense army the units in front have to leave first
        for (const Goto_order::Blocked& blocked : order.blocked) {
            order.units.push_back(blocked.unit);
        }
        order.blocked.clear();
        order.pass_begin = order.ordered.size();
    }
    for (const Goto_order::Blocked& blocked : order.blocked) {
        refuse_blocked_goto(order, blocked);
    }
    const Goto_order done = std::move(order);
    m_goto.reset();
    if (done.ordered.empty()) {
        refuse((done.refused.get_count() == 1) ? done.first_refusal : fmt::format("none can go:{}. The first one: {}", done.refused.get_text(), done.first_refusal));
        return;
    }
    const bool is_one = (done.units.size() == 1) && (done.refused.get_count() == 0);
    succeed(is_one ? describe_goto(done) : describe_many_goto(done));
}

auto Command_batch::make_command(const Unit_action action, const unit_id_t unit) -> Game_command
{
    switch (action) {
        case Unit_action::hide:    return Set_mode_command{.unit = unit, .mode = Unit_mode::low};
        case Unit_action::surface: return Set_mode_command{.unit = unit, .mode = Unit_mode::normal};
        default:                   return Disband_command{.unit = unit};
    }
}

void Command_batch::refuse_unit(Unit_list_order& order, const unit_id_t unit, const char* const name, std::string&& reason)
{
    order.refused.add(echo_text(to_unit_text(unit)), name);
    if (order.first_refusal.empty()) {
        order.first_refusal = std::move(reason);
    }
}

void Command_batch::go_on_unit_list()
{
    Unit_list_order& order = m_unit_list.value();
    while (order.next < order.units.size()) {
        const unit_id_t unit = order.units[order.next++];
        if (!is_turn() || find_end().has_value()) {
            refuse_unit(order, unit, get_name(Tool_error::turn_over), describe_error(Tool_error::turn_over, to_unit_text(unit)));
            continue;
        }
        if (m_control.get_view()->find_own_unit(unit) == nullptr) { // it was cargo of one before it
            refuse_unit(order, unit, get_name(Tool_error::unknown_unit), describe_error(Tool_error::unknown_unit, to_unit_text(unit)));
            continue;
        }
        m_command = make_command(order.action, unit);
        m_request = m_control.send_command(m_command);
        if (m_request != no_request) {
            return; // until its answer
        }
        refuse_unit(order, unit, get_name(Tool_error::not_sent), describe_error(Tool_error::not_sent, to_unit_text(unit)));
    }
    const Unit_list_order done = std::move(order);
    m_unit_list.reset();
    const std::string refused = done.refused.get_text();
    if (done.done_count > 0) {
        succeed(refused.empty() ? std::string{} : "but not for" + refused);
    } else {
        refuse((done.refused.get_count() == 1) ? done.first_refusal : fmt::format("for none:{}. The first one: {}", refused, done.first_refusal));
    }
}

// All of them, however many: the agent copies the ids
auto Command_batch::find_missing_orders() const -> std::string
{
    std::string units;
    std::string cities;
    for (const Unit& unit : m_control.get_view()->own_units) {
        if (m_agent_orders.needs_order(unit)) {
            (is_city(m_tiles, unit) ? cities : units) += " " + to_unit_text(unit.id);
        }
    }
    std::string text = units.empty() ? std::string{} : "units" + units;
    if (!cities.empty()) {
        text += (text.empty() ? "" : "; ") + ("cities that make nothing" + cities);
    }
    return text;
}

// Cities have none: they make something or not
void Command_batch::add_orders(const Game_command& command)
{
    std::visit(
        [this](const auto& concrete_command) -> void {
            using Command = std::remove_cvref_t<decltype(concrete_command)>;
            if constexpr (std::is_same_v<Command, Move_command> || std::is_same_v<Command, Unload_command> || std::is_same_v<Command, Ranged_attack_command>) {
                m_agent_orders.add_order(concrete_command.unit);
            } else if constexpr (std::is_same_v<Command, Set_mode_command> || std::is_same_v<Command, Build_command>) {
                m_agent_orders.add_order(concrete_command.unit);
            } else if constexpr (std::is_same_v<Command, Load_command>) {
                m_agent_orders.add_order(concrete_command.carrier);
                m_agent_orders.add_order(concrete_command.unit);
            }
        },
        command
    );
}

void Command_batch::tell(const Tell_order& order)
{
    m_is_telling = m_control.send_message(order.receiver, order.text) != no_request;
    if (!m_is_telling) {
        refuse(describe_error(Tool_error::not_sent));
    }
}

void Command_batch::on_told()
{
    m_is_telling = false;
    const Message_result result = m_control.get_message_answer().result;
    if (result == Message_result::ok) {
        succeed();
    } else {
        refuse(describe_error(get_error(result)));
    }
}

auto Command_batch::send(const Game_command& command) -> Progress
{
    m_command = command;
    m_request = m_control.send_command(command);
    if (m_request == no_request) {
        refuse(describe_error(Tool_error::not_sent));
        return Progress::go_on;
    }
    return Progress::wait;
}

auto Command_batch::send_step() -> Progress
{
    const Unit* const own_unit = m_control.get_view()->find_own_unit(m_steps->unit);
    if (own_unit == nullptr) { // the host can send a view between two steps, for example after a lost connection
        succeed(fmt::format("{} is lost; the last {} steps were not made", to_unit_text(m_steps->unit), m_steps->directions.size() - m_steps->next));
        return Progress::go_on;
    }
    const Unit& unit = *own_unit;
    m_steps->target = m_control.get_known_state().map.neighbor(unit.location, m_steps->directions[m_steps->next]);
    if ((unit.carrier != no_unit_id) && (m_steps->next == 0)) {
        return send(Unload_command{.unit = unit.id, .target = m_steps->target});
    }
    return send(Move_command{.unit = unit.id, .target = m_steps->target});
}

void Command_batch::on_answer(const Command_result result)
{
    if (result != Command_result::ok) {
        std::string reason = describe_refusal(m_tiles, m_names, m_control.get_known_state(), m_control.get_view()->player, m_command, result);
        if (m_unit_list.has_value()) {
            refuse_unit(m_unit_list.value(), m_unit_list->units[m_unit_list->next - 1], get_name(result), std::move(reason));
            return;
        }
        const bool        is_late_step = m_steps.has_value() && (m_steps->next > 0);
        refuse(is_late_step ? fmt::format("step {}, {} steps were made: {}", m_steps->next + 1, m_steps->next, reason) : reason);
        return;
    }
    add_orders(m_command);
    if (m_unit_list.has_value()) {
        ++m_unit_list->done_count;
        return;
    }
    if (m_steps.has_value()) {
        on_step_done();
        return;
    }
    succeed(std::holds_alternative<Ranged_attack_command>(m_command) ? describe_shot() : describe_building());
}

// Of a shot at a hex where no enemy was seen; empty for another one. It says only what the player sees, so a unit that was struck unseen
// gives the same text as a shot that did nothing.
auto Command_batch::describe_shot() const -> std::string
{
    const Tile_coordinate target   = std::get<Ranged_attack_command>(m_command).target;
    const Player_view&    view     = *m_control.get_view();
    const auto            has_shot = [&view, target](const Event_type type, const std::optional<Tile_coordinate> Known_event::* const place) -> bool {
        return std::any_of(
            view.events.begin(), view.events.end(), [&view, target, type, place](const Known_event& event) -> bool {
                return (event.type == type) && (event.player == view.player) && (event.other_player == no_player) && (event.*place == target);
            }
        );
    };
    if (!has_shot(Event_type::ranged_attack, &Known_event::other_location)) {
        return {};
    }
    const std::string& terrain = m_names.get_terrain_type(m_tiles.get_terrain_from_tile(view.known_terrain.terrain.get_terrain_tile(target)));
    if (has_shot(Event_type::terrain_damaged, &Known_event::location)) {
        return fmt::format("{} is {} now", to_text(target), terrain);
    }
    return view.is_visible(target)
        ? fmt::format("{} is {} as before", to_text(target), terrain)
        : fmt::format("you do not see {} now, so the effect is not known", to_text(target));
}

// Of m_command after it was carried out; empty when nothing is left to do
auto Command_batch::describe_building() const -> std::string
{
    const Build_command* const command = std::get_if<Build_command>(&m_command);
    const Unit* const          unit    = (command != nullptr) ? m_control.get_view()->find_own_unit(command->unit) : nullptr;
    if ((command != nullptr) && command->target.has_value()) {
        const Player_view&    view   = *m_control.get_view();
        const Tile_coordinate target = command->target.value();
        return fmt::format("{} is {} now", to_text(target), m_names.get_terrain_type(m_tiles.get_terrain_from_tile(view.known_terrain.terrain.get_terrain_tile(target))));
    }
    if ((unit == nullptr) || (unit->building == Building::none)) {
        return {};
    }
    return fmt::format("the {} is there after {} more turn{}", get_building_info(unit->building).name, unit->build_turns_left, (unit->build_turns_left == 1) ? "" : "s");
}

void Command_batch::on_step_done()
{
    const Player_view& view = *m_control.get_view();
    const Unit* const  unit = view.find_own_unit(m_steps->unit);
    ++m_steps->next;
    const std::size_t steps_left = m_steps->directions.size() - m_steps->next;
    const std::string dropped    = (steps_left > 0) ? fmt::format("; the last {} steps were not made", steps_left) : std::string{};
    if (unit == nullptr) {
        succeed(fmt::format("{} is lost{}", to_unit_text(m_steps->unit), dropped));
        return;
    }
    if (unit->location != m_steps->target) {
        succeed(fmt::format("attacked {}, {} stays at {}{}", to_text(m_steps->target), to_unit_text(unit->id), to_text(unit->location), dropped));
        return;
    }
    if (steps_left == 0) {
        succeed();
    }
}

// After the first steps of the unit; for the answer about many
void Command_batch::note_way(Goto_order& order, const unit_id_t unit_id) const
{
    const Unit* const unit = m_control.get_view()->find_own_unit(unit_id);
    if ((order.units.size() == 1) || (unit == nullptr) || !m_control.get_orders().get_move_to(unit_id).has_value()) {
        return;
    }
    const Game_state&            state = m_control.get_known_state();
    std::vector<Tile_coordinate> path;
    static_cast<void>(m_control.get_orders().find_way(m_tiles, state, unit_id, path));
    const Way_damage damage = get_way_damage(m_tiles, state, *unit, path);
    const int        turns = count_turns_left(m_tiles, state, *unit, path);
    order.min_turns      = (order.min_turns == 0) ? turns : std::min(order.min_turns, turns);
    order.max_turns      = std::max(order.max_turns, turns);
    order.max_damage      = std::max(order.max_damage, damage.max_damage);
    order.damaged_count  += (damage.max_damage > 0)      ? 1 : 0;
    order.may_stop_count += damage.stop_hex.has_value() ? 1 : 0;
}

auto Command_batch::describe_many_goto(const Goto_order& order) const -> std::string
{
    // Counted now: an order can have ended while the units after it took their steps
    int moving_count  = 0;
    int arrived_count = 0;
    int stopped_count = 0;
    int lost_count    = 0;
    for (const unit_id_t id : order.ordered) {
        const Unit* const unit = m_control.get_view()->find_own_unit(id);
        if (unit == nullptr) {
            ++lost_count;
        } else if (unit->location == order.find_nearest(id).value_or(order.target)) {
            ++arrived_count;
        } else if (m_control.get_orders().get_move_to(id).has_value()) {
            ++moving_count;
        } else {
            ++stopped_count;
        }
    }
    std::string text;
    const auto  add = [&text](const int count, const std::string& what) -> void {
        if (count > 0) {
            text += fmt::format("{}{} {}", text.empty() ? "" : ", ", count, what);
        }
    };
    if (m_control.get_known_state().known_terrain[m_control.get_view()->player].is_known(order.target)) {
        const std::string turns = (order.min_turns == order.max_turns) ? fmt::format("{}", order.max_turns) : fmt::format("{}-{}", order.min_turns, order.max_turns);
        add(moving_count, fmt::format("on the way with {} more turns", turns));
    } else {
        add(moving_count, "on the way, the hex is not explored");
    }
    add(arrived_count, "arrived");
    add(stopped_count, "stopped, see news");
    add(lost_count,    "lost");
    if (order.damaged_count > 0) {
        text += fmt::format("; terrain on the way can take hp of {}, up to {} of one", order.damaged_count, order.max_damage);
    }
    if (order.may_stop_count > 0) {
        text += fmt::format("; {} may stop before a hex that could destroy them", order.may_stop_count);
    }
    if (!order.nearest.empty()) {
        text += fmt::format("; {} cannot enter {} and go to the nearest hex that they can", order.nearest.size(), to_text(order.target));
    }
    const std::string refused = order.refused.get_text();
    return refused.empty() ? text : fmt::format("{}; not for{}", text, refused);
}

auto Command_batch::describe_goto(const Goto_order& order) const -> std::string
{
    const unit_id_t   unit_id = order.ordered.front();
    const Unit* const unit    = m_control.get_view()->find_own_unit(unit_id);
    if (unit == nullptr) {
        return fmt::format("{} is lost", to_unit_text(unit_id));
    }
    const std::optional<Tile_coordinate> nearest = order.find_nearest(unit_id);
    const std::string closed = nearest.has_value()
        ? fmt::format("; it cannot enter {} and goes to {}, the nearest hex that it can", to_text(order.target), to_text(nearest.value()))
        : std::string{};
    if (unit->location == nearest.value_or(order.target)) {
        return nearest.has_value() ? fmt::format("arrived at {}, the nearest hex to {} that it can enter", to_text(nearest.value()), to_text(order.target)) : std::string{"arrived"};
    }
    if (!m_control.get_orders().get_move_to(unit_id).has_value()) {
        return fmt::format("stopped at {}, see news", to_text(unit->location));
    }
    const Game_state&            state = m_control.get_known_state();
    std::vector<Tile_coordinate> path;
    static_cast<void>(m_control.get_orders().find_way(m_tiles, state, unit_id, path)); // an order without a way has ended
    const unit_id_t   blocker = m_control.get_orders().get_blocker(unit_id);
    const std::string rest    =
        describe_way_damage(get_way_damage(m_tiles, state, *unit, path), unit->hit_points) +
        ((blocker != no_unit_id) ? fmt::format(", waits for your {} in the next hex, which is on its way", to_unit_text(blocker)) : std::string{});
    if (!state.known_terrain[unit->player].is_known(order.target)) {
        return fmt::format(
            "at {}, goes on to {}, {} hexes away and not explored{}",
            to_text(unit->location), to_text(order.target), state.map.distance(unit->location, order.target), rest
        );
    }
    return fmt::format("at {}, {} hexes to go, {} more turns{}{}", to_text(unit->location), path.size(), count_turns_left(m_tiles, state, *unit, path), rest, closed);
}

void Command_batch::add_line(const std::string& text)
{
    m_text += fmt::format("{} {}\n", m_index + 1, text);
}

void Command_batch::succeed(const std::string& detail)
{
    add_line(detail.empty() ? std::string{"ok"} : fmt::format("ok: {}", detail));
    ++m_index;
    m_steps.reset();
}

void Command_batch::refuse(const std::string& reason)
{
    add_line(fmt::format("REFUSED {} {}", echo_text(m_commands[m_index]), reason));
    ++m_index;
    m_steps.reset();
}

void Command_batch::end(const std::string& reason)
{
    refuse(reason);
    const std::size_t rest = m_commands.size() - m_index;
    if (rest == 1) {
        m_text += fmt::format("{} not carried out\n", m_index + 1);
    } else if (rest > 1) {
        m_text += fmt::format("{}-{} not carried out\n", m_index + 1, m_commands.size());
    }
    m_goto.reset();
    m_unit_list.reset();
    m_request    = no_request;
    m_is_telling = false;
    m_running    = false;
}

auto Command_batch::find_unit(const std::string_view text, unit_id_t& out_unit) const -> std::optional<Parse_error>
{
    const std::optional<unit_id_t> id = parse_unit(text);
    if (!id.has_value()) {
        return Parse_error{.error = Tool_error::bad_unit, .values = echo_text(text)};
    }
    out_unit = id.value();
    const Player_view& view = *m_control.get_view();
    if (view.find_own_unit(out_unit) != nullptr) {
        return std::nullopt;
    }
    const Enemy_unit* const enemy = view.find_enemy_unit(out_unit);
    return (enemy != nullptr)
        ? Parse_error{.error = Tool_error::enemy_unit,   .values = fmt::format("{} belongs to {}", to_unit_text(out_unit), to_player_text(enemy->player))}
        : Parse_error{.error = Tool_error::unknown_unit, .values = to_unit_text(out_unit)};
}

auto Command_batch::parse_steps(const std::vector<std::string_view>& words) const -> Parsed_command
{
    Steps                            steps;
    const std::optional<Parse_error> unit_error = find_unit(words[1], steps.unit);
    if (unit_error.has_value()) {
        return unit_error.value();
    }
    const Unit& unit = *m_control.get_view()->find_own_unit(steps.unit);
    for (std::size_t i = 2; i < words.size(); ++i) {
        const std::optional<direction_t> direction = parse_direction(words[i]);
        if (!direction.has_value()) {
            return Parse_error{.error = Tool_error::bad_direction, .values = echo_text(words[i])};
        }
        steps.directions.push_back(direction.value());
    }
    // The words say which of the two is meant, and the rules tell when the unit is in the other state
    const bool is_unload = words[0] == "unload";
    if (is_unload != (unit.carrier != no_unit_id)) {
        const Tile_coordinate target = m_control.get_known_state().map.neighbor(unit.location, steps.directions.front());
        return is_unload
            ? Parsed_command{Game_command{Unload_command{.unit = unit.id, .target = target}}}
            : Parsed_command{Game_command{Move_command  {.unit = unit.id, .target = target}}};
    }
    return steps;
}

auto Command_batch::parse_map_hex(const std::string_view text, Tile_coordinate& out_hex) const -> std::optional<Parse_error>
{
    const std::optional<Tile_coordinate> hex = parse_hex(text);
    if (!hex.has_value()) {
        return Parse_error{.error = Tool_error::bad_hex, .values = echo_text(text)};
    }
    const Map& map = m_control.get_known_state().map;
    if (!map.contains(hex.value())) {
        return Parse_error{.error = Tool_error::hex_not_on_map, .values = fmt::format("{} on a map of {}x{}", to_text(hex.value()), map.width(), map.height())};
    }
    out_hex = hex.value();
    return std::nullopt;
}

// fire
auto Command_batch::parse_target(const std::vector<std::string_view>& words) const -> Parsed_command
{
    Ranged_attack_command      command;
    std::optional<Parse_error> error = find_unit(words[1], command.unit);
    if (!error.has_value()) {
        error = parse_map_hex(words[2], command.target);
    }
    return error.has_value() ? Parsed_command{error.value()} : Parsed_command{Game_command{command}};
}

// The units that can go do so also when others of the list can not
auto Command_batch::parse_goto(const std::vector<std::string_view>& words, const Fuel_rule fuel_rule) const -> Parsed_command
{
    Goto_order                 order{.fuel_rule = fuel_rule};
    std::optional<Parse_error> first_error;
    for (std::size_t i = 1; (i + 1) < words.size(); ++i) {
        if (parse_hex(words[i]).has_value() && parse_hex(words.back()).has_value()) {
            return Parse_error{.error = Tool_error::extra_argument, .values = "one hex, the last word"};
        }
        unit_id_t                  unit  = no_unit_id;
        std::optional<Parse_error> error = find_unit(words[i], unit);
        if (error.has_value()) {
            order.refused.add(echo_text(words[i]), get_name(error->error));
            if (!first_error.has_value()) {
                first_error = std::move(error);
            }
        } else if (std::find(order.units.begin(), order.units.end(), unit) == order.units.end()) {
            order.units.push_back(unit);
        }
    }
    if (order.units.empty()) {
        return first_error.value();
    }
    const std::optional<Parse_error> hex_error = parse_map_hex(words.back(), order.target);
    return hex_error.has_value() ? Parsed_command{hex_error.value()} : Parsed_command{std::move(order)};
}

auto Command_batch::parse_production(const std::vector<std::string_view>& words, const std::string_view rest) const -> Parsed_command
{
    Set_production_command           command;
    const std::optional<Parse_error> unit_error = find_unit(words[1], command.city);
    if (unit_error.has_value()) {
        return unit_error.value();
    }
    if (rest == "none") {
        const Unit& city = *m_control.get_view()->find_own_unit(command.city);
        if (is_city(m_tiles, city) && m_agent_orders.can_make_something(city)) {
            return Parse_error{.error = Tool_error::city_must_produce, .values = to_unit_text(command.city)};
        }
        return Game_command{command};
    }
    switch (m_names.find_product(m_tiles, rest, command.type)) {
        case Type_match::one:     return Game_command{command};
        case Type_match::several: return Parse_error{.error = Tool_error::ambiguous_type, .values = echo_text(rest)};
        default:                  return Parse_error{.error = Tool_error::unknown_type,   .values = echo_text(rest)};
    }
}

// The units that can be used get it also when others of the list can not
auto Command_batch::parse_pause(const std::vector<std::string_view>& words, const Pause_kind kind) const -> Parsed_command
{
    Pause_order                order{.kind = kind, .units = {}, .refused = {}};
    std::optional<Parse_error> first_error;
    for (std::size_t i = 1; i < words.size(); ++i) {
        unit_id_t                  unit  = no_unit_id;
        std::optional<Parse_error> error = find_unit(words[i], unit);
        if (!error.has_value() && is_city(m_tiles, *m_control.get_view()->find_own_unit(unit))) {
            if (kind == Pause_kind::sentry) {
                error = Parse_error{.error = Tool_error::not_for_city, .values = to_unit_text(unit)};
            } else if (m_agent_orders.can_make_something(*m_control.get_view()->find_own_unit(unit))) {
                error = Parse_error{.error = Tool_error::city_must_produce, .values = to_unit_text(unit)};
            }
        }
        if (!error.has_value()) {
            order.units.push_back(unit);
            continue;
        }
        order.refused.add(echo_text(words[i]), get_name(error->error));
        if (!first_error.has_value()) {
            first_error = std::move(error);
        }
    }
    return order.units.empty() ? Parsed_command{first_error.value()} : Parsed_command{std::move(order)};
}

auto Command_batch::parse_unit_list(const std::vector<std::string_view>& words, const Unit_action action) const -> Parsed_command
{
    Unit_list_order            order{.action = action};
    std::optional<Parse_error> first_error;
    for (std::size_t i = 1; i < words.size(); ++i) {
        unit_id_t                  unit  = no_unit_id;
        std::optional<Parse_error> error = find_unit(words[i], unit);
        if (!error.has_value()) {
            if (std::find(order.units.begin(), order.units.end(), unit) == order.units.end()) {
                order.units.push_back(unit);
            }
            continue;
        }
        order.refused.add(echo_text(words[i]), get_name(error->error));
        if (!first_error.has_value()) {
            first_error = std::move(error);
        }
    }
    if (order.units.empty()) {
        return first_error.value();
    }
    if (first_error.has_value()) {
        order.first_refusal = describe_error(first_error->error, first_error->values);
    }
    return order;
}

auto Command_batch::parse_build(const std::vector<std::string_view>& words) const -> Parsed_command
{
    Build_command                    command;
    const std::optional<Parse_error> unit_error = find_unit(words[1], command.unit);
    if (unit_error.has_value()) {
        return unit_error.value();
    }
    if (words.size() > 3) {
        const std::optional<direction_t> direction = parse_direction(words[3]);
        if (!direction.has_value()) {
            return Parse_error{.error = Tool_error::bad_direction, .values = echo_text(words[3])};
        }
        const Unit& unit = *m_control.get_view()->find_own_unit(command.unit);
        command.target   = m_control.get_known_state().map.neighbor(unit.location, direction.value());
    }
    for (const Building_info& info : get_buildings()) {
        if (words[2] == info.name) {
            command.building = info.building;
            return Game_command{command};
        }
    }
    return Parse_error{.error = Tool_error::unknown_building, .values = echo_text(words[2])};
}

auto Command_batch::parse_tell(const std::vector<std::string_view>& words, std::string_view rest) const -> Parsed_command
{
    const Player_view&       view     = *m_control.get_view();
    const std::optional<int> receiver = (words[1] == "all") ? std::optional<int>{no_player} : parse_player(words[1]);
    if (!receiver.has_value() || (receiver.value() >= static_cast<int>(view.players.size())) || (receiver.value() == view.player)) {
        return Parse_error{.error = Tool_error::bad_player, .values = echo_text(words[1])};
    }
    if ((rest.size() >= 2) && (rest.front() == '"') && (rest.back() == '"')) {
        rest = rest.substr(1, rest.size() - 2);
    }
    if (!is_valid_player_message(rest)) {
        return Parse_error{.error = Tool_error::bad_message, .values = fmt::format("{} characters", count_characters(rest))};
    }
    return Tell_order{.receiver = receiver.value(), .text = std::string{rest}};
}

// Quotes around the name are not part of it
auto Command_batch::parse_name(std::string_view text, std::string& out_name) const -> std::optional<Parse_error>
{
    if ((text.size() >= 2) && (text.front() == '"') && (text.back() == '"')) {
        text = text.substr(1, text.size() - 2);
    }
    if (text.size() > static_cast<std::size_t>(max_name_length)) {
        return Parse_error{.error = Tool_error::bad_name, .values = fmt::format("{} bytes", text.size())};
    }
    if (!is_valid_player_name(text)) {
        return Parse_error{.error = Tool_error::bad_name, .values = echo_text(text)};
    }
    out_name = text;
    return std::nullopt;
}

auto Command_batch::parse(const std::string_view text) const -> Parsed_command
{
    const std::vector<std::string_view> words = split(text);
    const Command_form* const           form  = words.empty() ? nullptr : find_form(words[0]);
    if (form == nullptr) {
        return Parse_error{.error = Tool_error::unknown_command, .values = {}};
    }
    if (words.size() < form->min_word_count) {
        return Parse_error{.error = Tool_error::missing_argument, .values = fmt::format("the form is {}", form->form)};
    }
    if (words.size() > form->max_word_count) {
        return Parse_error{.error = Tool_error::extra_argument, .values = fmt::format("the form is {}", form->form)};
    }
    switch (form->keyword) {
        case Keyword::move:
        case Keyword::unload:    return parse_steps(words);
        case Keyword::go_to:     return parse_goto(words, Fuel_rule::keep_way_back);
        case Keyword::go_to_for_good: return parse_goto(words, Fuel_rule::may_be_lost);
        case Keyword::fire:      return parse_target(words);
        case Keyword::produce:   return parse_production(words, get_rest(text, 2));
        case Keyword::hide:      return parse_unit_list(words, Unit_action::hide);
        case Keyword::surface:   return parse_unit_list(words, Unit_action::surface);
        case Keyword::disband:   return parse_unit_list(words, Unit_action::disband);
        case Keyword::build:     return parse_build(words);
        case Keyword::skip:      return parse_pause(words, Pause_kind::skip);
        case Keyword::sentry:    return parse_pause(words, Pause_kind::sentry);
        case Keyword::tell:      return parse_tell(words, get_rest(text, 2));
        case Keyword::end_round: return Game_command{End_round_command{}};
        case Keyword::resign:    return Game_command{Resign_command{}};
        default:                 break;
    }
    unit_id_t                        unit       = no_unit_id;
    const std::optional<Parse_error> unit_error = find_unit(words[1], unit);
    if (unit_error.has_value()) {
        return unit_error.value();
    }
    if (form->keyword == Keyword::cancel) {
        return Cancel_order{.unit = unit};
    }
    if (form->keyword == Keyword::load) {
        unit_id_t                        cargo       = no_unit_id;
        const std::optional<Parse_error> cargo_error = find_unit(words[2], cargo);
        return cargo_error.has_value() ? Parsed_command{cargo_error.value()} : Parsed_command{Game_command{Load_command{.carrier = unit, .unit = cargo}}};
    }
    std::string name;
    if (words.size() > 2) {
        const std::optional<Parse_error> name_error = parse_name(get_rest(text, 2), name);
        if (name_error.has_value()) {
            return name_error.value();
        }
    }
    return (form->keyword == Keyword::rename)
        ? Parsed_command{Game_command{Rename_city_command{.city = unit, .name = name}}}
        : Parsed_command{Game_command{Capture_command    {.unit = unit, .name = name}}};
}

} // namespace power_deluxe
