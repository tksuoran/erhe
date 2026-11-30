#pragma once

#include "operations/live_edit.hpp"
#include "operations/operation.hpp"
#include "scene/scene_navigation.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Navigation_mesh;
class Scene_root;

[[nodiscard]] auto c_str(Navigation_area area) -> const char*;

// The largest brush radius of a paint, meters.
inline constexpr float c_navigation_paint_max_radius = 50.0f;

// Whether the polygons already hold the stroke's after side when the operation is made.
enum class Navigation_paint_application : unsigned int
{
    applied_live = 0, // the stroke wrote them dab by dab: the first execute changes nothing
    not_applied
};

// One navigation paint stroke as one undo entry (doc/editor/navigation.md "Painting"); it applies while the mesh it
// painted is installed and changes nothing after a build replaced it.
class Navigation_paint_operation : public Operation
{
public:
    Navigation_paint_operation(
        const std::shared_ptr<Scene_root>&    scene_root,
        const std::shared_ptr<Navigation_mesh>& mesh,
        std::vector<Navigation_area_change>&& changes,
        Navigation_area                       area,
        Navigation_paint_application          application
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    void apply(App_context& context, Navigation_paint_side side);

    std::weak_ptr<Scene_root>           m_scene_root;
    std::weak_ptr<Navigation_mesh>      m_mesh;
    std::vector<Navigation_area_change> m_changes;
    Navigation_paint_application        m_application;
};

// A drag of the Navigation Paint tool, or one MCP navigation_paint call: its dabs paint the installed mesh at once
// inside a live edit, and its end records one Navigation_paint_operation.
class Navigation_paint_stroke
{
public:
    explicit Navigation_paint_stroke(App_context& context);
    ~Navigation_paint_stroke() noexcept;
    Navigation_paint_stroke(const Navigation_paint_stroke&) = delete;
    auto operator=(const Navigation_paint_stroke&) -> Navigation_paint_stroke& = delete;

    // Called after the stack abandoned the stroke (a scene close, the shutdown) and the areas were restored.
    void set_abandon_callback(std::function<void()> callback);

    // Empty when the stroke began, else why not.
    [[nodiscard]] auto begin(const std::shared_ptr<Scene_root>& scene_root, Navigation_area area) -> std::string;
    // Paints the polygons within `radius` of `center` (the scene root's space); the count it changed.
    auto dab(const glm::vec3& center, float radius) -> std::size_t;
    // Records the stroke as one undo entry, none when it changed nothing; the count of polygons it changed.
    auto end() -> std::size_t;
    // Writes the areas from before the stroke back and records nothing.
    void cancel();

    [[nodiscard]] auto is_open        () const -> bool;
    [[nodiscard]] auto get_scene_root () const -> const std::shared_ptr<Scene_root>&;
    [[nodiscard]] auto get_area       () const -> Navigation_area;
    [[nodiscard]] auto get_dab_count  () const -> std::size_t;
    [[nodiscard]] auto get_change_count() const -> std::size_t;

private:
    void restore_before(App_context& context);
    void close();
    void on_abandoned();

    App_context&                        m_context;
    std::shared_ptr<Scene_root>         m_scene_root; // while open
    std::shared_ptr<Navigation_mesh>    m_mesh;       // while open
    Navigation_area                     m_area{Navigation_area::walkable};
    Live_edit_token                     m_token;
    std::vector<Navigation_area_change> m_changes;
    std::vector<uint32_t>               m_polygons; // the dab's polygons, cleared at each dab, capacity kept
    std::size_t                         m_dab_count{0};
    std::function<void()>               m_abandon_callback;
};

} // namespace editor
