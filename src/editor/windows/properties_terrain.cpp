#include "windows/properties.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "operations/operation_stack.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_region_operation.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_texture_map_job.hpp"
#include "terrain/terrain_ui.hpp"
#include "content_library/content_library.hpp"
#include "scene/scene_root.hpp"
#include "windows/item_reference.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <fmt/format.h>

#include <imgui/imgui.h>

#include <algorithm>
#include <bit>
#include <mutex>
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
    add_entry(
        Property_row_id::properties_terrain_resolution, "Resolution",
        [this, terrain]() {
            terrain_resample_buttons(terrain);
        },
        "Upsample doubles the samples along both axes and keeps the drawn surface; downsample keeps every second sample.\n"
        "The terrain keeps its place and extent; each is one undo entry."
    );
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
                        std::make_shared<Terrain_surface_operation>(terrain, Terrain_surface_change{.snow_height = after, .checker_cells = {}, .collision_level = {}, .height_blend = {}, .blend_width = {}, .height_influence = {}, .texture_source = {}, .height_map = {}, .wet_roughness = {}, .wet_darkening = {}, .macro_variation = {}})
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
                        std::make_shared<Terrain_surface_operation>(terrain, Terrain_surface_change{.snow_height = {}, .checker_cells = after, .collision_level = {}, .height_blend = {}, .blend_width = {}, .height_influence = {}, .texture_source = {}, .height_map = {}, .wet_roughness = {}, .wet_darkening = {}, .macro_variation = {}})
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
                        std::make_shared<Terrain_surface_operation>(terrain, Terrain_surface_change{.snow_height = {}, .checker_cells = {}, .collision_level = after, .height_blend = {}, .blend_width = {}, .height_influence = {}, .texture_source = {}, .height_map = {}, .wet_roughness = {}, .wet_darkening = {}, .macro_variation = {}})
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
    // After the region grid, which a taller group would push out of the pane.
    add_entry(
        Property_row_id::properties_terrain_palette, "Palette",
        [this, terrain]() {
            terrain_palette_rows(terrain);
        },
        "Surface materials of the scene's library, drawn by the rule and the painted surface map.\n"
        "Drop a material, pick one, or clear an entry; an empty palette draws the height and slope color ramp."
    );
    add_entry(
        Property_row_id::properties_terrain_surface_rule, "Surface Rule",
        [this, terrain]() {
            terrain_surface_rule_rows(terrain);
        },
        "The palette entries of flat ground, steep slopes (25 to 45 degrees) and snow; an unset entry draws as entry 0"
    );
    add_entry(
        Property_row_id::properties_terrain_height_blend, "Height Blend",
        [this, terrain]() {
            bool enabled = (terrain->get_height_blend() == Terrain_height_blend::on);
            if (ImGui::Checkbox("##", &enabled)) {
                Terrain_surface_change change{};
                change.height_blend = enabled ? Terrain_height_blend::on : Terrain_height_blend::off;
                m_context.operation_stack->queue(std::make_shared<Terrain_surface_operation>(terrain, change));
            }
        },
        "Palette entries meet by the Height Map: an entry lies over the entries before it and shows first\n"
        "where the height map is low. Without a height map the entries blend linearly."
    );
    add_entry(
        Property_row_id::properties_terrain_blend_width, "Blend Width",
        [this, terrain]() {
            terrain_blend_slider(terrain, Terrain_blend_slider::blend_width);
        },
        "Width of the height blend's ramp: near 0 a hard boundary, 1 a soft one"
    );
    add_entry(
        Property_row_id::properties_terrain_height_influence, "Height Influence",
        [this, terrain]() {
            terrain_blend_slider(terrain, Terrain_blend_slider::height_influence);
        },
        "How far the heights move the boundary: 0 is the linear blend, as with Height Blend off"
    );
    add_entry(
        Property_row_id::properties_terrain_height_map, "Height Map",
        [this, terrain]() {
            terrain_height_map_texture(terrain);
        },
        "A texture of the scene's library the palette entries meet by, sampled at the Texture Source\n"
        "in its own UV transform. Drop a texture, pick one, or clear it; none blends linearly."
    );
    add_entry(
        Property_row_id::properties_terrain_height_channel, "Height Channel",
        [this, terrain]() {
            terrain_height_map_channel(terrain);
        },
        "The channel of the height map read as the height (alpha for a texture that holds the height in alpha)"
    );
    add_entry(
        Property_row_id::properties_terrain_height_map_rotation, "Height Map Rotation",
        [this, terrain]() {
            terrain_height_map_drag(terrain, Terrain_blend_slider::height_map_rotation);
        },
        "Rotation of the height map's texture coordinate, in degrees"
    );
    add_entry(
        Property_row_id::properties_terrain_height_map_scale, "Height Map Scale",
        [this, terrain]() {
            terrain_height_map_drag(terrain, Terrain_blend_slider::height_map_scale);
        },
        "Height map repeats per unit of the Texture Source (per metre): 0.1 repeats every 10 m"
    );
    add_entry(
        Property_row_id::properties_terrain_height_map_offset, "Height Map Offset",
        [this, terrain]() {
            terrain_height_map_drag(terrain, Terrain_blend_slider::height_map_offset);
        },
        "Offset of the height map's texture coordinate, in repeats"
    );
    add_entry(
        Property_row_id::properties_terrain_texture_source, "Texture Source",
        [this, terrain]() {
            const erhe::primitive::Texgen_mode current = terrain->get_texture_source();
            if (ImGui::BeginCombo("##", erhe::primitive::c_str(current))) {
                for (const erhe::property::Enum_entry& entry : erhe::primitive::c_texgen_mode_enum_info.get_entries()) {
                    const erhe::primitive::Texgen_mode mode     = static_cast<erhe::primitive::Texgen_mode>(entry.value);
                    const bool                         selected = (mode == current);
                    // The change site: one operation per pick.
                    if (ImGui::Selectable(erhe::primitive::c_str(mode), selected) && !selected) {
                        Terrain_surface_change change{};
                        change.texture_source = mode;
                        m_context.operation_stack->queue(std::make_shared<Terrain_surface_operation>(terrain, change));
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
        },
        "The texture coordinate of the palette materials' textures, each in its own UV transform.\n"
        "World XZ: the world position in metres. Terrain UV: the terrain's texture coordinates in metres,\n"
        "area preserving once generated."
    );
    // Last, below the region grid, which rows above it push out of the pane.
    add_entry(
        Property_row_id::properties_terrain_texture_coordinates, "Texture Coordinates",
        [this, terrain]() {
            terrain_texture_coordinate_buttons(terrain);
        },
        "Generate makes texture coordinates in a background job, by the chosen method. Isotropic: near area preserving,\n"
        "isotropic where the surface is flat. Area Transport: exactly area preserving, stretched along slopes.\n"
        "The terrain stays editable, and a height or region change before it completes discards the result.\n"
        "Generate and Clear are each one undo entry."
    );
    if (terrain->get_texture_map_job()) {
        add_entry(
            Property_row_id::properties_terrain_texture_job, "Texture Job",
            [this, terrain]() {
                terrain_texture_job_row(terrain);
            },
            "The running or the last texture coordinate job of this terrain"
        );
    }
    // Below the region grid, which rows above it push out of the pane.
    add_entry(
        Property_row_id::properties_terrain_wet_roughness, "Wet Roughness",
        [this, terrain]() {
            terrain_blend_slider(terrain, Terrain_blend_slider::wet_roughness);
        },
        "The roughness of fully wet ground: the painted wetness moves the roughness toward it, never up.\n"
        "Drawn under a palette only."
    );
    add_entry(
        Property_row_id::properties_terrain_wet_darkening, "Wet Darkening",
        [this, terrain]() {
            terrain_blend_slider(terrain, Terrain_blend_slider::wet_darkening);
        },
        "The share of the base color fully wet ground removes. Drawn under a palette only."
    );
    add_entry(
        Property_row_id::properties_terrain_macro_variation, "Macro Variation",
        [this, terrain]() {
            bool enabled = (terrain->get_macro_variation().mode == erhe::primitive::Macro_variation_mode::on);
            if (ImGui::Checkbox("##", &enabled)) {
                Terrain_surface_change change{};
                Terrain_macro_variation after = terrain->get_macro_variation();
                after.mode = enabled ? erhe::primitive::Macro_variation_mode::on : erhe::primitive::Macro_variation_mode::off;
                change.macro_variation = after;
                m_context.operation_stack->queue(std::make_shared<Terrain_surface_operation>(terrain, change));
            }
        },
        "Multiplies the base color by two colors driven by noise of the world position at two scales,\n"
        "with and without a palette; breaks the repetition of tiled textures seen from far away."
    );
    for (const std::pair<Property_row_id, Terrain_blend_slider>& row : {
        std::pair<Property_row_id, Terrain_blend_slider>{Property_row_id::properties_terrain_macro_color_0, Terrain_blend_slider::macro_color_0},
        std::pair<Property_row_id, Terrain_blend_slider>{Property_row_id::properties_terrain_macro_color_1, Terrain_blend_slider::macro_color_1},
        std::pair<Property_row_id, Terrain_blend_slider>{Property_row_id::properties_terrain_macro_scale_0, Terrain_blend_slider::macro_scale_0},
        std::pair<Property_row_id, Terrain_blend_slider>{Property_row_id::properties_terrain_macro_scale_1, Terrain_blend_slider::macro_scale_1},
        std::pair<Property_row_id, Terrain_blend_slider>{Property_row_id::properties_terrain_macro_strength, Terrain_blend_slider::macro_strength}
    }) {
        const Terrain_blend_slider slider = row.second;
        const char* label = "Macro Strength";
        const char* tooltip = "0 leaves the base color as it is, 1 applies the colors fully";
        switch (slider) {
            case Terrain_blend_slider::macro_color_0: label = "Macro Color 1"; tooltip = "The color shown where the noise at Macro Scale 1 is low (linear)"; break;
            case Terrain_blend_slider::macro_color_1: label = "Macro Color 2"; tooltip = "The color shown where the noise at Macro Scale 2 is low (linear)"; break;
            case Terrain_blend_slider::macro_scale_0: label = "Macro Scale 1"; tooltip = "The noise cell size of Macro Color 1, in metres"; break;
            case Terrain_blend_slider::macro_scale_1: label = "Macro Scale 2"; tooltip = "The noise cell size of Macro Color 2, in metres"; break;
            default: break;
        }
        add_entry(row.first, label, [this, terrain, slider]() { terrain_macro_edit(terrain, slider); }, tooltip);
    }
}

namespace {

[[nodiscard]] auto get_blend_value(const Terrain& terrain, const Terrain_blend_slider slider) -> float
{
    switch (slider) {
        case Terrain_blend_slider::blend_width:   return terrain.get_blend_width();
        case Terrain_blend_slider::wet_roughness: return terrain.get_wetness().roughness;
        case Terrain_blend_slider::wet_darkening: return terrain.get_wetness().darkening;
        default:                                  return terrain.get_height_influence();
    }
}

[[nodiscard]] auto get_blend_label(const Terrain_blend_slider slider) -> const char*
{
    switch (slider) {
        case Terrain_blend_slider::blend_width:   return "Blend width";
        case Terrain_blend_slider::wet_roughness: return "Wet roughness";
        case Terrain_blend_slider::wet_darkening: return "Wet darkening";
        default:                                  return "Height influence";
    }
}

[[nodiscard]] auto is_wetness_slider(const Terrain_blend_slider slider) -> bool
{
    return (slider == Terrain_blend_slider::wet_roughness) || (slider == Terrain_blend_slider::wet_darkening);
}

// The terrain's wetness settings with the slider's value in place of its field.
[[nodiscard]] auto with_wetness_value(const Terrain& terrain, const Terrain_blend_slider slider, const float value) -> Terrain_wetness
{
    Terrain_wetness wetness = terrain.get_wetness();
    if (slider == Terrain_blend_slider::wet_roughness) {
        wetness.roughness = value;
    } else {
        wetness.darkening = value;
    }
    return wetness;
}

[[nodiscard]] auto blend_value_refusal(const Terrain& terrain, const Terrain_blend_slider slider, const float value) -> std::optional<std::string>
{
    if (is_wetness_slider(slider)) {
        return wetness_refusal(with_wetness_value(terrain, slider, value));
    }
    return (slider == Terrain_blend_slider::blend_width) ? blend_width_refusal(value) : height_influence_refusal(value);
}

// Deferred out of the ImGui iteration, which does not write the material the render phase reads. Writes the material
// only: the terrain's settings keep the committed values.
void queue_blend_preview(App_context& context, const std::shared_ptr<Terrain>& terrain, const Terrain_blend_slider slider, const float value)
{
    context.imgui_windows->queue(
        [weak_terrain = std::weak_ptr<Terrain>{terrain}, slider, value]() {
            const std::shared_ptr<Terrain> locked = weak_terrain.lock();
            if (!locked) {
                return;
            }
            if (is_wetness_slider(slider)) {
                locked->preview_wetness(with_wetness_value(*locked, slider, value));
                return;
            }
            locked->preview_height_blend(
                (slider == Terrain_blend_slider::blend_width)      ? value : locked->get_blend_width(),
                (slider == Terrain_blend_slider::height_influence) ? value : locked->get_height_influence()
            );
        }
    );
}

// The material back to the terrain's committed settings.
void queue_blend_restore(App_context& context, const std::shared_ptr<Terrain>& terrain)
{
    context.imgui_windows->queue(
        [weak_terrain = std::weak_ptr<Terrain>{terrain}]() {
            const std::shared_ptr<Terrain> locked = weak_terrain.lock();
            if (locked) {
                locked->preview_height_blend(locked->get_blend_width(), locked->get_height_influence());
                locked->preview_height_map(locked->get_height_map());
                locked->preview_wetness(locked->get_wetness());
                locked->preview_macro_variation(locked->get_macro_variation());
            }
        }
    );
}

// Deferred as queue_blend_preview(): the height map's slot only.
void queue_height_map_preview(App_context& context, const std::shared_ptr<Terrain>& terrain, const Terrain_height_map& height_map)
{
    context.imgui_windows->queue(
        [weak_terrain = std::weak_ptr<Terrain>{terrain}, height_map]() {
            const std::shared_ptr<Terrain> locked = weak_terrain.lock();
            if (locked) {
                locked->preview_height_map(height_map);
            }
        }
    );
}

void queue_height_map_change(App_context& context, const std::shared_ptr<Terrain>& terrain, const Terrain_height_map& height_map)
{
    Terrain_surface_change change{};
    change.height_map = height_map;
    context.operation_stack->queue(std::make_shared<Terrain_surface_operation>(terrain, change));
}

} // anonymous namespace

void Properties::terrain_blend_slider(const std::shared_ptr<Terrain>& terrain, const Terrain_blend_slider slider)
{
    // The drag previews on the terrain material (the values rebuild nothing); the release records one operation, which
    // reads the committed setting as its replaced value.
    const bool editing = (m_terrain_blend_edit_id == terrain->get_id()) && (m_terrain_blend_edit_slider == slider);
    float value = editing ? m_terrain_blend_edit_value : get_blend_value(*terrain, slider);
    const bool changed = ImGui::SliderFloat("##", &value, 0.0f, 1.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemActivated()) {
        cancel_terrain_blend_preview();
        m_terrain_blend_edit_id     = terrain->get_id();
        m_terrain_blend_edit_slider = slider;
        m_terrain_blend_edit_value  = get_blend_value(*terrain, slider);
        m_terrain_blend_target      = terrain;
    }
    const bool owner = (m_terrain_blend_edit_id == terrain->get_id()) && (m_terrain_blend_edit_slider == slider);
    if (!owner) {
        return;
    }
    m_terrain_blend_seen_frame = ImGui::GetFrameCount();
    if (changed) {
        m_terrain_blend_edit_value = value;
    }
    // A frame queues one deferred step at most: a preview while the drag lasts, else the commit or the restore.
    if (!ImGui::IsItemDeactivated()) {
        if (changed) {
            queue_blend_preview(m_context, terrain, slider, value);
        }
        return;
    }
    const float after  = m_terrain_blend_edit_value;
    const bool  commit = ImGui::IsItemDeactivatedAfterEdit() && (after != get_blend_value(*terrain, slider));
    m_terrain_blend_edit_id = 0;
    m_terrain_blend_target.reset();
    const std::optional<std::string> refusal = blend_value_refusal(*terrain, slider, after);
    if (!commit || refusal.has_value()) {
        if (refusal.has_value()) {
            log_terrain->info("{} edit refused: {}", get_blend_label(slider), refusal.value());
        }
        queue_blend_restore(m_context, terrain);
        return;
    }
    Terrain_surface_change change{};
    switch (slider) {
        case Terrain_blend_slider::blend_width:   change.blend_width      = after; break;
        case Terrain_blend_slider::wet_roughness: change.wet_roughness    = after; break;
        case Terrain_blend_slider::wet_darkening: change.wet_darkening    = after; break;
        default:                                  change.height_influence = after; break;
    }
    m_context.operation_stack->queue(std::make_shared<Terrain_surface_operation>(terrain, change));
}

void Properties::terrain_height_map_texture(const std::shared_ptr<Terrain>& terrain)
{
    const Scene_root* const scene_root = dynamic_cast<const Scene_root*>(terrain->get_item_host());
    if (scene_root == nullptr) {
        return;
    }
    const std::shared_ptr<Content_library> library = scene_root->get_content_library();
    // Copied under the lock, as the palette rows do.
    m_terrain_palette_candidates.clear();
    if (library) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> library_lock{library->mutex};
        for (const std::shared_ptr<erhe::graphics::Texture>& texture : library->get_all<erhe::graphics::Texture>()) {
            m_terrain_palette_candidates.push_back(texture);
        }
    }
    Item_reference_options options{};
    options.candidates = m_terrain_palette_candidates;
    const Terrain_height_map& current = terrain->get_height_map();
    std::shared_ptr<erhe::Item_base> value = current.texture;
    const bool changed = item_reference_imgui(m_context, "height map", value, erhe::graphics::Texture::get_static_type(), options);
    m_terrain_palette_candidates.clear();
    if (!changed) {
        return;
    }
    // The change site: one operation per committed edit.
    const std::shared_ptr<erhe::graphics::Texture> texture = std::dynamic_pointer_cast<erhe::graphics::Texture>(value);
    if (texture == current.texture) {
        return;
    }
    bool listed = false;
    if (texture && library) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> library_lock{library->mutex};
        listed = library->has_item(*texture);
    }
    if (texture && !listed) {
        log_terrain->info("Height map refused: texture '{}' is not in the scene's texture library", texture->get_name());
        return;
    }
    Terrain_height_map after = current;
    after.texture = texture;
    queue_height_map_change(m_context, terrain, after);
}

void Properties::terrain_height_map_channel(const std::shared_ptr<Terrain>& terrain)
{
    const Terrain_height_map& current = terrain->get_height_map();
    if (!ImGui::BeginCombo("##", erhe::primitive::c_str(current.channel))) {
        return;
    }
    for (const erhe::primitive::Texture_channel channel : {erhe::primitive::Texture_channel::r, erhe::primitive::Texture_channel::g, erhe::primitive::Texture_channel::b, erhe::primitive::Texture_channel::a}) {
        const bool selected = (channel == current.channel);
        // The change site: one operation per pick.
        if (ImGui::Selectable(erhe::primitive::c_str(channel), selected) && !selected) {
            Terrain_height_map after = current;
            after.channel = channel;
            queue_height_map_change(m_context, terrain, after);
        }
        if (selected) {
            ImGui::SetItemDefaultFocus();
        }
    }
    ImGui::EndCombo();
}

void Properties::terrain_height_map_drag(const std::shared_ptr<Terrain>& terrain, const Terrain_blend_slider slider)
{
    // As terrain_blend_slider(): the drag previews on the terrain material, the release records one operation.
    const bool editing = (m_terrain_blend_edit_id == terrain->get_id()) && (m_terrain_blend_edit_slider == slider);
    Terrain_height_map value = editing ? m_terrain_height_map_edit : terrain->get_height_map();
    bool changed = false;
    switch (slider) {
        case Terrain_blend_slider::height_map_rotation: {
            float degrees = glm::degrees(value.rotation);
            changed = ImGui::DragFloat("##", &degrees, 0.5f, -360.0f, 360.0f, "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
            value.rotation = glm::radians(degrees);
            break;
        }
        case Terrain_blend_slider::height_map_scale: {
            changed = ImGui::DragFloat2("##", &value.scale.x, 0.001f, 0.001f, 100.0f, "%.4f", ImGuiSliderFlags_AlwaysClamp);
            break;
        }
        case Terrain_blend_slider::height_map_offset:
        default: {
            changed = ImGui::DragFloat2("##", &value.offset.x, 0.01f, -1000.0f, 1000.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            break;
        }
    }
    if (ImGui::IsItemActivated()) {
        cancel_terrain_blend_preview();
        m_terrain_blend_edit_id     = terrain->get_id();
        m_terrain_blend_edit_slider = slider;
        m_terrain_height_map_edit   = terrain->get_height_map();
        m_terrain_blend_target      = terrain;
    }
    const bool owner = (m_terrain_blend_edit_id == terrain->get_id()) && (m_terrain_blend_edit_slider == slider);
    if (!owner) {
        return;
    }
    m_terrain_blend_seen_frame = ImGui::GetFrameCount();
    if (changed) {
        m_terrain_height_map_edit = value;
    }
    if (!ImGui::IsItemDeactivated()) {
        if (changed && !height_map_refusal(value).has_value()) {
            queue_height_map_preview(m_context, terrain, value);
        }
        return;
    }
    const Terrain_height_map after  = m_terrain_height_map_edit;
    const bool               commit = ImGui::IsItemDeactivatedAfterEdit() && (after != terrain->get_height_map());
    m_terrain_blend_edit_id = 0;
    m_terrain_blend_target.reset();
    const std::optional<std::string> refusal = height_map_refusal(after);
    if (!commit || refusal.has_value()) {
        if (refusal.has_value()) {
            log_terrain->info("Height map edit refused: {}", refusal.value());
        }
        queue_blend_restore(m_context, terrain);
        return;
    }
    queue_height_map_change(m_context, terrain, after);
}

void Properties::terrain_macro_edit(const std::shared_ptr<Terrain>& terrain, const Terrain_blend_slider slider)
{
    // As terrain_height_map_drag(): the edit previews on the terrain material, the release records one operation. The
    // group makes a color's three fields one item for the activation and the release; no picker popup, which is a
    // window of its own outside the group.
    const bool editing = (m_terrain_blend_edit_id == terrain->get_id()) && (m_terrain_blend_edit_slider == slider);
    Terrain_macro_variation value = editing ? m_terrain_macro_edit : terrain->get_macro_variation();
    const ImGuiColorEditFlags color_flags = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_NoPicker;
    bool changed = false;
    ImGui::BeginGroup();
    switch (slider) {
        case Terrain_blend_slider::macro_color_0: changed = ImGui::ColorEdit3("##", &value.color_0.x, color_flags); break;
        case Terrain_blend_slider::macro_color_1: changed = ImGui::ColorEdit3("##", &value.color_1.x, color_flags); break;
        case Terrain_blend_slider::macro_scale_0: changed = ImGui::DragFloat("##", &value.scale_0, 0.5f, min_macro_scale, max_macro_scale, "%.1f m", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic); break;
        case Terrain_blend_slider::macro_scale_1: changed = ImGui::DragFloat("##", &value.scale_1, 0.5f, min_macro_scale, max_macro_scale, "%.1f m", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic); break;
        default:                                  changed = ImGui::SliderFloat("##", &value.strength, 0.0f, 1.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp); break;
    }
    ImGui::EndGroup();
    if (ImGui::IsItemActivated()) {
        cancel_terrain_blend_preview();
        m_terrain_blend_edit_id     = terrain->get_id();
        m_terrain_blend_edit_slider = slider;
        m_terrain_macro_edit        = terrain->get_macro_variation();
        m_terrain_blend_target      = terrain;
    }
    const bool owner = (m_terrain_blend_edit_id == terrain->get_id()) && (m_terrain_blend_edit_slider == slider);
    if (!owner) {
        return;
    }
    m_terrain_blend_seen_frame = ImGui::GetFrameCount();
    if (changed) {
        m_terrain_macro_edit = value;
    }
    if (!ImGui::IsItemDeactivated()) {
        if (changed && !macro_variation_refusal(value).has_value()) {
            m_context.imgui_windows->queue(
                [weak_terrain = std::weak_ptr<Terrain>{terrain}, value]() {
                    const std::shared_ptr<Terrain> locked = weak_terrain.lock();
                    if (locked) {
                        locked->preview_macro_variation(value);
                    }
                }
            );
        }
        return;
    }
    const Terrain_macro_variation after  = m_terrain_macro_edit;
    const bool                    commit = (after != terrain->get_macro_variation());
    m_terrain_blend_edit_id = 0;
    m_terrain_blend_target.reset();
    const std::optional<std::string> refusal = macro_variation_refusal(after);
    if (!commit || refusal.has_value()) {
        if (refusal.has_value()) {
            log_terrain->info("Macro variation edit refused: {}", refusal.value());
        }
        queue_blend_restore(m_context, terrain);
        return;
    }
    Terrain_surface_change change{};
    change.macro_variation = after;
    m_context.operation_stack->queue(std::make_shared<Terrain_surface_operation>(terrain, change));
}

void Properties::cancel_terrain_blend_preview()
{
    if (m_terrain_blend_edit_id == 0) {
        return;
    }
    const std::shared_ptr<Terrain> terrain = m_terrain_blend_target.lock();
    if (terrain) {
        queue_blend_restore(m_context, terrain);
    }
    m_terrain_blend_edit_id = 0;
    m_terrain_blend_target.reset();
}

void Properties::end_lost_terrain_blend_edit()
{
    if ((m_terrain_blend_edit_id != 0) && (m_terrain_blend_seen_frame != ImGui::GetFrameCount())) {
        cancel_terrain_blend_preview();
    }
}

void Properties::terrain_palette_rows(const std::shared_ptr<Terrain>& terrain)
{
    const Scene_root* const scene_root = dynamic_cast<const Scene_root*>(terrain->get_item_host());
    if (scene_root == nullptr) {
        return;
    }
    const std::shared_ptr<Content_library> library = scene_root->get_content_library();
    Item_reference_options options{};
    options.none_text = "(empty)";
    // Copied under the lock: the rows' widgets dispatch selection messages, which must not run with the library locked.
    m_terrain_palette_candidates.clear();
    if (library) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> library_lock{library->mutex};
        const std::vector<std::shared_ptr<erhe::Item_base>>& materials = library->get_all_of_kind(
            Content_library::get_kind_type_bit_of_type(erhe::primitive::Material::get_static_type())
        );
        m_terrain_palette_candidates.assign(materials.begin(), materials.end());
    }
    options.candidates = m_terrain_palette_candidates;
    const Terrain_palette& palette = terrain->get_palette();
    char label[32];
    for (std::size_t entry = 0; entry < palette.size(); ++entry) {
        const fmt::format_to_n_result<char*> end = fmt::format_to_n(label, sizeof(label) - 1, "palette {}", entry);
        *end.out = '\0';
        ImGui::Text("%zu", entry);
        ImGui::SameLine();
        std::shared_ptr<erhe::Item_base> value = palette[entry];
        if (!item_reference_imgui(m_context, label, value, erhe::primitive::Material::get_static_type(), options)) {
            continue;
        }
        // The change site: one operation per committed edit.
        const std::shared_ptr<erhe::primitive::Material> material = std::dynamic_pointer_cast<erhe::primitive::Material>(value);
        if (material == palette[entry]) {
            continue;
        }
        bool listed = false;
        if (material && library) {
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> library_lock{library->mutex};
            listed = library->has_item(*material);
        }
        if (material && !listed) {
            log_terrain->info("Palette entry {} refused: material '{}' is not in the scene's material library", entry, material->get_name());
            continue;
        }
        Terrain_palette_change change{};
        change.entries[entry] = material;
        m_context.operation_stack->queue(std::make_shared<Terrain_palette_operation>(terrain, change));
    }
    // The capacity stays; the references go, so a closed scene's materials are not held past the frame.
    m_terrain_palette_candidates.clear();
}

void Properties::terrain_surface_rule_rows(const std::shared_ptr<Terrain>& terrain)
{
    const Terrain_palette&             palette = terrain->get_palette();
    const erhe::terrain::Surface_rule& rule    = terrain->get_surface_rule();
    // Into a stack buffer: the combo labels are formatted every frame.
    char text[128];
    const auto entry_text = [&palette, &text](const std::optional<std::uint8_t> entry) -> const char* {
        if (!entry.has_value()) {
            return "(unset: entry 0)";
        }
        const std::shared_ptr<erhe::primitive::Material>& material = palette[entry.value()];
        const fmt::format_to_n_result<char*> end = fmt::format_to_n(
            text, sizeof(text) - 1, "{}: {}", entry.value(), material ? std::string_view{material->get_name()} : std::string_view{"(empty)"}
        );
        *end.out = '\0';
        return text;
    };
    const char* const names[] = {"Flat", "Steep", "Snow"};
    const std::optional<std::uint8_t> values[] = {rule.flat_entry, rule.steep_entry, rule.snow_entry};
    for (std::size_t field = 0; field < 3; ++field) {
        ImGui::PushID(static_cast<int>(field));
        ImGui::TextUnformatted(names[field]);
        ImGui::SameLine();
        std::optional<std::optional<std::uint8_t>> picked;
        if (ImGui::BeginCombo("##rule_entry", entry_text(values[field]))) {
            if (ImGui::Selectable(entry_text({}), !values[field].has_value())) {
                picked = std::optional<std::uint8_t>{};
            }
            for (std::uint8_t entry = 0; entry < erhe::terrain::surface_entry_count; ++entry) {
                if (ImGui::Selectable(entry_text(entry), values[field] == entry)) {
                    picked = std::optional<std::uint8_t>{entry};
                }
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
        if (!picked.has_value() || (picked.value() == values[field])) {
            continue;
        }
        erhe::terrain::Surface_rule after = rule;
        std::optional<std::uint8_t>* const targets[] = {&after.flat_entry, &after.steep_entry, &after.snow_entry};
        *targets[field] = picked.value();
        Terrain_palette_change change{};
        change.rule = after;
        m_context.operation_stack->queue(std::make_shared<Terrain_palette_operation>(terrain, change));
    }
}

void Properties::terrain_resample_buttons(const std::shared_ptr<Terrain>& terrain)
{
    const erhe::terrain::Terrain_data& data = terrain->get_data();
    // Into stack buffers: the labels and reasons are formatted every frame.
    char text[160];
    char reason[256];
    for (const erhe::terrain::Resample_direction direction : {erhe::terrain::Resample_direction::upsample, erhe::terrain::Resample_direction::downsample}) {
        const bool             upsample = (direction == erhe::terrain::Resample_direction::upsample);
        const std::string_view refusal  = write_terrain_resample_refusal(*terrain, direction, std::span<char>{reason, sizeof(reason) - 1});
        reason[refusal.size()] = '\0';
        ImGui::BeginDisabled(!refusal.empty());
        const bool clicked = ImGui::Button(upsample ? "Upsample" : "Downsample");
        ImGui::EndDisabled();
        // MCP addresses the buttons as "Resolution.upsample" and "Resolution.downsample".
        erhe::imgui::set_item_debug_role(erhe::terrain::c_str(direction));
        ImGui::SameLine();
        const fmt::format_to_n_result<char*> end = fmt::format_to_n(
            text, sizeof(text) - 1, "{:.3g} m, {} -> {:.3g} m, {} samples per region side",
            data.get_sample_spacing(), data.get_region_size(),
            erhe::terrain::get_resampled_sample_spacing(data.get_sample_spacing(), direction),
            erhe::terrain::get_resampled_region_size(data.get_region_size(), direction)
        );
        *end.out = '\0';
        ImGui::TextUnformatted(text);
        if (!refusal.empty()) {
            ImGui::TextWrapped("%s", reason);
        }
        if (clicked) {
            // The change site: one operation per click, run outside the ImGui iteration (the chunk build uploads buffers).
            m_context.operation_stack->queue(std::make_shared<Terrain_resample_operation>(terrain, direction));
        }
    }
}

namespace {

[[nodiscard]] auto get_texture_map_method_label(const erhe::terrain::Texture_map_method method) -> const char*
{
    return (method == erhe::terrain::Texture_map_method::isotropic) ? "Isotropic" : "Area Transport";
}

}

void Properties::terrain_texture_coordinate_buttons(const std::shared_ptr<Terrain>& terrain)
{
    const erhe::terrain::Terrain_data& data = terrain->get_data();
    const std::optional<erhe::terrain::Texture_map_record>& record = data.get_texture_map_record();
    // Into stack buffers: the state and the reasons are formatted every frame.
    char text[256];
    char reason[256];
    const auto show = [&text](const fmt::format_to_n_result<char*> end) {
        *end.out = '\0';
        ImGui::TextUnformatted(text);
    };
    if (!record.has_value()) {
        ImGui::TextUnformatted("none: the planar terrain UV");
    } else {
        const bool out_of_date = (record->freshness == erhe::terrain::Texture_map_freshness::out_of_date);
        show(fmt::format_to_n(
            text, sizeof(text) - 1, "{}, {}",
            out_of_date ? "out of date (the heights changed since)" : "current", get_texture_map_method_label(record->method)
        ));
        // The figures of measure_texture_map(): largest / rms of |log| area share and of log(s1 / s2).
        if (record->planar.has_value()) {
            show(fmt::format_to_n(
                text, sizeof(text) - 1, "area error {:.3f} / {:.3f} (planar {:.3f} / {:.3f})",
                record->max_abs_log, record->rms_log, record->planar->max_abs_log, record->planar->rms_log
            ));
        } else {
            show(fmt::format_to_n(text, sizeof(text) - 1, "area error {:.3f} / {:.3f}", record->max_abs_log, record->rms_log));
        }
        if (record->anisotropy.has_value() && record->planar.has_value()) {
            const erhe::terrain::Texture_map_anisotropy& map    = record->anisotropy.value();
            const erhe::terrain::Texture_map_anisotropy& planar = record->planar->anisotropy;
            show(fmt::format_to_n(
                text, sizeof(text) - 1, "anisotropy {:.3f} / {:.3f} (planar {:.3f} / {:.3f})",
                map.max_log, map.rms_log, planar.max_log, planar.rms_log
            ));
            show(fmt::format_to_n(
                text, sizeof(text) - 1, "flat anisotropy {:.3f} / {:.3f} (planar {:.3f} / {:.3f})",
                map.flat_max_log, map.flat_rms_log, planar.flat_max_log, planar.flat_rms_log
            ));
        } else {
            ImGui::TextUnformatted("anisotropy unknown (stored before the figures)");
        }
    }
    // The method and the weight are editor state for the next generate; the Generate click is their change site.
    if (ImGui::BeginCombo("##method", get_texture_map_method_label(m_terrain_texture_method))) {
        for (const erhe::terrain::Texture_map_method method : {erhe::terrain::Texture_map_method::isotropic, erhe::terrain::Texture_map_method::area_transport}) {
            const bool selected = (method == m_terrain_texture_method);
            if (ImGui::Selectable(get_texture_map_method_label(method), selected)) {
                m_terrain_texture_method = method;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    // MCP addresses the combo as "Texture Coordinates.method" and the slider as "Texture Coordinates.isotropy".
    erhe::imgui::set_item_debug_role("method");
    ImGui::SetItemTooltip("The method of the next Generate");
    const bool isotropic = (m_terrain_texture_method == erhe::terrain::Texture_map_method::isotropic);
    if (isotropic) {
        ImGui::SliderFloat("##isotropy", &m_terrain_isotropy_weight, 0.0f, static_cast<float>(max_isotropy_weight), "Isotropy %.2f", ImGuiSliderFlags_AlwaysClamp);
        erhe::imgui::set_item_debug_role("isotropy");
        ImGui::SetItemTooltip(
            "The balance of isotropy against area where the surface is flat.\n"
            "0: area preserving only, stretched like the planar map on slopes; 1: both weigh the same;\n"
            "2: texels square on flat ground and walls, their area off by more."
        );
    }
    const std::string_view refusal = write_terrain_texture_coordinates_generate_refusal(*terrain, m_terrain_texture_method, std::span<char>{reason, sizeof(reason) - 1});
    reason[refusal.size()] = '\0';
    ImGui::BeginDisabled(!refusal.empty());
    const bool generate = ImGui::Button("Generate");
    ImGui::EndDisabled();
    // MCP addresses the buttons as "Texture Coordinates.generate" and "Texture Coordinates.clear".
    erhe::imgui::set_item_debug_role("generate");
    ImGui::SameLine();
    const bool has_coordinates = data.has_texture_displacements();
    ImGui::BeginDisabled(!has_coordinates);
    const bool clear = ImGui::Button("Clear");
    ImGui::EndDisabled();
    erhe::imgui::set_item_debug_role("clear");
    if (!refusal.empty()) {
        ImGui::TextWrapped("Generate: %s", reason);
    }
    if (!has_coordinates) {
        ImGui::TextUnformatted("Clear: no generated texture coordinates");
    }
    // The change sites: a click starts one job, or queues one clear (the chunk build uploads buffers).
    if (generate) {
        Texture_map_job_parameters parameters{};
        parameters.method                    = m_terrain_texture_method;
        parameters.isotropic.isotropy_weight = static_cast<double>(m_terrain_isotropy_weight);
        const std::optional<std::string> start_refusal = m_context.terrain_texture_map_jobs->start(terrain, parameters, Texture_map_job_hold::none);
        if (start_refusal.has_value()) {
            log_terrain->info("Generate texture coordinates refused: {}", start_refusal.value());
        }
    }
    if (clear) {
        m_context.operation_stack->queue(std::make_shared<Terrain_texture_coordinates_operation>(terrain, erhe::terrain::Texture_displacements{}));
    }
}

void Properties::terrain_texture_job_row(const std::shared_ptr<Terrain>& terrain)
{
    const std::shared_ptr<Texture_map_job>& job = terrain->get_texture_map_job();
    if (!job) {
        return;
    }
    char text[320];
    const auto show = [&text](const fmt::format_to_n_result<char*> end) {
        *end.out = '\0';
        ImGui::TextWrapped("%s", text);
    };
    switch (job->get_state()) {
        case Texture_map_job_state::solving: {
            // Display only: the worker holds the job's lock for a progress write, never across a solve step.
            const Texture_map_job_progress progress = job->get_progress();
            const bool cancelling = job->is_cancel_requested();
            const fmt::format_to_n_result<char*> end = cancelling
                ? fmt::format_to_n(text, sizeof(text) - 1, "cancelling")
                : !progress.started
                    ? fmt::format_to_n(text, sizeof(text) - 1, "queued")
                    : progress.held
                        ? fmt::format_to_n(text, sizeof(text) - 1, "held at the first iteration")
                        : fmt::format_to_n(text, sizeof(text) - 1, "level {} of {}, iteration {}", progress.level_index + 1, progress.level_count, progress.iteration);
            *end.out = '\0';
            ImGui::ProgressBar(progress.fraction, ImVec2{ImGui::GetContentRegionAvail().x * 0.6f, 0.0f}, text);
            ImGui::SameLine();
            ImGui::BeginDisabled(cancelling);
            const bool cancel = ImGui::Button("Cancel");
            ImGui::EndDisabled();
            // MCP addresses the button as "Texture Job.cancel".
            erhe::imgui::set_item_debug_role("cancel");
            if (cancel) {
                job->request_cancel("cancelled by the user");
            }
            break;
        }
        case Texture_map_job_state::applying: {
            ImGui::TextUnformatted("solved; applying as one undo entry");
            break;
        }
        case Texture_map_job_state::finished:
        default: {
            if (job->get_outcome() == Texture_map_job_outcome::applied) {
                show(fmt::format_to_n(text, sizeof(text) - 1, "last generate applied: {} chunks rebuilt", job->get_rebuilt_chunks()));
            } else {
                show(fmt::format_to_n(text, sizeof(text) - 1, "last generate {}: {}", c_str(job->get_outcome()), job->get_reason()));
            }
            break;
        }
    }
}

void Properties::reset_terrain_grid_state()
{
    cancel_terrain_blend_preview();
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
