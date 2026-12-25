#include "tiles.hpp"

#include "core_log.hpp"
#include "file_util.hpp"
#include "map.hpp"
#include "tile_shape.hpp"
#include "types.hpp"

#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>

namespace hextiles {

Tiles::Tiles(const std::filesystem::path& definitions_directory)
    : m_definitions_directory{definitions_directory}
{
    Definitions definitions;
    std::string error;
    const bool  is_read =
        load_file(c_terrain_types_file,             read_terrain_types,             definitions.terrain_types,             error) &&
        load_file(c_terrain_groups_file,            read_terrain_groups,            definitions.terrain_groups,            error) &&
        load_file(c_terrain_replacement_rules_file, read_terrain_replacement_rules, definitions.terrain_replacement_rules, error) &&
        load_file(c_unit_types_file,                read_unit_types,                definitions.unit_types,                error);
    if (!is_read || !set_definitions(std::move(definitions), error)) {
        throw std::runtime_error{error};
    }
}

auto Tiles::get_definitions() const -> Definitions
{
    return Definitions{
        .terrain_types             = m_terrain_types,
        .terrain_groups            = m_terrain_groups,
        .terrain_replacement_rules = m_terrain_replacement_rules,
        .unit_types                = m_unit_types
    };
}

// Those with an index that would be read out of range are refused. What only a game can not take is told: the editors can repair it.
auto Tiles::set_definitions(Definitions&& definitions, std::string& out_error) -> bool
{
    constexpr std::size_t max_unit_type_count = static_cast<std::size_t>(Unit_group::width * Unit_group::height); // of these there are images
    if (definitions.unit_types.size() > max_unit_type_count) {
        definitions.unit_types.resize(max_unit_type_count);
    }
    const bool is_empty = definitions.terrain_types.empty() && definitions.terrain_groups.empty() && definitions.terrain_replacement_rules.empty() && definitions.unit_types.empty();
    if (!is_empty) {
        const std::optional<std::string> reference_error = find_reference_error(definitions);
        if (reference_error.has_value()) {
            out_error = fmt::format("{}: {}", erhe::file::to_string(m_definitions_directory), reference_error.value());
            return false;
        }
        const std::optional<std::string> error = find_definition_error(definitions);
        if (error.has_value()) {
            const std::string text = fmt::format("No game can be played with the definitions in {}: {}", erhe::file::to_string(m_definitions_directory), error.value());
            log_file->error("{}", text);
            erhe::file::add_file_notice(text);
        }
    }
    m_terrain_types             = std::move(definitions.terrain_types);
    m_terrain_groups            = std::move(definitions.terrain_groups);
    m_terrain_replacement_rules = std::move(definitions.terrain_replacement_rules);
    m_unit_types                = std::move(definitions.unit_types);
    update_terrain_groups();
    fit_terrain_replacement_rules();
    return true;
}

// A new load of one file; when that fails the definitions stay as they are
template <typename T>
void Tiles::reload(const char* const file_name, Reader<T>* const read_types, std::vector<T> Definitions::* const types)
{
    Definitions definitions = get_definitions();
    std::string error;
    if (!load_file(file_name, read_types, definitions.*types, error) || !set_definitions(std::move(definitions), error)) {
        log_file->error("{}", error);
        erhe::file::add_file_notice(error);
    }
}

Tiles::Tiles(Definitions&& definitions)
    : m_terrain_types            {std::move(definitions.terrain_types)}
    , m_terrain_groups           {std::move(definitions.terrain_groups)}
    , m_terrain_replacement_rules{std::move(definitions.terrain_replacement_rules)}
    , m_unit_types               {std::move(definitions.unit_types)}
{
    update_terrain_groups();
    fit_terrain_replacement_rules();
}

auto Tiles::get_definition_texts() const -> std::vector<Definition_text>
{
    return {
        Definition_text{.name = c_terrain_types_file,             .text = write_terrain_types            (m_terrain_types)},
        Definition_text{.name = c_terrain_groups_file,            .text = write_terrain_groups           (m_terrain_groups)},
        Definition_text{.name = c_terrain_replacement_rules_file, .text = write_terrain_replacement_rules(m_terrain_replacement_rules)},
        Definition_text{.name = c_unit_types_file,                .text = write_unit_types               (m_unit_types)}
    };
}

auto make_tiles(const std::span<const Definition_text> texts, std::string& out_error) -> std::shared_ptr<const Tiles>
{
    Definitions                      definitions;
    const std::optional<std::string> error = read_definitions(texts, definitions);
    out_error = error.value_or(std::string{});
    return error.has_value() ? nullptr : std::make_shared<const Tiles>(std::move(definitions));
}

auto copy_for_game(const Tiles& tiles, std::string& out_error) -> std::shared_ptr<const Tiles>
{
    return make_tiles(tiles.get_definition_texts(), out_error);
}

// A file that is missing leaves the types as they are, one that can not be read is an error
template <typename T>
auto Tiles::load_file(const char* const file_name, Reader<T>* const read_types, std::vector<T>& out_types, std::string& out_error) const -> bool
{
    const std::filesystem::path path = erhe::file::get_configuration_path(m_definitions_directory / file_name);
    const std::string           text = read_file_string(path);
    if (text.empty()) {
        return true;
    }
    const std::optional<std::string> error = read_types(text, out_types);
    if (error.has_value()) {
        out_error = fmt::format("{}: {}", erhe::file::to_string(path), error.value());
    }
    return !error.has_value();
}

// The text is read back as the next start reads it
template <typename T>
void Tiles::save(const char* const file_name, const std::string& text, Reader<T>* const read_types, std::vector<T> Definitions::* const types) const
{
    Definitions                definitions = get_definitions();
    std::optional<std::string> error       = read_types(text, definitions.*types);
    if (!error.has_value()) {
        error = find_reference_error(definitions, file_name);
    }
    if (error.has_value()) {
        const std::string notice = fmt::format("{} was not saved, the program could not start with it: {}", erhe::file::to_string(m_definitions_directory / file_name), error.value());
        log_file->error("{}", notice);
        erhe::file::add_file_notice(notice);
        return;
    }
    save_file(file_name, text);
}

void Tiles::save_file(const char* const file_name, const std::string& text) const
{
    std::string error = fmt::format("cannot make the directory {}", erhe::file::to_string(m_definitions_directory));
    if (
        !erhe::file::ensure_directory_exists(m_definitions_directory) || // that of the user can be new
        !erhe::file::write_file_via_temp(m_definitions_directory / file_name, text, &error)
    ) {
        erhe::file::add_file_notice(error);
    }
}

auto Tiles::definition_path(const char* file_name) const -> std::string
{
    return (m_definitions_directory / file_name).string();
}

using json = nlohmann::json;

auto Tiles::get_terrain_type(terrain_t terrain) const -> const Terrain_type&
{
    ERHE_VERIFY(terrain < m_terrain_types.size());
    return m_terrain_types[terrain];
}

auto Tiles::get_terrain_type(terrain_t terrain) -> Terrain_type&
{
    ERHE_VERIFY(terrain < m_terrain_types.size());
    return m_terrain_types[terrain];
}

auto Tiles::get_terrain_type_count() const -> size_t
{
    return m_terrain_types.size();
}

auto Tiles::get_terrain_group_count() const -> size_t
{
    return m_terrain_groups.size();
}

auto Tiles::get_terrain_replacement_rule_count() const -> size_t
{
    return m_terrain_replacement_rules.size();
}

auto Tiles::get_unit_type_count() const -> size_t
{
    return m_unit_types.size();
}

auto Tiles::get_unit_type(unit_t unit) const -> const Unit_type&
{
    ERHE_VERIFY(unit < m_unit_types.size());
    return m_unit_types[unit];
}

auto Tiles::get_unit_type(unit_t unit) -> Unit_type&
{
    ERHE_VERIFY(unit < m_unit_types.size());
    return m_unit_types[unit];
}

auto Tiles::get_city_unit_type(int city_size) const -> unit_t
{
    for (unit_t t = 1; t < m_unit_types.size(); ++t) {
        if (m_unit_types[t].city_size == city_size) {
            return t;
        }
    }
    return 0;
}

auto Tiles::get_start_unit_type() const -> unit_t
{
    for (unit_t t = 1; t < m_unit_types.size(); ++t) {
        if (is_start_unit(m_unit_types[t])) {
            return t;
        }
    }
    return Unit_none;
}

auto Tiles::get_terrain_group(size_t group) const -> const Terrain_group&
{
    ERHE_VERIFY(group < m_terrain_groups.size());
    return m_terrain_groups.at(group);
}

auto Tiles::get_terrain_group(size_t group) -> Terrain_group&
{
    ERHE_VERIFY(group < m_terrain_groups.size());
    return m_terrain_groups.at(group);
}

auto Tiles::get_terrain_replacement_rule(size_t replacement_rule) const -> const Terrain_replacement_rule&
{
    ERHE_VERIFY(replacement_rule < m_terrain_replacement_rules.size());
    return m_terrain_replacement_rules.at(replacement_rule);
}

auto Tiles::get_terrain_replacement_rule(size_t replacement_rule) -> Terrain_replacement_rule&
{
    ERHE_VERIFY(replacement_rule < m_terrain_replacement_rules.size());
    return m_terrain_replacement_rules.at(replacement_rule);
}

auto Tiles::get_terrain_from_tile(terrain_tile_t terrain_tile) const -> terrain_t
{
    if (terrain_tile < Base_tiles::count) {
        return static_cast<terrain_t>(terrain_tile);
    }

    const int group_id = (terrain_tile - Base_tiles::count) / (Tile_group::width * Tile_group::height);
    ERHE_VERIFY(group_id < Tile_group::count);
    ERHE_VERIFY(group_id < m_terrain_groups.size());

    const auto&     terrain_group      = m_terrain_groups.at(group_id);
    const terrain_t base_terrain       = terrain_group.base_terrain_type;
    const auto&     base_terrain_type  = m_terrain_types[base_terrain];
    const int       base_terrain_group = base_terrain_type.group;
    if (base_terrain_group != group_id) {
        log_tiles->error("base terrain group != group");
        //ERHE_VERIFY(m_terrain_types[multishape.base_terrain_type].group == group);
    }
    return terrain_group.base_terrain_type;
}

auto Tiles::is_terrain_tile(const terrain_tile_t terrain_tile) const -> bool
{
    if (terrain_tile < Base_tiles::count) {
        return static_cast<std::size_t>(terrain_tile) < m_terrain_types.size();
    }
    const std::size_t group_id = static_cast<std::size_t>((terrain_tile - Base_tiles::count) / (Tile_group::width * Tile_group::height));
    return (group_id < static_cast<std::size_t>(Tile_group::count)) && (group_id < m_terrain_groups.size());
}

auto Tiles::get_terrain_tile_from_terrain(terrain_t terrain) const -> terrain_tile_t
{
    return static_cast<terrain_tile_t>(terrain);
}

auto Tiles::get_terrain_group_tile(int group, unsigned int neighbor_mask) const -> terrain_tile_t
{
    ERHE_VERIFY(group < m_terrain_groups.size());
    const auto shape_group = m_terrain_groups[group].shape_group;
    ERHE_VERIFY(shape_group < Tile_group::count);
    return static_cast<terrain_tile_t>(
        Base_tiles::count +
        shape_group * Tile_group::width * Tile_group::height + neighbor_mask
    );
}

#pragma region Terrain type IO
namespace {

auto convert_city_size(const int csize) -> int
{
    switch (csize) {
        case 16: return 4;
        case 14: return 3;
        case 12: return 2;
        case 10: return 1;
        default: return 0;
    }
}

}

void Tiles::load_terrain_defs()
{
    reload(c_terrain_types_file, read_terrain_types, &Definitions::terrain_types);
}

void Tiles::save_terrain_defs()
{
    save(c_terrain_types_file, write_terrain_types(m_terrain_types), read_terrain_types, &Definitions::terrain_types);
}
#pragma endregion Terrain type IO
#pragma region Terrain group IO
void Tiles::update_terrain_groups()
{
    for (auto& terrain_type : m_terrain_types) {
        terrain_type.group = -1;
    }
    for (int group_id = 0; group_id < m_terrain_groups.size(); ++group_id) {
        Terrain_group& group = m_terrain_groups[group_id];
        ERHE_VERIFY(group.base_terrain_type < Base_tiles::count);
        m_terrain_types[group.base_terrain_type].group = group_id;
    }
}

void Tiles::load_terrain_group_defs()
{
#if 0
    terrain_t Terrain_water_deep       { 1u};
    terrain_t Terrain_water_deep_medium{ 2u};
    terrain_t Terrain_water_medium     { 3u};
    terrain_t Terrain_water_medium_low { 4u};
    terrain_t Terrain_water_low        { 5u};
    terrain_t Terrain_water_low_plain  { 6u};
    terrain_t Terrain_road             {20u};
    terrain_t Terrain_peak             {28u};
    terrain_t Terrain_forest           {41u};
    terrain_t Terrain_mountain         {45u};
    terrain_t t0{0};
    terrain_t t11{11};
    terrain_t t18{18};
    terrain_t t22{22};
    terrain_t t29{29};
    terrain_t t44{44};
    terrain_t t49{49};

    m_terrain_groups.clear();
    m_terrain_groups.push_back(
        Terrain_group{
            .shape_group       = 0,
            .base_terrain_type = Terrain_road,
            .link_first        = { t11, t0, t0 },
            .link_last         = { t22, t0, t0 },
            .link_group        = { -1, -1, -1 },
            .promoted          = -1,
            .demoted           = -1
        }
    );
    m_terrain_groups.push_back(
        Terrain_group{
            .shape_group       = 1,
            .base_terrain_type = Terrain_peak,
            .link_first        = { Terrain_peak, t0, t0 },
            .link_last         = { t29,          t0, t0 },
            .link_group        = { -1, -1, -1 },
            .promoted          = -1,
            .demoted           = 3
        }
    );
    m_terrain_groups.push_back(
        Terrain_group{
            .shape_group       = 2,
            .base_terrain_type = Terrain_forest,
            .link_first        = { Terrain_forest, t0, t0 },
            .link_last         = { t44,            t0, t0 },
            .link_group        = { -1, -1, -1 },
            .promoted          = -1,
            .demoted           = -1
        }
    );
    m_terrain_groups.push_back(
        Terrain_group{
            .shape_group       = 3,
            .base_terrain_type = Terrain_mountain,
            .link_first        = { Terrain_mountain, Terrain_peak, t0 },
            .link_last         = { t49, t29, t0 },
            .link_group        = { 1, -1, -1 },
            .promoted          =  1,
            .demoted           = -1
        }
    );
    m_terrain_groups.push_back(
        Terrain_group{
            .shape_group       = 4,
            .base_terrain_type = Terrain_water_low_plain,
            .link_first        = { Terrain_water_low, t0, t0 },
            .link_last         = { t18,               t0, t0 },
            .link_group        = {  5,  6, -1 },
            .promoted          = -1,
            .demoted           = -1
        }
    );
    m_terrain_groups.push_back(
        Terrain_group{
            .shape_group       = 5,
            .base_terrain_type = Terrain_water_medium_low,
            .link_first        = { Terrain_water_medium,     t0, t0 },
            .link_last         = { Terrain_water_medium_low, t0, t0 },
            .link_group        = { 6, -1, -1 },
            .promoted          = -1,
            .demoted           = -1
        }
    );
    m_terrain_groups.push_back(
        Terrain_group{
            .shape_group       = 6,
            .base_terrain_type = Terrain_water_deep_medium,
            .link_first        = { Terrain_water_deep,        t0, t0 },
            .link_last         = { Terrain_water_deep_medium, t0, t0 },
            .link_group        = { -1, -1, -1 },
            .promoted          = -1,
            .demoted           = -1
        }
    );

    //                             b   f0  f1  f2  l0  l1  l2  g0  g1  g2  p   d
    //m_terrain_groups.emplace_back( 20, 11, -1, -1, 22, -1, -1, -1, -1, -1, -1, -1 ); // 0 Road
    //m_terrain_groups.emplace_back( 28, 28, -1, -1, 29, -1, -1, -1, -1, -1, -1,  3 ); // 1 Peak
    //m_terrain_groups.emplace_back( 41, 41, -1, -1, 44, -1, -1, -1, -1, -1, -1, -1 ); // 2 Forest
    //m_terrain_groups.emplace_back( 45, 45, 28, -1, 49, 29, -1,  1, -1, -1,  1, -1 ); // 3 Mountain
    //m_terrain_groups.emplace_back(  6,  5, -1, -1, 18, -1, -1,  5,  6, -1, -1, -1 ); // 4 Water Low - plain (coast)
    //m_terrain_groups.emplace_back(  4,  3, -1, -1,  4, -1, -1,  6, -1, -1, -1, -1 ); // 5 Water Medium - low
    //m_terrain_groups.emplace_back(  2,  1, -1, -1,  2, -1, -1, -1, -1, -1, -1, -1 ); // 6 Water Deep - medium
    save_terrain_group_defs();
#endif

    reload(c_terrain_groups_file, read_terrain_groups, &Definitions::terrain_groups);
}

void Tiles::save_terrain_group_defs()
{
    save(c_terrain_groups_file, write_terrain_groups(m_terrain_groups), read_terrain_groups, &Definitions::terrain_groups);
}
#pragma endregion Terrain group IO
#pragma region Terrain replacement rule IO
void Tiles::load_terrain_replacement_rule_defs()
{
#if 0
    constexpr terrain_t Terrain_peak              = 28u;
    constexpr terrain_t Terrain_mountain          = 45u;
    constexpr terrain_t Terrain_water_deep        =  1u;
    constexpr terrain_t Terrain_water_deep_medium =  2u;
    constexpr terrain_t Terrain_water_medium      =  3u;
    constexpr terrain_t Terrain_water_medium_low  =  4u;
    constexpr terrain_t Terrain_water_low         =  5u;
    constexpr terrain_t Terrain_water_low_plain   =  6u;
    constexpr terrain_t Terrain_plain             = 31u;

    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_water_medium,
            .secondary   = { Terrain_plain },
            .replacement = Terrain_water_low_plain
        }
    );
    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_water_deep,
            .secondary   = { Terrain_plain },
            .replacement = Terrain_water_low_plain
        }
    );

    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_water_low,
            .secondary   = { Terrain_plain },
            .replacement = Terrain_water_low_plain
        }
    );

    // Replace non-low water next to plain with coast
    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_plain,
            .secondary   = { Terrain_water_deep, Terrain_water_medium  },
            .replacement = Terrain_water_low_plain
        }
    );

    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_plain,
            .secondary   = { Terrain_water_deep, Terrain_water_medium },
            .replacement = Terrain_water_low_plain
        }
    );

    // Replace deep water next to low water with medium water
    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_water_low,
            .secondary   = { Terrain_water_deep },
            .replacement = Terrain_water_medium
        }
    );

    // Replace non-ground next to plain with coast
    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = false,
            .primary     = Terrain_plain,
            .secondary   = { Terrain_plain, Terrain_mountain, Terrain_peak },
            .replacement = Terrain_water_low_plain
        }
    );

    // Replace low water next to medium water with medium low water
    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_water_medium,
            .secondary   = { Terrain_water_low },
            .replacement = Terrain_water_medium_low
        }
    );

    // Replace deep water next to medium water with deep medium water
    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_water_medium,
            .secondary   = { Terrain_water_deep },
            .replacement = Terrain_water_deep_medium
        }
    );

    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_water_low_plain,
            .secondary   = { Terrain_water_medium },
            .replacement = Terrain_water_medium_low
        }
    );

    m_terrain_replacement_rules.push_back(
        Terrain_replacement_rule{
            .equal       = true,
            .primary     = Terrain_water_deep,
            .secondary   = { Terrain_water_low_plain },
            .replacement = Terrain_water_deep_medium
        }
    );

    save_terrain_replacement_rule_defs();
#endif
    reload(c_terrain_replacement_rules_file, read_terrain_replacement_rules, &Definitions::terrain_replacement_rules);
}

// The editor has three secondary terrains for each rule
void Tiles::fit_terrain_replacement_rules()
{
    for (auto& rule : m_terrain_replacement_rules) {
        if (rule.secondary.size() > 3) {
            rule.secondary.erase(rule.secondary.begin() + 3, rule.secondary.end());
        }
        while (rule.secondary.size() < 3) {
            rule.secondary.push_back(terrain_t{0});
        }
    }
}

void Tiles::save_terrain_replacement_rule_defs()
{
    save(c_terrain_replacement_rules_file, write_terrain_replacement_rules(m_terrain_replacement_rules), read_terrain_replacement_rules, &Definitions::terrain_replacement_rules);
}
#pragma endregion Terrain replacement rule IO
#pragma region Unit type IO
namespace {

auto convert_btype(const int value) -> uint32_t
{
    switch (value) {
        case 1:  return Battle_type::bit_air;
        case 2:  return Battle_type::bit_ground;
        case 3:  return Battle_type::bit_sea;
        case 4:  return Battle_type::bit_underwater;
        case 5:  return Battle_type::bit_city;
        default: return 0;
    }
}

}

void Tiles::load_unit_defs()
{
    //load_unit_defs_v1();
    //save_unit_defs();
    reload(c_unit_types_file, read_unit_types, &Definitions::unit_types);
}

void Tiles::save_unit_defs()
{
    save(c_unit_types_file, write_unit_types(m_unit_types), read_unit_types, &Definitions::unit_types);
}

void Tiles::load_unit_defs_v1()
{
    const std::string def_data = read_file_string(definition_path("unit_types_v1.json"));
    if (def_data.empty()) {
        return;
    }
    const auto  j = json::parse(def_data);
    const auto& json_unit_types = j["unit_types"];
    m_unit_types.reserve(json_unit_types.size());
    for (const auto& json_unit_type : json_unit_types) {
        Unit_type unit_type;
        unit_type.name            = json_unit_type["Name" ];

        // Production
        unit_type.tech_level      = json_unit_type["Tech" ];
        unit_type.production_time = json_unit_type["PTime"];
        unit_type.city_size       = 0;

        // flags
        int levels   = json_unit_type["Levels"];
        int specials = json_unit_type["Specials"];

        static constexpr int SA_HAS_PARACH    =   1;
        static constexpr int SA_DO_PLAIN      =   2;
        static constexpr int SA_DO_FIELD      =   4;
        static constexpr int SA_DO_ROAD       =   8;
        static constexpr int SA_DO_BRIDGE     =  16;
        static constexpr int SA_DO_FORTRESS   =  32;
        static constexpr int SA_DO_NOT_CDEF   =  64;
        static constexpr int SA_NCITY_LOAD    = 128;
        static constexpr int SA_NPRCH_UNLOAD  = 256;

        if (specials & SA_HAS_PARACH) {
            unit_type.flags |= (1u << Unit_flags::bit_has_parachute);
        }
        if (specials & SA_DO_PLAIN) {
            unit_type.flags |= (1u << Unit_flags::bit_can_build_plain);
        }
        if (specials & SA_DO_FIELD) {
            unit_type.flags |= (1u << Unit_flags::bit_can_build_field);
        }
        if (specials & SA_DO_ROAD) {
            unit_type.flags |= (1u << Unit_flags::bit_can_build_road);
        }
        if (specials & SA_DO_BRIDGE) {
            unit_type.flags |= (1u << Unit_flags::bit_can_build_bridge);
        }
        if (specials & SA_DO_FORTRESS) {
            unit_type.flags |= (1u << Unit_flags::bit_can_build_fortress);
        }
        if ((specials & SA_DO_NOT_CDEF) == 0) {
            unit_type.flags |= (1u << Unit_flags::bit_city_defense);
        }
        if ((specials & SA_NCITY_LOAD) == 0) {
            unit_type.flags |= (1u << Unit_flags::bit_city_load);
        }
        if ((specials & SA_NPRCH_UNLOAD) == 0) {
            unit_type.flags |= (1u << Unit_flags::bit_airdrop_unload);
        }

        if (levels > 0) {
            unit_type.flags |= (1u << Unit_flags::bit_has_stealth_mode);
        }

        unit_type.hit_points                   = json_unit_type["Hits"     ];
        unit_type.repair_per_turn              = json_unit_type["Repair"   ];
        unit_type.move_type_bits               = json_unit_type["MType"    ];
        unit_type.move_points[0]               = json_unit_type["Moves"    ][0];
        unit_type.move_points[1]               = json_unit_type["Moves"    ][1];
        unit_type.terrain_defense              = json_unit_type["TDef"     ];
        unit_type.fuel                         = json_unit_type["Fuel"     ];
        unit_type.refuel_per_turn              = json_unit_type["Refuel"   ];
        unit_type.cargo_types                  = json_unit_type["CType"    ];
        unit_type.cargo_space                  = json_unit_type["Cargo"    ];
        unit_type.cargo_load_count_per_turn    = json_unit_type["Loading"  ];
        unit_type.battle_type                  = convert_btype(json_unit_type["BType"]);
        unit_type.attack[0]                    = json_unit_type["Attack"   ][0];
        unit_type.attack[1]                    = json_unit_type["Attack"   ][1];
        unit_type.attack[2]                    = json_unit_type["Attack"   ][2];
        unit_type.attack[3]                    = json_unit_type["Attack"   ][3];
        unit_type.defense[0]                   = json_unit_type["Defence"  ][0];
        unit_type.defense[1]                   = json_unit_type["Defence"  ][1];
        unit_type.defense[2]                   = json_unit_type["Defence"  ][2];
        unit_type.defense[3]                   = json_unit_type["Defence"  ][3];
        unit_type.city_light_ground_modifier   = json_unit_type["LgtGndMod"];
        unit_type.city_attack_modifier         = json_unit_type["CAttack"  ];
        unit_type.stealth_version              = json_unit_type["LUI"    ];
        unit_type.stealth_attack               = json_unit_type["LAtt"   ];
        unit_type.stealth_defense              = json_unit_type["LDef"   ];
        unit_type.vision_range[0]              = json_unit_type["Vision" ][0];
        unit_type.vision_range[1]              = json_unit_type["Vision" ][1];
        unit_type.visible_from_range[0]        = json_unit_type["VFrom"  ][0];
        unit_type.visible_from_range[1]        = json_unit_type["VFrom"  ][1];
        unit_type.range[0]                     = json_unit_type["Range"  ][0];
        unit_type.range[1]                     = json_unit_type["Range"  ][1];
        unit_type.ranged_attack_modifier       = json_unit_type["RAttack"];
        unit_type.ranged_attack_ammo           = json_unit_type["Ammo"   ];
        unit_type.ranged_attack_count_per_turn = json_unit_type["Shots"  ];
        unit_type.audio_loop                   = json_unit_type["Sfx"    ];
        unit_type.audio_frequency              = json_unit_type["Frequ"  ];
        m_unit_types.push_back(unit_type);
    }

    while (m_unit_types.size() < 63) {
        Unit_type placeholder;
        m_unit_types.push_back(placeholder);
    }

    if (m_unit_types.size() > 64) {
        m_unit_types.erase(m_unit_types.begin() + 64);
    }
}

#pragma endregion Unit type IO

auto Tiles::remove_terrain_group(int group_id) -> bool
{
    if (
        (group_id < 0) ||
        (group_id >= m_terrain_groups.size())
    ) {
        return false;
    }

    m_terrain_groups.erase(m_terrain_groups.begin() + group_id);
    return true;
}

auto Tiles::remove_terrain_replacement_rule(int rule_id) -> bool
{
    if (
        (rule_id < 0) ||
        (rule_id >= m_terrain_replacement_rules.size())
    ) {
        return false;
    }

    m_terrain_replacement_rules.erase(m_terrain_replacement_rules.begin() + rule_id);
    return true;
}

void Tiles::add_terrain_group()
{
    Terrain_group group{};
    m_terrain_groups.push_back(group);
}

void Tiles::add_terrain_replacement_rule()
{
    Terrain_replacement_rule rule{};
    rule.secondary.push_back(terrain_t{0});
    rule.secondary.push_back(terrain_t{0});
    rule.secondary.push_back(terrain_t{0});
    m_terrain_replacement_rules.push_back(rule);
}

auto get_terrain_type_at(const Tiles& tiles, const Map& map, const Tile_coordinate position) -> const Terrain_type&
{
    return tiles.get_terrain_type(tiles.get_terrain_from_tile(map.get_terrain_tile(position)));
}

namespace {

// Whether a shape of the group joins a neighbor with the terrain
[[nodiscard]] auto links_to(const Tiles& tiles, const int group, const terrain_t neighbor_terrain) -> bool
{
    const Terrain_group& terrain_group  = tiles.get_terrain_group(static_cast<std::size_t>(group));
    const int            neighbor_group = tiles.get_terrain_type(neighbor_terrain).group;
    if (neighbor_group == group) {
        return true;
    }
    for (std::size_t i = 0; i < 2; ++i) {
        const bool is_linked_group = (terrain_group.link_group[i] >= 0) && (neighbor_group == terrain_group.link_group[i]);
        const bool is_linked_terrain =
            (terrain_group.link_first[i] > 0) &&
            (terrain_group.link_last [i] > 0) &&
            (neighbor_terrain >= terrain_group.link_first[i]) &&
            (neighbor_terrain <= terrain_group.link_last [i]);
        if (is_linked_group || is_linked_terrain) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto get_terrain_at(const Tiles& tiles, const Map& map, const Tile_coordinate position) -> terrain_t
{
    return tiles.get_terrain_from_tile(map.get_terrain_tile(position));
}

// A bit for each direction; the shape of the group
[[nodiscard]] auto get_link_mask(const Tiles& tiles, const Map& map, const Tile_coordinate position, const int group) -> uint32_t
{
    uint32_t mask = 0u;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        if (links_to(tiles, group, get_terrain_at(tiles, map, map.neighbor(position, direction)))) {
            mask |= 1u << direction;
        }
    }
    return mask;
}

}

void update_group_terrain(
    const Tiles&    tiles,
    Map&            map,
    Tile_coordinate position
)
{
    int group = get_terrain_type_at(tiles, map, position).group;
    if (group < 0) {
        return;
    }

    uint32_t neighbor_mask;
    bool promote;
    bool demote;
    size_t counter = 0u;
    do {
        const Terrain_group& terrain_group = tiles.get_terrain_group(group);
        neighbor_mask = get_link_mask(tiles, map, position, group);
        demote        = false;
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const int neighbor_group = get_terrain_type_at(tiles, map, map.neighbor(position, direction)).group;
            if (
                (terrain_group.demoted >= 0) &&
                (neighbor_group != group) &&
                (neighbor_group != terrain_group.demoted)
            ) {
                demote = true;
            }
        }
        promote = (neighbor_mask == direction_mask_all) && (terrain_group.promoted > 0);
        ERHE_VERIFY((promote && demote) == false);
        if (promote) {
            group = terrain_group.promoted;
        } else if (demote) {
            group = terrain_group.demoted;
        }
    } while (
        (promote || demote) &&
        (++counter < 2U)
    );

    const terrain_tile_t updated_terrain_tile = tiles.get_terrain_group_tile(group, neighbor_mask);
    map.set_terrain_tile(position, updated_terrain_tile);
}

auto place_terrain(const Tiles& tiles, Map& map, const Tile_coordinate position, const terrain_t terrain) -> Placed_hexes
{
    Placed_hexes changed;
    const auto   set_tile = [&map, &changed](const Tile_coordinate hex, const terrain_tile_t tile) -> void {
        if (map.get_terrain_tile(hex) != tile) {
            map.set_terrain_tile(hex, tile);
            changed.push_back(hex);
        }
    };
    const terrain_t old_terrain = get_terrain_at(tiles, map, position);
    const int       group       = tiles.get_terrain_type(terrain).group;
    set_tile(
        position,
        (group >= 0) ? tiles.get_terrain_group_tile(group, get_link_mask(tiles, map, position, group)) : tiles.get_terrain_tile_from_terrain(terrain)
    );
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate neighbor       = map.neighbor(position, direction);
        const int             neighbor_group = get_terrain_type_at(tiles, map, neighbor).group;
        if ((neighbor_group >= 0) && (links_to(tiles, neighbor_group, old_terrain) != links_to(tiles, neighbor_group, terrain))) {
            set_tile(neighbor, tiles.get_terrain_group_tile(neighbor_group, get_link_mask(tiles, map, neighbor, neighbor_group)));
        }
    }
    return changed;
}

} // namespace hextiles
