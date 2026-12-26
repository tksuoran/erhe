#pragma once

#include "erhe_imgui/imgui_window.hpp"
#include "app_message.hpp"
#include "erhe_message_bus/message_bus.hpp"
#include "windows/property_editor.hpp"

#include <memory>
#include <string>
#include <vector>

namespace erhe::imgui { class Imgui_windows; }

struct Graphics_preset_entry;

namespace erhe::window { class Context_window; }

enum class Mouse_wheel_direction_setting : unsigned int;

namespace editor {

// Gives the window the direction the setting names: platform_default is inverted on macOS and normal elsewhere.
void apply_mouse_wheel_direction(erhe::window::Context_window& window, Mouse_wheel_direction_setting setting);

class App_context;
class App_message_bus;

class Settings_window : public erhe::imgui::Imgui_window, public Property_editor
{
public:
    Settings_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 app_context,
        App_message_bus&             app_message_bus
    );

    // Implements Imgui_window
    void imgui() override;

private:
    class Font_sizes
    {
    public:
        float ui             {0.0f};
        float material_design{0.0f};
        float icon           {0.0f};
    };

    [[nodiscard]] auto get_graphics_preset() -> Graphics_preset_entry&;

    // Change-site handlers for the graphics preset section (replace the former
    // per-frame auto-apply): a field edit of the active preset applies it +
    // schedules the preset file save; a selection change (Edit combo, Add /
    // Remove) also adopts the selected preset as the active one.
    void on_graphics_preset_edited  ();
    void on_graphics_preset_selected();

    erhe::message_bus::Subscription<Graphics_settings_message> m_graphics_settings_subscription;
    App_context&             m_context;
    int                      m_msaa_sample_count_entry_index{0};
    std::vector<const char*> m_graphics_preset_names;
    int                      m_graphics_preset_index{0};
    int                      m_shadow_resolution_index{0};
    int                      m_shadow_depth_bits_index{0};
    Font_sizes               m_font_sizes_at_edit_start; // the icon fonts follow UI Font Size
    std::string              m_present_calibration_feedback; // set by the re-measure button only
};

}
