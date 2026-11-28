#include "windows/properties.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "operations/operation_stack.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_region_operation.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_ui.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <fmt/format.h>

#include <imgui/imgui.h>

#include <algorithm>
#include <bit>
#include <optional>
#include <string>
#include <string_view>

namespace editor {

namespace {

enum class Region_cell : unsigned int
{
    none = 0,
    allocated,
    neighbour
};

[[nodiscard]] auto get_region_cell(const erhe::terrain::Terrain_data& data, const glm::ivec2 region) -> Region_cell
{
    if (data.find_region(region) != nullptr) {
        return Region_cell::allocated;
    }
    for (int dj = -1; dj <= 1; ++dj) {
        for (int di = -1; di <= 1; ++di) {
            if (data.find_region(region + glm::ivec2{di, dj}) != nullptr) {
                return Region_cell::neighbour;
            }
        }
    }
    return Region_cell::none;
}

} // anonymous namespace

void Properties::terrain_properties(const std::shared_ptr<Terrain>& terrain)
{
    ERHE_PROFILE_FUNCTION();

    if (!terrain) {
        return;
    }
    add_entry(Property_row_id::properties_terrain_sample_spacing, "Sample Spacing", [terrain]() {
        ImGui::Text("%.2f m", terrain->get_data().get_sample_spacing());
    });
    add_entry(Property_row_id::properties_terrain_region_size, "Region Size", [terrain]() {
        ImGui::Text("%d x %d samples", terrain->get_data().get_region_size(), terrain->get_data().get_region_size());
    });
    add_entry(Property_row_id::properties_terrain_counts, "Counts", [terrain]() {
        ImGui::Text(
            "%zu regions, %zu samples, %zu chunks",
            terrain->get_data().get_region_count(), terrain->get_data().get_sample_count(), terrain->get_chunks().size()
        );
    });
    add_entry(Property_row_id::properties_terrain_height_range, "Height Range", [terrain]() {
        const std::optional<glm::vec2> range = terrain->get_height_range();
        if (range.has_value()) {
            ImGui::Text("%.2f .. %.2f m", range.value().x, range.value().y);
        } else {
            ImGui::TextUnformatted("-");
        }
    });
    if (!terrain->get_unread_regions().empty()) {
        add_entry(Property_row_id::properties_terrain_unread_regions, "Unread Regions", [terrain]() {
            std::string text;
            for (const glm::ivec2 region : terrain->get_unread_regions()) {
                text += fmt::format("{}({}, {})", text.empty() ? "" : " ", region.x, region.y);
            }
            ImGui::TextWrapped("did not read from the terrain container: %s", text.c_str());
        });
    }
    add_entry(
        Property_row_id::properties_terrain_snow_height, "Snow Height",
        [this, terrain]() {
            // The drag edits a copy; the release records one operation, which rebuilds the chunks' colors once.
            if (m_terrain_snow_edit_id != terrain->get_id()) {
                m_terrain_snow_edit = terrain->get_snow_height();
            }
            ImGui::DragFloat("##", &m_terrain_snow_edit, 0.5f, -max_terrain_height, max_terrain_height, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemActivated()) {
                m_terrain_snow_edit_id = terrain->get_id();
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                const float before = terrain->get_snow_height();
                const float after  = m_terrain_snow_edit;
                const std::optional<std::string> refusal = snow_height_refusal(after);
                if (refusal.has_value()) {
                    log_terrain->info("Snow height edit refused: {}", refusal.value());
                } else if (after != before) {
                    m_context.operation_stack->queue(
                        std::make_shared<Terrain_surface_operation>(terrain, Terrain_surface_change{.snow_height = after, .checker_cells = {}, .collision_level = {}})
                    );
                }
            }
            if (ImGui::IsItemDeactivated()) {
                m_terrain_snow_edit_id = 0;
            }
        },
        "Snow covers the terrain above this height, blended over the 10 m below it"
    );
    add_entry(
        Property_row_id::properties_terrain_checker_cells, "Checker Cells",
        [this, terrain]() {
            // The slider edits the exponent of a copy; the release records one operation.
            const erhe::terrain::Terrain_data& data = terrain->get_data();
            const int region_size = data.get_region_size();
            if (m_terrain_checker_edit_id != terrain->get_id()) {
                m_terrain_checker_exponent = std::countr_zero(static_cast<unsigned int>(terrain->get_checker_cells()));
            }
            const int   min_exponent = std::countr_zero(static_cast<unsigned int>(min_checker_cells));
            const int   max_exponent = std::countr_zero(static_cast<unsigned int>(region_size));
            const int   cells        = 1 << std::clamp(m_terrain_checker_exponent, min_exponent, max_exponent);
            const float cell_size    = (static_cast<float>(region_size) * data.get_sample_spacing()) / static_cast<float>(cells);
            char text[64];
            const fmt::format_to_n_result<char*> end = fmt::format_to_n(text, sizeof(text) - 1, "{} per region, {:.2f} m", cells, cell_size);
            *end.out = '\0';
            ImGui::SliderInt("##", &m_terrain_checker_exponent, min_exponent, max_exponent, text, ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemActivated()) {
                m_terrain_checker_edit_id = terrain->get_id();
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                const int after = 1 << std::clamp(m_terrain_checker_exponent, min_exponent, max_exponent);
                const std::optional<std::string> refusal = checker_cells_refusal(after, region_size);
                if (refusal.has_value()) {
                    log_terrain->info("Checker cells edit refused: {}", refusal.value());
                } else if (after != terrain->get_checker_cells()) {
                    m_context.operation_stack->queue(
                        std::make_shared<Terrain_surface_operation>(terrain, Terrain_surface_change{.snow_height = {}, .checker_cells = after, .collision_level = {}})
                    );
                }
            }
            if (ImGui::IsItemDeactivated()) {
                m_terrain_checker_edit_id = 0;
            }
        },
        "Checker cells along each region side: a power of two up to one cell per sample quad"
    );
    add_entry(
        Property_row_id::properties_terrain_collision_level, "Collision Level",
        [this, terrain]() {
            // The slider edits a copy; the release records one operation, which rebuilds the bodies once.
            if (m_terrain_collision_edit_id != terrain->get_id()) {
                m_terrain_collision_level = terrain->get_collision_level();
            }
            ImGui::SliderInt("##", &m_terrain_collision_level, 0, max_collision_level, "level %d", ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemActivated()) {
                m_terrain_collision_edit_id = terrain->get_id();
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                const int after = m_terrain_collision_level;
                const std::optional<std::string> refusal = collision_level_refusal(after);
                if (refusal.has_value()) {
                    log_terrain->info("Collision level edit refused: {}", refusal.value());
                } else if (after != terrain->get_collision_level()) {
                    m_context.operation_stack->queue(
                        std::make_shared<Terrain_surface_operation>(terrain, Terrain_surface_change{.snow_height = {}, .checker_cells = {}, .collision_level = after})
                    );
                }
            }
            if (ImGui::IsItemDeactivated()) {
                m_terrain_collision_edit_id = 0;
            }
        },
        "The chunk level of detail the collision bodies are built from: 0 is the sample grid, 4 the coarsest"
    );
    add_entry(
        Property_row_id::properties_terrain_region_fill, "New Region Fill",
        [this]() {
            ImGui::PushID("region_fill");
            ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
            terrain_fill_imgui(m_terrain_region_fill);
            ImGui::PopItemWidth();
            ImGui::PopID();
        },
        "The fill of a region a click on a + cell of the region grid adds"
    );
    add_entry(
        Property_row_id::properties_terrain_regions, "Regions",
        [this, terrain]() {
            terrain_region_grid(terrain);
        },
        "Filled cells are allocated regions, + cells their unallocated neighbours.\n"
        "Click + to add a region with the New Region Fill; click a region, then click it again to remove it."
    );
}

void Properties::reset_terrain_grid_state()
{
    m_terrain_armed_id   = 0;
    m_terrain_message_id = 0;
    m_terrain_message.clear();
}

void Properties::terrain_region_grid(const std::shared_ptr<Terrain>& terrain)
{
    const erhe::terrain::Terrain_data&  data    = terrain->get_data();
    const Terrain_region_layout&        layout  = terrain->get_region_layout();
    const std::vector<int>&             columns = layout.columns;
    const std::vector<int>&             rows    = layout.rows;
    if (columns.empty() || rows.empty()) {
        return;
    }

    // Only the cells in the child's visible rectangle are drawn, so a frame costs the same however far apart the regions lie.
    const float  cell_size = ImGui::GetFrameHeight();
    const float  pitch     = cell_size + 2.0f;
    const ImVec2 cell{cell_size, cell_size};
    const ImVec2 content{static_cast<float>(columns.size()) * pitch, static_cast<float>(rows.size()) * pitch};
    const float  visible_rows = std::min(static_cast<float>(rows.size()), 12.0f);
    const ImVec2 child_size{-FLT_MIN, (visible_rows * pitch) + ImGui::GetStyle().ScrollbarSize + 4.0f};
    if (!ImGui::BeginChild("##terrain_regions", child_size, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGui::EndChild();
        return;
    }
    ImGui::Dummy(content);
    const float scroll_x = ImGui::GetScrollX();
    const float scroll_y = ImGui::GetScrollY();
    const ImVec2 view    = ImGui::GetWindowSize();
    const int first_column = std::max(0, static_cast<int>(scroll_x / pitch));
    const int first_row    = std::max(0, static_cast<int>(scroll_y / pitch));
    const int end_column   = std::min(static_cast<int>(columns.size()), static_cast<int>((scroll_x + view.x) / pitch) + 1);
    const int end_row      = std::min(static_cast<int>(rows.size()),    static_cast<int>((scroll_y + view.y) / pitch) + 1);

    const ImVec4 allocated_color{0.25f, 0.45f, 0.20f, 1.0f};
    const ImVec4 armed_color    {0.70f, 0.20f, 0.15f, 1.0f};
    char label[64];
    for (int row = first_row; row < end_row; ++row) {
        for (int column = first_column; column < end_column; ++column) {
            const int i = columns[static_cast<std::size_t>(column)];
            const int j = rows[static_cast<std::size_t>(row)];
            ImGui::SetCursorPos(ImVec2{static_cast<float>(column) * pitch, static_cast<float>(row) * pitch});
            if ((i == Terrain_region_layout::gap_coordinate) || (j == Terrain_region_layout::gap_coordinate)) {
                ImGui::TextDisabled("..");
                continue;
            }
            const glm::ivec2  region{i, j};
            const Region_cell kind = get_region_cell(data, region);
            if (kind == Region_cell::none) {
                continue;
            }
            const bool armed = (kind == Region_cell::allocated) && (m_terrain_armed_id == terrain->get_id()) && (m_terrain_armed_region == region);
            const char* const text = armed ? "x" : (kind == Region_cell::neighbour) ? "+" : "";
            const fmt::format_to_n_result<char*> end = fmt::format_to_n(label, sizeof(label) - 1, "{}##region {} {}", text, i, j);
            *end.out = '\0';
            if (kind == Region_cell::allocated) {
                ImGui::PushStyleColor(ImGuiCol_Button, armed ? armed_color : allocated_color);
            }
            const bool clicked = ImGui::Button(label, cell);
            if (kind == Region_cell::allocated) {
                ImGui::PopStyleColor();
            }
            if (erhe::imgui::is_item_recording()) {
                // MCP addresses a cell as "region <i> <j>" (doc/agents/mcp_ui_driving.md "How an item gets a label").
                const fmt::format_to_n_result<char*> name_end = fmt::format_to_n(label, sizeof(label) - 1, "region {} {}", i, j);
                erhe::imgui::set_item_debug_label(std::string_view{label, name_end.out});
            }
            if (ImGui::IsItemHovered()) {
                if (kind == Region_cell::neighbour) {
                    ImGui::SetTooltip("Region (%d, %d): click to add", i, j);
                } else if (armed) {
                    ImGui::SetTooltip("Region (%d, %d): click again to remove", i, j);
                } else {
                    ImGui::SetTooltip("Region (%d, %d): click to arm its removal", i, j);
                }
            }
            if (!clicked) {
                continue;
            }
            m_terrain_message.clear();
            std::optional<std::string> refusal;
            if (kind == Region_cell::neighbour) {
                m_terrain_armed_id = 0;
                refusal = terrain_region_add_refusal(*terrain, region, m_terrain_region_fill);
                if (!refusal.has_value()) {
                    m_context.operation_stack->queue(
                        std::make_shared<Terrain_region_operation>(terrain, region, Terrain_region_change::add, m_terrain_region_fill)
                    );
                }
            } else if (!armed) {
                m_terrain_armed_id     = terrain->get_id();
                m_terrain_armed_region = region;
            } else {
                m_terrain_armed_id = 0;
                refusal = terrain_region_remove_refusal(*terrain, region);
                if (!refusal.has_value()) {
                    m_context.operation_stack->queue(
                        std::make_shared<Terrain_region_operation>(terrain, region, Terrain_region_change::remove, erhe::terrain::Region_fill{})
                    );
                }
            }
            if (refusal.has_value()) {
                log_terrain->info("Region {} refused: {}", (kind == Region_cell::neighbour) ? "add" : "remove", refusal.value());
                m_terrain_message_id = terrain->get_id();
                m_terrain_message    = refusal.value();
            }
        }
    }
    ImGui::EndChild();
    if ((m_terrain_message_id == terrain->get_id()) && !m_terrain_message.empty()) {
        ImGui::TextWrapped("%s", m_terrain_message.c_str());
    }
}

} // namespace editor
