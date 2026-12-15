#include "animation/pose_adoption.hpp"

#include "animation/animation_keying.hpp"
#include "animation/scene_animation.hpp"
#include "app_context.hpp"

#include "erhe_item/item.hpp"
#include "erhe_property/dependency_property.hpp"

#include <utility>

namespace editor {

Pose_adoption::Pose_adoption() = default;

Pose_adoption::Pose_adoption(const std::shared_ptr<erhe::Item_base>& item, std::vector<const erhe::property::Dependency_property*> properties)
    : m_item      {item}
    , m_properties{std::move(properties)}
{
}

auto Pose_adoption::is_empty() const -> bool
{
    return !m_item || m_properties.empty();
}

auto Pose_adoption::get_item() const -> const std::shared_ptr<erhe::Item_base>&
{
    return m_item;
}

void Pose_adoption::drop(App_context& context) const
{
    if (is_empty() || !can_adopt_playback_pose(context, *m_item)) {
        return;
    }
    for (const erhe::property::Dependency_property* const property : m_properties) {
        m_item->clear_animated_value(*property);
    }
}

void Pose_adoption::show(App_context& context) const
{
    Scene_animation* const playback = is_empty() ? nullptr : find_scene_animation(context, *m_item);
    if (playback != nullptr) {
        playback->show_pose(*m_item, m_properties);
    }
}

auto find_pose_adoption(
    const App_context&                                             context,
    const std::shared_ptr<erhe::Item_base>&                        item,
    const std::vector<const erhe::property::Dependency_property*>& properties
) -> Pose_adoption
{
    if (!item || !can_adopt_playback_pose(context, *item)) {
        return {};
    }
    std::vector<const erhe::property::Dependency_property*> adopted;
    for (const erhe::property::Dependency_property* const property : properties) {
        if (item->has_animated_value(*property) && !item->get_expression(*property).has_value()) {
            adopted.push_back(property);
        }
    }
    return Pose_adoption{item, std::move(adopted)};
}

}
