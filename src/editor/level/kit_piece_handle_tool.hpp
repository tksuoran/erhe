#pragma once

#include "level/kit_handle_drag_input.hpp"
#include "level/kit_handle_view.hpp"
#include "level/kit_parameter_handle.hpp"
#include "level/kit_shape.hpp"
#include "scene/analytic_hover_provider.hpp"
#include "tools/tool.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::commands { class Commands; }
namespace erhe::scene    { class Mesh; }

namespace editor {

class App_message_bus;
struct Close_scene_message;
class Headset_view;
struct Hover_scene_view_message;
struct Items_removed_message;
class Kit_layout_changed_message;
class Kit_shape_changed_message;
struct Mesh_component_mode_changed_message;
struct Mesh_geometry_changed_message;
struct Selection_message;
struct Tool_select_message;

// Shows, picks and drags the parameter handles of the selected kit piece (doc/editor/level_tools.md "Parameter handles").
class Kit_piece_handle_tool
    : public Tool
    , public Analytic_hover_provider
    , private IKit_handle_drag
{
public:
    static constexpr int c_priority{4};

    Kit_piece_handle_tool(
        erhe::commands::Commands& commands,
        App_context&              context,
        App_message_bus&          app_message_bus,
        Headset_view&             headset_view,
        Tools&                    tools
    );

    // Implements Tool
    void tool_render(const Render_context& context) override;

    // Implements Analytic_hover_provider
    [[nodiscard]] auto get_analytic_hover_name () const -> const std::string& override;
    [[nodiscard]] auto get_analytic_hover_merge() const -> Analytic_hover_merge override;
    [[nodiscard]] auto pick_analytic_hover(
        Scene_view& scene_view,
        glm::vec3   ray_origin,
        glm::vec3   ray_direction
    ) -> std::optional<Hover_entry> override;
    [[nodiscard]] auto is_analytic_drag_held(const Scene_view& scene_view) const -> bool override;
    void clear_analytic_hover(Scene_view& scene_view) override;

    [[nodiscard]] auto get_target        () const -> std::shared_ptr<erhe::scene::Mesh>; // null when no handles are shown
    [[nodiscard]] auto get_hovered_handle() const -> std::optional<std::size_t>;         // index into Kit_shape_definition::handles
    [[nodiscard]] auto get_dragged_handle() const -> std::optional<std::size_t>;
    // The handles the view draws and picks (cleared, then filled).
    void get_shown_handles(Scene_view& scene_view, std::vector<std::size_t>& out_handles) const;
    // The readout's texts (cleared, then filled) and its handle, the dragged one, else the hovered one; the change only during a drag.
    [[nodiscard]] auto get_readout(std::string& out_value, std::string& out_change) const -> std::optional<std::size_t>;

    [[nodiscard]] auto is_hovering(const Scene_view& scene_view) const -> bool; // the pointer in the view is on a handle
    // A view's Parameter Handles switch changed: a pointer drag whose view shows the handles no more is cancelled.
    void               on_handles_hidden  ();

private:
    // Implements IKit_handle_drag, through the handle drag of Level_kits
    [[nodiscard]] auto on_drag_ready      () -> bool override;
    [[nodiscard]] auto on_drag            (Kit_pointer_motion motion) -> bool override;
    void               on_drag_released   () override;
    auto               cancel_pointer_drag() -> bool override;

    void update_target     ();
    void on_items_removed  (const Items_removed_message& message);
    void on_close_scene    (const Close_scene_message& message);
    void set_target        (const std::shared_ptr<erhe::scene::Mesh>& target);
    [[nodiscard]] auto find_handle_shape(std::size_t handle_index) const -> const Kit_handle_shape*; // null when it does not apply at the values
    // The target when the view shows its handles, else null.
    [[nodiscard]] auto get_target_in_view(Scene_view& scene_view) const -> std::shared_ptr<erhe::scene::Mesh>;
    // None for a handle that has no size in the view, and for that of a driven parameter.
    [[nodiscard]] auto make_view_handle(
        const Scene_view&          scene_view,
        const Kit_handle_eye&      eye,
        const glm::mat4&           world_from_node,
        const Kit_handle_shape&    handle_shape
    ) const -> std::optional<Kit_view_handle>;

    [[nodiscard]] auto is_pointer_drag_live() const -> bool;
    void on_hover_scene_view(Hover_scene_view_message& message);
    void render_readout     (const Render_context& context, const Kit_view_handle& handle, std::size_t handle_index);

    std::weak_ptr<erhe::scene::Mesh> m_target;
    Kit_parameter_values             m_values;        // what the target shows
    std::vector<Kit_handle_shape>    m_handle_shapes; // at m_values, in the target's frame

    class Hovered
    {
    public:
        const Scene_view* scene_view{nullptr}; // compared only, never dereferenced
        std::size_t       index     {0};
        glm::vec3         position  {0.0f}; // on the control ray
    };
    std::optional<Hovered>            m_hovered;
    std::optional<Kit_handle_pointer> m_pointer_drag; // from the press to the release; is_pointer_drag_live() says whether it still drags

    std::string m_readout_value; // scratch of render_readout()
    std::string m_readout_change;

    Kit_handle_drag_commands m_drag_commands;

    erhe::message_bus::Subscription<Selection_message>             m_selection_subscription;
    erhe::message_bus::Subscription<Mesh_geometry_changed_message> m_mesh_geometry_changed_subscription;
    erhe::message_bus::Subscription<Kit_shape_changed_message>     m_kit_shape_changed_subscription;
    erhe::message_bus::Subscription<Kit_layout_changed_message>    m_kit_layout_changed_subscription;
    erhe::message_bus::Subscription<Items_removed_message>         m_items_removed_subscription;
    erhe::message_bus::Subscription<Close_scene_message>           m_close_scene_subscription;
    erhe::message_bus::Subscription<Hover_scene_view_message>      m_hover_scene_view_subscription;
    erhe::message_bus::Subscription<Tool_select_message>           m_tool_select_subscription;
    erhe::message_bus::Subscription<Mesh_component_mode_changed_message> m_mesh_component_mode_changed_subscription;
};

} // namespace editor
