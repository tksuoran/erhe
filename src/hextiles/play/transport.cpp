#include "transport.hpp"

#include "cargo.hpp"
#include "movement.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <span>
#include <utility>

namespace hextiles {

namespace {

constexpr int max_idle_rounds   = 3;  // who stands in the way can leave in this time
constexpr int max_refused_count = 8;
constexpr int extra_rounds      = 12; // and three times what the plan takes
constexpr int max_attempts      = 8;  // changes of the phase before one command

}

auto c_str(const Transport_wait wait) -> const char*
{
    switch (wait) {
        case Transport_wait::none:                      return "It goes on";
        case Transport_wait::units_on_their_way:        return "Units are on their way";
        case Transport_wait::carrier_on_its_way:        return "The carrier is on its way";
        case Transport_wait::loading_limit:             return "The carrier can not load or unload more in this round";
        case Transport_wait::refueling:                 return "It takes fuel";
        case Transport_wait::place_taken:               return "An own unit is in the way";
        case Transport_wait::landed_units_on_their_way: return "The units are ashore and on their way";
        default:                                        return "?";
    }
}

auto c_str(const Transport_end end) -> const char*
{
    switch (end) {
        case Transport_end::none:           return "It goes on";
        case Transport_end::arrived:        return "The units have arrived";
        case Transport_end::units_lost:     return "The units are lost";
        case Transport_end::carrier_lost:   return "The carrier is lost";
        case Transport_end::closed:         return "The way is closed";
        case Transport_end::way_blocked:    return "Other units are in the way";
        case Transport_end::takes_too_long: return "It takes too long";
        default:                            return "?";
    }
}

Transport::Transport(
    const Tiles&                  tiles,
    const unit_id_t               carrier,
    const std::vector<unit_id_t>& units,
    const Tile_coordinate         target,
    const double                  max_risk,
    const Landed_units            landed_units
)
    : m_tiles       {tiles}
    , m_carrier     {carrier}
    , m_target      {target}
    , m_max_risk    {max_risk}
    , m_landed_units{landed_units}
{
    for (const unit_id_t unit : units) {
        m_members.push_back(Member{.unit = unit});
    }
}

auto Transport::get_end() const -> Transport_end
{
    return m_end;
}

auto Transport::get_obstacle() const -> Transport_obstacle
{
    return m_obstacle;
}

auto Transport::get_text() const -> std::string
{
    return
        (m_end == Transport_end::closed) ? c_str(m_obstacle) :
        (m_end != Transport_end::none)   ? c_str(m_end)      :
                                           c_str(m_wait);
}

auto Transport::get_plan() const -> const Transport_plan&
{
    return m_plan;
}

auto Transport::get_left_behind() const -> const std::vector<unit_id_t>&
{
    return m_left_behind;
}

auto Transport::needs_carrier() const -> bool
{
    return (m_end == Transport_end::none) && (m_phase != Phase::done);
}

auto Transport::has_member(const unit_id_t unit) const -> bool
{
    return std::any_of(m_members.begin(), m_members.end(), [unit](const Member& member) -> bool { return member.unit == unit; });
}

auto Transport::find_unit(const Game_state& state, const unit_id_t id) const -> const Unit*
{
    const Unit* const unit = state.find_unit(id);
    return ((unit != nullptr) && (unit->player == m_player) && !is_city(m_tiles, *unit)) ? unit : nullptr;
}

auto Transport::count(const Member_state state) const -> int
{
    return static_cast<int>(std::count_if(m_members.begin(), m_members.end(), [state](const Member& member) -> bool { return member.state == state; }));
}

auto Transport::give(const Game_command& command, const Tile_coordinate hex, Transport_step& out_step) -> bool
{
    out_step.command = command;
    m_command_hex    = hex;
    m_has_acted      = true;
    m_wait           = Transport_wait::none;
    return true;
}

auto Transport::wait_for(const Transport_wait wait, Transport_step& out_step) -> bool
{
    out_step.wait = wait;
    return true;
}

void Transport::clear_paths()
{
    m_carrier_path.clear();
    m_carrier_path_revision = -1;
    for (Member& member : m_members) {
        member.path.clear();
        member.path_revision = -1;
        member.is_settled    = false;
    }
}

void Transport::on_refused(Transport_planner& planner)
{
    ++m_refused_count;
    planner.close_hex(m_command_hex);
    clear_paths();
}

void Transport::leave_behind(const Member_state state)
{
    for (const Member& member : m_members) {
        if (member.state == state) {
            m_left_behind.push_back(member.unit);
        }
    }
    std::erase_if(m_members, [state](const Member& member) -> bool { return member.state == state; });
}

void Transport::fail(const Game_state& state, const Transport_end end)
{
    if (m_failure == Transport_end::none) {
        m_failure = end;
    }
    leave_behind(Member_state::waiting);
    leave_behind(Member_state::aboard);
    finish(state);
}

// The carrier has nothing to carry any more
void Transport::finish(const Game_state& state)
{
    const Unit* const carrier = find_unit(state, m_carrier);
    const bool        is_out  =
        (carrier != nullptr) && (carrier->carrier == no_unit_id) && is_aircraft(m_tiles.get_unit_type(carrier->type)) &&
        !has_own_city(m_tiles, state, m_player, carrier->location);
    m_phase        = is_out ? Phase::going_home : Phase::done;
    m_is_refueling = false;
    m_carrier_path.clear();
}

void Transport::close(const Game_state& state, const Transport_obstacle obstacle)
{
    if (m_failure == Transport_end::none) {
        m_obstacle = obstacle;
    }
    fail(state, Transport_end::closed);
}

void Transport::update_members(const Game_state& state)
{
    for (std::size_t i = 0; i < m_members.size();) {
        Member&           member = m_members[i];
        const Unit* const unit   = state.find_unit(member.unit);
        const bool        exists = (unit != nullptr) && (unit->player == m_player);
        if (exists && is_city(m_tiles, *unit)) {
            m_has_arrived = m_has_arrived || (unit->location == m_target); // it has captured the target
        } else if (exists && (unit->carrier != no_unit_id) && (unit->carrier != m_carrier)) {
            m_left_behind.push_back(member.unit);
        } else if (exists) {
            member.state =
                (unit->carrier == m_carrier)           ? Member_state::aboard :
                (member.state == Member_state::aboard) ? Member_state::landed :
                                                         member.state;
            if ((member.state != Member_state::landed) || (m_landed_units == Landed_units::go_to_target)) {
                ++i;
                continue;
            }
            m_has_arrived = true; // for this transport
        }
        m_members.erase(m_members.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void Transport::start_round(const Game_state& state)
{
    const bool is_first = m_round_count == 0;
    m_turn  = state.turn;
    m_round = state.round;
    ++m_round_count;
    m_idle_rounds  = (is_first || m_has_acted || m_was_refueled) ? 0 : (m_idle_rounds + 1);
    m_has_acted    = false;
    m_was_refueled = false;
    m_must_plan    = true;
    clear_paths();
}

auto Transport::next(Transport_planner& planner) -> Transport_step
{
    Transport_step step;
    step.end = m_end;
    if (m_end != Transport_end::none) {
        return step;
    }
    const Game_state& state = planner.get_state();
    m_player = state.current_player;
    update_members(state);
    if ((state.turn != m_turn) || (state.round != m_round)) {
        start_round(state);
    }
    if ((m_phase != Phase::done) && (find_unit(state, m_carrier) == nullptr)) {
        fail(state, Transport_end::carrier_lost);
    }
    if (m_refused_count > max_refused_count) {
        fail(state, Transport_end::way_blocked);
        m_end = m_failure;
    }
    if ((m_round_limit > 0) && (m_round_count > m_round_limit)) {
        const bool is_second_time = m_failure != Transport_end::none;
        fail(state, Transport_end::takes_too_long);
        m_round_limit += extra_rounds; // for the way home
        m_end          = is_second_time ? m_failure : m_end;
    }
    if (m_end != Transport_end::none) {
        step.end = m_end;
        return step;
    }

    if (next_of_landed(planner, step) && step.command.has_value()) {
        return step;
    }
    const Transport_wait wait_of_landed = step.wait;
    step.wait = Transport_wait::none;
    if (next_of_carrier(planner, step)) {
        m_wait = step.wait;
        return step;
    }
    if (wait_of_landed != Transport_wait::none) {
        step.wait = wait_of_landed;
        m_wait    = step.wait;
        return step;
    }

    const bool is_beside = std::any_of(
        m_members.begin(), m_members.end(),
        [this, &planner, &state](const Member& member) -> bool {
            const Unit& unit = *find_unit(state, member.unit);
            return (unit.location == m_target) || ((state.map.distance(unit.location, m_target) == 1) && !planner.is_open(unit, m_target));
        }
    );
    m_end =
        (m_failure != Transport_end::none) ? m_failure                  :
        (m_has_arrived || is_beside)       ? Transport_end::arrived     :
        m_members.empty()                  ? Transport_end::units_lost  :
                                             Transport_end::way_blocked;
    step.end = m_end;
    return step;
}

auto Transport::move_member(Transport_planner& planner, Member& member, Transport_step& out_step) -> Move_result
{
    const Game_state& state     = planner.get_state();
    const Unit&       unit      = *find_unit(state, member.unit);
    const bool        is_landed = member.state == Member_state::landed;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (member.path.empty() || (member.path_revision != planner.get_revision())) {
            const Transport_planner::Place place =
                is_landed ? planner.find_way_to_target(unit, m_target, member.path) : planner.find_way_to_load(unit, m_plan.load_hex, member.path);
            member.path_revision = planner.get_revision();
            if (place.is_there) {
                return Move_result::there;
            }
            if (member.path.empty()) {
                return Move_result::stands;
            }
        }
        const Tile_coordinate next = member.path.front();
        if (!planner.is_open(unit, next)) {
            member.path.clear();
            continue;
        }
        if (unit.mode == Unit_mode::low) {
            static_cast<void>(give(Set_mode_command{.unit = unit.id, .mode = Unit_mode::normal}, unit.location, out_step));
            return Move_result::command;
        }
        if (unit.move_points < get_move_cost(m_tiles, state, unit, next)) {
            return Move_result::no_move_points;
        }
        member.path.erase(member.path.begin());
        static_cast<void>(give(Move_command{.unit = unit.id, .target = next}, next, out_step));
        return Move_result::command;
    }
    return Move_result::stands;
}

auto Transport::next_of_landed(Transport_planner& planner, Transport_step& out_step) -> bool
{
    bool is_on_its_way = false;
    for (Member& member : m_members) {
        if ((member.state != Member_state::landed) || member.is_settled) {
            continue;
        }
        const Move_result result = move_member(planner, member, out_step);
        if (result == Move_result::command) {
            for (Member& other : m_members) {
                other.is_settled = false;
            }
            return true;
        }
        member.is_settled = result != Move_result::no_move_points;
        is_on_its_way     = is_on_its_way || (result == Move_result::no_move_points);
    }
    return is_on_its_way && wait_for(Transport_wait::landed_units_on_their_way, out_step);
}

auto Transport::next_of_carrier(Transport_planner& planner, Transport_step& out_step) -> bool
{
    for (int attempt = 0; attempt < max_attempts; ++attempt) {
        bool has_step = false;
        switch (m_phase) {
            case Phase::gathering:  has_step = gather (planner, out_step); break;
            case Phase::carrying:   has_step = carry  (planner, out_step); break;
            case Phase::going_home: has_step = go_home(planner, out_step); break;
            default:                return false;
        }
        if (has_step) {
            return true;
        }
    }
    fail(planner.get_state(), Transport_end::way_blocked);
    m_phase = Phase::done;
    return false;
}

auto Transport::step_carrier(Transport_planner& planner, Transport_step& out_step) -> Move_result
{
    const Game_state&     state   = planner.get_state();
    const Unit&           carrier = *find_unit(state, m_carrier);
    const Tile_coordinate next    = m_carrier_path.front();
    if (!planner.is_open(carrier, next)) {
        m_carrier_path.clear();
        return Move_result::stands;
    }
    if (carrier.mode == Unit_mode::low) {
        static_cast<void>(give(Set_mode_command{.unit = carrier.id, .mode = Unit_mode::normal}, carrier.location, out_step));
        return Move_result::command;
    }
    if (carrier.move_points < get_move_cost(m_tiles, state, carrier, next)) {
        return Move_result::no_move_points;
    }
    m_carrier_path.erase(m_carrier_path.begin());
    static_cast<void>(give(Move_command{.unit = carrier.id, .target = next}, next, out_step));
    return Move_result::command;
}

// Leaves units behind that can not come to the carrier
auto Transport::leave_unreachable(Transport_planner& planner) -> bool
{
    const Transport_carrier carrier{.unit = m_carrier, .type = find_unit(planner.get_state(), m_carrier)->type};
    std::vector<unit_id_t>  left;
    for (const Member& member : m_members) {
        if (member.state != Member_state::waiting) {
            continue;
        }
        const Unit            unit  = *find_unit(planner.get_state(), member.unit);
        const Transport_plans plans = planner.plan_all(
            Transport_request{.units = std::span<const Unit>{&unit, 1}, .target = m_target, .carriers = std::span<const Transport_carrier>{&carrier, 1}, .max_risk = m_max_risk}
        );
        if (find_best(plans) == nullptr) {
            left.push_back(member.unit);
        }
    }
    const std::size_t waiting_count = static_cast<std::size_t>(count(Member_state::waiting));
    const bool        is_any_aboard = count(Member_state::aboard) > 0;
    if ((left.size() == waiting_count) && !is_any_aboard) {
        return false;
    }
    if (left.empty()) { // each one can go, but not together: the first one goes
        bool is_first = !is_any_aboard;
        for (const Member& member : m_members) {
            if (member.state == Member_state::waiting) {
                if (!is_first) {
                    left.push_back(member.unit);
                }
                is_first = false;
            }
        }
        if (left.empty()) {
            return false;
        }
    }
    std::erase_if(m_members, [&left](const Member& member) -> bool { return std::find(left.begin(), left.end(), member.unit) != left.end(); });
    m_left_behind.insert(m_left_behind.end(), left.begin(), left.end());
    return true;
}

auto Transport::make_plan(Transport_planner& planner) -> bool
{
    const Game_state& state = planner.get_state();
    m_units.clear();
    for (const Member& member : m_members) {
        if (member.state != Member_state::landed) {
            m_units.push_back(*find_unit(state, member.unit));
        }
    }
    m_carriers.assign(1, Transport_carrier{.unit = m_carrier, .type = find_unit(state, m_carrier)->type});
    Transport_request     request{.units = m_units, .target = m_target, .carriers = m_carriers, .max_risk = m_max_risk};
    const Transport_plans plans = planner.plan_all(request);
    const Transport_plan* best  = find_best(plans);
    if (best == nullptr) {
        m_obstacle = Transport_obstacle::none;
        for (const Transport_plan& plan : plans) {
            m_obstacle = std::max(m_obstacle, plan.obstacle);
        }
        return false;
    }
    if (m_round_limit > 0) { // it stays with the place to load when that is about as good
        request.load_hex = m_plan.load_hex;
        const Transport_plans       old_plans = planner.plan_all(request);
        const Transport_plan* const old_best  = find_best(old_plans);
        if ((old_best != nullptr) && (old_best->rounds <= (best->rounds + 1))) {
            m_plan = *old_best;
            return true;
        }
    }
    m_plan        = *best;
    m_round_limit = std::max(m_round_limit, m_round_count + (3 * m_plan.rounds) + extra_rounds);
    return true;
}

auto Transport::refuel(Transport_planner& planner, Transport_step& out_step) -> bool
{
    const Game_state& state   = planner.get_state();
    const Unit&       carrier = *find_unit(state, m_carrier);
    const Unit_type&  type    = m_tiles.get_unit_type(carrier.type);
    if (has_own_city(m_tiles, state, m_player, carrier.location)) {
        m_is_refueling = false;
        if (carrier.fuel < type.fuel) {
            m_was_refueled = true;
            return wait_for(Transport_wait::refueling, out_step);
        }
        close(state, Transport_obstacle::not_enough_fuel);
        return false;
    }
    if (is_aircraft(type) || !planner.find_way_home(carrier, m_carrier_path) || m_carrier_path.empty() || (static_cast<int>(m_carrier_path.size()) > carrier.fuel)) {
        close(state, Transport_obstacle::not_enough_fuel);
        return false;
    }
    m_is_refueling = true;
    switch (step_carrier(planner, out_step)) {
        case Move_result::command:        return true;
        case Move_result::no_move_points: return wait_for(Transport_wait::carrier_on_its_way, out_step);
        default: break;
    }
    if (m_idle_rounds >= max_idle_rounds) {
        fail(state, Transport_end::way_blocked);
        return false;
    }
    return wait_for(Transport_wait::place_taken, out_step);
}

auto Transport::gather(Transport_planner& planner, Transport_step& out_step) -> bool
{
    const Game_state& state = planner.get_state();
    if (count(Member_state::waiting) == 0) {
        m_phase = Phase::carrying;
        m_carrier_path.clear();
        return false;
    }
    const Unit&      carrier = *find_unit(state, m_carrier);
    const Unit_type& type    = m_tiles.get_unit_type(carrier.type);
    if (m_is_refueling) {
        if (carrier.fuel < type.fuel) {
            return refuel(planner, out_step);
        }
        m_is_refueling = false;
        m_carrier_path.clear();
    }
    if (m_must_plan) {
        while (!make_plan(planner)) {
            if (m_obstacle == Transport_obstacle::not_enough_fuel) {
                return refuel(planner, out_step);
            }
            if (!leave_unreachable(planner)) {
                if (count(Member_state::aboard) > 0) {
                    leave_behind(Member_state::waiting);
                    return false;
                }
                close(state, m_obstacle);
                return false;
            }
            if (count(Member_state::waiting) == 0) {
                return false;
            }
        }
        m_must_plan = false;
        m_obstacle  = Transport_obstacle::none;
    }

    // Who comes on this trip
    const bool loads_only_in_city = (type.flags & (1u << Unit_flags::bit_city_load)) != 0u;
    const bool can_load_here      = !loads_only_in_city || is_city_terrain(m_tiles, state.map, carrier.location);
    int        room               = type.cargo_space - carrier.cargo_used;
    int        trip_count         = 0;
    bool       is_at_limit        = false;
    bool       is_on_its_way      = false;
    for (Member& member : m_members) {
        if (member.state != Member_state::waiting) {
            continue;
        }
        const Unit& unit = *find_unit(state, member.unit);
        const int   size = get_cargo_size(m_tiles, unit);
        if (size > room) {
            continue;
        }
        room -= size;
        ++trip_count;
        if (can_load_here && (state.map.distance(unit.location, carrier.location) <= 1)) {
            if (carrier.loading_count < type.cargo_load_count_per_turn) {
                return give(Load_command{.carrier = carrier.id, .unit = unit.id}, unit.location, out_step);
            }
            is_at_limit = true;
            continue;
        }
        if (is_aircraft(m_tiles.get_unit_type(unit.type)) && (carrier.location != m_plan.load_hex)) {
            continue; // it would lose fuel beside the place
        }
        const Move_result result = move_member(planner, member, out_step);
        if (result == Move_result::command) {
            return true;
        }
        is_on_its_way = is_on_its_way || (result == Move_result::no_move_points);
    }
    if (trip_count == 0) {
        m_phase = Phase::carrying;
        m_carrier_path.clear();
        return false;
    }

    bool is_carrier_on_its_way = false;
    for (int attempt = 0; (attempt < 2) && (carrier.location != m_plan.load_hex); ++attempt) {
        if (m_carrier_path.empty() || (m_carrier_path_revision != planner.get_revision())) {
            const Transport_obstacle obstacle = planner.find_way_of_carrier(carrier, m_plan.load_hex, m_max_risk, m_carrier_path);
            m_carrier_path_revision = planner.get_revision();
            if (obstacle == Transport_obstacle::not_enough_fuel) {
                return refuel(planner, out_step);
            }
            if (obstacle == Transport_obstacle::too_dangerous) {
                close(state, obstacle);
                return false;
            }
            if (obstacle != Transport_obstacle::none) {
                break;
            }
        }
        const Move_result result = step_carrier(planner, out_step);
        if (result == Move_result::command) {
            return true;
        }
        if (result == Move_result::no_move_points) {
            is_carrier_on_its_way = true;
            break;
        }
    }
    if (m_idle_rounds >= max_idle_rounds) {
        if (count(Member_state::aboard) > 0) {
            leave_behind(Member_state::waiting);
        } else {
            fail(state, Transport_end::way_blocked);
        }
        return false;
    }
    return wait_for(
        is_at_limit           ? Transport_wait::loading_limit      :
        is_on_its_way         ? Transport_wait::units_on_their_way :
        is_carrier_on_its_way ? Transport_wait::carrier_on_its_way :
                                Transport_wait::place_taken,
        out_step
    );
}

auto Transport::move_waiting(Transport_planner& planner, Transport_step& out_step) -> bool
{
    for (Member& member : m_members) {
        if ((member.state != Member_state::waiting) || is_aircraft(m_tiles.get_unit_type(find_unit(planner.get_state(), member.unit)->type))) {
            continue;
        }
        if (move_member(planner, member, out_step) == Move_result::command) {
            return true;
        }
    }
    return false;
}

auto Transport::unload(Transport_planner& planner, const Unit& carrier, Transport_step& out_step) -> bool
{
    const Game_state& state = planner.get_state();
    const Unit_type&  type  = m_tiles.get_unit_type(carrier.type);
    Transport_wait    wait  = Transport_wait::place_taken;
    if (carrier.loading_count >= type.cargo_load_count_per_turn) {
        wait = Transport_wait::loading_limit;
    } else {
        for (const Unit& unit : m_units) {
            const std::optional<Tile_coordinate> landing = planner.find_landing(carrier, unit, m_target, m_max_risk);
            if (!landing.has_value()) {
                continue;
            }
            const Unit_type& info = m_tiles.get_unit_type(unit.type);
            if (is_aircraft(info) && (unit.fuel < std::min(info.fuel, planner.get_flight_fuel(unit, landing.value(), m_target).value_or(0)))) {
                wait           = Transport_wait::refueling;
                m_was_refueled = true;
                continue;
            }
            if (unit.move_points < get_move_cost(m_tiles, state, unit, landing.value())) {
                wait = Transport_wait::units_on_their_way;
                continue;
            }
            return give(Unload_command{.unit = unit.id, .target = landing.value()}, landing.value(), out_step);
        }
    }
    if (move_waiting(planner, out_step)) {
        return true;
    }
    if (is_aircraft(type) && !carrier.moved && !has_own_city(m_tiles, state, m_player, carrier.location)) {
        const std::optional<int> steps_home = planner.get_steps_home(carrier, carrier.location);
        if (steps_home.has_value() && ((carrier.fuel - 1) < std::max(1, steps_home.value()))) {
            close(state, Transport_obstacle::not_enough_fuel);
            return false;
        }
    }
    if (m_idle_rounds >= max_idle_rounds) {
        fail(state, Transport_end::way_blocked);
        return false;
    }
    return wait_for(wait, out_step);
}

auto Transport::carry(Transport_planner& planner, Transport_step& out_step) -> bool
{
    const Game_state& state = planner.get_state();
    m_units.clear();
    m_mates.clear();
    for (const Member& member : m_members) {
        if (member.state == Member_state::aboard) {
            m_units.push_back(*find_unit(state, member.unit));
        } else if ((member.state == Member_state::landed) && !member.is_settled) {
            m_mates.push_back(member.unit);
        }
    }
    if (m_units.empty()) {
        if (count(Member_state::waiting) > 0) {
            m_phase = Phase::gathering;
            m_carrier_path.clear();
        } else {
            finish(state);
        }
        return false;
    }
    const Unit&      carrier = *find_unit(state, m_carrier);
    const Unit_type& type    = m_tiles.get_unit_type(carrier.type);
    if (m_is_refueling) {
        if (carrier.fuel < type.fuel) {
            return refuel(planner, out_step);
        }
        m_is_refueling = false;
        m_carrier_path.clear();
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (m_carrier_path.empty() || (m_carrier_path_revision != planner.get_revision())) {
            const Transport_obstacle obstacle = planner.find_way_to_unload(carrier, m_units, m_target, m_max_risk, m_mates, m_plan.unload_hex, m_carrier_path);
            m_carrier_path_revision = planner.get_revision();
            if (obstacle == Transport_obstacle::not_enough_fuel) {
                return refuel(planner, out_step);
            }
            if (obstacle != Transport_obstacle::none) {
                if ((obstacle == Transport_obstacle::too_dangerous) || (m_idle_rounds >= max_idle_rounds)) {
                    close(state, obstacle);
                    return false;
                }
                break; // own units could leave
            }
            if (m_carrier_path.empty()) {
                return unload(planner, carrier, out_step);
            }
        }
        const Move_result result = step_carrier(planner, out_step);
        if (result == Move_result::command) {
            return true;
        }
        if (result == Move_result::no_move_points) {
            return move_waiting(planner, out_step) || wait_for(Transport_wait::carrier_on_its_way, out_step);
        }
    }
    return move_waiting(planner, out_step) || wait_for(Transport_wait::place_taken, out_step);
}

auto Transport::go_home(Transport_planner& planner, Transport_step& out_step) -> bool
{
    const Game_state& state   = planner.get_state();
    const Unit&       carrier = *find_unit(state, m_carrier);
    if ((carrier.carrier != no_unit_id) || has_own_city(m_tiles, state, m_player, carrier.location)) {
        m_phase = Phase::done;
        return false;
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (m_carrier_path.empty() || (m_carrier_path_revision != planner.get_revision())) {
            if (!planner.find_way_home(carrier, m_carrier_path) || m_carrier_path.empty()) {
                m_phase = Phase::done; // nobody can help it
                return false;
            }
            m_carrier_path_revision = planner.get_revision();
        }
        if ((m_carrier_path.size() == 1) && !has_own_city(m_tiles, state, m_player, m_carrier_path.front())) {
            for (const Unit& ship : state.units) {
                const Unit_type& type = m_tiles.get_unit_type(ship.type);
                if (
                    (ship.player == m_player) && (ship.location == m_carrier_path.front()) && (ship.id != carrier.id) && (ship.loading_count < type.cargo_load_count_per_turn) &&
                    ((type.cargo_types & m_tiles.get_unit_type(carrier.type).move_type_bits) != 0u) && ((ship.cargo_used + get_cargo_size(m_tiles, carrier)) <= type.cargo_space)
                ) {
                    return give(Load_command{.carrier = ship.id, .unit = carrier.id}, carrier.location, out_step);
                }
            }
            if (m_idle_rounds < max_idle_rounds) {
                return wait_for(Transport_wait::loading_limit, out_step);
            }
            m_phase = Phase::done; // there is no room any more
            return false;
        }
        const Move_result result = step_carrier(planner, out_step);
        if (result == Move_result::command) {
            return true;
        }
        if (result == Move_result::no_move_points) {
            return wait_for(Transport_wait::carrier_on_its_way, out_step);
        }
    }
    return wait_for(Transport_wait::place_taken, out_step);
}

} // namespace hextiles
