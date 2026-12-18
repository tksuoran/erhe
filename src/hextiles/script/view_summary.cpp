#include "script/view_summary.hpp"

#include "game/game.hpp"
#include "player_control.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <nlohmann/json.hpp>

#include <optional>

namespace hextiles {

namespace {

[[nodiscard]] auto c_str(const Neighbor_use use) -> const char*
{
    switch (use) {
        case Neighbor_use::move:   return "move";
        case Neighbor_use::unload: return "unload";
        case Neighbor_use::attack: return "attack";
        default:                   return "none";
    }
}

[[nodiscard]] auto to_json(const Tile_coordinate position) -> nlohmann::json
{
    return nlohmann::json::array({position.x, position.y});
}

[[nodiscard]] auto to_json(const Tiles& tiles, const Unit_orders& orders, const Unit& unit) -> nlohmann::json
{
    const std::optional<Tile_coordinate> move_to = orders.get_move_to(unit.id);
    return nlohmann::json{
        {"id",                  unit.id},
        {"type",                tiles.get_unit_type(unit.type).name},
        {"is_city",             is_city(tiles, unit)},
        {"location",            to_json(unit.location)},
        {"hit_points",          unit.hit_points},
        {"move_points",         unit.move_points},
        {"carrier",             unit.carrier},
        {"name",                unit.name},
        {"production",          (unit.production == Unit_none) ? std::string{} : tiles.get_unit_type(unit.production).name},
        {"production_progress", unit.production_progress},
        {"is_waiting",          orders.is_waiting(unit.id)},
        {"is_on_sentry",        orders.is_on_sentry(unit.id)},
        {"move_to",             move_to.has_value() ? to_json(move_to.value()) : nlohmann::json{}}
    };
}

void add_view(const Tiles& tiles, const Player_control& control, const Player_view& view, nlohmann::json& summary)
{
    summary["player"]         = view.player;
    summary["turn"]           = view.turn;
    summary["round"]          = view.round;
    summary["current_player"] = view.current_player;
    summary["winner"]         = view.winner;
    summary["technology"]     = view.technology;
    summary["map"]            = nlohmann::json::array({view.known_terrain.terrain.width(), view.known_terrain.terrain.height()});

    summary["players"] = nlohmann::json::array();
    for (const Public_player& player : view.players) {
        summary["players"].push_back(nlohmann::json{{"name", player.name}, {"eliminated", player.eliminated}});
    }
    summary["own_units"] = nlohmann::json::array();
    for (const Unit& unit : view.own_units) {
        summary["own_units"].push_back(to_json(tiles, control.get_orders(), unit));
    }
    summary["enemy_units"] = nlohmann::json::array();
    for (const Enemy_unit& unit : view.enemy_units) {
        summary["enemy_units"].push_back(
            nlohmann::json{
                {"id",       unit.id},
                {"player",   unit.player},
                {"type",     tiles.get_unit_type(unit.type).name},
                {"location", to_json(unit.location)}
            }
        );
    }

    // Known city terrain without a city unit, also when it is out of sight now
    summary["free_cities"] = nlohmann::json::array();
    int known_count   = 0;
    int visible_count = 0;
    view.known_terrain.terrain.for_each_tile(
        [&](const Tile_coordinate position) -> void {
            visible_count += view.is_visible(position) ? 1 : 0;
            if (!view.known_terrain.is_known(position)) {
                return;
            }
            ++known_count;
            const Game_state& state = control.get_known_state();
            if (is_city_terrain(tiles, state.map, position) && (find_city_unit(tiles, state, position) == nullptr)) {
                summary["free_cities"].push_back(to_json(position));
            }
        }
    );
    summary["known_hex_count"]   = known_count;
    summary["visible_hex_count"] = visible_count;
}

}

auto make_view_summary(const Tiles& tiles, Game& game) -> nlohmann::json
{
    const Player_control& control = game.get_control();
    const Session* const  session = game.get_session();
    nlohmann::json        summary;
    summary["state"]       = (session != nullptr) ? c_str(session->get_session_state()) : "none";
    summary["lobby"]       = (session != nullptr) ? nlohmann::json(session->get_lobby().player_names) : nlohmann::json::array();
    summary["is_own_turn"] = control.is_own_turn();
    summary["message"]     = control.get_message();
    summary["away_players"] = nlohmann::json::array();
    if (session != nullptr) {
        for (const int player : session->get_away_players()) {
            summary["away_players"].push_back(player);
        }
    }
    if (game.get_client_session() != nullptr) {
        summary["end"]     = c_str(game.get_client_session()->get_end());
        summary["refusal"] = c_str(game.get_client_session()->get_refusal());
    }

    const std::optional<Tile_coordinate> selected_hex  = control.get_selected_hex();
    const Unit* const                    selected_unit = control.get_selected_unit();
    summary["selected_hex"]  = selected_hex.has_value() ? to_json(selected_hex.value()) : nlohmann::json{};
    summary["selected_unit"] = (selected_unit != nullptr) ? selected_unit->id : no_unit_id;
    summary["waiting_count"] = control.get_waiting_count();
    summary["neighbors"]     = nlohmann::json::array();
    for (const Neighbor_hex& neighbor : control.get_neighbors()) {
        summary["neighbors"].push_back(nlohmann::json{{"location", to_json(neighbor.position)}, {"use", c_str(neighbor.use)}});
    }
    summary["reports"]          = nlohmann::json::array();
    summary["new_report_count"] = control.get_reports().get_new_count();
    for (const Report& report : control.get_reports().get_reports()) {
        summary["reports"].push_back(nlohmann::json{{"turn", report.turn}, {"text", report.text}});
    }
    if (control.get_view() != nullptr) {
        add_view(tiles, control, *control.get_view(), summary);
    }
    return summary;
}

} // namespace hextiles
