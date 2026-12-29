#include "definitions.hpp"

#include "combat.hpp"
#include "name_text.hpp"
#include "tile_shape.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <utility>

namespace power_deluxe {

namespace {

using json = nlohmann::json;

constexpr int max_value             = 1000; // of what has no lower limit
constexpr int max_hit_points        = 250;  // the battle oracle has a probability for each
constexpr int max_range             = 32;   // in hexes
constexpr int max_modifier          = 100;  // ten times as strong
constexpr int max_shot_count        = 50;   // in a turn
constexpr int max_city_size         = 4;
constexpr int max_generate_value    = 1'000'000;
constexpr int max_sound_number      = 1000;
constexpr int max_unit_type_count   = Unit_group::width * Unit_group::height; // images of one player
constexpr int min_terrain_type_count = Terrain_field + 1;                     // the highest one that the rules name
constexpr int max_rule_count        = 256;

[[nodiscard]] auto make_type_name(const char* const kind, const std::size_t index, const std::string& name) -> std::string
{
    return is_valid_city_name(name) ? fmt::format("{} {} ({})", kind, index, name) : fmt::format("{} {}", kind, index);
}

// Reads the fields of one object; keeps the first error
class Object_reader
{
public:
    Object_reader(const json& object, std::string where)
        : m_object{object}
        , m_where {std::move(where)}
    {
        if (!object.is_object()) {
            m_error = fmt::format("{} is no JSON object", m_where);
        }
    }

    void read(const char* const key, int& out_value)
    {
        const json* const value = find(key);
        if (value != nullptr) {
            read_integer(key, *value, out_value);
        }
    }

    void read(const char* const key, uint32_t& out_value)
    {
        const json* const value = find(key);
        if (value != nullptr) {
            read_integer(key, *value, out_value);
        }
    }

    void read(const char* const key, float& out_value)
    {
        const json* const value = find(key);
        if (value == nullptr) {
            return;
        }
        const double number = value->is_number() ? value->get<double>() : std::numeric_limits<double>::infinity();
        if (std::abs(number) > static_cast<double>(std::numeric_limits<float>::max())) {
            fail(key, "is no number");
            return;
        }
        out_value = static_cast<float>(number);
    }

    void read(const char* const key, bool& out_value)
    {
        const json* const value = find(key);
        if (value == nullptr) {
            return;
        }
        if (!value->is_boolean()) {
            fail(key, "is not true or false");
            return;
        }
        out_value = value->get<bool>();
    }

    void read(const char* const key, std::string& out_value)
    {
        const json* const value = find(key);
        if (value == nullptr) {
            return;
        }
        if (!value->is_string()) {
            fail(key, "is no text");
            return;
        }
        out_value = value->get<std::string>();
    }

    template <std::size_t count>
    void read(const char* const key, int (&out_values)[count])
    {
        const json* const value = find(key);
        if (value == nullptr) {
            return;
        }
        if (!value->is_array() || (value->size() != count)) {
            fail(key, fmt::format("has not {} values", count));
            return;
        }
        for (std::size_t i = 0; i < count; ++i) {
            read_integer(key, (*value)[i], out_values[i]);
        }
    }

    void read(const char* const key, etl::vector<terrain_t, Terrain_replacement_rule::max_secondary_count>& out_values)
    {
        const json* const value = find(key);
        if (value == nullptr) {
            return;
        }
        if (!value->is_array() || (value->size() > out_values.max_size())) {
            fail(key, fmt::format("has not 0 to {} values", out_values.max_size()));
            return;
        }
        for (const json& entry : *value) {
            terrain_t terrain = 0;
            read_integer(key, entry, terrain);
            out_values.push_back(terrain);
        }
    }

    [[nodiscard]] auto get_error() const -> const std::optional<std::string>& { return m_error; }

private:
    void fail(const char* const key, const std::string& what)
    {
        if (!m_error.has_value()) {
            m_error = fmt::format("{}: {} {}", m_where, key, what);
        }
    }

    [[nodiscard]] auto find(const char* const key) -> const json*
    {
        if (m_error.has_value()) {
            return nullptr;
        }
        const json::const_iterator i = m_object.find(key);
        if (i == m_object.end()) {
            fail(key, "is missing");
            return nullptr;
        }
        return &i.value();
    }

    template <typename T>
    void read_integer(const char* const key, const json& value, T& out_value)
    {
        constexpr int64_t min = std::numeric_limits<T>::min();
        constexpr int64_t max = std::numeric_limits<T>::max();
        const bool is_large   = value.is_number_unsigned() && (value.get<uint64_t>() > static_cast<uint64_t>(max));
        if (!value.is_number_integer() || is_large || (value.get<int64_t>() < min) || (value.get<int64_t>() > max)) {
            fail(key, "is no integer of 32 bits");
            return;
        }
        out_value = static_cast<T>(value.get<int64_t>());
    }

    const json&                m_object;
    std::string                m_where;
    std::optional<std::string> m_error;
};

template <typename T, typename F>
[[nodiscard]] auto read_types(const std::string_view text, const char* const key, const char* const kind, std::vector<T>& out_types, const F& read_type) -> std::optional<std::string>
{
    const json root = json::parse(text.begin(), text.end(), nullptr, false);
    if (!root.is_object() || !root.contains(key) || !root.at(key).is_array()) {
        return fmt::format("it is no JSON object with the list {}", key);
    }
    std::vector<T> types;
    for (const json& object : root.at(key)) {
        Object_reader reader{object, fmt::format("{} {}", kind, types.size())};
        T             type{};
        read_type(reader, type);
        if (reader.get_error().has_value()) {
            return reader.get_error();
        }
        types.push_back(std::move(type));
    }
    out_types = std::move(types);
    return std::nullopt;
}

template <typename T, typename F>
[[nodiscard]] auto write_types(const std::span<const T> types, const char* const key, const F& write_type) -> std::string
{
    json list = json::array();
    for (const T& type : types) {
        json object;
        write_type(type, object);
        list.push_back(std::move(object));
    }
    json root;
    root[key] = std::move(list);
    return root.dump(-1, ' ', false, json::error_handler_t::replace);
}

// The first value out of its limits
class Limit_check
{
public:
    explicit Limit_check(std::string where)
        : m_where{std::move(where)}
    {
    }

    void check(const char* const field, const int value, const int min_value, const int limit)
    {
        if ((value < min_value) || (value > limit)) {
            fail(fmt::format("{} is {}, and it can be {} to {}", field, value, min_value, limit));
        }
    }

    template <std::size_t count>
    void check(const char* const field, const int (&values)[count], const int min_value, const int limit)
    {
        for (const int value : values) {
            check(field, value, min_value, limit);
        }
    }

    void check_bits(const char* const field, const uint32_t value, const uint32_t bit_count)
    {
        if ((value >> bit_count) != 0u) {
            fail(fmt::format("{} is {}, and it has {} bits", field, value, bit_count));
        }
    }

    void fail(const std::string& what)
    {
        if (!m_error.has_value()) {
            m_error = fmt::format("{}: {}", m_where, what);
        }
    }

    [[nodiscard]] auto get_error() const -> const std::optional<std::string>& { return m_error; }

private:
    std::string                m_where;
    std::optional<std::string> m_error;
};

// The values that a game runs on; a terrain that can not be entered is never paid for
[[nodiscard]] auto find_terrain_type_error(const Terrain_type& type, const std::size_t index) -> std::optional<std::string>
{
    Limit_check limits{make_type_name("terrain type", index, type.name)};
    if (!is_valid_city_name(type.name)) {
        limits.fail("name is too long or has characters that cannot be shown");
    }
    limits.check_bits("move_type_allow_mask", type.move_type_allow_mask, Movement_type::bit_count);
    limits.check_bits("move_type_level_mask", type.move_type_level_mask, Movement_type::bit_count);
    limits.check_bits("flags",                type.flags,                static_cast<uint32_t>(Terrain_flags::bit_count));
    limits.check("move_cost",          type.move_cost, (type.move_type_allow_mask != 0u) ? 1 : 0, max_value);
    limits.check("threat",             type.threat,             0, max_value);
    limits.check("defence_bonus",      type.defence_bonus,      0, max_modifier);
    limits.check("city_size",          type.city_size,          0, max_city_size);
    limits.check("strength",           type.strength,           0, max_value);
    limits.check("generate_elevation", type.generate_elevation, -max_generate_value, max_generate_value);
    limits.check("generate_priority",  type.generate_priority,  -max_generate_value, max_generate_value);
    limits.check("generate_min_temperature", type.generate_min_temperature, -max_generate_value, max_generate_value);
    limits.check("generate_max_temperature", type.generate_max_temperature, -max_generate_value, max_generate_value);
    limits.check("generate_min_humidity",    type.generate_min_humidity,    -max_generate_value, max_generate_value);
    limits.check("generate_max_humidity",    type.generate_max_humidity,    -max_generate_value, max_generate_value);
    if (!(std::abs(type.generate_ratio) <= static_cast<float>(max_generate_value))) {
        limits.fail("generate_ratio is too large");
    }
    return limits.get_error();
}

// The indexes that the map editor, the type editors and the map generator read. The group of a tile of a map is
// found by shape_group, so each one names a group.
[[nodiscard]] auto find_terrain_group_reference_error(const std::vector<Terrain_group>& groups, const int terrain_count) -> std::optional<std::string>
{
    const int group_count = static_cast<int>(groups.size());
    for (std::size_t index = 0; index < groups.size(); ++index) {
        const Terrain_group& group = groups[index];
        Limit_check          limits{fmt::format("terrain group {}", index)};
        limits.check("shape_group",       group.shape_group,       0, std::min(group_count, Tile_group::count) - 1);
        limits.check("base_terrain_type", group.base_terrain_type, 0, terrain_count - 1);
        limits.check("link_first",        group.link_first,        0, terrain_count - 1);
        limits.check("link_last",         group.link_last,         0, terrain_count - 1);
        limits.check("promoted",          group.promoted,          -1, group_count - 1);
        limits.check("demoted",           group.demoted,           -1, group_count - 1);
        if (limits.get_error().has_value()) {
            return limits.get_error();
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto find_terrain_group_error(const std::vector<Terrain_group>& groups) -> std::optional<std::string>
{
    const int group_count = static_cast<int>(groups.size());
    if (group_count > Tile_group::count) {
        return fmt::format("{} terrain groups, and there can be {}", group_count, Tile_group::count);
    }
    for (std::size_t index = 0; index < groups.size(); ++index) {
        const Terrain_group& group = groups[index];
        Limit_check          limits{fmt::format("terrain group {}", index)};
        limits.check("link_group", group.link_group, -1, group_count - 1);
        for (std::size_t other = 0; other < index; ++other) {
            if (groups[other].base_terrain_type == group.base_terrain_type) {
                limits.fail(fmt::format("base_terrain_type is that of group {} too", other));
            }
        }
        if (limits.get_error().has_value()) {
            return limits.get_error();
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto find_replacement_rule_reference_error(const std::vector<Terrain_replacement_rule>& rules, const int terrain_count) -> std::optional<std::string>
{
    for (std::size_t index = 0; index < rules.size(); ++index) {
        const Terrain_replacement_rule& rule = rules[index];
        Limit_check                     limits{fmt::format("terrain replacement rule {}", index)};
        limits.check("primary",     rule.primary,     0, terrain_count - 1);
        limits.check("replacement", rule.replacement, 0, terrain_count - 1);
        for (const terrain_t terrain : rule.secondary) {
            limits.check("secondary", terrain, 0, terrain_count - 1);
        }
        if (limits.get_error().has_value()) {
            return limits.get_error();
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto find_terrain_type_reference_error(const std::vector<Terrain_type>& types) -> std::optional<std::string>
{
    const int terrain_count = static_cast<int>(types.size());
    for (std::size_t index = 0; index < types.size(); ++index) {
        Limit_check limits{make_type_name("terrain type", index, types[index].name)};
        limits.check("damaged_version", types[index].damaged_version, 0, terrain_count - 1);
        limits.check("generate_base",   types[index].generate_base,   0, terrain_count - 1);
        if (limits.get_error().has_value()) {
            return limits.get_error();
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto find_unit_type_reference_error(const std::vector<Unit_type>& types) -> std::optional<std::string>
{
    for (std::size_t index = 0; index < types.size(); ++index) {
        Limit_check limits{make_type_name("unit type", index, types[index].name)};
        limits.check("stealth_version", types[index].stealth_version, 0, static_cast<int>(types.size()) - 1);
        if (limits.get_error().has_value()) {
            return limits.get_error();
        }
    }
    return std::nullopt;
}

// The most that a strike can roll; modifiers are in tenths
[[nodiscard]] auto get_highest_strike(const int value, const std::initializer_list<int> modifiers) -> double
{
    double highest = static_cast<double>(value) * static_cast<double>(max_experience) / 10.0;
    for (const int modifier : modifiers) {
        highest *= std::max(1.0, std::abs(static_cast<double>(modifier)) / 10.0);
    }
    return highest;
}

constexpr std::size_t min_unit_type_count = 2; // none and the start unit

[[nodiscard]] auto find_unit_type_error(const Unit_type& type, const std::size_t index, const int highest_defence_bonus) -> std::optional<std::string>
{
    Limit_check limits{make_type_name("unit type", index, type.name)};
    const bool  is_city    = type.city_size > 0;
    const bool  is_in_game = (index != static_cast<std::size_t>(Unit_none)) && (is_city || (type.production_time > 0) || is_start_unit(type));
    const bool  is_carrier = (type.cargo_space > 0) && (type.cargo_types != 0u);
    if (!is_valid_city_name(type.name)) {
        limits.fail("name is too long or has characters that cannot be shown");
    }
    limits.check     ("tech_level",                type.tech_level,                0, max_value);
    limits.check     ("production_time",           type.production_time,           0, max_value);
    limits.check     ("city_size",                 type.city_size,                 0, max_city_size);
    limits.check_bits("flags",                     type.flags,                     Unit_flags::bit_count);
    limits.check     ("hitpoints",                 type.hit_points,                is_in_game ? 1 : 0, max_hit_points);
    limits.check     ("repair_per_turn",           type.repair_per_turn,           0, max_value);
    limits.check_bits("move_type_bits",            type.move_type_bits,            Movement_type::bit_count);
    limits.check     ("moves",                     type.move_points,               0, max_value);
    limits.check     ("terrain_defense",           type.terrain_defense,           0, max_value);
    limits.check     ("fuel",                      type.fuel,                      0, max_value);
    limits.check     ("refuel_per_turn",           type.refuel_per_turn,           0, max_value);
    limits.check_bits("cargo_types",               type.cargo_types,               Movement_type::bit_count);
    limits.check     ("cargo_space",               type.cargo_space,               0, max_value);
    limits.check     ("cargo_load_count_per_turn", type.cargo_load_count_per_turn, is_carrier ? 1 : 0, max_value);
    if (type.battle_type >= Battle_type::bit_count) {
        limits.fail(fmt::format("battle_type is {}, and it can be 0 to {}", type.battle_type, Battle_type::bit_count - 1));
    }
    limits.check("attack",                       type.attack,                       0, max_value);
    limits.check("defense",                      type.defense,                      0, max_value);
    limits.check("vision_range",                 type.vision_range,                 0, max_range);
    limits.check("visible_from",                 type.visible_from_range,           0, max_range);
    limits.check("range",                        type.range,                        0, max_range);
    limits.check("ranged_attack_ammo",           type.ranged_attack_ammo,           0, max_value);
    limits.check("ranged_attack_count_per_turn", type.ranged_attack_count_per_turn, 0, max_shot_count);
    limits.check("Sfx",                          type.audio_loop,                   0, max_sound_number);
    limits.check("Frequ",                        type.audio_frequency,              0, max_sound_number);

    // A type that attacks nothing can have any modifiers, and some of the original files have
    const int highest_attack  = *std::max_element(std::begin(type.attack),  std::end(type.attack));
    const int highest_defense = *std::max_element(std::begin(type.defense), std::end(type.defense));
    const double attack_result  = get_highest_strike(
        highest_attack, {type.city_light_ground_modifier, type.city_attack_modifier, type.ranged_attack_modifier, type.stealth_attack}
    );
    const double defense_result = get_highest_strike(highest_defense, {highest_defence_bonus, type.stealth_defense});
    if (attack_result > static_cast<double>(max_strike_result)) {
        limits.fail(fmt::format("attack with its modifiers can be {:.0f}, and the limit is {}", attack_result, max_strike_result));
    }
    if (defense_result > static_cast<double>(max_strike_result)) {
        limits.fail(fmt::format("defense with its modifiers can be {:.0f}, and the limit is {}", defense_result, max_strike_result));
    }
    return limits.get_error();
}

}

auto read_terrain_types(const std::string_view text, std::vector<Terrain_type>& out_types) -> std::optional<std::string>
{
    return read_types(
        text, "terrain_types", "terrain type", out_types,
        [](Object_reader& reader, Terrain_type& type) -> void {
            reader.read("move_type_allow_mask",     type.move_type_allow_mask);
            reader.read("move_cost",                type.move_cost);
            reader.read("threat",                   type.threat);
            reader.read("damaged_version",          type.damaged_version);
            reader.read("defence_bonus",            type.defence_bonus);
            reader.read("city_size",                type.city_size);
            reader.read("strength",                 type.strength);
            reader.read("move_type_level_mask",     type.move_type_level_mask);
            reader.read("flags",                    type.flags);
            reader.read("generate_elevation",       type.generate_elevation);
            reader.read("generate_priority",        type.generate_priority);
            reader.read("generate_base",            type.generate_base);
            reader.read("generate_min_temperature", type.generate_min_temperature);
            reader.read("generate_max_temperature", type.generate_max_temperature);
            reader.read("generate_min_humidity",    type.generate_min_humidity);
            reader.read("generate_max_humidity",    type.generate_max_humidity);
            reader.read("generate_ratio",           type.generate_ratio);
            reader.read("group",                    type.group);
            reader.read("name",                     type.name);
        }
    );
}

auto write_terrain_types(const std::span<const Terrain_type> types) -> std::string
{
    return write_types<Terrain_type>(
        types, "terrain_types",
        [](const Terrain_type& type, json& out) -> void {
            out["move_type_allow_mask"    ] = type.move_type_allow_mask;
            out["move_cost"               ] = type.move_cost;
            out["threat"                  ] = type.threat;
            out["damaged_version"         ] = type.damaged_version;
            out["defence_bonus"           ] = type.defence_bonus;
            out["city_size"               ] = type.city_size;
            out["strength"                ] = type.strength;
            out["move_type_level_mask"    ] = type.move_type_level_mask;
            out["flags"                   ] = type.flags;
            out["generate_elevation"      ] = type.generate_elevation;
            out["generate_priority"       ] = type.generate_priority;
            out["generate_base"           ] = type.generate_base;
            out["generate_min_temperature"] = type.generate_min_temperature;
            out["generate_max_temperature"] = type.generate_max_temperature;
            out["generate_min_humidity"   ] = type.generate_min_humidity;
            out["generate_max_humidity"   ] = type.generate_max_humidity;
            out["generate_ratio"          ] = type.generate_ratio;
            out["group"                   ] = type.group;
            out["name"                    ] = type.name;
        }
    );
}

auto read_terrain_groups(const std::string_view text, std::vector<Terrain_group>& out_groups) -> std::optional<std::string>
{
    return read_types(
        text, "terrain_groups", "terrain group", out_groups,
        [](Object_reader& reader, Terrain_group& group) -> void {
            reader.read("shape_group",       group.shape_group);
            reader.read("base_terrain_type", group.base_terrain_type);
            reader.read("link_first",        group.link_first);
            reader.read("link_last",         group.link_last);
            reader.read("link_group",        group.link_group);
            reader.read("promoted",          group.promoted);
            reader.read("demoted",           group.demoted);
        }
    );
}

auto write_terrain_groups(const std::span<const Terrain_group> groups) -> std::string
{
    return write_types<Terrain_group>(
        groups, "terrain_groups",
        [](const Terrain_group& group, json& out) -> void {
            out["shape_group"      ] = group.shape_group;
            out["base_terrain_type"] = group.base_terrain_type;
            out["link_first"       ] = group.link_first;
            out["link_last"        ] = group.link_last;
            out["link_group"       ] = group.link_group;
            out["promoted"         ] = group.promoted;
            out["demoted"          ] = group.demoted;
        }
    );
}

auto read_terrain_replacement_rules(const std::string_view text, std::vector<Terrain_replacement_rule>& out_rules) -> std::optional<std::string>
{
    return read_types(
        text, "terrain_replacement_rules", "terrain replacement rule", out_rules,
        [](Object_reader& reader, Terrain_replacement_rule& rule) -> void {
            reader.read("enabled",     rule.enabled);
            reader.read("equal",       rule.equal);
            reader.read("primary",     rule.primary);
            reader.read("secondary",   rule.secondary);
            reader.read("replacement", rule.replacement);
        }
    );
}

auto write_terrain_replacement_rules(const std::span<const Terrain_replacement_rule> rules) -> std::string
{
    return write_types<Terrain_replacement_rule>(
        rules, "terrain_replacement_rules",
        [](const Terrain_replacement_rule& rule, json& out) -> void {
            out["enabled"    ] = rule.enabled;
            out["equal"      ] = rule.equal;
            out["primary"    ] = rule.primary;
            out["secondary"  ] = rule.secondary;
            out["replacement"] = rule.replacement;
        }
    );
}

auto read_unit_types(const std::string_view text, std::vector<Unit_type>& out_types) -> std::optional<std::string>
{
    return read_types(
        text, "unit_types", "unit type", out_types,
        [](Object_reader& reader, Unit_type& type) -> void {
            reader.read("name",                         type.name);
            reader.read("tech_level",                   type.tech_level);
            reader.read("production_time",              type.production_time);
            reader.read("city_size",                    type.city_size);
            reader.read("flags",                        type.flags);
            reader.read("hitpoints",                    type.hit_points);
            reader.read("repair_per_turn",              type.repair_per_turn);
            reader.read("move_type_bits",               type.move_type_bits);
            reader.read("moves",                        type.move_points);
            reader.read("terrain_defense",              type.terrain_defense);
            reader.read("fuel",                         type.fuel);
            reader.read("refuel_per_turn",              type.refuel_per_turn);
            reader.read("cargo_types",                  type.cargo_types);
            reader.read("cargo_space",                  type.cargo_space);
            reader.read("cargo_load_count_per_turn",    type.cargo_load_count_per_turn);
            reader.read("battle_type",                  type.battle_type);
            reader.read("attack",                       type.attack);
            reader.read("defense",                      type.defense);
            reader.read("city_light_ground_modifier",   type.city_light_ground_modifier);
            reader.read("city_attack_modifier",         type.city_attack_modifier);
            reader.read("stealth_attack",               type.stealth_attack);
            reader.read("stealth_defense",              type.stealth_defense);
            reader.read("stealth_version",              type.stealth_version);
            reader.read("vision_range",                 type.vision_range);
            reader.read("visible_from",                 type.visible_from_range);
            reader.read("range",                        type.range);
            reader.read("ranged_attack_modifier",       type.ranged_attack_modifier);
            reader.read("ranged_attack_ammo",           type.ranged_attack_ammo);
            reader.read("ranged_attack_count_per_turn", type.ranged_attack_count_per_turn);
            reader.read("Sfx",                          type.audio_loop);
            reader.read("Frequ",                        type.audio_frequency);
        }
    );
}

auto write_unit_types(const std::span<const Unit_type> types) -> std::string
{
    return write_types<Unit_type>(
        types, "unit_types",
        [](const Unit_type& type, json& out) -> void {
            out["name"                        ] = type.name;
            out["tech_level"                  ] = type.tech_level;
            out["production_time"             ] = type.production_time;
            out["city_size"                   ] = type.city_size;
            out["flags"                       ] = type.flags;
            out["hitpoints"                   ] = type.hit_points;
            out["repair_per_turn"             ] = type.repair_per_turn;
            out["move_type_bits"              ] = type.move_type_bits;
            out["moves"                       ] = type.move_points;
            out["terrain_defense"             ] = type.terrain_defense;
            out["fuel"                        ] = type.fuel;
            out["refuel_per_turn"             ] = type.refuel_per_turn;
            out["cargo_types"                 ] = type.cargo_types;
            out["cargo_space"                 ] = type.cargo_space;
            out["cargo_load_count_per_turn"   ] = type.cargo_load_count_per_turn;
            out["battle_type"                 ] = type.battle_type;
            out["attack"                      ] = type.attack;
            out["defense"                     ] = type.defense;
            out["city_light_ground_modifier"  ] = type.city_light_ground_modifier;
            out["city_attack_modifier"        ] = type.city_attack_modifier;
            out["stealth_attack"              ] = type.stealth_attack;
            out["stealth_defense"             ] = type.stealth_defense;
            out["stealth_version"             ] = type.stealth_version;
            out["vision_range"                ] = type.vision_range;
            out["visible_from"                ] = type.visible_from_range;
            out["range"                       ] = type.range;
            out["ranged_attack_modifier"      ] = type.ranged_attack_modifier;
            out["ranged_attack_ammo"          ] = type.ranged_attack_ammo;
            out["ranged_attack_count_per_turn"] = type.ranged_attack_count_per_turn;
            out["Sfx"                         ] = type.audio_loop;
            out["Frequ"                       ] = type.audio_frequency;
        }
    );
}

namespace {

[[nodiscard]] auto in_file(const char* const file, const std::optional<std::string>& error) -> std::optional<std::string>
{
    return error.has_value() ? std::optional<std::string>{fmt::format("{}: {}", file, error.value())} : std::nullopt;
}

}

auto find_reference_error(const Definitions& definitions, const std::string_view file_name) -> std::optional<std::string>
{
    const int terrain_count = static_cast<int>(definitions.terrain_types.size());
    if (file_name == c_terrain_types_file) {
        if ((terrain_count < min_terrain_type_count) || (terrain_count > Base_tiles::count)) {
            return fmt::format("{}: {} terrain types, and there can be {} to {}", c_terrain_types_file, terrain_count, min_terrain_type_count, Base_tiles::count);
        }
        return in_file(c_terrain_types_file, find_terrain_type_reference_error(definitions.terrain_types));
    }
    if (file_name == c_terrain_groups_file) {
        return in_file(c_terrain_groups_file, find_terrain_group_reference_error(definitions.terrain_groups, terrain_count));
    }
    if (file_name == c_terrain_replacement_rules_file) {
        return in_file(c_terrain_replacement_rules_file, find_replacement_rule_reference_error(definitions.terrain_replacement_rules, terrain_count));
    }
    ERHE_VERIFY(file_name == c_unit_types_file);
    return in_file(c_unit_types_file, find_unit_type_reference_error(definitions.unit_types));
}

auto find_reference_error(const Definitions& definitions) -> std::optional<std::string>
{
    for (const char* const file_name : {c_terrain_types_file, c_terrain_groups_file, c_terrain_replacement_rules_file, c_unit_types_file}) {
        const std::optional<std::string> error = find_reference_error(definitions, file_name);
        if (error.has_value()) {
            return error;
        }
    }
    return std::nullopt;
}

auto find_definition_error(const Definitions& definitions) -> std::optional<std::string>
{
    const std::vector<Terrain_type>& terrain_types = definitions.terrain_types;
    const std::vector<Unit_type>&    unit_types    = definitions.unit_types;
    const std::optional<std::string> reference_error = find_reference_error(definitions);
    if (reference_error.has_value()) {
        return reference_error;
    }
    if (const std::optional<std::string> group_error = find_terrain_group_error(definitions.terrain_groups); group_error.has_value()) {
        return in_file(c_terrain_groups_file, group_error);
    }
    if (definitions.terrain_replacement_rules.size() > static_cast<std::size_t>(max_rule_count)) {
        return fmt::format("{}: {} terrain replacement rules, and there can be {}", c_terrain_replacement_rules_file, definitions.terrain_replacement_rules.size(), max_rule_count);
    }
    if ((unit_types.size() < min_unit_type_count) || (unit_types.size() > static_cast<std::size_t>(max_unit_type_count))) {
        return fmt::format("{}: {} unit types, and there can be {} to {}", c_unit_types_file, unit_types.size(), min_unit_type_count, max_unit_type_count);
    }

    int highest_defence_bonus = 0;
    for (std::size_t index = 0; index < terrain_types.size(); ++index) {
        const std::optional<std::string> error = find_terrain_type_error(terrain_types[index], index);
        if (error.has_value()) {
            return in_file(c_terrain_types_file, error);
        }
        highest_defence_bonus = std::max(highest_defence_bonus, terrain_types[index].defence_bonus);
    }
    for (std::size_t index = 0; index < unit_types.size(); ++index) {
        const std::optional<std::string> error = find_unit_type_error(unit_types[index], index, highest_defence_bonus);
        if (error.has_value()) {
            return in_file(c_unit_types_file, error);
        }
    }

    // What the setup of a game and a capture look for
    const std::ptrdiff_t start_unit_count = std::count_if(unit_types.begin() + 1, unit_types.end(), is_start_unit);
    if (start_unit_count != 1) {
        return fmt::format("{}: {} unit types are the start unit that each player begins with, and there is one", c_unit_types_file, start_unit_count);
    }
    if (std::any_of(unit_types.begin() + 1, unit_types.end(), [](const Unit_type& type) -> bool { return is_start_unit(type) && (type.city_size > 0); })) {
        return fmt::format("{}: the start unit that each player begins with is a city", c_unit_types_file);
    }
    for (int city_size = 1; city_size <= max_city_size; ++city_size) {
        const bool has_type = std::any_of(unit_types.begin() + 1, unit_types.end(), [city_size](const Unit_type& type) -> bool { return type.city_size == city_size; });
        if (!has_type) {
            return fmt::format("{}: no unit type is a city of size {}", c_unit_types_file, city_size);
        }
    }
    if (std::none_of(terrain_types.begin(), terrain_types.end(), [](const Terrain_type& type) -> bool { return type.city_size > 0; })) {
        return fmt::format("{}: no terrain type is a place for a city", c_terrain_types_file);
    }
    return std::nullopt;
}

auto read_definitions(const std::span<const Definition_text> texts, Definitions& out_definitions) -> std::optional<std::string>
{
    constexpr std::array<const char*, definition_file_count> file_names{
        c_terrain_types_file, c_terrain_groups_file, c_terrain_replacement_rules_file, c_unit_types_file
    };
    std::array<const Definition_text*, definition_file_count> files{};
    std::size_t                                               size = 0;
    for (const Definition_text& text : texts) {
        const std::array<const char*, definition_file_count>::const_iterator i = std::find(file_names.begin(), file_names.end(), text.name);
        if (i == file_names.end()) {
            return fmt::format("this program does not read the file {}", is_valid_city_name(text.name) ? text.name : std::string{"with a name that cannot be shown"});
        }
        const Definition_text*& file = files[static_cast<std::size_t>(i - file_names.begin())];
        if (file != nullptr) {
            return fmt::format("{} is there twice", text.name);
        }
        file  = &text;
        size += text.text.size();
    }
    if (size > max_definition_text_size) {
        return fmt::format("the texts have {} bytes, and the limit is {}", size, max_definition_text_size);
    }
    for (std::size_t i = 0; i < definition_file_count; ++i) {
        if (files[i] == nullptr) {
            return fmt::format("{} is missing", file_names[i]);
        }
    }

    Definitions definitions;
    const std::array<std::optional<std::string>, definition_file_count> errors{
        read_terrain_types            (files[0]->text, definitions.terrain_types),
        read_terrain_groups           (files[1]->text, definitions.terrain_groups),
        read_terrain_replacement_rules(files[2]->text, definitions.terrain_replacement_rules),
        read_unit_types               (files[3]->text, definitions.unit_types)
    };
    for (std::size_t i = 0; i < definition_file_count; ++i) {
        if (errors[i].has_value()) {
            return fmt::format("{}: {}", file_names[i], errors[i].value());
        }
    }
    const std::optional<std::string> error = find_definition_error(definitions);
    if (!error.has_value()) {
        out_definitions = std::move(definitions);
    }
    return error;
}

} // namespace power_deluxe
