#include "terrain/terrain_ui.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <cstdint>

namespace editor {

void terrain_fill_imgui(erhe::terrain::Region_fill& fill)
{
    static constexpr const char* c_fill_kind_strings[] = { "Flat", "Noise" };
    int kind = static_cast<int>(fill.kind);
    if (ImGui::Combo("Fill", &kind, c_fill_kind_strings, IM_ARRAYSIZE(c_fill_kind_strings))) {
        fill.kind = static_cast<erhe::terrain::Fill_kind>(kind);
    }
    ImGui::DragFloat("Height", &fill.height, 0.1f, -max_terrain_height, max_terrain_height, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
    if (fill.kind != erhe::terrain::Fill_kind::noise) {
        return;
    }
    erhe::terrain::Noise_parameters& noise = fill.noise;
    ImGui::DragFloat("Amplitude", &noise.amplitude, 0.1f, -erhe::terrain::max_noise_amplitude, erhe::terrain::max_noise_amplitude, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat(
        "Feature Size", &noise.feature_size, 1.0f, erhe::terrain::min_noise_feature_size, erhe::terrain::max_noise_feature_size, "%.2f m",
        ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic
    );
    ImGui::SliderInt("Octaves", &noise.octave_count, erhe::terrain::min_noise_octave_count, erhe::terrain::max_noise_octave_count, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::InputScalar("Seed", ImGuiDataType_U32, &noise.seed);
}

void terrain_create_settings_imgui(Terrain_create_settings& settings)
{
    ImGui::InputText("Name", &settings.name);
    ImGui::DragFloat(
        "Sample Spacing", &settings.sample_spacing, 0.05f, erhe::terrain::min_sample_spacing, erhe::terrain::max_sample_spacing, "%.2f m",
        ImGuiSliderFlags_AlwaysClamp
    );
    static constexpr const char* c_region_size_strings[] = { "64", "128", "256", "512", "1024" };
    int size_index = 0;
    for (int i = 0; i < IM_ARRAYSIZE(c_region_size_strings); ++i) {
        if ((64 << i) == settings.region_size) {
            size_index = i;
        }
    }
    if (ImGui::Combo("Region Size", &size_index, c_region_size_strings, IM_ARRAYSIZE(c_region_size_strings))) {
        settings.region_size = 64 << size_index;
    }
    ImGui::SliderInt2("Region Count", &settings.region_count.x, 1, max_create_region_count, "%d", ImGuiSliderFlags_AlwaysClamp);
    terrain_fill_imgui(settings.fill);
}

} // namespace editor
