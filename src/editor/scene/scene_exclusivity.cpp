#include "scene/scene_exclusivity.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"

#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace editor {

Scene_exclusivity::Scene_exclusivity(Scene_root& scene_root, App_message_bus* const app_message_bus)
    : m_scene_root     {scene_root}
    , m_app_message_bus{app_message_bus}
{
}

Scene_exclusivity::~Scene_exclusivity() noexcept = default;

void Scene_exclusivity::on_node_registered(erhe::scene::Node& node)
{
    on_binding_may_have_changed(node);
}

void Scene_exclusivity::on_node_unregistered(erhe::scene::Node& node)
{
    on_binding_may_have_changed(node);
}

void Scene_exclusivity::on_values_changed(erhe::scene::Node&, const erhe::property::Dependency_property& property)
{
    if (get_binding_of_property(property) != Physics_binding::none) {
        mark_stale();
    }
}

void Scene_exclusivity::on_node_active_changed(erhe::scene::Node&)
{
    // An inactive node keeps its binding and its channels.
}

void Scene_exclusivity::on_binding_may_have_changed(const erhe::scene::Node& node)
{
    if (get_physics_binding(node) != Physics_binding::none) {
        mark_stale();
    }
}

void Scene_exclusivity::mark_stale()
{
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        m_stale = true;
    }
    request_update();
}

void Scene_exclusivity::request_update()
{
    const std::weak_ptr<Scene_root> scene_root = m_scene_root.weak_from_this();
    if ((m_app_message_bus == nullptr) || scene_root.expired()) { // expired in the scene root's constructor and destructor
        return;
    }
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        if (!m_stale || m_update_requested) {
            return;
        }
        m_update_requested = true;
    }
    m_app_message_bus->scene_exclusivity.queue_message(Scene_exclusivity_message{.scene_root = scene_root});
}

void Scene_exclusivity::on_update_requested(App_context& context)
{
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        m_update_requested = false;
    }
    // A scene outside the editor's list stays stale until it registers (request_update()).
    if (context.app_scenes->is_host_registered(&m_scene_root)) {
        update(context);
    }
}

void Scene_exclusivity::update(App_context& context)
{
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        if (!m_stale) {
            return;
        }
    }
    refresh(context);
}

void Scene_exclusivity::refresh(App_context& context)
{
    {
        // Before the scan, so that a change beside it marks the list again.
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        m_stale = false;
    }
    std::vector<std::shared_ptr<erhe::scene::Animation>> animations;
    const std::shared_ptr<Content_library>               library = m_scene_root.get_content_library();
    if (library) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
        animations = library->get_all<erhe::scene::Animation>();
    }
    report_expression_channels(animations);
    std::vector<Node_conflict> previous;
    std::swap(previous, m_conflicts);
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_scene_root.item_host_mutex};
        collect_exclusivity_conflicts(animations, *m_scene_root.get_scene().get_root_node(), m_conflicts);
    }
    const std::size_t count = m_conflicts.size();
    if (count == 0) {
        m_play_refusal.clear();
        return;
    }
    m_play_refusal = fmt::format(
        "{} both animated and physics-bound; resolve {} under Conflicts in the Physics window",
        (count == 1) ? std::string{"1 node is"} : fmt::format("{} nodes are", count),
        (count == 1) ? "it" : "them"
    );
    report(context, previous);
}

void Scene_exclusivity::report_expression_channels(const Animation_span animations)
{
    std::vector<Expression_channel> previous;
    std::swap(previous, m_expression_channels);
    collect_expression_channels(animations, m_expression_channels);
    for (const Expression_channel& channel : m_expression_channels) {
        const std::shared_ptr<const erhe::Item_base>        item      = channel.item.lock();
        const std::shared_ptr<erhe::scene::Animation>       animation = channel.animation.lock();
        const bool is_reported = std::any_of(
            previous.begin(), previous.end(),
            [&channel, &item](const Expression_channel& reported) -> bool {
                return (reported.property == channel.property) && (reported.item.lock() == item);
            }
        );
        if (is_reported || !item || !animation) {
            continue;
        }
        log_scene->warn(
            "'{}': '{}' of '{}' has an expression and is animated by '{}'; the animation plays over the expression",
            m_scene_root.get_name(), erhe::property::Property_registry::get().qualified_name(*item, *channel.property), item->get_name(), animation->get_name()
        );
    }
}

void Scene_exclusivity::report(App_context& context, const std::vector<Node_conflict>& previous) const
{
    std::unordered_set<const erhe::scene::Node*> reported;
    for (const Node_conflict& conflict : previous) {
        reported.insert(conflict.bound_node.lock().get());
    }
    std::string text;
    bool        any_new{false};
    for (const Node_conflict& conflict : m_conflicts) {
        if (reported.contains(conflict.bound_node.lock().get())) {
            continue;
        }
        any_new = true;
        describe_conflict(conflict, text);
        log_physics->warn("'{}': {}", m_scene_root.get_name(), text);
    }
    if (any_new && (context.operation_stack != nullptr)) {
        context.operation_stack->set_notice(fmt::format("'{}' does not play: {}", m_scene_root.get_name(), m_play_refusal));
    }
}

auto Scene_exclusivity::get_conflicts() const -> const std::vector<Node_conflict>&
{
    return m_conflicts;
}

auto Scene_exclusivity::get_play_refusal() const -> const char*
{
    return m_conflicts.empty() ? nullptr : m_play_refusal.c_str();
}

} // namespace editor
