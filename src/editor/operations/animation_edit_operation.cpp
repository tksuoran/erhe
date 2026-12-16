#include "operations/animation_edit_operation.hpp"

#include "app_context.hpp"
#include "assets/asset_manager.hpp"
#include "editor_log.hpp"
#include "scene/scene_exclusivity.hpp"
#include "scene/scene_root.hpp"

#include "erhe_item/item.hpp"
#include "erhe_scene/animation.hpp"

#include <fmt/format.h>

#include <algorithm>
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
    on_animation_edited(context, m_animation);
    // R5.8: the edit dirties the animation's defining container (apply runs
    // for execute and undo alike - the file no longer matches either way).
    if (context.asset_manager != nullptr) {
        context.asset_manager->mark_item_dirty(*m_animation);
    }
}

Animation_structure_operation::Animation_structure_operation(
    const std::string_view                         label,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    Animation_edit_function                        edit,
    const Pose_after_edit                          pose,
    std::vector<std::shared_ptr<erhe::Item_base>>  keyed_items
)
    : m_animation     {animation}
    , m_edit          {std::move(edit)}
    , m_pose          {pose}
    , m_authored_items{std::move(keyed_items)}
{
    set_description(fmt::format("[{}] {} of animation '{}'", get_serial(), label, m_animation->get_name()));
    m_usership.set_user_label("undo stack: animation keying");
}

void Animation_structure_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute {}", describe());
    if (m_edit) {
        m_before = capture_animation_state(*m_animation);
        std::string refusal = m_edit(context, *m_animation);
        if (!refusal.empty()) {
            set_refused(std::move(refusal));
            return;
        }
        m_after = capture_animation_state(*m_animation);
        m_edit  = {};
        std::erase_if(
            m_authored_items,
            [](const std::shared_ptr<erhe::Item_base>& item) -> bool { return (item->get_flag_bits() & erhe::Item_flags::session_only) == 0; }
        );
        if (context.asset_manager != nullptr) {
            m_usership.adopt(*context.asset_manager, m_animation);
        }
    } else {
        restore_animation_state(*m_animation, m_after);
    }
    for (const std::shared_ptr<erhe::Item_base>& item : m_authored_items) {
        item->disable_flag_bits(erhe::Item_flags::session_only);
    }
    on_changed(context);
}

void Animation_structure_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo {}", describe());
    restore_animation_state(*m_animation, m_before);
    on_changed(context);
    for (const std::shared_ptr<erhe::Item_base>& item : m_authored_items) {
        item->enable_flag_bits(erhe::Item_flags::session_only);
    }
}

void Animation_structure_operation::on_changed(App_context& context) const
{
    if (Scene_root* const scene_root = dynamic_cast<Scene_root*>(m_animation->get_item_host()); scene_root != nullptr) {
        scene_root->get_scene_exclusivity().mark_stale();
    }
    on_animation_edited(context, m_animation, m_pose);
    // See Animation_edit_operation::apply.
    if (context.asset_manager != nullptr) {
        context.asset_manager->mark_item_dirty(*m_animation);
    }
}

auto make_channel_removal_operation(
    const std::shared_ptr<erhe::scene::Animation>&             animation,
    std::function<bool(const erhe::scene::Animation_channel&)> is_removed
) -> std::shared_ptr<Operation>
{
    if (std::none_of(animation->channels.begin(), animation->channels.end(), is_removed)) {
        return {};
    }
    return std::make_shared<Animation_structure_operation>(
        "Remove channels", animation,
        [is_removed = std::move(is_removed)](App_context&, erhe::scene::Animation& edited) -> std::string {
            erhe::scene::Animation_state state = capture_animation_state(edited);
            remove_channels(state, is_removed);
            restore_animation_state(edited, state);
            return {};
        },
        Pose_after_edit::as_shown
    );
}

}
