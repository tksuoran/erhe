#include "operations/animation_edit_operation.hpp"

#include "animation/animation_player.hpp"
#include "app_context.hpp"
#include "assets/asset_manager.hpp"
#include "editor_log.hpp"
#include "scene/scene_exclusivity.hpp"
#include "scene/scene_root.hpp"

#include "erhe_item/item.hpp"
#include "erhe_scene/animation.hpp"

#include <fmt/format.h>

#include <utility>

namespace editor {

Animation_edit_operation::Animation_edit_operation(
    std::string&&                           label,
    std::shared_ptr<erhe::scene::Animation> animation,
    std::vector<erhe::scene::Animation_sampler_state>&&  before,
    std::vector<erhe::scene::Animation_sampler_state>&&  after
)
    : m_animation{std::move(animation)}
    , m_before   {std::move(before)}
    , m_after    {std::move(after)}
{
    set_description(
        fmt::format(
            "[{}] Animation_edit_operation({}, animation = {}, samplers = {})",
            get_serial(),
            label,
            m_animation->get_name(),
            m_after.size()
        )
    );
    m_usership.set_user_label("undo stack: animation edit");
}

void Animation_edit_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute {}", describe());
    if ((m_usership.get_state() == Asset_resolve_state::unresolved) && (context.asset_manager != nullptr)) {
        m_usership.adopt(*context.asset_manager, m_animation);
    }
    apply(context, m_after);
}

void Animation_edit_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo {}", describe());
    apply(context, m_before);
}

void Animation_edit_operation::apply(App_context& context, const std::vector<erhe::scene::Animation_sampler_state>& states)
{
    for (const erhe::scene::Animation_sampler_state& state : states) {
        restore_sampler_state(*m_animation.get(), state);
    }
    if (context.animation_player != nullptr) {
        context.animation_player->on_animation_edited(m_animation);
    }
    // R5.8: the edit dirties the animation's defining container (apply runs
    // for execute and undo alike - the file no longer matches either way).
    if (context.asset_manager != nullptr) {
        context.asset_manager->mark_item_dirty(*m_animation);
    }
}

Animation_structure_operation::Animation_structure_operation(
    std::string&&                           label,
    std::shared_ptr<erhe::scene::Animation> animation,
    erhe::scene::Animation_state&&                       before,
    erhe::scene::Animation_state&&                       after,
    const Pose_after_edit                   pose,
    std::vector<std::shared_ptr<erhe::Item_base>>&&      authored_items
)
    : m_animation     {std::move(animation)}
    , m_before        {std::move(before)}
    , m_after         {std::move(after)}
    , m_pose          {pose}
    , m_authored_items{std::move(authored_items)}
{
    set_description(
        fmt::format(
            "[{}] Animation_structure_operation({}, animation = {}, channels {} -> {})",
            get_serial(),
            label,
            m_animation->get_name(),
            m_before.channels.size(),
            m_after.channels.size()
        )
    );
    m_usership.set_user_label("undo stack: animation keying");
}

void Animation_structure_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute {}", describe());
    if ((m_usership.get_state() == Asset_resolve_state::unresolved) && (context.asset_manager != nullptr)) {
        m_usership.adopt(*context.asset_manager, m_animation);
    }
    for (const std::shared_ptr<erhe::Item_base>& item : m_authored_items) {
        item->disable_flag_bits(erhe::Item_flags::session_only);
    }
    apply(context, m_after);
}

void Animation_structure_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo {}", describe());
    apply(context, m_before);
    for (const std::shared_ptr<erhe::Item_base>& item : m_authored_items) {
        item->enable_flag_bits(erhe::Item_flags::session_only);
    }
}

void Animation_structure_operation::apply(App_context& context, const erhe::scene::Animation_state& state)
{
    if ((context.animation_player != nullptr) && (context.animation_player->get_animation() == m_animation)) {
        clear_animated_values_of_dropped_channels(*m_animation.get(), state);
    }
    restore_animation_state(*m_animation.get(), state);
    if (Scene_root* const scene_root = dynamic_cast<Scene_root*>(m_animation->get_item_host()); scene_root != nullptr) {
        scene_root->get_scene_exclusivity().mark_stale();
    }
    if (context.animation_player != nullptr) {
        context.animation_player->on_animation_edited(m_animation, m_pose);
    }
    // See Animation_edit_operation::apply.
    if (context.asset_manager != nullptr) {
        context.asset_manager->mark_item_dirty(*m_animation);
    }
}

}
