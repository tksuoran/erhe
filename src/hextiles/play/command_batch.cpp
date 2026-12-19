#include "command_batch.hpp"

#include "agent_format.hpp"
#include "agent_orders.hpp"
#include "game_state.hpp"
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

namespace hextiles {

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
    capture,
    produce,
    fire,
    load,
    unload,
    skip,
    sentry,
    rename,
    cancel,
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
    {Keyword::go_to,     "goto",      3, 3,         "goto <unit> <x,y>"},
    {Keyword::capture,   "capture",   2, any_count, "capture <unit> [name]"},
    {Keyword::produce,   "produce",   3, any_count, "produce <city> <type>"},
    {Keyword::fire,      "fire",      3, 3,         "fire <unit> <x,y>"},
    {Keyword::load,      "load",      3, 3,         "load <carrier> <unit>"},
    {Keyword::unload,    "unload",    3, any_count, "unload <unit> <direction> [more directions]"},
    {Keyword::skip,      "skip",      2, any_count, "skip <unit> [more units]"},
    {Keyword::sentry,    "sentry",    2, any_count, "sentry <unit> [more units]"},
    {Keyword::rename,    "rename",    3, any_count, "rename <city> <name>"},
    {Keyword::cancel,    "cancel",    2, 2,         "cancel <unit>"},
    {Keyword::end_round, "end_round", 1, 1,         "end_round"},
    {Keyword::resign,    "resign",    1, 1,         "resign"}
};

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

Command_batch::Command_batch(const Tiles& tiles, const Agent_names& names, Player_control& control, Agent_orders& agent_orders)
    : m_tiles       {tiles}
    , m_names       {names}
    , m_control     {control}
    , m_agent_orders{agent_orders}
{
}

auto Command_batch::get_command_formats() -> std::string
{
    return fmt::format(
        "move u7 N NE: steps to neighbor hexes. A step into a hex with an enemy, also an unseen one, attacks; the attacker stays where it is\n"
        "goto u7 34,12: walks there around other units and never attacks; goes on by itself at the start of your next rounds. "
            "It goes around terrain that takes hp when that way is not much longer. "
            "It stops when an enemy comes next to it, the way is blocked or the terrain of the next hex could destroy it, and the news tell it; move still goes there. "
            "The hex can be far away and not explored: the unit explores on its way there, "
            "in as many rounds as it takes, and stops when it can come no nearer\n"
        "capture u7 [name]: u7 stands on city terrain without a city, becomes the city and is gone as a unit\n"
        "produce u3 Panzer: the city builds this type again and again; another type replaces it\n"
        "fire u7 34,12: one ranged shot at a hex with a seen enemy\n"
        "load u9 u7: carrier u9 takes u7 from its hex or a neighbor hex\n"
        "unload u7 SE: u7 leaves its carrier; further directions are moves\n"
        "skip u7 u9 u12: these units do nothing more in this round; not for cities\n"
        "sentry u7 u9: these stay where they are, also in the next rounds, until one wakes: when an enemy comes into sight within "
            "{} hexes or when it is damaged. cancel wakes one too. The news tell it, and it needs an order again\n"
        "cancel u7: forgets its goto or sentry; it needs an order again\n"
        "rename u3 Rome\n"
        "end_round: ends your round, and your turn when it was the last round; refused while a unit needs an order or a city makes nothing\n"
        "resign: gives up the game, also outside your turn\n",
        sentry_wake_distance
    );
}

void Command_batch::start(const std::span<const std::string> commands)
{
    const Player_view* const view = m_control.get_view();
    m_commands.assign(commands.begin(), commands.end());
    m_index   = 0;
    m_running = true;
    m_turn    = (view != nullptr) ? view->turn : 0;
    m_request = no_request;
    m_text.clear();
    m_steps.reset();
    m_goto .reset();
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
        const bool is_waiting = (m_request != no_request) || m_goto.has_value();
        if (is_waiting && !m_control.is_connected()) {
            end(describe_error(Tool_error::connection_lost));
            return;
        }
        if (m_request != no_request) {
            m_request = no_request;
            on_answer(m_control.get_last_answer().result);
            continue;
        }
        if (m_goto.has_value()) {
            const Goto_order order = m_goto.value();
            m_goto.reset();
            finish_goto(order);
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

auto Command_batch::begin() -> Progress
{
    const std::optional<Tool_error> end_error = find_end();
    if (end_error.has_value()) {
        end(describe_error(end_error.value()));
        return Progress::go_on;
    }
    const bool is_turn   = m_control.is_own_turn() && (m_control.get_view()->turn == m_turn); // a later turn can have begun since
    const bool is_resign = split(m_commands[m_index]) == std::vector<std::string_view>{"resign"};
    if (!is_turn && !is_resign) {
        end(describe_error((m_index == 0) ? Tool_error::not_your_turn : Tool_error::turn_over));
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
    if (const Goto_order* const order = std::get_if<Goto_order>(&parsed)) {
        return begin_goto(*order);
    }
    if (const Pause_order* const pause = std::get_if<Pause_order>(&parsed)) {
        for (const unit_id_t unit : pause->units) {
            if (pause->kind == Pause_kind::skip) {
                m_agent_orders.skip(unit);
            } else {
                m_agent_orders.set_sentry(unit);
            }
        }
        succeed(pause->refused.empty() ? std::string{} : fmt::format("but not for{}", pause->refused));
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

auto Command_batch::begin_goto(const Goto_order& order) -> Progress
{
    m_goto = order;
    const Path_result result = m_control.order_move_toward(order.unit, order.target);
    if (result != Path_result::ok) {
        m_goto.reset();
        refuse(describe_error(get_error(result), fmt::format("{} to {}", to_unit_text(order.unit), to_text(order.target))));
    }
    return Progress::go_on;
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
            } else if constexpr (std::is_same_v<Command, Load_command>) {
                m_agent_orders.add_order(concrete_command.carrier);
                m_agent_orders.add_order(concrete_command.unit);
            }
        },
        command
    );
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
    const Unit& unit = *m_control.get_view()->find_own_unit(m_steps->unit);
    m_steps->target = m_control.get_known_state().map.neighbor(unit.location, m_steps->directions[m_steps->next]);
    if ((unit.carrier != no_unit_id) && (m_steps->next == 0)) {
        return send(Unload_command{.unit = unit.id, .target = m_steps->target});
    }
    return send(Move_command{.unit = unit.id, .target = m_steps->target});
}

void Command_batch::on_answer(const Command_result result)
{
    if (result != Command_result::ok) {
        const std::string reason = describe_refusal(m_tiles, m_names, m_control.get_known_state(), m_control.get_view()->player, m_command, result);
        const bool        is_late_step = m_steps.has_value() && (m_steps->next > 0);
        refuse(is_late_step ? fmt::format("step {}, {} steps were made: {}", m_steps->next + 1, m_steps->next, reason) : reason);
        return;
    }
    add_orders(m_command);
    if (m_steps.has_value()) {
        on_step_done();
        return;
    }
    succeed();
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

void Command_batch::finish_goto(const Goto_order& order)
{
    m_agent_orders.add_order(order.unit);
    const Unit* const unit = m_control.get_view()->find_own_unit(order.unit);
    if (unit == nullptr) {
        succeed(fmt::format("{} is lost", to_unit_text(order.unit)));
        return;
    }
    if (unit->location == order.target) {
        succeed("arrived");
        return;
    }
    if (!m_control.get_orders().get_move_to(order.unit).has_value()) {
        succeed(fmt::format("stopped at {}, see news", to_text(unit->location)));
        return;
    }
    const Game_state&            state = m_control.get_known_state();
    std::vector<Tile_coordinate> path;
    static_cast<void>(m_control.get_orders().find_way(m_tiles, state, order.unit, path)); // an order without a way has ended
    const std::string damage = describe_way_damage(get_way_damage(m_tiles, state, *unit, path), unit->hit_points);
    if (!state.known_terrain[unit->player].is_known(order.target)) {
        succeed(
            fmt::format(
                "at {}, goes on to {}, {} hexes away and not explored{}",
                to_text(unit->location), to_text(order.target), state.map.distance(unit->location, order.target), damage
            )
        );
        return;
    }
    succeed(fmt::format("at {}, {} hexes to go, {} more rounds{}", to_text(unit->location), path.size(), std::max(1, count_rounds(m_tiles, state.map, *unit, path) - 1), damage));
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
    m_request = no_request;
    m_running = false;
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

// goto and fire
auto Command_batch::parse_target(const std::vector<std::string_view>& words) const -> Parsed_command
{
    unit_id_t                        unit_id    = no_unit_id;
    const std::optional<Parse_error> unit_error = find_unit(words[1], unit_id);
    if (unit_error.has_value()) {
        return unit_error.value();
    }
    const std::optional<Tile_coordinate> target = parse_hex(words[2]);
    if (!target.has_value()) {
        return Parse_error{.error = Tool_error::bad_hex, .values = echo_text(words[2])};
    }
    const Map& map = m_control.get_known_state().map;
    if (!map.contains(target.value())) {
        return Parse_error{.error = Tool_error::hex_not_on_map, .values = fmt::format("{} on a map of {}x{}", to_text(target.value()), map.width(), map.height())};
    }
    if (words[0] == "fire") {
        return Game_command{Ranged_attack_command{.unit = unit_id, .target = target.value()}};
    }
    const Unit& unit = *m_control.get_view()->find_own_unit(unit_id);
    if (is_city(m_tiles, unit) || (unit.carrier != no_unit_id)) {
        return Game_command{Move_command{.unit = unit_id, .target = target.value()}}; // the rules refuse it with the reason
    }
    return Goto_order{.unit = unit_id, .target = target.value()};
}

auto Command_batch::parse_production(const std::vector<std::string_view>& words, const std::string_view rest) const -> Parsed_command
{
    Set_production_command           command;
    const std::optional<Parse_error> unit_error = find_unit(words[1], command.city);
    if (unit_error.has_value()) {
        return unit_error.value();
    }
    if (rest == "none") {
        if (is_city(m_tiles, *m_control.get_view()->find_own_unit(command.city)) && m_agent_orders.can_make_something()) {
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
            } else if (m_agent_orders.can_make_something()) {
                error = Parse_error{.error = Tool_error::city_must_produce, .values = to_unit_text(unit)};
            }
        }
        if (!error.has_value()) {
            order.units.push_back(unit);
            continue;
        }
        order.refused += fmt::format(" {} ({})", echo_text(words[i]), get_name(error->error));
        if (!first_error.has_value()) {
            first_error = std::move(error);
        }
    }
    return order.units.empty() ? Parsed_command{first_error.value()} : Parsed_command{std::move(order)};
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
        case Keyword::go_to:
        case Keyword::fire:      return parse_target(words);
        case Keyword::produce:   return parse_production(words, get_rest(text, 2));
        case Keyword::skip:      return parse_pause(words, Pause_kind::skip);
        case Keyword::sentry:    return parse_pause(words, Pause_kind::sentry);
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

} // namespace hextiles
