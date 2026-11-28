#pragma once

#include "tools/tool.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_stroke.hpp"
#include "app_message.hpp"
#include "config/generated/terrain_brush_operation.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

struct Terrain_tool_config;

namespace erhe { class Item_host; }

// The Terrain tool (doc/editor/terrain.md "Terrain tool").
namespace editor {

class App_context;
class App_message_bus;
class Icon_set;
class Scene_root;
class Scene_view;
class Terrain;
class Terrain_tool;
class Tools;

inline constexpr std::size_t terrain_brush_segment_count = 64;

// The saved operation of Terrain_tool_config and the library's operation.
[[nodiscard]] auto to_brush_operation (Terrain_brush_operation operation) -> erhe::terrain::Brush_operation;
[[nodiscard]] auto to_config_operation(erhe::terrain::Brush_operation operation) -> Terrain_brush_operation;

// The button of a stroke: left applies the selected operation, right the opposite of raise or lower.
enum class Terrain_stroke_button : unsigned int
{
    left,
    right
};

[[nodiscard]] auto c_str(Terrain_stroke_button button) -> const char*;

// The opposite of raise or lower; smooth and flatten have none.
[[nodiscard]] auto get_inverted_operation(erhe::terrain::Brush_operation operation) -> std::optional<erhe::terrain::Brush_operation>;

// A drag of one button: the press begins a stroke, the release of that button ends it.
class Terrain_tool_stroke_command : public erhe::commands::Command
{
public:
    Terrain_tool_stroke_command(erhe::commands::Commands& commands, const char* name, Terrain_tool& tool, Terrain_stroke_button button);
    void try_ready          () override;
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;
    void on_inactive        () override;

private:
    Terrain_tool&         m_tool;
    Terrain_stroke_button m_button;
};

// Shift + wheel: the brush radius.
class Terrain_tool_radius_command : public erhe::commands::Command
{
public:
    Terrain_tool_radius_command(erhe::commands::Commands& commands, Terrain_tool& tool);
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    Terrain_tool& m_tool;
};

// Escape: cancels the open stroke.
class Terrain_tool_cancel_command : public erhe::commands::Command
{
public:
    Terrain_tool_cancel_command(erhe::commands::Commands& commands, Terrain_tool& tool);
    auto try_call() -> bool override;

private:
    Terrain_tool& m_tool;
};

// Each update (an update binding): one dab of the open stroke.
class Terrain_tool_dab_command : public erhe::commands::Command
{
public:
    Terrain_tool_dab_command(erhe::commands::Commands& commands, Terrain_tool& tool);
    auto try_call() -> bool override;

private:
    Terrain_tool& m_tool;
};

// The terrain point under the pointer: the hover hit's (x, z) at the terrain's own height.
class Terrain_brush
{
public:
    std::weak_ptr<Scene_root> scene_root;
    std::weak_ptr<Terrain>    terrain;
    glm::vec3                 center{0.0f};
    float                     radius{1.0f}; // the configured radius within the terrain's limit
};

// One circle of the brush drawing, laid on the terrain; a point without a quad under it is left out.
class Terrain_brush_circle
{
public:
    std::array<glm::vec3, terrain_brush_segment_count>    points{};
    std::array<std::uint8_t, terrain_brush_segment_count> on_terrain{};
};

// The tool's values, written together by MCP terrain_set_tool_settings.
class Terrain_tool_values
{
public:
    erhe::terrain::Brush_operation operation{erhe::terrain::Brush_operation::raise};
    float                          radius   {20.0f};
    float                          strength {5.0f};
    float                          falloff  {0.5f};
};

class Terrain_tool : public Tool
{
public:
    static constexpr int c_priority{4};

    Terrain_tool(
        Terrain_tool_config&      config,
        erhe::commands::Commands& commands,
        App_context&              context,
        App_message_bus&          app_message_bus,
        Icon_set&                 icon_set,
        Tools&                    tools
    );
    ~Terrain_tool() noexcept override;
    Terrain_tool(const Terrain_tool&) = delete;
    auto operator=(const Terrain_tool&) -> Terrain_tool& = delete;

    // Implements Tool
    void tool_render           (const Render_context& context)           override;
    void tool_properties       (erhe::imgui::Imgui_window& imgui_window) override;
    void handle_priority_update(int old_priority, int new_priority)      override;

    // Commands
    [[nodiscard]] auto is_stroke_ready(Terrain_stroke_button button) const -> bool;
    void               begin_stroke   (Terrain_stroke_button button);
    void               end_stroke     (Terrain_stroke_button button);
    [[nodiscard]] auto cancel_stroke  () -> bool;
    [[nodiscard]] auto adjust_radius  (float wheel_steps) -> bool;
    void               apply_dab      ();

    [[nodiscard]] auto get_brush     () const -> const std::optional<Terrain_brush>&;
    [[nodiscard]] auto is_stroke_open() const -> bool;
    // The open stroke's button and operation; none without a stroke.
    [[nodiscard]] auto get_stroke_button   () const -> std::optional<Terrain_stroke_button>;
    [[nodiscard]] auto get_stroke_operation() const -> std::optional<erhe::terrain::Brush_operation>;
    [[nodiscard]] auto get_config    () const -> const Terrain_tool_config&;
    // The distance of the brush circle's first point from the brush centre, in the horizontal plane.
    [[nodiscard]] auto get_circle_radius() const -> float;

    // The tool's values, as its Tool Properties widgets set them; each finite, clamped to its limits.
    void set_operation(erhe::terrain::Brush_operation operation);
    void set_radius   (float radius);
    void set_strength (float strength);
    void set_falloff  (float falloff);
    // All four at once, one change notification (MCP terrain_set_tool_settings).
    void set_values   (const Terrain_tool_values& values);

private:
    void on_hover_scene_view(Hover_scene_view_message& message);
    void on_close_scene     (const erhe::Item_host* closing_host);
    void on_stroke_abandoned();
    void update_brush       ();
    void update_brush_circles();
    void on_settings_changed();
    void finish_stroke      ();
    [[nodiscard]] auto is_pointer_in_view(const Scene_view& scene_view) const -> bool;
    [[nodiscard]] auto get_brush_settings(const Terrain& terrain) const -> Terrain_brush_settings;

    Terrain_tool_config&                                      m_config;
    erhe::message_bus::Subscription<Hover_scene_view_message> m_hover_scene_view_subscription;
    erhe::message_bus::Subscription<Hover_mesh_message>       m_hover_mesh_subscription;
    erhe::message_bus::Subscription<Close_scene_message>      m_close_scene_subscription;
    Terrain_tool_stroke_command                               m_stroke_command;
    Terrain_tool_stroke_command                               m_inverted_stroke_command;
    Terrain_tool_radius_command                               m_radius_command;
    Terrain_tool_cancel_command                               m_cancel_command;
    Terrain_tool_dab_command                                  m_dab_command;
    Terrain_stroke                                            m_stroke;
    Terrain_stroke_button                                     m_stroke_button{Terrain_stroke_button::left}; // of the open stroke
    std::optional<Terrain_brush>                              m_brush;
    Terrain_brush_circle                                      m_outer_circle;
    Terrain_brush_circle                                      m_falloff_circle;
    std::string                                               m_last_stroke; // what the last stroke did, for Tool Properties
};

} // namespace editor
