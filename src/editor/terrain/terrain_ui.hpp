#pragma once

namespace erhe::terrain { class Region_fill; }

namespace editor {

class Terrain_create_settings;

// ImGui widgets of the terrain inputs, bounded by the limits of terrain/terrain_settings.hpp; main thread, ImGui time.
void terrain_fill_imgui           (erhe::terrain::Region_fill& fill);
void terrain_create_settings_imgui(Terrain_create_settings& settings);

} // namespace editor
