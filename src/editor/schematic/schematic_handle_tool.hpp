#pragma once

#include "level/kit_handle_drag_input.hpp"
#include "level/kit_handle_view.hpp"
#include "level/kit_piece_handle_drag.hpp"
#include "scene/analytic_hover_provider.hpp"
#include "schematic/schematic_handle.hpp"
#include "tools/tool.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::commands { class Commands; }

namespace editor {

class App_message_bus;
class Headset_view;
struct Hover_scene_view_message;
struct Mesh_component_mode_changed_message;
class Schematic_handle_node;
struct Tool_select_message;

// Shows, picks and drags the handles of the handle nodes of a scene's schematic in its views (doc/editor/schematic_view.md
// "Handle nodes"). A handle is placed where it is drawn and picked: nothing is kept of it between frames.
class Schematic_handle_tool
    : public Tool
    , public Analytic_hover_provider
    , private IKit_handle_drag
{
public:
    static constexpr int c_priority{4};

    Schematic_handle_tool(
        erhe::commands::Commands& commands,
        App_context&              context,
        App_message_bus&          app_message_bus,
        Headset_view&             headset_view,
        Tools&                    tools
    );

    // Implements Tool
    void tool_render(const Render_context& context) override;

    // Implements Analytic_hover_provider; after Kit_piece_handle_tool, whose handles win
    [[nodiscard]] auto get_analytic_hover_name () const -> const std::string& override;
    [[nodiscard]] auto get_analytic_hover_merge() const -> Analytic_hover_merge override;
    [[nodiscard]] auto pick_analytic_hover(
        Scene_view& scene_view,
        glm::vec3   ray_origin,
        glm::vec3   ray_direction
    ) -> std::optional<Hover_entry> override;
    [[nodiscard]] auto is_analytic_drag_held(const Scene_view& scene_view) const -> bool override;
    void clear_analytic_hover(Scene_view& scene_view) override;

    // The drag of a handle, pointer or scripted: a parameter gesture on its node. Each returns the refusal, empty for none.
    [[nodiscard]] auto begin_drag(const std::shared_ptr<Schematic_handle_node>& node, Kit_handle_drag_source source, int part = c_kit_handle_whole) -> std::string;
    // motion: the whole of it since the begin, from where the handle was then.
    void step_drag   (const Schematic_handle_motion& motion, const Schematic_drag_snap& snap);
    void release_drag(); // one undo entry
    void cancel_drag ();
    [[nodiscard]] auto get_drag_source() const -> std::optional<Kit_handle_drag_source>; // of the live drag
    [[nodiscard]] auto get_dragged    () const -> std::shared_ptr<Schematic_handle_node>;
    [[nodiscard]] auto get_hovered    () const -> std::shared_ptr<Schematic_handle_node>;
    // Why the handle takes no drag, empty when it does.
    [[nodiscard]] auto get_drag_refusal(const Schematic_handle_node& node) const -> std::string;
    // The handle as the view draws and picks it; nullopt when it does not.
    [[nodiscard]] auto get_view_handle(const Scene_view& scene_view, const Schematic_handle_node& node) const -> std::optional<Kit_view_handle>;
    [[nodiscard]] auto is_shown(const Scene_view& scene_view, const Schematic_handle_node& node) const -> bool;
    // The readout's texts of the dragged handle, else of the hovered one (cleared, then filled); the second is the change during
    // a drag, else why the handle takes none. False for no handle.
    [[nodiscard]] auto get_readout(std::string& out_value, std::string& out_change) const -> bool;
    // A view's Parameter Handles switch changed: a pointer drag whose view shows the handles no more is cancelled.
    void on_handles_hidden();

private:
    // Implements IKit_handle_drag
    [[nodiscard]] auto on_drag_ready      () -> bool override;
    [[nodiscard]] auto on_drag            (Kit_pointer_motion motion) -> bool override;
    void               on_drag_released   () override;
    auto               cancel_pointer_drag() -> bool override;

    void on_hover_scene_view(Hover_scene_view_message& message);
    [[nodiscard]] auto is_pointer_drag_live() const -> bool;
    [[nodiscard]] auto make_view_handle(const Scene_view& scene_view, const Kit_handle_eye& eye, const Schematic_handle_node& node) const -> std::optional<Kit_view_handle>;
    [[nodiscard]] auto make_constraint(const Scene_view& scene_view) const -> Kit_pointer_constraint; // of the drag that begins
    // Null when the view shows no handles.
    [[nodiscard]] auto get_handles_in_view(const Scene_view& scene_view) const -> const std::vector<std::shared_ptr<Schematic_handle_node>>*;

    class Hovered
    {
    public:
        const Scene_view*                    scene_view{nullptr}; // compared only, never dereferenced
        std::weak_ptr<Schematic_handle_node> node;
        glm::vec3                            position  {0.0f}; // on the control ray
        int                                  part      {c_kit_handle_whole};
    };
    std::optional<Hovered> m_hovered;

    // The gesture of the node says whether it is live: whatever ends a parameter preview ends it.
    class Drag
    {
    public:
        std::weak_ptr<Schematic_handle_node> node;
        Kit_handle_drag_source               source {Kit_handle_drag_source::pointer};
        Schematic_handle                     pressed; // the handle at the begin
        int                                  part   {c_kit_handle_whole};
    };
    std::optional<Drag>               m_drag;
    std::optional<Kit_handle_pointer> m_pointer; // from the press to the release

    std::string m_readout_value; // scratch of tool_render()
    std::string m_readout_change;

    Kit_handle_drag_commands m_drag_commands;

    erhe::message_bus::Subscription<Hover_scene_view_message>            m_hover_scene_view_subscription;
    erhe::message_bus::Subscription<Tool_select_message>                 m_tool_select_subscription;
    erhe::message_bus::Subscription<Mesh_component_mode_changed_message> m_mesh_component_mode_changed_subscription;
};

} // namespace editor
