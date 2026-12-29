#include "unit_order_store.hpp"

#include "definition_hash.hpp"
#include "session_log.hpp"

#include "erhe_file/file.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <limits>
#include <optional>
#include <random>
#include <system_error>
#include <utility>

namespace power_deluxe {

namespace {

[[nodiscard]] auto to_json(const Tile_coordinate position) -> nlohmann::json
{
    return nlohmann::json::array({static_cast<int>(position.x), static_cast<int>(position.y)});
}

[[nodiscard]] auto make_id() -> uint64_t
{
    std::random_device random_device;
    const uint64_t     id = (static_cast<uint64_t>(random_device()) << 32u) | random_device();
    return std::max<uint64_t>(id, 1);
}

// Reads a file that anything can have written; is_ok is false after the first value that does not fit
class Order_reader
{
public:
    [[nodiscard]] auto get_unsigned(const nlohmann::json& json, const char* const key, const uint64_t limit) -> uint64_t
    {
        const auto i = json.is_object() ? json.find(key) : json.end();
        if (!json.is_object() || (i == json.end()) || !i->is_number_unsigned() || (i->get<uint64_t>() > limit)) {
            is_ok = false;
            return 0;
        }
        return i->get<uint64_t>();
    }

    [[nodiscard]] auto get_int(const nlohmann::json& json, const char* const key) -> int
    {
        return static_cast<int>(get_unsigned(json, key, static_cast<uint64_t>(std::numeric_limits<int>::max())));
    }

    [[nodiscard]] auto get_position(const nlohmann::json& json, const char* const key) -> Tile_coordinate
    {
        constexpr uint64_t limit = 4096; // more than a map has; restore() looks whether it is on the map
        const auto         i     = json.is_object() ? json.find(key) : json.end();
        const bool is_valid =
            json.is_object() && (i != json.end()) && i->is_array() && (i->size() == 2) &&
            (*i)[0].is_number_unsigned() && (*i)[1].is_number_unsigned() && ((*i)[0].get<uint64_t>() < limit) && ((*i)[1].get<uint64_t>() < limit);
        if (!is_valid) {
            is_ok = false;
            return Tile_coordinate{};
        }
        return Tile_coordinate{(*i)[0].get<coordinate_t>(), (*i)[1].get<coordinate_t>()};
    }

    bool is_ok{true};
};

[[nodiscard]] auto read_order(Order_reader& reader, const nlohmann::json& json) -> Saved_order
{
    Saved_order order;
    order.unit         = static_cast<unit_id_t>(reader.get_unsigned(json, "unit", std::numeric_limits<unit_id_t>::max()));
    order.type         = static_cast<unit_t>(reader.get_int(json, "type"));
    order.location     = reader.get_position(json, "at");
    order.is_skipped   = json.is_object() && json.contains("skip");
    order.is_on_sentry = json.is_object() && json.contains("sentry");
    if (json.is_object() && json.contains("to")) {
        order.target          = reader.get_position(json, "to");
        order.hit_points      = reader.get_int(json, "hit_points");
        order.terrain_defense = reader.get_int(json, "terrain_defense");
        if (json.contains("near") && json["near"].is_array()) {
            for (const nlohmann::json& enemy : json["near"]) {
                if (enemy.is_number_unsigned() && (enemy.get<uint64_t>() <= std::numeric_limits<unit_id_t>::max())) {
                    order.near_enemies.push_back(enemy.get<unit_id_t>());
                }
            }
        }
    }
    return order;
}

[[nodiscard]] auto to_json(const Saved_order& order) -> nlohmann::json
{
    nlohmann::json json{{"unit", order.unit}, {"type", order.type}, {"at", to_json(order.location)}};
    if (order.is_skipped) {
        json["skip"] = true;
    }
    if (order.is_on_sentry) {
        json["sentry"] = true;
    }
    if (order.target.has_value()) {
        json["to"]              = to_json(order.target.value());
        json["hit_points"]      = order.hit_points;
        json["terrain_defense"] = order.terrain_defense;
        json["near"]            = order.near_enemies;
    }
    return json;
}

}

auto get_players_hash(const std::span<const std::string> player_names, const int player) -> uint64_t
{
    Content_hash hash;
    for (const std::string& name : player_names) {
        hash.add(name);
    }
    hash.add(player);
    return hash.get();
}

Unit_order_store::Unit_order_store(const std::filesystem::path& path)
    : m_path{path}
{
    load();
}

void Unit_order_store::load()
{
    m_games.clear();
    std::error_code error;
    if (!std::filesystem::exists(m_path, error)) {
        return;
    }
    const std::optional<std::string> text = erhe::file::read("orders of the units", m_path);
    const nlohmann::json             json = text.has_value() ? nlohmann::json::parse(text.value(), nullptr, false) : nlohmann::json{};
    if (!json.is_object() || !json.contains("games") || !json["games"].is_array()) {
        return; // then the units have no orders
    }
    for (const nlohmann::json& entry : json["games"]) {
        Order_reader      reader;
        Saved_game_orders game;
        game.id      = reader.get_unsigned(entry, "id",      std::numeric_limits<uint64_t>::max());
        game.players = reader.get_unsigned(entry, "players", std::numeric_limits<uint64_t>::max());
        game.turn    = reader.get_int     (entry, "turn");
        if (!reader.is_ok || !entry.contains("orders") || !entry["orders"].is_array()) {
            continue;
        }
        for (const nlohmann::json& order : entry["orders"]) {
            game.orders.push_back(read_order(reader, order));
        }
        if (reader.is_ok) {
            m_games.push_back(std::move(game));
        }
    }
}

auto Unit_order_store::save(const Saved_game_orders& game) -> uint64_t
{
    load();
    const std::size_t old_count = std::erase_if(m_games, [&game](const Saved_game_orders& other) -> bool { return other.id == game.id; });
    if (game.orders.empty()) {
        if (old_count > 0) {
            write();
        }
        return game.id;
    }
    Saved_game_orders& stored = m_games.emplace_back(game);
    if (stored.id == 0) {
        stored.id = make_id();
    }
    const uint64_t id = stored.id;
    if (m_games.size() > max_game_count) {
        m_games.erase(m_games.begin(), m_games.end() - static_cast<std::ptrdiff_t>(max_game_count));
    }
    write();
    return id;
}

auto Unit_order_store::find(const uint64_t players, const Game_state& state, const int player) const -> const Saved_game_orders*
{
    const Saved_game_orders* best       = nullptr;
    std::ptrdiff_t           best_count = 0;
    for (const Saved_game_orders& game : m_games) {
        if (game.players != players) {
            continue;
        }
        const std::ptrdiff_t count = std::count_if(
            game.orders.begin(), game.orders.end(), [&state, player](const Saved_order& order) -> bool { return fits(order, state, player); }
        );
        if ((count > 0) && (count >= best_count)) { // the newer one of two
            best       = &game;
            best_count = count;
        }
    }
    return best;
}

void Unit_order_store::write() const
{
    nlohmann::json games = nlohmann::json::array();
    for (const Saved_game_orders& game : m_games) {
        nlohmann::json orders = nlohmann::json::array();
        for (const Saved_order& order : game.orders) {
            orders.push_back(to_json(order));
        }
        games.push_back(nlohmann::json{{"id", game.id}, {"players", game.players}, {"turn", game.turn}, {"orders", std::move(orders)}});
    }
    const nlohmann::json json{{"version", 1}, {"games", std::move(games)}};
    std::error_code      error;
    std::filesystem::create_directories(m_path.parent_path(), error);
    if (error || !erhe::file::write_file_via_temp(m_path, json.dump())) {
        log_session->warn("The orders of the units could not be stored, so they are gone when the program starts again");
    }
}

} // namespace power_deluxe
