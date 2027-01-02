#include "script/view_summary.hpp"

#include "game/city_view.hpp"
#include "game/game.hpp"
#include "game/host_window.hpp"
#include "building.hpp"
#include "combat.hpp"
#include "fuel_range.hpp"
#include "manual.hpp"
#include "map_animation.hpp"
#include "map_sounds.hpp"
#include "map_window.hpp"
#include "oracle_explorer.hpp"
#include "page_window.hpp"
#include "player_control.hpp"
#include "replay_control.hpp"
#include "report.hpp"
#include "rule_helpers.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "touch_ui.hpp"
#include "game/unit_card.hpp"
#include "ui_scale.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_commands/commands.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace power_deluxe {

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

[[nodiscard]] auto c_str(const Odds_tone tone) -> const char*
{
    switch (tone) {
        case Odds_tone::good: return "good";
        case Odds_tone::bad:  return "bad";
        default:              return "neutral";
    }
}

[[nodiscard]] auto to_json(const Tile_coordinate position) -> nlohmann::json
{
    return nlohmann::json::array({position.x, position.y});
}

[[nodiscard]] auto to_json(const Sound& sound) -> nlohmann::json
{
    return nlohmann::json{{"effect", sound_effects[sound.effect].name}, {"sample_rate", sound.sample_rate}};
}

[[nodiscard]] auto make_sound_summary(Game& game) -> nlohmann::json
{
    const Map_sounds&          sounds = game.get_map_presenter().get_sounds();
    const std::optional<Sound> loop   = sounds.get_loop();
    const std::size_t          count  = sounds.get_played_count();
    nlohmann::json summary{
        {"is_on",        game.get_view_settings().sound == Sound_mode::on},
        {"volume",       game.get_view_settings().volume},
        {"device",       c_str(game.get_sound_state())},
        {"loop",         loop.has_value() ? to_json(loop.value()) : nlohmann::json{}},
        {"played_count", count},
        {"played",       nlohmann::json::array()}
    };
    for (std::size_t i = count - std::min(count, Map_sounds::history_size); i < count; ++i) {
        const Played_sound& played = sounds.get_played(i);
        nlohmann::json      entry  = to_json(played.sound);
        entry["is_loop"] = played.use == Sound_use::loop;
        entry["time"]    = played.time_s;
        summary["played"].push_back(std::move(entry));
    }
    return summary;
}

// The orders of a replay are nullptr
[[nodiscard]] auto to_json(const Tiles& tiles, const Unit_orders* const orders, const Unit& unit) -> nlohmann::json
{
    const std::optional<Tile_coordinate> move_to = (orders != nullptr) ? orders->get_move_to(unit.id) : std::nullopt;
    return nlohmann::json{
        {"id",                  unit.id},
        {"player",              unit.player},
        {"type",                tiles.get_unit_type(unit.type).name},
        {"is_city",             is_city(tiles, unit)},
        {"location",            to_json(unit.location)},
        {"hit_points",          unit.hit_points},
        {"move_points",         unit.move_points},
        {"fuel",                unit.fuel},
        {"is_low",              unit.mode == Unit_mode::low},
        {"building",            (unit.building == Building::none) ? std::string{} : std::string{get_building_info(unit.building).name}},
        {"build_turns_left",   unit.build_turns_left},
        {"ammunition",          unit.ammunition},
        {"shots_left",          get_shots_left(tiles.get_unit_type(unit.type), unit)},
        {"carrier",             unit.carrier},
        {"name",                unit.name},
        {"production",          (unit.production == Unit_none) ? std::string{} : tiles.get_unit_type(unit.production).name},
        {"production_progress", unit.production_progress},
        {"pause_turns_left",    unit.pause_turns_left},
        {"is_waiting",          (orders != nullptr) && orders->is_waiting(unit.id)},
        {"is_on_sentry",        (orders != nullptr) && orders->is_on_sentry(unit.id)},
        {"move_to",             move_to.has_value() ? to_json(move_to.value()) : nlohmann::json{}}
    };
}

void add_view(const Tiles& tiles, const Unit_orders* const orders, const Player_view& view, nlohmann::json& summary)
{
    summary["player"]         = view.player;
    summary["turn"]           = view.turn;
    summary["current_player"] = view.current_player;
    summary["winner"]         = view.winner;
    summary["technology"]     = view.technology;
    summary["win_reason"]     = describe_win_reason(get_win_reason(view));
    summary["max_turn_count"] = view.parameters.max_turn_count;
    summary["enemy_health"]   = (view.parameters.enemy_health == Enemy_health::shown) ? "shown" : "hidden";
    summary["player_counts"]  = nlohmann::json::array(); // as Player_view has them
    for (const Player_count& count : view.player_counts) {
        summary["player_counts"].push_back(nlohmann::json{{"cities", count.cities}, {"units", count.units}});
    }
    summary["map"]            = nlohmann::json::array({view.known_terrain.terrain.width(), view.known_terrain.terrain.height()});

    summary["players"] = nlohmann::json::array();
    for (const Public_player& player : view.players) {
        summary["players"].push_back(nlohmann::json{{"name", player.name}, {"eliminated", player.eliminated}});
    }
    summary["own_units"] = nlohmann::json::array();
    for (const Unit& unit : view.own_units) {
        summary["own_units"].push_back(to_json(tiles, orders, unit));
        if (is_city(tiles, unit)) {
            nlohmann::json& can_produce = summary["own_units"].back()["can_produce"]; // at any technology
            can_produce = nlohmann::json::array();
            for (unit_t type = Unit_none + 1; type < static_cast<unit_t>(tiles.get_unit_type_count()); ++type) {
                const Unit_type& unit_type = tiles.get_unit_type(type);
                if (can_be_produced_at(tiles, view.known_terrain.terrain, unit_type, unit.location)) {
                    can_produce.push_back(unit_type.name);
                }
            }
        }
    }
    summary["enemy_units"] = nlohmann::json::array();
    for (const Enemy_unit& unit : view.enemy_units) {
        summary["enemy_units"].push_back(
            nlohmann::json{
                {"id",       unit.id},
                {"player",   unit.player},
                {"type",     tiles.get_unit_type(unit.type).name},
                {"location", to_json(unit.location)},
                {"is_low",   unit.mode == Unit_mode::low},
                {"hit_points", unit.hit_points.has_value() ? nlohmann::json(unit.hit_points.value()) : nlohmann::json{}}
            }
        );
    }

    summary["city_names"] = nlohmann::json::array(); // as they were when the player last saw them
    for (const City_name& city_name : view.known_terrain.city_names) {
        summary["city_names"].push_back(nlohmann::json{{"location", to_json(city_name.location)}, {"name", city_name.name}});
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
            if (is_city_terrain(tiles, view.known_terrain.terrain, position) && !has_city_unit(tiles, view, position)) {
                summary["free_cities"].push_back(to_json(position));
            }
        }
    );
    summary["known_hex_count"]   = known_count;
    summary["visible_hex_count"] = visible_count;
}

[[nodiscard]] auto to_json(const Pair_attack& attack) -> nlohmann::json
{
    const Duel_round_state& result = attack.prediction.get_result();
    nlohmann::json          after  = nlohmann::json::array(); // each battle round or shot
    for (const Duel_round_state& state : attack.prediction.get_rounds()) {
        after.push_back(nlohmann::json{{"destroyed", state.defender.destroyed}, {"left", state.defender.expected_hit_points}});
    }
    return nlohmann::json{
        {"attacker",             attack.duel.attacker.type},
        {"defender",             attack.duel.defender.type},
        {"attacker_terrain",     attack.duel.attacker_terrain},
        {"defender_terrain",     attack.duel.defender_terrain},
        {"attacker_hit_points",  attack.duel.attacker.hit_points},
        {"defender_hit_points",  attack.duel.defender.hit_points},
        {"is_attacker_low",      attack.duel.attacker.mode == Unit_mode::low},
        {"is_defender_low",      attack.duel.defender.mode == Unit_mode::low},
        {"attacker_experience",  attack.duel.attacker.experience},
        {"defender_experience",  attack.duel.defender.experience},
        {"attacker_destroyed",   result.attacker.destroyed},
        {"defender_destroyed",   result.defender.destroyed},
        {"attacker_left",        result.attacker.expected_hit_points},
        {"defender_left",        result.defender.expected_hit_points},
        {"attacker_loss",        attack.prediction.attacker_loss.get_total()},
        {"defender_loss",        attack.prediction.defender_loss.get_total()},
        {"issues",               attack.issue_texts},
        {"is_ranged",            attack.duel.kind == Attack_kind::ranged},
        {"defender_after",       std::move(after)}
    };
}

[[nodiscard]] auto to_names(const Tiles& tiles, const std::span<const Opponent_result> opponents) -> nlohmann::json
{
    nlohmann::json names = nlohmann::json::array();
    for (const Opponent_result& opponent : opponents) {
        names.push_back(tiles.get_unit_type(opponent.type).name);
    }
    return names;
}

}

auto make_oracle_summary(const Tiles& tiles, const Oracle_explorer& explorer) -> nlohmann::json
{
    nlohmann::json        summary;
    const Matchup_matrix& matrix = explorer.get_matrix();
    summary["is_ranged"] = explorer.get_setup().kind == Attack_kind::ranged;
    summary["measure"] = c_str(explorer.get_measure());
    summary["order"]   = c_str(explorer.get_order());
    summary["rows"]    = matrix.get_rows();
    summary["columns"] = matrix.get_columns();
    summary["cells"]   = nlohmann::json::array();
    for (const unit_t attacker : matrix.get_types().units) {
        for (const unit_t defender : matrix.get_types().units) {
            const Matrix_cell& cell = matrix.get_cell(attacker, defender);
            summary["cells"].push_back(
                nlohmann::json{
                    {"attacker",           attacker},
                    {"defender",           defender},
                    {"attacker_destroyed", cell.attacker_destroyed},
                    {"defender_destroyed", cell.defender_destroyed},
                    {"attacker_left",      cell.attacker_hit_points},
                    {"defender_left",      cell.defender_hit_points},
                    {"attacker_loss",      cell.attacker_loss.get_total()},
                    {"defender_loss",      cell.defender_loss.get_total()},
                    {"is_possible",        cell.issues.is_possible()}
                }
            );
        }
    }
    if (explorer.has_pair()) {
        summary["attack"]         = to_json(explorer.get_attack());
        summary["counter_attack"] = to_json(explorer.get_counter_attack());
    }
    if (explorer.get_selected_type() != Unit_none) {
        const Type_report& report = explorer.get_type_report();
        summary["type"] = nlohmann::json{
            {"name",           tiles.get_unit_type(explorer.get_selected_type()).name},
            {"beats",          to_names(tiles, report.beats)},
            {"beaten_by",      to_names(tiles, report.beaten_by)},
            {"best_by_ratio",  tiles.get_unit_type(report.best_by_ratio ).name},
            {"best_by_return", tiles.get_unit_type(report.best_by_return).name}
        };
    }
    return summary;
}

auto make_view_summary(Game& game) -> nlohmann::json
{
    const Player_control& control = game.get_control();
    const Session* const  session = game.get_session();
    const std::shared_ptr<const Tiles>& tiles = game.get_view_source().get_tiles(); // nullptr without a view
    nlohmann::json                      summary;
    summary["has_own_definitions"] = game.has_own_definitions();
    summary["state"]       = (session != nullptr) ? c_str(session->get_session_state()) : "none";
    summary["lobby"]       = (session != nullptr) ? nlohmann::json(session->get_lobby().player_names) : nlohmann::json::array();
    summary["lobby_kinds"] = nlohmann::json::array();
    if (session != nullptr) {
        for (const Seat_kind kind : session->get_lobby().player_kinds) {
            summary["lobby_kinds"].push_back((kind == Seat_kind::human) ? "human" : ((kind == Seat_kind::agent) ? "agent" : "bot"));
        }
        summary["lobby_styles"] = session->get_lobby().player_styles; // empty texts for those who are no bots
        summary["lobby_turn"]  = session->get_lobby().turn;
        summary["seat_states"] = nlohmann::json::array();
        for (const Seat_state state : session->get_lobby().seat_states) {
            summary["seat_states"].push_back((state == Seat_state::taken) ? "taken" : (state == Seat_state::open) ? "open" : "dropped");
        }
        summary["protection_turn_count"] = session->get_lobby().parameters.protection_turn_count;
    }
    summary["bot_count"]   = game.get_bot_count();
    summary["host_map"]    = nlohmann::json{}; // only while Host Game is shown: a client never has the seed
    if (game.get_host_window().is_window_visible()) {
        const Host_window& host_window = game.get_host_window();
        const Map&         map         = host_window.get_map();
        uint64_t           hash        = 14695981039346656037ull; // FNV-1a over the terrain tiles
        for (int y = 0; y < map.height(); ++y) {
            for (int x = 0; x < map.width(); ++x) {
                hash = (hash ^ static_cast<uint64_t>(map.get_terrain_tile(Tile_coordinate{static_cast<coordinate_t>(x), static_cast<coordinate_t>(y)}))) * 1099511628211ull;
            }
        }
        summary["host_map"] = nlohmann::json{
            {"choice", c_str(host_window.get_map_choice())}, {"width", map.width()}, {"height", map.height()},
            {"seed", host_window.get_parameters().seed}, {"terrain_hash", hash},
            {"water_share", host_window.get_water_share()}, // of the generated maps
            {"player_limit", host_window.get_player_limit()},
            {"placed_cities", {host_window.get_layout().coastal_city_count, host_window.get_layout().land_city_count}}
        };
        summary["host_map"]["cities"]       = nlohmann::json::array();
        summary["host_map"]["start_cities"] = host_window.get_layout().start_cities;
        for (const Tile_coordinate city : host_window.get_layout().cities) {
            summary["host_map"]["cities"].push_back(to_json(city));
        }
    }
    summary["is_own_turn"] = control.is_own_turn();
    summary["message"]     = control.get_message();
    summary["fuel_question"] = nlohmann::json{};
    if (game.get_fuel_question().has_value()) {
        summary["fuel_question"] = nlohmann::json{{"unit", game.get_fuel_question().value().unit}, {"target", to_json(game.get_fuel_question().value().target)}};
    }
    summary["fuel_warning"] = (game.get_view_settings().fuel_warning == Fuel_warning::on);
    summary["move_gestures"] = (game.get_view_settings().move_gestures == Move_gestures::on);
    summary["open_lobbies"] = nlohmann::json::array();
    for (const Found_lobby& lobby : game.get_lan_search().get_lobbies()) {
        summary["open_lobbies"].push_back({
            {"name", lobby.notice.name}, {"address", lobby.address}, {"port", lobby.notice.port}, {"player_count", lobby.notice.player_count}, {"player_limit", lobby.notice.player_limit}
        });
    }
    summary["is_background_hosting"] = (game.get_background_hosting() == Background_hosting::on);
    summary["away_players"] = nlohmann::json::array();
    if (session != nullptr) {
        for (const int player : session->get_away_players()) {
            summary["away_players"].push_back(player);
        }
    }
    if (game.get_client_session() != nullptr) {
        summary["end"]     = c_str(game.get_client_session()->get_end());
        summary["end_text"] = game.get_client_session()->get_end_text();
        summary["refusal"] = c_str(game.get_client_session()->get_refusal());
        summary["free_names"] = std::vector<std::string>{game.get_client_session()->get_free_names().begin(), game.get_client_session()->get_free_names().end()};
    }

    const Map_view_source&               source        = game.get_view_source();
    const std::optional<Tile_coordinate> selected_hex  = source.get_selected_hex();
    const Unit* const                    selected_unit = source.get_selected_unit();
    summary["selected_hex"]  = selected_hex.has_value() ? to_json(selected_hex.value()) : nlohmann::json{};
    summary["selected_unit"] = (selected_unit != nullptr) ? selected_unit->id : no_unit_id;
    summary["waiting_count"] = control.get_waiting_count();
    summary["low_mode_hexes"] = nlohmann::json::array(); // known ones where the selected unit can be in low mode
    if (selected_unit != nullptr) {
        const Known_terrain& known = source.get_view()->known_terrain;
        const Unit_type&     type  = tiles->get_unit_type(selected_unit->type);
        known.terrain.for_each_tile(
            [&tiles, &summary, &known, &type](const Tile_coordinate position) -> void {
                if (known.is_known(position) && can_be_low(type, get_terrain_type_at(*tiles, known.terrain, position))) {
                    summary["low_mode_hexes"].push_back(to_json(position));
                }
            }
        );
    }
    summary["can_build"] = nlohmann::json::array(); // what the selected unit can build now
    for (const Building_info& info : get_buildings()) {
        if ((selected_unit == nullptr) || !control.is_own_turn()) {
            continue;
        }
        const Command_result result = (info.building == Building::demolition)
            ? check_demolition_near(*tiles, control.get_known_state(), *selected_unit)
            : check_build(*tiles, control.get_known_state(), *selected_unit, info.building);
        if (result == Command_result::ok) {
            summary["can_build"].push_back(info.name);
        }
    }
    summary["aims_demolition"] = control.is_aiming_demolition();
    summary["neighbors"]     = nlohmann::json::array();
    for (const Neighbor_hex& neighbor : source.get_neighbors()) {
        summary["neighbors"].push_back(nlohmann::json{{"location", to_json(neighbor.position)}, {"use", c_str(neighbor.use)}});
    }
    const Move_area* const move_area = source.get_move_area();
    summary["move_area"] = nlohmann::json{};
    if (move_area != nullptr) {
        summary["move_area"] = nlohmann::json{{"hexes", nlohmann::json::array()}, {"edge_count", move_area->edges.size()}};
        for (const Tile_coordinate position : move_area->hexes) {
            summary["move_area"]["hexes"].push_back(to_json(position));
        }
        summary["move_area"]["damage_hexes"] = nlohmann::json::array();
        for (const Tile_coordinate position : move_area->damage_hexes) {
            summary["move_area"]["damage_hexes"].push_back(to_json(position));
        }
        summary["move_area"]["fuel_risk_hexes"] = nlohmann::json::array();
        summary["move_area"]["fuel_risks"]      = nlohmann::json::array();
        for (const Fuel_risk& risk : move_area->fuel_risks) {
            summary["move_area"]["fuel_risk_hexes"].push_back(to_json(risk.position));
            summary["move_area"]["fuel_risks"].push_back({
                {"hex",       to_json(risk.position)},
                {"fuel_left", risk.fuel_left.has_value() ? nlohmann::json(risk.fuel_left.value()) : nlohmann::json{}},
                {"steps",     risk.step_count},
                {"place",     risk.place.has_value() ? to_json(risk.place.value()) : nlohmann::json{}}
            });
        }
    }
    const Fire_range* const fire_range = source.get_fire_range();
    summary["fire_range"] = nlohmann::json{};
    if (fire_range != nullptr) {
        summary["fire_range"] = nlohmann::json{{"distance", fire_range->distance}, {"targets", nlohmann::json::array()}};
        for (const Tile_coordinate target : fire_range->targets) {
            summary["fire_range"]["targets"].push_back(to_json(target));
        }
        summary["fire_range"]["other_hexes"] = nlohmann::json::array();
        for (const Tile_coordinate position : fire_range->other_hexes) {
            summary["fire_range"]["other_hexes"].push_back(to_json(position));
        }
    }
    const Terrain_odds* const terrain_odds = control.get_terrain_odds();
    summary["terrain_odds"] = (terrain_odds == nullptr) ? nlohmann::json{} : nlohmann::json{
        {"target",      to_json(terrain_odds->target)},
        {"chance",      terrain_odds->chance},
        {"chance_text", terrain_odds->chance_text},
        {"note",        terrain_odds->note}
    };
    summary["demolition_hexes"] = nlohmann::json::array();
    for (const Tile_coordinate position : control.get_demolition_hexes()) {
        summary["demolition_hexes"].push_back(to_json(position));
    }
    const Demolition_preview* const demolition = control.get_demolition_preview();
    summary["demolition_preview"] = (demolition == nullptr) ? nlohmann::json{} : nlohmann::json{
        {"target", to_json(demolition->target)},
        {"now",    c_str(demolition->now)},
        {"text",   demolition->text},
        {"note",   demolition->note}
    };
    const Attack_odds* const odds = control.get_attack_odds();
    summary["attack_odds"] = (odds == nullptr) ? nlohmann::json{} : nlohmann::json{
        {"unit",               odds->unit},
        {"target",             to_json(odds->target)},
        {"attacker",           tiles->get_unit_type(odds->duel.attacker.type).name},
        {"defender",           tiles->get_unit_type(odds->duel.defender.type).name},
        {"defender_hit_points", odds->duel.defender.hit_points},
        {"attacker_count",     odds->attacker_count},
        {"defender_count",     odds->defender_count},
        {"is_estimate",        odds->is_estimate},
        {"is_adjacent",        odds->is_adjacent},
        {"now",                c_str(odds->now)},
        {"attacker_destroyed", odds->attacker_destroyed},
        {"defender_destroyed", odds->defender_destroyed},
        {"attacker_left",      odds->attacker_left},
        {"defender_left",      odds->defender_left},
        {"chance_text",        odds->chance_text},
        {"left_text",          odds->left_text},
        {"loss_text",          odds->loss_text},
        {"shots_text",         odds->shots_text},
        {"is_ranged",          odds->duel.kind == Attack_kind::ranged},
        {"tone",               c_str(get_tone(*odds))},
        {"assumption_text",    odds->assumption_text},
        {"notes",              odds->notes}
    };
    summary["odds_on_map"] = control.get_pointed_odds() != nullptr;
    summary["messages"]             = nlohmann::json::array();
    summary["unread_message_count"] = control.get_unread_message_count();
    summary["message_error"]        = game.get_messages_window().get_error();
    for (const Player_message& message : control.get_messages()) {
        summary["messages"].push_back(
            nlohmann::json{{"number", message.number}, {"sender", message.sender}, {"receiver", message.receiver}, {"turn", message.turn}, {"text", message.text}}
        );
    }
    summary["reports"]          = nlohmann::json::array();
    summary["new_report_count"] = control.get_reports().get_new_count();
    for (const Report& report : source.get_reports().get_reports()) {
        summary["reports"].push_back(
            nlohmann::json{
                {"turn",     report.turn},
                {"text",     report.text},
                {"is_note",  report.tone == Report_tone::note},
                {"position", report.position.has_value() ? nlohmann::json(report.position.value()) : nlohmann::json{}}
            }
        );
    }
    Map_animation&                animation = game.get_map_presenter().get_animation();
    std::vector<Unit_sprite>      units;
    std::vector<Explosion_sprite> explosions;
    animation.get_sprites(units, explosions);
    nlohmann::json& animation_summary = summary["animation"];
    animation_summary = nlohmann::json{
        {"is_on",             game.get_view_settings().animation == Animation_mode::on},
        {"is_pulse",          game.get_view_settings().selection == Selection_style::pulse},
        {"is_running",        animation.is_running()},
        {"selection_opacity", animation.get_selection_opacity()},
        {"units",             nlohmann::json::array()},
        {"explosions",        nlohmann::json::array()}
    };
    for (const Unit_sprite& unit : units) {
        animation_summary["units"].push_back(
            nlohmann::json{
                {"unit",       unit.unit},
                {"location",   to_json(unit.position)},
                {"offset",     nlohmann::json::array({unit.texel_offset.x, unit.texel_offset.y})},
                {"is_sliding", animation.is_sliding(unit.unit)}
            }
        );
    }
    for (const Explosion_sprite& explosion : explosions) {
        animation_summary["explosions"].push_back(nlohmann::json{{"location", to_json(explosion.position)}, {"frame", explosion.frame}});
    }
    const View_settings& settings = game.get_view_settings();
    const Map_presenter& presenter = game.get_map_presenter();
    const Fuel_range&    fuel_range = presenter.get_fuel_range();
    summary["marks"] = nlohmann::json{
        {"has_move_marks",  settings.move_marks  == Mark_display::on},
        {"has_health_bars", settings.health_bars == Mark_display::on},
        {"has_fuel_range",  settings.fuel_range  == Mark_display::on},
        {"has_production",  settings.production  == Mark_display::on},
        {"has_city_names",  settings.city_names  == Mark_display::on},
        {"products",        nlohmann::json::array()},
        {"moving_units",    nlohmann::json::array()},
        {"fuel_range",      nullptr}
    };
    for (const unit_id_t unit : presenter.get_unit_marks().get_moving_units()) {
        summary["marks"]["moving_units"].push_back(unit);
    }
    for (const City_product& product : presenter.get_products()) {
        summary["marks"]["products"].push_back(
            nlohmann::json{{"city", product.city}, {"type", tiles->get_unit_type(product.type).name}, {"percent", product.percent}}
        );
    }
    if (fuel_range.get_unit() != no_unit_id) {
        summary["marks"]["fuel_range"] = nlohmann::json{
            {"unit",         fuel_range.get_unit()},
            {"reach_count",  fuel_range.get_reach_count()},
            {"return_count", fuel_range.get_return_count()}
        };
    }
    summary["sounds"] = make_sound_summary(game);
    const Replay_control& replay = game.get_replay_control();
    summary["is_observer"] = game.is_observer();
    summary["replay"]      = !replay.is_open() ? nlohmann::json{} : nlohmann::json{
        {"position",    replay.get_position()},
        {"end",         replay.get_end()},
        {"is_playing",  replay.is_playing()},
        {"is_finished", replay.is_finished()},
        {"speed",       c_str(replay.get_speed())},
        {"view_player", replay.get_view_player()},
        {"error",       replay.get_error()},
        {"source",      (replay.get_source() == Replay_source::file) ? "file" : "live"},
        {"index_end",   replay.get_index_end()},
        {"is_scrubbing", replay.is_scrubbing()},
        {"report_build_count", replay.get_report_build_count()},
        {"battles",      game.get_replay_control().get_timeline().get_markers(Replay_marker::battle).size()},
        {"captures",     game.get_replay_control().get_timeline().get_markers(Replay_marker::capture).size()},
        {"eliminations", game.get_replay_control().get_timeline().get_markers(Replay_marker::elimination).size()}
    };
    summary["recap"] = nlohmann::json{
        {"is_available", game.has_recap()},
        {"is_shown",     game.get_recap().is_open() && !game.get_recap().is_holding()},
        {"is_holding",   game.get_recap().is_holding()},
        {"is_playing",   game.get_recap().is_playing()},
        {"position",     game.get_recap().get_position()},
        {"end",          game.get_recap_end()},
        {"speed",        c_str(game.get_view_settings().recap_speed)},
        {"is_at_turn_start", game.get_view_settings().recap_start == Recap_start::at_once}
    };
    const erhe::net::Port_mapping_status internet = game.get_internet_status(); // the address is for the lobby only
    summary["internet"] = nlohmann::json{
        {"state",         erhe::net::c_str(internet.state)},
        {"failure",       erhe::net::c_str(internet.failure)},
        {"external_port", internet.external_port}
    };
    summary["is_reviewing"] = game.is_reviewing();
    summary["recording_path"]  = (game.get_host_session() != nullptr) ? game.get_host_session()->get_recording_path().string() : std::string{};
    summary["recording_error"] = (game.get_host_session() != nullptr) ? game.get_host_session()->get_recording_error() : std::string{};
    const Replays_window& replays_window = game.get_replays_window();
    summary["replays"] = nlohmann::json{{"message", replays_window.get_message()}, {"is_visible", replays_window.is_window_visible()}, {"rows", nlohmann::json::array()}};
    for (const Recording_summary& recording : replays_window.get_summaries()) {
        nlohmann::json row{
            {"file",        recording.path.filename().string()},
            {"status",      c_str(recording.recording_status)},
            {"message",     recording.message},
            {"is_finished", recording.is_finished},
            {"winner",      recording.winner},
            {"win_reason",  describe_win_reason(recording.win_reason)},
            {"turn",        recording.turn},
            {"file_size",   recording.file_size},
            {"players",     nlohmann::json::array()}
        };
        for (const Recorded_player& player : recording.players) {
            row["players"].push_back(nlohmann::json{{"name", player.name}, {"kind", (player.kind == Seat_kind::human) ? "human" : ((player.kind == Seat_kind::agent) ? "agent" : "bot")}});
        }
        summary["replays"]["rows"].push_back(std::move(row));
    }
    if (source.get_view() != nullptr) {
        add_view(*tiles, (&source != &control) ? nullptr : &control.get_orders(), *source.get_view(), summary);
    }
    return summary;
}

auto make_map_window_summary(const Map_window& map_window, const Tile_renderer& tile_renderer) -> nlohmann::json
{
    if (!map_window.is_window_visible()) {
        return nlohmann::json{};
    }
    const glm::vec2                      position      = map_window.get_content_position();
    const glm::vec2                      size          = map_window.get_content_size();
    const std::optional<Tile_coordinate> hover_tile    = map_window.get_hover_tile_position();
    const std::optional<terrain_tile_t>  hover_terrain = map_window.get_hover_terrain_tile();
    const std::optional<Edge_triangles>  triangles     = map_window.get_edge_triangles();
    const std::optional<Map_card>        card          = map_window.get_card();
    const Map_icons&                     icons         = map_window.get_icons();
    const nlohmann::json                 icon_summary{ // the counts are since the start
        {"source",       c_str(icons.get_source())},
        {"drawn",        icons.get_drawn_count()},
        {"uploads",      icons.get_upload_count()},
        {"window_drawn", tile_renderer.get_window_icons().get_drawn_count()}
    };
    nlohmann::json                       card_summary;
    if (card.has_value()) {
        card_summary = nlohmann::json{
            {"hex",      to_json(card.value().position)},
            {"position", nlohmann::json::array({card.value().corner.x, card.value().corner.y})},
            {"size",     nlohmann::json::array({card.value().size.x, card.value().size.y})}
        };
    }
    nlohmann::json                       triangle_tips;
    if (triangles.has_value()) {
        for (const Edge_triangle& triangle : triangles.value()) {
            triangle_tips.push_back(nlohmann::json::array({triangle.corners[0].x, triangle.corners[0].y}));
        }
    }
    return nlohmann::json{
        {"center_tile",   to_json(map_window.get_center_tile())},
        {"triangles",     triangle_tips},
        {"card",          card_summary},
        {"position",      nlohmann::json::array({position.x, position.y})},
        {"size",          nlohmann::json::array({size.x, size.y})},
        {"zoom",          map_window.get_zoom()},
        {"grid",          static_cast<int>(map_window.get_grid())},
        {"icons",         icon_summary},
        {"marker_icons",  map_window.uses_marker_icons()},
        {"terrain_scale", map_window.get_terrain_scale()},
        {"hover_tile",    hover_tile.has_value()    ? to_json(hover_tile.value())           : nlohmann::json{}},
        {"hover_terrain", hover_terrain.has_value() ? nlohmann::json(hover_terrain.value()) : nlohmann::json{}}
    };
}

auto make_key_summary(const erhe::commands::Commands& commands) -> nlohmann::json
{
    nlohmann::json summary = nlohmann::json::object();
    for (const erhe::commands::Key_binding& binding : commands.get_key_bindings()) {
        summary[binding.get_command()->get_name()].push_back(erhe::window::c_str(binding.get_keycode()));
    }
    return summary;
}

auto make_touch_summary(const Touch_ui& touch_ui, Game& game, const ImGuiContext& imgui_context) -> nlohmann::json
{
    const Touch_panel* const panel = game.get_touch_panel();
    if (panel == nullptr) {
        return nlohmann::json{};
    }
    const auto to_array = [](const Dp_rectangle& rectangle) -> nlohmann::json {
        return nlohmann::json::array({rectangle.position.x, rectangle.position.y, rectangle.size.x, rectangle.size.y});
    };
    const Touch_layout& layout = touch_ui.get_layout();
    nlohmann::json      regions{
        {"map",         to_array(layout.map)},
        {"menu",        to_array(layout.menu_button)},
        {"city_info",     to_array(layout.city_info)},
        {"city_previous", to_array(layout.city_previous)},
        {"city_next",     to_array(layout.city_next)},
        {"first_product", to_array(layout.first_product)},
        {"panel",       to_array(layout.panel)},
        {"info",        to_array(layout.info)},
        {"previous",    to_array(layout.previous)},
        {"next",        to_array(layout.next)},
        {"honeycomb",   to_array(layout.honeycomb)},
        {"center",      to_array(layout.center)},
        {"skip",        to_array(layout.skip)},
        {"products",    to_array(layout.products)},
        {"list",        to_array(layout.list)},
        {"end_turn",    to_array(layout.end_turn)},
        {"back",        to_array(layout.page_back)},
        {"title",       to_array(layout.page_title)},
        {"page",        to_array(layout.page_body)},
        {"wide_page",   to_array(layout.wide_page_body)},
        {"page_list",   to_array(layout.page_list)}
    };
    const auto add_all = [&regions, &to_array](const char* const name, const std::span<const Dp_rectangle> rectangles) -> void {
        for (const Dp_rectangle& rectangle : rectangles) {
            regions[name].push_back(to_array(rectangle));
        }
    };
    add_all("lists", layout.lists);
    add_all("tabs",              layout.tabs);
    add_all("direction_buttons", layout.direction_buttons);
    add_all("commands",          layout.commands);
    nlohmann::json cut_off = nlohmann::json::array();
    for (const ImGuiWindow* const window : imgui_context.Windows) {
        const bool is_region        = (window->Flags & ImGuiWindowFlags_ChildWindow) != 0;
        const bool scrolls_sideways = (window->Flags & ImGuiWindowFlags_HorizontalScrollbar) != 0;
        if (window->WasActive && is_region && !scrolls_sideways && (window->ScrollMax.x > 0.0f)) {
            cut_off.push_back(window->Name);
        }
    }
    nlohmann::json scrolls_down = nlohmann::json::array();
    for (const ImGuiWindow* const window : imgui_context.Windows) {
        if (window->WasActive && ((window->Flags & ImGuiWindowFlags_ChildWindow) != 0) && (window->ScrollMax.y > 0.0f)) {
            scrolls_down.push_back(window->Name);
        }
    }
    const Page_window* const   page       = touch_ui.get_page();
    const Player_control&      control    = game.get_control();
    const Order_aim&           aim        = control.get_aim();
    const Order_preview* const preview    = control.get_preview();
    const Unit_card&           card       = panel->get_card();
    nlohmann::json             bars       = nlohmann::json::object();
    for (std::size_t i = 0; i < card.bar_count; ++i) {
        bars[card.bars[i].label] = nlohmann::json{{"value", card.bars[i].value}, {"max", card.bars[i].max_value}, {"is_low", card.bars[i].is_low}};
    }
    const auto add_terrain = [&control](nlohmann::json& button, const std::optional<terrain_tile_t>& terrain_tile) -> void { // that the button shows
        const Tiles* const tiles = control.get_tiles().get();
        button["terrain_tile"] = terrain_tile.has_value() ? nlohmann::json(terrain_tile.value()) : nlohmann::json{};
        button["terrain"]      = terrain_tile.has_value() ? nlohmann::json(tiles->get_terrain_type(tiles->get_terrain_from_tile(terrain_tile.value())).name) : nlohmann::json{};
    };
    nlohmann::json             directions = nlohmann::json::array();
    for (std::size_t i = 0; i < panel->get_directions().size(); ++i) {
        const Direction_state& state = panel->get_directions()[i];
        directions.push_back(nlohmann::json{
            {"position", to_json(panel->get_direction_position(static_cast<direction_t>(i)))}, {"use", c_str(state.use)}, {"reason", state.reason}, {"risk", c_str(state.risk)}, {"win", state.win}, {"lose", state.lose}
        });
        const Direction_drawing drawing = panel->get_direction_drawing(static_cast<direction_t>(i));
        nlohmann::json&         button  = directions.back();
        add_terrain(button, drawing.terrain_tile);
        button["look"]  = c_str(get_look(drawing));
        button["units"] = drawing.units.has_value()
            ? nlohmann::json{{"unit_tile", drawing.units.value().unit_tile}, {"player", drawing.units.value().player}, {"is_enemy", drawing.has_enemy}}
            : nlohmann::json{};
    }
    nlohmann::json commands = nlohmann::json::array();
    for (const Command_state& state : panel->get_commands()) {
        commands.push_back(nlohmann::json{{"command", c_str(state.command)}, {"reason", (state.reason != nullptr) ? state.reason : ""}, {"turns", state.turns}});
        add_terrain(commands.back(), state.terrain_tile);
    }
    const City_view&        city     = panel->get_city_view();
    const Product_question& question = panel->get_product_question();
    nlohmann::json          products = nlohmann::json::array();
    for (const Product_state& state : city.products) {
        const Unit* const unit = (control.get_view() != nullptr) ? control.get_view()->find_own_unit(city.city) : nullptr;
        products.push_back(nlohmann::json{
            {"type",       (state.type == Unit_none) ? std::string{"None"} : control.get_tiles()->get_unit_type(state.type).name},
            {"state",      (state.block == Product_block::no_way_out) ? "no_way_out" : ((state.block == Product_block::technology) ? "technology" : "open")},
            {"turns",      std::max(1, state.time - state.kept)},
            {"kept",       state.kept},
            {"is_current", (unit != nullptr) && (unit->production == state.type)}
        });
    }
    nlohmann::json city_summary{
        {"city",     city.city},
        {"card",     city.has_card ? nlohmann::json{{"title", city.card.title.data()}, {"place", city.card.place.data()}, {"state", city.card.state.data()}} : nlohmann::json{}},
        {"makes",    city.makes.data()},
        {"ready",    city.ready.data()},
        {"fields",   city.fields.data()},
        {"products", products},
        {"asked",    nlohmann::json{}},
        {"idle_city", city.idle_city}
    };
    if (question.city != no_unit_id) {
        city_summary["asked"] = nlohmann::json{
            {"type",   (question.type == Unit_none) ? std::string{"None"} : control.get_tiles()->get_unit_type(question.type).name},
            {"title",  question.title.data()},
            {"detail", question.detail.data()}
        };
    }
    return nlohmann::json{
        {"city",       city_summary},
        {"directions", directions}, // by direction_t
        {"commands",   commands},   // by place
        {"aim", nlohmann::json{
            {"mode",        c_str(aim.mode)},
            {"target",      aim.target.has_value() ? to_json(aim.target.value()) : nlohmann::json{}},
            {"is_possible", (preview != nullptr) && preview->is_possible},
            {"detail",      (preview != nullptr) ? preview->detail : std::string{}}
        }},
        {"notice",  panel->get_notice()},
        {"card",    nlohmann::json{{"title", card.title.data()}, {"place", card.place.data()}, {"state", card.state.data()}, {"bars", bars}}},
        {"scale",   dp(1000.0f) / 1000.0f}, // pixels per dp; dp() gives whole ones
        {"cut_off", cut_off},
        {"scrolls_down", scrolls_down},
        {"regions", regions},
        {"page",    (page != nullptr) ? nlohmann::json(page->get_title()) : nlohmann::json{}},
        {"press_count", touch_ui.get_press_count()},
        {"press_vibration", touch_ui.get_press_vibration()}, // in percent, 0: off
        {"tab",     ((page == nullptr) && game.is_shown()) ? nlohmann::json(c_str(panel->get_tab())) : nlohmann::json{}}
    };
}

auto make_manual_summary(const Manual& manual) -> nlohmann::json
{
    return nlohmann::json{{"is_there", manual.is_there()}, {"url", manual.get_url()}, {"open_count", manual.get_open_count()}};
}

} // namespace power_deluxe
