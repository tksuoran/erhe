#include "unit_purpose.hpp"

#include "agent_format.hpp"
#include "combat.hpp"
#include "game_rules.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <tuple>

namespace power_deluxe {

namespace {

constexpr std::size_t ground_index = 1; // of Unit_type::attack and defense; a city is ground

[[nodiscard]] auto to_decimal(const int numerator) -> std::string
{
    return fmt::format("{:g}", static_cast<double>(numerator) / static_cast<double>(City_attack::denominator));
}

[[nodiscard]] auto get_close_city_attack(const Unit_type& type) -> int
{
    return type.attack[ground_index] * type.city_attack_modifier * Strike_factors::neutral_modifier;
}

// Ships are left out: they can not come near every city
[[nodiscard]] auto is_land_or_air(const Unit_type& type) -> bool
{
    constexpr uint32_t ground_bits = (1u << Movement_type::bit_light_ground) | (1u << Movement_type::bit_heavy_ground);
    return is_aircraft(type) || ((type.move_type_bits & ground_bits) != 0u);
}

}

auto get_city_attack(const Unit_type& type) -> City_attack
{
    const int close = get_close_city_attack(type);
    const int fired = has_ranged_attack(type, Unit_mode::normal) ? (type.attack[ground_index] * type.city_attack_modifier * type.ranged_attack_modifier) : 0;
    return ((fired > 0) && (fired >= close)) ? City_attack{.numerator = fired, .is_fired = true} : City_attack{.numerator = close};
}

auto describe_city_attack(const Unit_type& type) -> std::string
{
    return to_decimal(get_city_attack(type).numerator);
}

auto find_best_city_attacker(const Tiles& tiles, const int technology) -> unit_t
{
    unit_t                     best = Unit_none;
    std::tuple<int, bool, int> best_score{0, false, 0};
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type = tiles.get_unit_type(type_id);
        if (!can_be_produced(type) || (type.hit_points <= 0) || (type.tech_level > technology) || !is_land_or_air(type)) {
            continue;
        }
        const City_attack                attack = get_city_attack(type);
        const std::tuple<int, bool, int> score{attack.numerator, attack.is_fired, -type.tech_level};
        if ((attack.numerator > 0) && ((best == Unit_none) || (score > best_score))) {
            best       = type_id;
            best_score = score;
        }
    }
    return best;
}

auto is_outdated(const Tiles& tiles, const unit_t type, const int technology) -> bool
{
    const unit_t best = find_best_city_attacker(tiles, technology);
    return
        (best != Unit_none) &&
        (get_city_attack(tiles.get_unit_type(best)).numerator >= (2 * get_city_attack(tiles.get_unit_type(type)).numerator));
}

auto describe_new_type(const Tiles& tiles, const Agent_names& names, const unit_t type_id, const int production_factor, const int technology) -> std::string
{
    const Unit_type& type = tiles.get_unit_type(type_id);
    std::string      text = fmt::format(
        "You can make {} now: attack air {} ground {} sea {} sub {} city {}",
        names.get_unit_type(type_id), type.attack[0], type.attack[1], type.attack[2], type.attack[3], to_decimal(get_close_city_attack(type))
    );
    if (has_ranged_attack(type, Unit_mode::normal)) {
        text += fmt::format(
            ", fires {} a turn up to {} hexes with attack x{:g}", type.ranged_attack_count_per_turn, get_mode_values(type, Unit_mode::normal).range,
            static_cast<double>(type.ranged_attack_modifier) / static_cast<double>(Strike_factors::neutral_modifier)
        );
    }
    if ((type.cargo_space > 0) && (type.cargo_types != 0u)) {
        text += fmt::format(", carries {}", type.cargo_space);
    }
    text += fmt::format(
        ", defense against ground {}, {} turns in a City{}", type.defense[ground_index],
        get_production_time(tiles, tiles.get_city_unit_type(largest_city_size), type_id, production_factor, 0), largest_city_size
    );
    if (find_best_city_attacker(tiles, technology) == type_id) {
        text += fmt::format("; your best land or air type against cities{}", get_city_attack(type).is_fired ? fmt::format(", {} by fire", describe_city_attack(type)) : std::string{});
    }
    return text + ".";
}

} // namespace power_deluxe
