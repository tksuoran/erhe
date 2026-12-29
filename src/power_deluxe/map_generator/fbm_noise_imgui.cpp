#include "map_generator/fbm_noise.hpp"

#include <imgui/imgui.h>

namespace power_deluxe {

void Fbm_noise::imgui()
{
    ImGui::DragInt   ("Octaves",    &m_octaves,     0.1f,     1,         9);
    ImGui::DragFloat ("Frequency",  &m_frequency,   0.1f,     0.001f,   10.0f);
    ImGui::DragFloat ("Lacunarity", &m_lacunarity,  0.1f,     0.001f,   10.0f);
    ImGui::DragFloat ("Gain",       &m_gain,        0.1f,     0.001f,    1.0f);
    ImGui::DragFloat2("Location",   &m_location[0], 0.1f, -1000.0f,   1000.0f);
}

} // namespace power_deluxe
