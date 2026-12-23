#pragma once

#include "erhe_renderer/primitive_renderer.hpp"

#include <glm/glm.hpp>

#include <array>
#include <optional>
#include <string>

struct Debug_visualizations_style;

namespace erhe::renderer { class Text_renderer; }
namespace erhe::scene {
    class Camera;
    class Mesh;
}

// The view form, the pick tests and the drawing of viewport handles, whatever the handle sets (doc/editor/level_tools.md "Parameter handles").
namespace editor {

class Hover_entry;
class Render_context;
class Scene_view;

// The eye of a view; every ray of an orthographic one is parallel to back.
class Kit_handle_eye
{
public:
    explicit Kit_handle_eye(const erhe::scene::Camera& camera);

    [[nodiscard]] auto get_to_eye(const glm::vec3& from) const -> glm::vec3; // unit

    glm::vec3 position    {0.0f};
    glm::vec3 back        {0.0f}; // unit
    bool      orthographic{false};
};

enum class Kit_view_handle_kind : unsigned int {
    face = 0, // a rectangle on a side
    line,     // a segment with a bar at its end
    arc,      // an arc about a center, with a cross at its end
    point     // a mark that faces the eye, with an arm along each axis it moves on
};

// An arm of a point handle, a part of its own: a drag of it goes along it.
class Kit_handle_arm
{
public:
    glm::vec3 direction{0.0f}; // of any length; zero: the handle has no such arm
    glm::vec4 color    {1.0f};
};

inline constexpr int c_kit_handle_whole{-1}; // the part of a handle that is no arm

// A handle in world space, before it is sized for a view.
class Kit_world_handle
{
public:
    Kit_view_handle_kind kind             {Kit_view_handle_kind::face};
    glm::vec3       grip             {0.0f};
    glm::vec3       direction        {0.0f}; // of any length above zero, as the two axes across it
    glm::vec3       axis_u           {0.0f};
    glm::vec3       axis_v           {0.0f};
    glm::vec3       start            {0.0f}; // line: its other end
    glm::vec3       side_center      {0.0f}; // face: the center of the whole side the grip is on
    glm::vec2       side_half_extents{0.0f}; // face: the side's halves, in lengths of axis_u and axis_v
    glm::vec3       center           {0.0f}; // arc: whose direction is its axis, and whose axes go from the center to 0 and 90 degrees
    float           angle            {0.0f}; // arc: radians to the grip
    std::array<Kit_handle_arm, 3> arms;      // point
    glm::vec2       grip_on_side     {0.0f}; // face: the grip from the side's center, in the same lengths
};

enum class Kit_handle_drag_state : unsigned int {
    idle = 0,
    dragged // shown along the line of sight too
};

// A handle in world space, sized for one view; drawing and pick share it.
class Kit_view_handle
{
public:
    Kit_view_handle_kind kind           {Kit_view_handle_kind::face};
    glm::vec3       grip           {0.0f};
    glm::vec3       direction      {0.0f}; // unit
    glm::vec3       start          {0.0f}; // line
    glm::vec3       side_u         {0.0f}; // unit: a face rectangle's sides, a line bar's direction
    glm::vec3       side_v         {0.0f}; // face, an arc cross
    glm::vec3       center         {0.0f}; // arc
    glm::vec3       arc_u          {0.0f}; // arc: from the center to 0 and 90 degrees
    glm::vec3       arc_v          {0.0f};
    float           angle          {0.0f}; // arc: radians
    glm::vec3       face           {0.0f}; // face: the center of the whole side
    glm::vec3       face_u         {0.0f}; // and its halves
    glm::vec3       face_v         {0.0f};
    std::array<Kit_handle_arm, 3> arms;    // point: as long as drawn
    int             highlighted_part{c_kit_handle_whole}; // for draw_highlighted()
    glm::vec2       half_sizes     {0.0f}; // full, as hovered and picked: along side_u and side_v; a line bar's is x
    glm::vec2       idle_half_sizes{0.0f};
    float           world_per_pixel{0.0f}; // at the grip
    glm::vec3       pull           {0.0f}; // toward the eye: a handle lies on a surface, its lines are drawn before it
};

inline constexpr float c_kit_handle_face_pick_pixels  {12.0f}; // the least width of a face handle's pick area
inline constexpr float c_kit_handle_line_pick_pixels  {8.0f};  // the reach of the pick around a line handle's bar
inline constexpr float c_kit_handle_face_size_limit   {0.6f};  // of the side's shorter half; the room from the grip to its edges also limits
inline constexpr float c_kit_handle_min_direction_sine{0.17f}; // 10 degrees: a handle nearer to the line of sight is not shown

// Nullopt when the view shows no such handle: a zero axis, or for a face or a line a direction (nearly) along the line of sight.
[[nodiscard]] auto make_kit_view_handle(
    const Scene_view&                 scene_view,
    const Kit_handle_eye&             eye,
    const Debug_visualizations_style& style,
    const Kit_world_handle&           handle,
    Kit_handle_drag_state             drag_state
) -> std::optional<Kit_view_handle>;

class Kit_handle_hit
{
public:
    float t     {0.0f}; // along the ray, in lengths of its direction
    float margin{0.0f}; // how far in front of its surface the handle is drawn
    int   part  {c_kit_handle_whole}; // or the index of an arm
};

// The hit of the ray on the handle; nullopt when it misses, or is not nearer than nearest_t.
[[nodiscard]] auto pick_kit_handle(
    const Kit_view_handle& handle,
    const glm::vec3&       ray_origin,
    const glm::vec3&       ray_direction,
    float                  nearest_t
) -> std::optional<Kit_handle_hit>;

// Whether the pointer is on something in front of the hit handle; own_mesh (null: none), which the handle is on, never is.
[[nodiscard]] auto is_kit_handle_covered(
    const Hover_entry&       content,
    const erhe::scene::Mesh* own_mesh,
    const glm::vec3&         ray_origin,
    const glm::vec3&         ray_direction,
    const Kit_handle_hit&    hit
) -> bool;

// Draws the handles of one view. In one bucket the last drawn wins a pixel: draw the highlighted handles after the idle ones.
class Kit_handle_painter
{
public:
    Kit_handle_painter(const Render_context& context, const Debug_visualizations_style& style);

    void draw_idle       (const Kit_view_handle& handle);
    void draw_highlighted(const Kit_view_handle& handle); // the hovered or the dragged one

private:
    void add_line     (const glm::vec4& color, float width, const glm::vec3& a, const glm::vec3& b);
    void add_arc      (const glm::vec4& color, float width, const Kit_view_handle& handle); // from 0 to the grip, a whole turn at most
    void add_arms     (const Kit_view_handle& handle, float strength, float width, int skipped_part);
    void add_rectangle(const glm::vec4& color, float width, const glm::vec3& center, const glm::vec3& u, const glm::vec3& v);

    const Debug_visualizations_style&  m_style;
    float                              m_hidden_strength;
    glm::vec3                          m_pull{0.0f}; // of the handle that is drawn
    erhe::renderer::Primitive_renderer m_visible_lines;
    erhe::renderer::Primitive_renderer m_hidden_lines;
    erhe::renderer::Primitive_renderer m_visible_fill;
    erhe::renderer::Primitive_renderer m_hidden_fill;
};

// The readout's lines beside pointer_position, the pointer on the handle, else beside its grip; change may be empty. Viewports only.
void draw_kit_handle_readout(
    const Render_context&           context,
    erhe::renderer::Text_renderer&  text_renderer,
    const Kit_view_handle&          handle,
    const std::optional<glm::vec3>& pointer_position,
    const std::string&              value,
    const std::string&              change
);

} // namespace editor
