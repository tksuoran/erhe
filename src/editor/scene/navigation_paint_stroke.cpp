#include "scene/navigation_paint_stroke.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "navigation/navigation_mesh.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"

#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <span>

namespace editor {

auto c_str(const Navigation_area area) -> const char*
{
    switch (area) {
        case Navigation_area::steep:           return "steep";
        case Navigation_area::blocked:         return "blocked";
        case Navigation_area::forced_walkable: return "forced_walkable";
        case Navigation_area::walkable:        return "walkable";
    }
    return "?";
}

Navigation_paint_operation::Navigation_paint_operation(
    const std::shared_ptr<Scene_root>&      scene_root,
    const std::shared_ptr<Navigation_mesh>& mesh,
    std::vector<Navigation_area_change>&&   changes,
    const Navigation_area                   area,
    const Navigation_paint_application      application
)
    : m_scene_root {scene_root}
    , m_mesh       {mesh}
    , m_changes    {std::move(changes)}
    , m_application{application}
{
    ERHE_VERIFY(scene_root && mesh && !m_changes.empty());
    set_description(fmt::format("[{}] Navigation paint {} of {}: {} polygons", get_serial(), c_str(area), scene_root->get_name(), m_changes.size()));
}

void Navigation_paint_operation::execute(App_context& context)
{
    if (m_application == Navigation_paint_application::applied_live) {
        // The stroke wrote the after side dab by dab; redo writes it from here on.
        m_application = Navigation_paint_application::not_applied;
        return;
    }
    apply(context, Navigation_paint_side::after);
}

void Navigation_paint_operation::undo(App_context& context)
{
    apply(context, Navigation_paint_side::before);
}

void Navigation_paint_operation::apply(App_context& context, const Navigation_paint_side side)
{
    const std::shared_ptr<Scene_root>      scene_root = m_scene_root.lock();
    const std::shared_ptr<Navigation_mesh> mesh       = m_mesh.lock();
    if (!scene_root || !mesh || !scene_root->get_navigation().apply_area_changes(mesh, m_changes, side)) {
        log_navigation->info("{}: the navigation mesh it painted is no longer installed; nothing changed", describe());
        return;
    }
    scene_root->get_navigation().rebuild_visualization(context);
}

Navigation_paint_stroke::Navigation_paint_stroke(App_context& context)
    : m_context{context}
{
}

Navigation_paint_stroke::~Navigation_paint_stroke() noexcept
{
    if (is_open()) {
        log_navigation->warn("Navigation paint stroke left open at its end: cancelled");
        cancel();
    }
}

void Navigation_paint_stroke::set_abandon_callback(std::function<void()> callback)
{
    m_abandon_callback = std::move(callback);
}

auto Navigation_paint_stroke::begin(const std::shared_ptr<Scene_root>& scene_root, const Navigation_area area) -> std::string
{
    ERHE_VERIFY(!is_open());
    if (!scene_root || scene_root->is_closed()) {
        return "there is no scene";
    }
    const std::shared_ptr<Navigation_mesh> mesh = scene_root->get_navigation().get_mesh();
    if (!mesh) {
        return fmt::format("scene '{}' has no navigation mesh - build one first", scene_root->get_name());
    }
    if ((m_context.scene_save_service != nullptr) && m_context.scene_save_service->is_read_only(*scene_root)) {
        return fmt::format("scene '{}' is read-only while a save or a navigation build runs", scene_root->get_name());
    }
    if (m_context.operation_stack == nullptr) {
        return "there is no undo stack";
    }
    if (m_context.operation_stack->refuse_gesture_during_play("Navigation paint stroke")) {
        return m_context.operation_stack->get_play_refusal("Navigation paint stroke");
    }
    std::string refusal;
    m_token = m_context.operation_stack->begin_live_edit(
        "a navigation paint stroke is in progress (finish or cancel it first)",
        [this]() { on_abandoned(); },
        refusal
    );
    if (!refusal.empty()) {
        return "a stroke cannot begin while " + refusal;
    }
    m_scene_root = scene_root;
    m_mesh       = mesh;
    m_area       = area;
    m_dab_count  = 0;
    m_changes.clear();
    return {};
}

auto Navigation_paint_stroke::dab(const glm::vec3& center, const float radius) -> std::size_t
{
    ERHE_VERIFY(is_open());
    ++m_dab_count;
    m_mesh->find_polygons_in_radius(center, radius, m_polygons);
    if (m_polygons.empty()) {
        return 0;
    }
    Scene_navigation& navigation = m_scene_root->get_navigation();
    const std::size_t changed    = navigation.paint_polygons(m_mesh, m_polygons, m_area, m_changes);
    if (changed > 0) {
        navigation.rebuild_visualization(m_context);
    }
    return changed;
}

auto Navigation_paint_stroke::end() -> std::size_t
{
    ERHE_VERIFY(is_open());
    const std::size_t change_count = m_changes.size();
    if (change_count == 0) {
        static_cast<void>(m_context.operation_stack->cancel_live_edit(m_token));
        close();
        return 0;
    }
    const std::shared_ptr<Navigation_paint_operation> operation = std::make_shared<Navigation_paint_operation>(
        m_scene_root, m_mesh, std::move(m_changes), m_area, Navigation_paint_application::applied_live
    );
    m_changes.clear();
    const bool executed = m_context.operation_stack->execute_in_live_edit(m_token, operation);
    ERHE_VERIFY(executed && !operation->is_refused());
    const Live_edit_end live_edit_end = m_context.operation_stack->end_live_edit(m_token);
    ERHE_VERIFY(live_edit_end == Live_edit_end::recorded);
    close();
    return change_count;
}

void Navigation_paint_stroke::cancel()
{
    ERHE_VERIFY(is_open());
    restore_before(m_context);
    if (!m_changes.empty()) {
        m_scene_root->get_navigation().rebuild_visualization(m_context);
    }
    static_cast<void>(m_context.operation_stack->cancel_live_edit(m_token));
    close();
}

void Navigation_paint_stroke::restore_before(App_context&)
{
    if (!m_changes.empty()) {
        static_cast<void>(m_scene_root->get_navigation().apply_area_changes(m_mesh, m_changes, Navigation_paint_side::before));
    }
}

void Navigation_paint_stroke::close()
{
    m_changes.clear();
    m_polygons.clear();
    m_mesh.reset();
    m_scene_root.reset();
}

void Navigation_paint_stroke::on_abandoned()
{
    // The stack ended the live edit (a scene close or the shutdown): the areas go back; the visualization is made
    // again at the next frame's start, when one runs and the scene is still open.
    restore_before(m_context);
    if (!m_changes.empty() && (m_context.imgui_windows != nullptr)) {
        App_context& context = m_context;
        m_context.imgui_windows->queue([&context, weak_scene_root = std::weak_ptr<Scene_root>{m_scene_root}]() {
            const std::shared_ptr<Scene_root> scene_root = weak_scene_root.lock();
            if (scene_root && !scene_root->is_closed()) {
                scene_root->get_navigation().rebuild_visualization(context);
            }
        });
    }
    close();
    if (m_abandon_callback) {
        m_abandon_callback();
    }
}

auto Navigation_paint_stroke::is_open() const -> bool
{
    return static_cast<bool>(m_scene_root);
}

auto Navigation_paint_stroke::get_scene_root() const -> const std::shared_ptr<Scene_root>&
{
    return m_scene_root;
}

auto Navigation_paint_stroke::get_area() const -> Navigation_area
{
    return m_area;
}

auto Navigation_paint_stroke::get_dab_count() const -> std::size_t
{
    return m_dab_count;
}

auto Navigation_paint_stroke::get_change_count() const -> std::size_t
{
    return m_changes.size();
}

} // namespace editor
