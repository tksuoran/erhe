#include "game/oracle_window.hpp"

#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "menu_window.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace power_deluxe {

namespace {

// Blue and orange differ for color-blind people too; gray is nothing
constexpr ImVec4 good_for_attacker{0.224f, 0.529f, 0.898f, 1.0f}; // #3987e5
constexpr ImVec4 bad_for_attacker {0.878f, 0.478f, 0.184f, 1.0f}; // #e07a2f
constexpr ImVec4 nothing          {0.220f, 0.220f, 0.220f, 1.0f}; // #383838
constexpr ImVec4 survivor_color   {0.610f, 0.610f, 0.610f, 1.0f};
constexpr ImVec4 dark_text        {0.050f, 0.050f, 0.050f, 1.0f};
constexpr ImVec4 light_text       {0.937f, 0.937f, 0.937f, 1.0f};

constexpr int   attacker_color       = 0; // the player whose colors the units have
constexpr int   defender_color       = 1;
constexpr int   image_scale          = 2;
constexpr float row_name_width       = 110.0f; // beside the image
constexpr float smallest_cell_width  = 31.0f;
constexpr float largest_cell_width   = 40.0f;
constexpr float smallest_cell_height = 25.0f;
constexpr float largest_cell_height  = 34.0f;
constexpr float angled_header_height = 78.0f;
constexpr float angled_header_spill  = 64.0f; // right of the last column
constexpr float details_width        = 590.0f; // when there is room
constexpr float small_font_scale     = 0.82f;
constexpr float bars_height          = 44.0f;

[[nodiscard]] auto mix(const ImVec4& a, const ImVec4& b, const float t) -> ImVec4
{
    return ImVec4{a.x + (t * (b.x - a.x)), a.y + (t * (b.y - a.y)), a.z + (t * (b.z - a.z)), 1.0f};
}

// position: get_color_position()
[[nodiscard]] auto get_color(const double position) -> ImVec4
{
    return mix(nothing, (position < 0.0) ? bad_for_attacker : good_for_attacker, static_cast<float>(std::abs(position)));
}

[[nodiscard]] auto get_text_color(const ImVec4& background) -> const ImVec4&
{
    const float luminance = (0.30f * background.x) + (0.59f * background.y) + (0.11f * background.z);
    return (luminance > 0.48f) ? dark_text : light_text;
}

[[nodiscard]] auto get_row_header_width() -> float
{
    return Tile_renderer::get_image_size(image_scale).x + scaled(row_name_width);
}

void push_small_font()
{
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * small_font_scale);
}

// Names an item whose ImGui label is not shown, for the script
template <typename... Args>
void name_item(fmt::format_string<Args...> format, Args&&... args)
{
    if (erhe::imgui::is_item_recording()) {
        erhe::imgui::set_item_debug_label(fmt::format(format, std::forward<Args>(args)...));
    }
}

void disabled_label(const char* const text)
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", text);
    ImGui::SameLine();
}

void percent_text(const double probability)
{
    const double percent = 100.0 * probability;
    if (percent <= 0.0) {
        ImGui::TextDisabled("never");
    } else if (percent < 0.1) {
        ImGui::TextUnformatted("< 0.1 %");
    } else if ((percent > 99.9) && (percent < 100.0)) {
        ImGui::TextUnformatted("> 99.9 %");
    } else {
        ImGui::Text("%.1f %%", percent);
    }
}

void ratio_text(const double ratio)
{
    if (ratio >= highest_ratio) {
        ImGui::TextUnformatted("99 or more");
    } else {
        ImGui::Text("%.1f", ratio);
    }
}

void column_header(const char* const text)
{
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", text);
}

void average_tooltip(const char* const name, const char* const opponents, const Matrix_measure measure, const double average)
{
    if (!ImGui::BeginTooltip()) {
        return;
    }
    ImGui::TextUnformatted(name);
    if (is_chance(measure)) {
        ImGui::Text("%s: %.1f %% on average over the %s", c_str(measure), 100.0 * average, opponents);
    } else {
        ImGui::Text("%s: %+.2f on average over the %s", c_str(measure), average, opponents);
    }
    ImGui::TextDisabled("Click: what it beats and what beats it");
    ImGui::EndTooltip();
}

}

Oracle_window::Oracle_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    const Game&                  game,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer,
    const Tiles&                 tiles
)
    : Imgui_window   {imgui_renderer, imgui_windows, "Battle Oracle", "battle_oracle"}
    , m_menu_window  {menu_window}
    , m_tile_renderer{tile_renderer}
    , m_game         {game}
    , m_program_tiles{tiles}
    , m_explorer     {std::make_unique<Oracle_explorer>(tiles)}
{
    hide_window();
}

auto Oracle_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

void Oracle_window::hidden()
{
    m_is_shown = false;
}

void Oracle_window::open()
{
    request_window_focus();
}

void Oracle_window::open(const Duel& duel)
{
    update_definitions();
    if (m_explorer->is_ready()) {
        m_explorer->open_pair(duel);
        m_requested_detail = Detail::pair;
    }
    open();
}

auto Oracle_window::get_explorer() const -> const Oracle_explorer&
{
    return *m_explorer;
}

auto Oracle_window::get_tiles() const -> const Tiles&
{
    return m_game_tiles ? *m_game_tiles : m_program_tiles;
}

void Oracle_window::on_game_changed()
{
    if (m_is_shown) {
        update_definitions();
    }
}

// An explorer has the results of its definitions, so others get a new one
void Oracle_window::update_definitions()
{
    if (m_game.get_definitions() != m_game_tiles) {
        std::unique_ptr<Oracle_explorer> old_explorer = std::move(m_explorer);
        const std::shared_ptr<const Tiles> old_tiles  = std::move(m_game_tiles); // until the old explorer is gone
        m_game_tiles = m_game.get_definitions();
        m_explorer   = std::make_unique<Oracle_explorer>(get_tiles());
        m_explorer->update_definitions();
        if (m_explorer->is_ready()) {
            m_explorer->set_order  (old_explorer->get_order());
            m_explorer->set_measure(old_explorer->get_measure());
        }
        old_explorer.reset();
    }
    m_explorer->update_definitions();
}

auto Oracle_window::get_name(const unit_t type) const -> const char*
{
    return get_tiles().get_unit_type(type).name.c_str();
}

void Oracle_window::unit_image(const unit_t type, const Side side)
{
    m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile((side == Side::attacker) ? attacker_color : defender_color, type), image_scale);
}

void Oracle_window::show_type(const unit_t type)
{
    m_explorer->select_type(type);
    m_requested_detail = Detail::type;
}

void Oracle_window::show_pair(const unit_t attacker, const unit_t defender)
{
    m_explorer->open_pair(attacker, defender);
    m_requested_detail = Detail::pair;
}

void Oracle_window::imgui()
{
    if (!m_is_shown) {
        m_is_shown = true;
        update_definitions(); // the editors can have changed the types while the window was away
    }
    header_imgui();
    own_definitions_imgui(m_game);
    if (!m_explorer->is_ready()) {
        ImGui::TextColored(warning_color, "There is nothing to compare: a unit type and land, forest, city and water terrains are needed");
        return;
    }
    setup_imgui();
    view_imgui();
    const float       available    = ImGui::GetContentRegionAvail().x;
    const std::size_t column_count = m_explorer->get_matrix().get_columns().size();
    const float       cells_width  = std::clamp(
        (available - scaled(details_width) - get_row_header_width() - scaled(angled_header_spill)) / static_cast<float>(std::max<std::size_t>(1, column_count)),
        scaled(smallest_cell_width),
        scaled(largest_cell_width)
    ) * static_cast<float>(column_count);
    const float       wanted_width = get_row_header_width() + cells_width + scaled(angled_header_spill) + ImGui::GetStyle().ScrollbarSize;
    matrix_imgui(std::min(wanted_width, 0.8f * available));
    ImGui::SameLine();
    details_imgui();
}

void Oracle_window::header_imgui()
{
    if (ImGui::Button("Close")) {
        m_menu_window.close_battle_oracle();
    }
    ImGui::SameLine();
    if (ImGui::Button("Read Types Again")) {
        update_definitions();
    }
    ImGui::SetItemTooltip("After a change in the Unit Editor or the Terrain Editor. Opening this window does it too.");
    ImGui::SameLine(0.0f, scaled(16.0f));
    kind_imgui();
    ImGui::SameLine(0.0f, scaled(16.0f));
    ImGui::AlignTextToFramePadding();
    if (is_ranged()) {
        ImGui::TextUnformatted("One unit fires all its shots of a turn at one other unit, which is in range and does not strike back.");
    } else {
        ImGui::TextUnformatted("Single fights: one unit attacks one other unit, and nobody else is in the two hexes.");
    }
}

auto Oracle_window::is_ranged() const -> bool
{
    return m_explorer->get_setup().kind == Attack_kind::ranged;
}

void Oracle_window::kind_imgui()
{
    if (!m_explorer->is_ready()) {
        return;
    }
    if (ImGui::RadioButton("Close Attacks", !is_ranged())) {
        m_explorer->set_kind(Attack_kind::close);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Ranged Attacks", is_ranged())) {
        m_explorer->set_kind(Attack_kind::ranged);
    }
    ImGui::SetItemTooltip("The rows are the types that can fire");
}

void Oracle_window::terrain_row(const terrain_t terrain, std::optional<terrain_t>& selected, bool& is_changed)
{
    const Terrain_type& type = get_tiles().get_terrain_type(terrain);
    ImGui::PushID(terrain);
    m_tile_renderer.terrain_image(get_tiles().get_terrain_tile_from_terrain(terrain), image_scale);
    ImGui::SameLine();
    if (ImGui::Selectable(type.name.c_str(), selected == terrain)) {
        selected   = terrain;
        is_changed = true;
    }
    ImGui::SameLine(scaled(130.0f));
    if (type.city_size > 0) {
        ImGui::TextDisabled("defense x %.1f, size %d", 0.1 * type.defence_bonus, type.city_size);
    } else {
        ImGui::TextDisabled("defense x %.1f", 0.1 * type.defence_bonus);
    }
    ImGui::PopID();
}

auto Oracle_window::terrain_combo(const char* const name, std::optional<terrain_t>& terrain, const float width, const Open_choice open_choice) -> bool
{
    bool                 is_changed = false;
    std::array<char, 64> preview;
    if (terrain.has_value()) {
        const Terrain_type& type = get_tiles().get_terrain_type(terrain.value());
        *fmt::format_to_n(preview.data(), preview.size() - 1, "{}  x {:.1f}", type.name, 0.1 * type.defence_bonus).out = '\0';
    } else {
        *fmt::format_to_n(preview.data(), preview.size() - 1, "Open terrain").out = '\0';
    }
    ImGui::SetNextItemWidth(width);
    ImGui::PushID(name);
    if (ImGui::BeginCombo("##terrain", preview.data(), ImGuiComboFlags_HeightLargest)) {
        if (open_choice == Open_choice::listed) {
            if (ImGui::Selectable("Open terrain", !terrain.has_value())) {
                terrain.reset();
                is_changed = true;
            }
            ImGui::SetItemTooltip("Open land, open water for ships, and a city where it stands");
        }
        for (const terrain_t choice : m_explorer->get_terrains()) {
            terrain_row(choice, terrain, is_changed);
        }
        ImGui::EndCombo();
    } else {
        name_item("{}", name);
        ImGui::SetItemTooltip("Where the unit stands, and how much the terrain multiplies its defense");
    }
    ImGui::PopID();
    return is_changed;
}

void Oracle_window::side_setup_imgui(const Side side, Side_setup& setup, uint32_t& battle_types)
{
    const bool is_attacker = side == Side::attacker;
    ImGui::PushID(is_attacker ? "attacker" : "defender");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(is_attacker ? "Attackers (rows)" : "Defenders (columns)");

    ImGui::SameLine(scaled(176.0f));
    disabled_label("on");
    static_cast<void>(terrain_combo(is_attacker ? "Attackers terrain" : "Defenders terrain", setup.terrain, scaled(150.0f), Open_choice::listed));

    ImGui::SameLine(0.0f, scaled(14.0f));
    disabled_label("experience");
    ImGui::SetNextItemWidth(scaled(90.0f));
    ImGui::SliderInt("##experience", &setup.experience, initial_experience, max_experience, "%d", ImGuiSliderFlags_AlwaysClamp);
    name_item("{} experience", is_attacker ? "Attackers" : "Defenders");
    ImGui::SetItemTooltip("%d is a new unit, %d is the most", initial_experience, max_experience);

    ImGui::SameLine(0.0f, scaled(14.0f));
    disabled_label("hit points");
    ImGui::SetNextItemWidth(scaled(110.0f));
    ImGui::SliderInt("##hit points", &setup.hit_points_percent, 1, 100, "%d %%", ImGuiSliderFlags_AlwaysClamp);
    name_item("{} hit points", is_attacker ? "Attackers" : "Defenders");
    ImGui::SetItemTooltip("Of the full hit points of each type");

    ImGui::SameLine(0.0f, scaled(14.0f));
    disabled_label("show");
    const uint32_t end = is_attacker ? Battle_type::bit_city : Battle_type::bit_count; // a city does not attack
    for (uint32_t battle_type = 0; battle_type < end; ++battle_type) {
        ImGui::CheckboxFlags(Battle_type::c_str(battle_type), &battle_types, 1u << battle_type);
        ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::PopID();
}

void Oracle_window::setup_imgui()
{
    Matrix_setup  setup  = m_explorer->get_setup();
    Matrix_filter filter = m_explorer->get_filter();
    ImGui::BeginGroup();
    side_setup_imgui(Side::attacker, setup.attacker, filter.attacker_battle_types);
    side_setup_imgui(Side::defender, setup.defender, filter.defender_battle_types);
    ImGui::EndGroup();
    if (setup != m_explorer->get_setup()) {
        m_explorer->set_setup(setup);
    }
    if (filter != m_explorer->get_filter()) {
        m_explorer->set_filter(filter);
    }
    ImGui::SameLine(0.0f, scaled(14.0f));
    ImGui::BeginGroup();
    const ImVec2 button_size{scaled(130.0f), 0.0f};
    if (ImGui::Button("Exchange Sides", button_size)) {
        m_explorer->exchange_sides();
    }
    ImGui::SetItemTooltip("Attackers become defenders, with their terrain and condition; the chosen pair too");
    if (ImGui::Button("New Units", button_size)) {
        m_explorer->reset_to_new_units();
    }
    ImGui::SetItemTooltip("Experience %d and all hit points for everyone; the terrains stay", initial_experience);
    ImGui::EndGroup();
}

void Oracle_window::view_imgui()
{
    disabled_label("Color and number");
    ImGui::SetNextItemWidth(scaled(236.0f));
    if (ImGui::BeginCombo("##measure", c_str(m_explorer->get_measure()))) {
        for (std::size_t i = 0; i < matrix_measure_count; ++i) {
            const Matrix_measure measure = static_cast<Matrix_measure>(i);
            if (ImGui::Selectable(c_str(measure), measure == m_explorer->get_measure())) {
                m_explorer->set_measure(measure);
            }
        }
        ImGui::EndCombo();
    } else {
        name_item("Measure");
    }

    ImGui::SameLine(0.0f, scaled(14.0f));
    disabled_label("Order");
    ImGui::SetNextItemWidth(scaled(165.0f));
    if (ImGui::BeginCombo("##order", c_str(m_explorer->get_order()))) {
        for (std::size_t i = 0; i < matrix_order_count; ++i) {
            const Matrix_order order = static_cast<Matrix_order>(i);
            if (ImGui::Selectable(c_str(order), order == m_explorer->get_order())) {
                m_explorer->set_order(order);
            }
        }
        ImGui::EndCombo();
    } else {
        name_item("Order");
        ImGui::SetItemTooltip("Average result: the best attackers on top, the weakest defenders on the left");
    }

    ImGui::SameLine(0.0f, scaled(14.0f));
    disabled_label("Technology up to");
    Matrix_filter filter = m_explorer->get_filter();
    const int     last   = m_explorer->get_matrix().get_last_technology();
    int           limit  = std::min(last, filter.technology_limit);
    ImGui::SetNextItemWidth(scaled(130.0f));
    if (ImGui::SliderInt("##technology", &limit, 0, last, "%d", ImGuiSliderFlags_AlwaysClamp)) {
        filter.technology_limit = limit;
        m_explorer->set_filter(filter);
    }
    name_item("Technology");
    ImGui::SameLine(0.0f, scaled(20.0f));
    legend_imgui();
}

void Oracle_window::legend_imgui()
{
    const Matrix_measure measure    = m_explorer->get_measure();
    const bool           has_chance = is_chance(measure);
    std::array<char, 24> low;
    std::array<char, 24> high;
    if (has_chance) {
        *fmt::format_to_n(low .data(), low .size() - 1, "0 %"  ).out = '\0';
        *fmt::format_to_n(high.data(), high.size() - 1, "100 %").out = '\0';
    } else {
        const double scale_end = m_explorer->get_matrix().get_scale_end(measure);
        *fmt::format_to_n(low .data(), low .size() - 1, "lost {:.0f}", scale_end).out = '\0';
        *fmt::format_to_n(high.data(), high.size() - 1, "won {:.0f}",  scale_end).out = '\0';
    }
    ImGui::BeginGroup();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(low.data());
    ImGui::SameLine();
    const float  width    = scaled(has_chance ? 90.0f : 150.0f);
    const float  height   = ImGui::GetFrameHeight();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2{width, height});
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    const float       top       = position.y + scaled(5.0f);
    const float       bottom    = position.y + height - scaled(5.0f);
    const ImU32       middle    = ImGui::GetColorU32(nothing);
    if (has_chance) {
        const ImU32 full = ImGui::GetColorU32(is_good_for_attacker(measure) ? good_for_attacker : bad_for_attacker);
        draw_list->AddRectFilledMultiColor(ImVec2{position.x, top}, ImVec2{position.x + width, bottom}, middle, full, full, middle);
    } else {
        const float center = position.x + (0.5f * width);
        const ImU32 bad    = ImGui::GetColorU32(bad_for_attacker);
        const ImU32 good   = ImGui::GetColorU32(good_for_attacker);
        draw_list->AddRectFilledMultiColor(ImVec2{position.x, top}, ImVec2{center,             bottom}, bad,    middle, middle, bad);
        draw_list->AddRectFilledMultiColor(ImVec2{center,     top}, ImVec2{position.x + width, bottom}, middle, good,   good,   middle);
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(high.data());
    ImGui::EndGroup();
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(scaled(420.0f));
        ImGui::TextUnformatted("Blue is good for the attacker, orange is bad for it, gray is nothing. An empty cell: it never happens, or nothing is won or lost.");
        ImGui::TextUnformatted("Production time won is the production time destroyed less the one lost. A destroyed unit costs all of its production time, a damaged one the share of the hit points that it lost.");
        ImGui::TextUnformatted("Won per production time is the same, divided by the production time of the attacker: 1 means that it wins what it costs. A city costs no production time.");
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    ImGui::SameLine(0.0f, scaled(16.0f));
    const ImVec2 mark = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2{scaled(10.0f), height});
    draw_list->AddTriangleFilled(
        ImVec2{mark.x, mark.y + scaled(8.0f)}, ImVec2{mark.x + scaled(9.0f), mark.y + scaled(8.0f)}, ImVec2{mark.x, mark.y + scaled(17.0f)}, ImGui::GetColorU32(warning_color)
    );
    ImGui::SameLine(0.0f, scaled(4.0f));
    ImGui::TextDisabled("not allowed");
    ImGui::SetItemTooltip("One of the two cannot stand there, or the attacker has too few move points. The fight is computed all the same.");
}

void Oracle_window::matrix_imgui(const float width)
{
    const Matchup_matrix& matrix       = m_explorer->get_matrix();
    const int             row_count    = static_cast<int>(matrix.get_rows().size());
    const int             column_count = static_cast<int>(matrix.get_columns().size());
    const float           height       = ImGui::GetContentRegionAvail().y;
    if ((row_count == 0) || (column_count == 0)) {
        ImGui::BeginChild("nothing", ImVec2{width, height});
        ImGui::TextDisabled("No type has a chosen battle type and technology");
        ImGui::EndChild();
        return;
    }
    const float  scrollbar    = ImGui::GetStyle().ScrollbarSize;
    const ImVec2 image_size   = Tile_renderer::get_image_size(image_scale);
    const float  cells_width  = width - get_row_header_width() - scaled(angled_header_spill) - scrollbar;
    const float  cells_height = height - scaled(angled_header_height) - image_size.y - scaled(8.0f);
    const float  smallest_height = std::max(scaled(smallest_cell_height), image_size.y + 1.0f);
    const ImVec2 cell_size{
        std::floor(std::clamp(cells_width  / static_cast<float>(column_count), scaled(smallest_cell_width),  scaled(largest_cell_width))),
        std::floor(std::clamp(cells_height / static_cast<float>(row_count),    smallest_height, std::max(smallest_height, scaled(largest_cell_height))))
    };

    push_small_font();
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding,             ImVec2{0.0f, 0.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,             ImVec2{0.0f, 0.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_TableAngledHeadersAngle, 0.25f * std::numbers::pi_v<float>);
    constexpr ImGuiTableFlags table_flags =
        ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings |
        ImGuiTableFlags_HighlightHoveredColumn | ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_NoPadInnerX;
    if (ImGui::BeginTable("matrix", column_count + 1, table_flags, ImVec2{width, height})) {
        constexpr ImGuiTableColumnFlags column_flags =
            ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize | ImGuiTableColumnFlags_NoReorder | ImGuiTableColumnFlags_NoHide;
        ImGui::TableSetupScrollFreeze(1, 2);
        ImGui::TableSetupColumn("##attacker", column_flags, get_row_header_width());
        for (const unit_t defender : matrix.get_columns()) {
            ImGui::TableSetupColumn(get_name(defender), column_flags | ImGuiTableColumnFlags_AngledHeader, cell_size.x);
        }
        m_next_pointed = Place{};
        matrix_header_imgui(cell_size);
        for (int row = 0; row < row_count; ++row) {
            ImGui::TableNextRow(ImGuiTableRowFlags_None, cell_size.y);
            matrix_row_imgui(row, cell_size);
        }
        m_pointed = m_next_pointed;
        ImGui::EndTable();
    }
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
}

void Oracle_window::matrix_header_imgui(const ImVec2 cell_size)
{
    const ImVec2 image_size = Tile_renderer::get_image_size(image_scale);
    const Matchup_matrix& matrix = m_explorer->get_matrix();
    ImGui::TableAngledHeadersRow();
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers, image_size.y + scaled(2.0f));
    ImGui::TableSetColumnIndex(0);
    ImGui::TextDisabled("attacks");
    for (int column = 0; column < static_cast<int>(matrix.get_columns().size()); ++column) {
        const unit_t defender = matrix.get_columns()[column];
        ImGui::TableSetColumnIndex(column + 1);
        ImGui::PushID(defender);
        const ImVec2 position   = ImGui::GetCursorPos();
        const bool   is_unit    = get_tiles().get_unit_type(defender).city_size == 0;
        const bool   is_pressed = ImGui::Selectable("##defender", m_pointed.column == column, ImGuiSelectableFlags_AllowOverlap, ImVec2{cell_size.x, image_size.y});
        name_item("against {}", get_name(defender));
        if (ImGui::IsItemHovered()) {
            average_tooltip(get_name(defender), "attackers shown", m_explorer->get_measure(), matrix.get_column_average(column));
        }
        ImGui::SetCursorPos(ImVec2{position.x + (0.5f * (cell_size.x - image_size.x)), position.y});
        unit_image(defender, Side::defender);
        ImGui::PopID();
        if (is_pressed && is_unit) {
            show_type(defender);
        }
    }
}

void Oracle_window::matrix_row_imgui(const int row, const ImVec2 cell_size)
{
    const ImVec2 image_size = Tile_renderer::get_image_size(image_scale);
    const Matchup_matrix&             matrix       = m_explorer->get_matrix();
    const std::span<const Shown_cell> cells        = m_explorer->get_shown_cells();
    const int                         column_count = static_cast<int>(matrix.get_columns().size());
    const unit_t                      attacker     = matrix.get_rows()[row];
    ImGui::PushID(attacker);
    ImGui::TableSetColumnIndex(0);
    if (m_pointed.row == row) {
        ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, ImGui::GetColorU32(ImGuiCol_HeaderHovered));
    }
    const ImVec2 position   = ImGui::GetCursorPos();
    const bool   is_pressed = ImGui::Selectable("##attacker", m_explorer->get_selected_type() == attacker, ImGuiSelectableFlags_AllowOverlap, ImVec2{get_row_header_width() - scaled(4.0f), cell_size.y});
    name_item("{}", get_name(attacker));
    if (ImGui::IsItemHovered()) {
        average_tooltip(get_name(attacker), "defenders shown", m_explorer->get_measure(), matrix.get_row_average(row));
    }
    const float image_top = 0.5f * (cell_size.y - image_size.y);
    const float text_top  = 0.5f * (cell_size.y - ImGui::GetTextLineHeight());
    ImGui::SetCursorPos(ImVec2{position.x + scaled(2.0f), position.y + image_top});
    unit_image(attacker, Side::attacker);
    ImGui::SetCursorPos(ImVec2{position.x + image_size.x + scaled(8.0f), position.y + text_top});
    ImGui::TextUnformatted(get_name(attacker));
    for (int column = 0; column < column_count; ++column) {
        ImGui::TableSetColumnIndex(column + 1);
        cell_imgui(cells[(static_cast<std::size_t>(row) * column_count) + column], Place{.row = row, .column = column}, cell_size);
    }
    ImGui::PopID();
    if (is_pressed) {
        show_type(attacker);
    }
}

void Oracle_window::cell_imgui(const Shown_cell& cell, const Place place, const ImVec2 cell_size)
{
    const ImVec2 minimum = ImGui::GetCursorScreenPos();
    const ImVec2 maximum{minimum.x + cell_size.x - 1.0f, minimum.y + cell_size.y - 1.0f};
    ImGui::PushID(cell.defender);
    const bool is_pressed = ImGui::InvisibleButton("cell", cell_size);
    name_item("{} attacks {}", get_name(cell.attacker), get_name(cell.defender));
    if (ImGui::IsItemHovered()) {
        m_next_pointed = place;
        cell_tooltip(cell);
    }
    ImGui::PopID();

    const ImVec4           color     = get_color(cell.color_position);
    const ImU32            text      = ImGui::GetColorU32(get_text_color(color));
    ImDrawList* const      draw_list = ImGui::GetWindowDrawList();
    const std::string_view label     = cell.text.get();
    draw_list->AddRectFilled(minimum, maximum, ImGui::GetColorU32(color));
    if (!label.empty()) {
        const ImVec2 size = ImGui::CalcTextSize(label.data(), label.data() + label.size());
        draw_list->AddText(
            ImVec2{std::floor(minimum.x + (0.5f * (cell_size.x - size.x))), std::floor(minimum.y + (0.5f * (cell_size.y - size.y)))},
            text, label.data(), label.data() + label.size()
        );
    }
    if (!cell.is_possible) {
        draw_list->AddTriangleFilled(minimum, ImVec2{minimum.x + scaled(8.0f), minimum.y}, ImVec2{minimum.x, minimum.y + scaled(8.0f)}, ImGui::GetColorU32(warning_color));
    }
    const ImU32 line_color = ImGui::GetColorU32(ImGuiCol_Text, 0.6f);
    if (m_pointed.row == place.row) {
        draw_list->AddLine(minimum, ImVec2{maximum.x + 1.0f, minimum.y}, line_color);
        draw_list->AddLine(ImVec2{minimum.x, maximum.y}, ImVec2{maximum.x + 1.0f, maximum.y}, line_color);
    }
    if (m_pointed.column == place.column) {
        draw_list->AddLine(minimum, ImVec2{minimum.x, maximum.y + 1.0f}, line_color);
        draw_list->AddLine(ImVec2{maximum.x, minimum.y}, ImVec2{maximum.x, maximum.y + 1.0f}, line_color);
    }
    const Duel& pair        = m_explorer->get_attack().duel;
    const bool  is_the_pair = m_explorer->has_pair() && (pair.attacker.type == cell.attacker) && (pair.defender.type == cell.defender);
    if (is_the_pair) {
        draw_list->AddRect(minimum, maximum, ImGui::GetColorU32(ImGuiCol_Text), 0.0f, 2.0f);
    }
    if (is_pressed) {
        show_pair(cell.attacker, cell.defender);
    }
}

void Oracle_window::cell_tooltip(const Shown_cell& cell)
{
    if (!ImGui::BeginTooltip()) {
        return;
    }
    const Matrix_cell& values   = m_explorer->get_matrix().get_cell(cell.attacker, cell.defender);
    const char* const  attacker = get_name(cell.attacker);
    const char* const  defender = get_name(cell.defender);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{8.0f, 3.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{8.0f, 1.0f});
    ImGui::Text("%s attacks %s", attacker, defender);
    if (ImGui::BeginTable("values", 4, ImGuiTableFlags_SizingFixedFit)) {
        column_header("");
        column_header("Destroyed");
        column_header("Hit points left");
        column_header("Production time lost");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(attacker);
        ImGui::TableNextColumn();
        percent_text(values.attacker_destroyed);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f of %d", values.attacker_hit_points, get_tiles().get_unit_type(cell.attacker).hit_points);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f of %d", values.attacker_loss.get_total(), get_tiles().get_unit_type(cell.attacker).production_time);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(defender);
        ImGui::TableNextColumn();
        percent_text(values.defender_destroyed);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f of %d", values.defender_hit_points, get_tiles().get_unit_type(cell.defender).hit_points);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f of %d", values.defender_loss.get_total(), get_tiles().get_unit_type(cell.defender).production_time);
        ImGui::EndTable();
    }
    ImGui::Text(
        "%s wins %+.2f production time, %+.2f for each one it costs",
        attacker, get_value(values, Matrix_measure::production_won), get_value(values, Matrix_measure::production_return)
    );
    if (values.issues.attacker_can_not_stand) {
        ImGui::TextColored(warning_color, "%s cannot stand there", attacker);
    }
    if (values.issues.defender_can_not_stand) {
        ImGui::TextColored(warning_color, "%s cannot stand there", defender);
    }
    if (values.issues.attacker_is_silent_in_city) {
        ImGui::TextColored(warning_color, "%s does not fire from an owned city", attacker);
    }
    if (values.issues.attacker_lacks_move_points) {
        ImGui::TextColored(warning_color, "%s has too few move points to attack into the terrain", attacker);
    }
    ImGui::TextDisabled("Click: why");
    ImGui::PopStyleVar(2);
    ImGui::EndTooltip();
}

void Oracle_window::details_imgui()
{
    if (!ImGui::BeginChild("details", ImVec2{0.0f, 0.0f}, ImGuiChildFlags_None, ImGuiWindowFlags_NoNavInputs)) {
        ImGui::EndChild();
        return;
    }
    if (ImGui::BeginTabBar("details")) {
        const ImGuiTabItemFlags pair_flags = (m_requested_detail == Detail::pair) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        const ImGuiTabItemFlags type_flags = (m_requested_detail == Detail::type) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        m_requested_detail = Detail::none;
        if (ImGui::BeginTabItem("Pair", nullptr, pair_flags)) {
            pair_imgui();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Type", nullptr, type_flags)) {
            type_imgui();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
}

auto Oracle_window::unit_imgui(const Side side, Battle_unit& unit, terrain_t& terrain) -> bool
{
    const bool          is_attacker = side == Side::attacker;
    const char* const   side_name   = is_attacker ? "Attacker" : "Defender";
    const Battle_types& types       = m_explorer->get_matrix().get_types();
    bool                is_changed  = false;
    ImGui::PushID(side_name);
    unit_image(unit.type, side);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(scaled(120.0f));
    if (ImGui::BeginCombo("##type", get_name(unit.type), ImGuiComboFlags_HeightLargest)) {
        for (const std::vector<unit_t>* const group : {&types.units, &types.cities}) {
            for (const unit_t type : *group) {
                ImGui::PushID(type);
                unit_image(type, side);
                ImGui::SameLine();
                if (ImGui::Selectable(get_name(type), type == unit.type) && (type != unit.type)) {
                    unit.type       = type;
                    unit.hit_points = get_tiles().get_unit_type(type).hit_points;
                    unit.mode       = Unit_mode::normal;
                    is_changed      = true;
                }
                ImGui::PopID();
            }
        }
        ImGui::EndCombo();
    } else {
        name_item("{} type", side_name);
    }
    ImGui::SameLine();
    std::optional<terrain_t> chosen_terrain{terrain};
    if (terrain_combo(is_attacker ? "Attacker terrain" : "Defender terrain", chosen_terrain, scaled(125.0f), Open_choice::none)) {
        terrain    = chosen_terrain.value();
        is_changed = true;
    }
    ImGui::SameLine();
    if (has_low_mode(get_tiles().get_unit_type(unit.type))) {
        bool is_low = unit.mode == Unit_mode::low;
        if (ImGui::Checkbox("Hidden", &is_low)) {
            unit.mode  = is_low ? Unit_mode::low : Unit_mode::normal;
            is_changed = true;
        }
        name_item("{} hidden", side_name);
        ImGui::SetItemTooltip("Hidden or dived, with other factors for attack and defense");
        ImGui::SameLine();
    }
    const float slider_width = std::clamp(0.5f * (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x), scaled(60.0f), scaled(160.0f));
    ImGui::SetNextItemWidth(slider_width);
    is_changed |= ImGui::SliderInt("##hit points", &unit.hit_points, 1, get_tiles().get_unit_type(unit.type).hit_points, "%d hp", ImGuiSliderFlags_AlwaysClamp);
    name_item("{} hit points", side_name);
    ImGui::SetItemTooltip("Hit points, of %d", get_tiles().get_unit_type(unit.type).hit_points);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(slider_width);
    is_changed |= ImGui::SliderInt("##experience", &unit.experience, initial_experience, max_experience, "exp. %d", ImGuiSliderFlags_AlwaysClamp);
    name_item("{} experience", side_name);
    ImGui::SetItemTooltip("Experience: %d is a new unit, %d is the most", initial_experience, max_experience);
    ImGui::PopID();
    return is_changed;
}

void Oracle_window::pair_imgui()
{
    if (!m_explorer->has_pair()) {
        ImGui::TextDisabled("Click a cell of the matrix to see how the fight goes and why.");
        ImGui::TextDisabled("Click the name of a type to see what it beats and what beats it.");
        return;
    }
    push_small_font();
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{4.0f, 0.0f}); // all of it fits into the window without scrolling
    Duel       duel                = m_explorer->get_attack().duel;
    const bool is_attacker_changed = unit_imgui(Side::attacker, duel.attacker, duel.attacker_terrain);
    const bool is_defender_changed = unit_imgui(Side::defender, duel.defender, duel.defender_terrain);
    if (is_attacker_changed || is_defender_changed) {
        m_explorer->open_pair(duel);
    }
    if (ImGui::BeginTable("attacks", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableNextColumn();
        ImGui::PushID("attack");
        attack_imgui(m_explorer->get_attack());
        ImGui::PopID();
        ImGui::TableNextColumn();
        ImGui::PushID("counter attack");
        attack_imgui(m_explorer->get_counter_attack());
        ImGui::PopID();
        ImGui::EndTable();
    }
    strikes_imgui();
    ImGui::PopStyleVar();
    ImGui::PopFont();
}

void Oracle_window::attack_imgui(const Pair_attack& attack)
{
    const Duel&             duel     = attack.duel;
    const Duel_round_state& result   = attack.prediction.get_result();
    const char* const       attacker = get_name(duel.attacker.type);
    const char* const       defender = get_name(duel.defender.type);
    ImGui::PushStyleColor(ImGuiCol_Text, light_text);
    if (is_ranged()) {
        ImGui::Text("%s fires at %s: %d shot%s in a turn", attacker, defender, duel.shots, (duel.shots == 1) ? "" : "s");
    } else {
        ImGui::Text("%s attacks %s", attacker, defender);
    }
    ImGui::PopStyleColor();
    for (const std::string& text : attack.issue_texts) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("%s", text.c_str());
        ImGui::PopStyleColor();
    }
    if (ImGui::BeginTable("result", 3, ImGuiTableFlags_SizingStretchProp)) {
        column_header("");
        column_header("Destroyed");
        column_header("Time lost");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(attacker);
        ImGui::TableNextColumn();
        percent_text(result.attacker.destroyed);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f of %d", attack.prediction.attacker_loss.get_total(), get_tiles().get_unit_type(duel.attacker.type).production_time);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(defender);
        ImGui::TableNextColumn();
        percent_text(result.defender.destroyed);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f of %d", attack.prediction.defender_loss.get_total(), get_tiles().get_unit_type(duel.defender.type).production_time);
        ImGui::EndTable();
    }
    const double won = attack.prediction.defender_loss.get_total() - attack.prediction.attacker_loss.get_total();
    ImGui::Text("Production time won: %+.2f", won);
    if (!is_ranged()) { // else it loses nothing
        hit_points_imgui(result.attacker, duel.attacker.type, Side::attacker);
    }
    hit_points_imgui(result.defender, duel.defender.type, Side::defender);
    rounds_imgui(attack);
}

void Oracle_window::hit_points_imgui(const Duel_side_state& side, const unit_t type, const Side side_of_unit)
{
    const std::vector<double>& probabilities = side.hit_points;
    const double highest = *std::max_element(probabilities.begin(), probabilities.end());
    ImGui::Spacing();
    ImGui::Text("%s keeps %.1f hit points", get_name(type), side.expected_hit_points);
    const float       width     = ImGui::GetContentRegionAvail().x;
    const ImVec2      position  = ImGui::GetCursorScreenPos();
    const float       slot      = std::min(scaled(20.0f), width / static_cast<float>(probabilities.size()));
    const float       gap       = (slot >= 4.0f) ? 1.0f : 0.0f;
    const float       bottom    = position.y + scaled(bars_height);
    const bool        is_lost   = side_of_unit == Side::attacker;
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    ImGui::PushID(is_lost ? "attacker bars" : "defender bars");
    ImGui::InvisibleButton("bars", ImVec2{slot * static_cast<float>(probabilities.size()), scaled(bars_height)});
    const int pointed = ImGui::IsItemHovered() ? static_cast<int>((ImGui::GetIO().MousePos.x - position.x) / slot) : -1;
    ImGui::PopID();
    for (std::size_t i = 0; i < probabilities.size(); ++i) {
        const float left   = position.x + (slot * static_cast<float>(i));
        const float height = static_cast<float>(probabilities[i] / highest) * scaled(bars_height);
        if (static_cast<int>(i) == pointed) {
            draw_list->AddRectFilled(ImVec2{left, position.y}, ImVec2{left + slot, bottom}, ImGui::GetColorU32(ImGuiCol_FrameBg));
        }
        if (probabilities[i] > 0.0) {
            const ImVec4& color = (i > 0) ? survivor_color : (is_lost ? bad_for_attacker : good_for_attacker);
            draw_list->AddRectFilled(ImVec2{left, std::min(bottom - 1.0f, bottom - height)}, ImVec2{left + slot - gap, bottom}, ImGui::GetColorU32(color));
        }
    }
    const float right = position.x + (slot * static_cast<float>(probabilities.size()));
    draw_list->AddLine(ImVec2{position.x, bottom}, ImVec2{right, bottom}, ImGui::GetColorU32(ImGuiCol_TextDisabled));
    if ((pointed >= 0) && (pointed < static_cast<int>(probabilities.size())) && ImGui::BeginTooltip()) {
        if (pointed == 0) {
            ImGui::TextUnformatted("Destroyed");
        } else {
            ImGui::Text("%d hit points left", pointed);
        }
        percent_text(probabilities[pointed]);
        ImGui::EndTooltip();
    }

    ImGui::TextDisabled("0");
    const int                  full      = static_cast<int>(probabilities.size()) - 1;
    const std::vector<double>::const_iterator top = std::max_element(probabilities.begin(), probabilities.end());
    std::array<char, 48>       peak;
    *fmt::format_to_n(peak.data(), peak.size() - 1, "peak {} hp, {:.0f} %", top - probabilities.begin(), 100.0 * highest).out = '\0';
    std::array<char, 16>       full_label;
    *fmt::format_to_n(full_label.data(), full_label.size() - 1, "{}", full).out = '\0';
    const float label_y = ImGui::GetItemRectMin().y;
    const ImU32 color   = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const float bars_right = right - ImGui::CalcTextSize(full_label.data()).x;
    draw_list->AddText(ImVec2{bars_right, label_y}, color, full_label.data());
    const float peak_width = ImGui::CalcTextSize(peak.data()).x;
    const bool  fits          = (position.x + scaled(14.0f) + peak_width + scaled(6.0f)) < bars_right;
    draw_list->AddText(ImVec2{fits ? (position.x + scaled(14.0f) + (0.5f * (bars_right - position.x - scaled(14.0f) - peak_width))) : (right + scaled(8.0f)), label_y}, color, peak.data());
}

void Oracle_window::rounds_imgui(const Pair_attack& attack)
{
    ImGui::Spacing();
    if (!ImGui::BeginTable("rounds", 5, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        return;
    }
    column_header("After");
    if (is_ranged()) {
        ImGui::SetItemTooltip("After each shot of the turn");
    } else {
        ImGui::SetItemTooltip("In each battle round the attacker strikes first, then the defender. An attack has %d battle rounds.", battle_round_count);
    }
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", get_name(attack.duel.attacker.type));
    column_header("dead");
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", get_name(attack.duel.defender.type));
    column_header("dead");
    int round = 0;
    for (const Duel_round_state& state : attack.prediction.get_rounds()) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text("%d", ++round);
        for (const Duel_side_state* const side : {&state.attacker, &state.defender}) {
            ImGui::TableNextColumn();
            ImGui::Text("%.1f hp", side->expected_hit_points);
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%.0f %%", 100.0 * side->destroyed);
        }
    }
    ImGui::EndTable();
}

void Oracle_window::strikes_imgui()
{
    const Duel& duel = m_explorer->get_attack().duel;
    ImGui::SeparatorText(is_ranged() ? "Why: one shot of each" : "Why: one strike of each, the same both ways round");
    if (!ImGui::BeginTable("strikes", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        return;
    }
    ImGui::TableNextColumn();
    ImGui::TableNextColumn();
    const char* const verb = is_ranged() ? "fires" : "strikes";
    ImGui::Text("%s %s", get_name(duel.attacker.type), verb);
    ImGui::TableNextColumn();
    ImGui::Text("%s %s", get_name(duel.defender.type), verb);
    const std::array<const Strike_explanation*, 2> strikes{&m_explorer->get_attacker_strike(), &m_explorer->get_defender_strike()};
    for (std::size_t i = 0; i < strike_row_count; ++i) {
        const Strike_row row      = static_cast<Strike_row>(i);
        const bool       is_mode  = (row == Strike_row::attack_mode) || (row == Strike_row::defense_mode);
        if (is_mode && std::all_of(strikes.begin(), strikes.end(), [i](const Strike_explanation* const strike) -> bool { return strike->entries[i].is_neutral; })) {
            continue; // few fights have it
        }
        const bool       is_total = (row == Strike_row::attack_value) || (row == Strike_row::defense_value) || (row >= Strike_row::hit_chance);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (is_total) {
            ImGui::TextUnformatted(c_str(row));
        } else {
            ImGui::TextDisabled("%s", c_str(row));
        }
        for (const Strike_explanation* const strike : strikes) {
            const Strike_entry& entry = strike->entries[i];
            ImGui::TableNextColumn();
            if (entry.is_neutral) {
                ImGui::TextDisabled("%s", entry.value.c_str());
            } else {
                ImGui::TextColored(is_total ? new_color : light_text, "%s", entry.value.c_str());
            }
            if (!entry.reason.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", entry.reason.c_str());
            }
        }
    }
    ImGui::EndTable();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("A strike draws an attack and a defense, each between a quarter and the whole of its value. Attack less defense is the damage.");
    ImGui::PopTextWrapPos();
}

void Oracle_window::type_imgui()
{
    const unit_t type = m_explorer->get_selected_type();
    if (type == Unit_none) {
        ImGui::TextDisabled("Click the name of a type to see what it beats and what beats it.");
        return;
    }
    const Unit_type&   unit_type = get_tiles().get_unit_type(type);
    const Type_report& report    = m_explorer->get_type_report();
    push_small_font();
    unit_image(type, Side::attacker);
    ImGui::SameLine();
    ImGui::TextUnformatted(unit_type.name.c_str());
    ImGui::SameLine(0.0f, scaled(16.0f));
    ImGui::TextDisabled(
        "%s, technology %d, production time %d, %d hit points",
        Battle_type::c_str(unit_type.battle_type), unit_type.tech_level, unit_type.production_time, unit_type.hit_points
    );
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled(
        "As new units, each attacks the other once in a close attack, and the defender is on open terrain. A type beats another when it destroys %.1f or more production time for each one it loses.",
        beats_ratio
    );
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    const auto best_counter = [&](const char* const title, const unit_t counter) -> void {
        ImGui::PushID(title);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(title);
        ImGui::SameLine(scaled(320.0f));
        if (counter == Unit_none) {
            ImGui::TextDisabled("nothing beats it");
        } else {
            unit_image(counter, Side::defender);
            ImGui::SameLine();
            if (ImGui::SmallButton(get_name(counter))) {
                show_pair(counter, type);
            }
        }
        ImGui::PopID();
    };
    best_counter("Best ratio against it: destroyed for each lost", report.best_by_ratio);
    best_counter("Best return against it: won for each it costs", report.best_by_return);
    ImGui::Spacing();
    if (ImGui::BeginTable("opponents", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableNextColumn();
        opponents_imgui("Beats", "It beats nothing", report.beats);
        ImGui::TableNextColumn();
        opponents_imgui("Beaten by", "Nothing beats it", report.beaten_by);
        ImGui::EndTable();
    }
    ImGui::PopFont();
}

void Oracle_window::opponents_imgui(const char* const title, const char* const empty_text, const std::span<const Opponent_result> opponents)
{
    ImGui::Text("%s %d", title, static_cast<int>(opponents.size()));
    if (opponents.empty()) {
        ImGui::TextDisabled("%s", empty_text);
        return;
    }
    if (!ImGui::BeginTable(title, 3, ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    column_header("");
    column_header("Ratio");
    ImGui::SetItemTooltip("Production time that the winner destroys for each one that it loses");
    column_header("Return");
    ImGui::SetItemTooltip("Production time destroyed less lost, for each one that the winner costs");
    unit_t pressed = Unit_none;
    for (const Opponent_result& opponent : opponents) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID(opponent.type);
        unit_image(opponent.type, Side::defender);
        ImGui::SameLine();
        if (ImGui::Selectable(get_name(opponent.type), false, ImGuiSelectableFlags_SpanAllColumns)) {
            pressed = opponent.type;
        }
        ImGui::TableNextColumn();
        ratio_text(opponent.ratio);
        ImGui::TableNextColumn();
        ImGui::Text("%+.2f", opponent.production_return);
        ImGui::PopID();
    }
    ImGui::EndTable();
    if (pressed != Unit_none) {
        show_type(pressed); // changes the list
    }
}

} // namespace power_deluxe
