#pragma once

#include <optional>

namespace erhe::imgui { class Imgui_renderer; }

namespace editor {

class Animation_window;
class Scene_animation;
enum class Playback_loop : unsigned int;

// The controls that the toolbars of the Animation window and the Timeline window share.

// Material Design Icons. IconsMaterialDesignIcons.h also defines arrays, so one translation unit (icon_browser.cpp) includes it.
inline constexpr const char* c_icon_magnet        = "\xf3\xb0\x8d\x87"; // U+F0347
inline constexpr const char* c_icon_pause         = "\xf3\xb0\x8f\xa4"; // U+F03E4
inline constexpr const char* c_icon_play          = "\xf3\xb0\x90\x8a"; // U+F040A
inline constexpr const char* c_icon_repeat        = "\xf3\xb0\x91\x96"; // U+F0456
inline constexpr const char* c_icon_repeat_off    = "\xf3\xb0\x91\x97"; // U+F0457
inline constexpr const char* c_icon_skip_next     = "\xf3\xb0\x92\xad"; // U+F04AD
inline constexpr const char* c_icon_skip_previous = "\xf3\xb0\x92\xae"; // U+F04AE
inline constexpr const char* c_icon_stop          = "\xf3\xb0\x93\x9b"; // U+F04DB
inline constexpr const char* c_icon_chevron_left  = "\xf3\xb0\x85\x81"; // U+F0141
inline constexpr const char* c_icon_chevron_right = "\xf3\xb0\x85\x82"; // U+F0142
inline constexpr const char* c_icon_fit_to_page   = "\xf3\xb0\xbb\xb6"; // U+F0EF6

// True when pressed. Without an icon font the button shows the tooltip.
[[nodiscard]] auto transport_button(const erhe::imgui::Imgui_renderer& imgui_renderer, const char* icon, const char* tooltip) -> bool;

// The loop the press asks for.
[[nodiscard]] auto loop_button(const erhe::imgui::Imgui_renderer& imgui_renderer, Playback_loop loop) -> std::optional<Playback_loop>;

// The time an edit asks for.
[[nodiscard]] auto time_field(float time, float start_time, float end_time) -> std::optional<float>;

void speed_field  (Scene_animation& playback);
void autokey_combo(Animation_window& animation_window);

inline constexpr float c_time_field_width   {130.0f};
inline constexpr float c_speed_field_width  {110.0f};
inline constexpr float c_autokey_combo_width{100.0f};

} // namespace editor
