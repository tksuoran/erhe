#pragma once

#include "tools/tool.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_stroke.hpp"
#include "app_message.hpp"
#include "config/generated/terrain_brush_operation.hpp"
#include "config/generated/terrain_brush_shape.hpp"
#include "config/generated/terrain_smudge_patch_anchor.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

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

// The saved operation of Terrain_tool_config and the stroke's operation.
[[nodiscard]] auto to_terrain_operation(Terrain_brush_operation operation) -> Terrain_operation;
// A Terrain tool operation: the walkability operations are not (doc/editor/terrain.md "Terrain tool"); to_config_operation() needs one.
[[nodiscard]] auto is_terrain_tool_operation(Terrain_operation operation) -> bool;
[[nodiscard]] auto to_config_operation (Terrain_operation operation) -> Terrain_brush_operation;
[[nodiscard]] auto to_brush_shape      (Terrain_brush_shape shape) -> erhe::terrain::Brush_shape;
[[nodiscard]] auto to_config_shape     (erhe::terrain::Brush_shape shape) -> Terrain_brush_shape;
[[nodiscard]] auto c_str               (erhe::terrain::Brush_shape shape) -> const char*;
[[nodiscard]] auto find_brush_shape    (std::string_view name) -> std::optional<erhe::terrain::Brush_shape>;
[[nodiscard]] auto to_patch_anchor     (Terrain_smudge_patch_anchor anchor) -> erhe::terrain::Smudge_patch_anchor;
[[nodiscard]] auto to_config_anchor    (erhe::terrain::Smudge_patch_anchor anchor) -> Terrain_smudge_patch_anchor;
[[nodiscard]] auto c_str               (erhe::terrain::Smudge_patch_anchor anchor) -> const char*;
[[nodiscard]] auto find_patch_anchor   (std::string_view name) -> std::optional<erhe::terrain::Smudge_patch_anchor>;

// The button of a stroke: each button has its own operation.
enum class Terrain_stroke_button : unsigned int
{
    left,
    right
};

[[nodiscard]] auto c_str(Terrain_stroke_button button) -> const char*;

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

// One outline of the brush drawing, laid on the terrain; a point without a quad under it is left out.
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
    Terrain_operation operation      {Terrain_operation::raise}; // the left button's
    Terrain_operation right_operation{Terrain_operation::lower};
    float             radius        {20.0f};
    float             strength      {5.0f};
    float             falloff       {0.5f};
    std::uint8_t      entry         {0}; // the left button's
    std::uint8_t      right_entry   {1};
    float             spray_strength{default_spray_strength};
    erhe::terrain::Brush_shape shape{erhe::terrain::Brush_shape::sphere};
    erhe::terrain::Smudge_patch_anchor patch_anchor{erhe::terrain::Smudge_patch_anchor::sample_grid};
    Terrain_content_follow content_follow{Terrain_content_follow::move};
    glm::vec3         tint_color    {1.0f, 1.0f, 1.0f}; // linear, 0 .. 1 per channel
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
    // The terrain whose palette Tool Properties lists (the one the brush was last on); null when none.
    [[nodiscard]] auto get_palette_terrain() const -> std::shared_ptr<Terrain>;
    [[nodiscard]] auto is_stroke_open() const -> bool;
    // The open stroke's button and operation; none without a stroke.
    [[nodiscard]] auto get_stroke_button   () const -> std::optional<Terrain_stroke_button>;
    [[nodiscard]] auto get_stroke_operation() const -> std::optional<Terrain_operation>;
    [[nodiscard]] auto get_config    () const -> const Terrain_tool_config&;
    // The distance of the brush outline's first point from the brush centre, in the horizontal plane.
    [[nodiscard]] auto get_circle_radius() const -> float;

    // The tool's values, as its Tool Properties widgets set them; each finite, clamped to its limits.
    void set_operation     (Terrain_stroke_button button, Terrain_operation operation);
    void set_radius        (float radius);
    void set_strength      (float strength);
    void set_falloff       (float falloff);
    void set_entry         (Terrain_stroke_button button, std::uint8_t entry);
    void set_spray_strength(float spray_strength);
    void set_shape         (erhe::terrain::Brush_shape shape);
    void set_patch_anchor  (erhe::terrain::Smudge_patch_anchor anchor);
    void set_content_follow(Terrain_content_follow content_follow);
    [[nodiscard]] auto get_content_follow() const -> Terrain_content_follow;
    void set_tint_color    (glm::vec3 tint_color);
    // All at once, one change notification (MCP terrain_set_tool_settings).
    void set_values        (const Terrain_tool_values& values);

private:
    void on_hover_scene_view(Hover_scene_view_message& message);
    void on_close_scene     (const erhe::Item_host* closing_host);
    void on_items_removed   (const Removed_items& removed);
    void on_stroke_abandoned();
    void update_brush       ();
    void update_brush_circles();
    void on_settings_changed();
    void finish_stroke      ();
    [[nodiscard]] auto is_pointer_in_view(const Scene_view& scene_view) const -> bool;
    [[nodiscard]] auto get_operation     (Terrain_stroke_button button) const -> Terrain_operation;
    [[nodiscard]] auto get_entry         (Terrain_stroke_button button) const -> int;
    [[nodiscard]] auto get_brush_settings(const Terrain& terrain, Terrain_stroke_button button) const -> Terrain_brush_settings;
    void wetness_problem_imgui();
    void palette_entry_imgui();

    Terrain_tool_config&                                      m_config;
    erhe::message_bus::Subscription<Hover_scene_view_message> m_hover_scene_view_subscription;
    erhe::message_bus::Subscription<Hover_mesh_message>       m_hover_mesh_subscription;
    erhe::message_bus::Subscription<Close_scene_message>      m_close_scene_subscription;
    erhe::message_bus::Subscription<Items_removed_message>    m_items_removed_subscription;
    Terrain_tool_stroke_command                               m_stroke_command;
    Terrain_tool_stroke_command                               m_right_stroke_command;
    Terrain_tool_radius_command                               m_radius_command;
    Terrain_tool_cancel_command                               m_cancel_command;
    Terrain_tool_dab_command                                  m_dab_command;
    Terrain_stroke                                            m_stroke;
    Terrain_stroke_button                                     m_stroke_button{Terrain_stroke_button::left}; // of the open stroke
    std::optional<Terrain_brush>                              m_brush;
    std::weak_ptr<Terrain>                                    m_last_terrain; // of the last brush: Tool Properties lists its palette
    Terrain_brush_circle                                      m_outer_circle;
    Terrain_brush_circle                                      m_falloff_circle;
    std::string                                               m_last_stroke; // what the last stroke did, for Tool Properties
};

} // namespace editor
