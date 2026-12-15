#include "animation/animation_player.hpp"

#include "animation/animation_window.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "assets/asset_manager.hpp"
#include "scene/scene_root.hpp"

#include "erhe_profile/profile.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

#include <algorithm>

namespace editor {

Animation_player::Animation_player(App_context& context, App_message_bus& app_message_bus)
    : m_context{context}
{
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(static_cast<erhe::Item_host*>(message.scene_root.get()));
        }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(*message.removed.get());
        }
    );
}

void Animation_player::on_items_removed(const Removed_items& removed)
{
    // The played animation left the editor (undo of its import, or its
    // defining scene leaving the registry). The window clears the player
    // through set_animation(), but the player can also be targeted directly
    // (MCP set_animation_target), so it drops its own reference.
    if (m_animation && removed.lookup.contains(m_animation.get())) {
        set_animation({});
    }
}

void Animation_player::on_close_scene(erhe::Item_host* const closing_host)
{
    // R5.6: animations are not hosted; ask the manager whether the closing
    // scene's container record defines this one (transient tool state drops
    // the asset when its defining scene closes - the R3 decision).
    if (m_animation && (m_context.asset_manager != nullptr) && m_context.asset_manager->is_hosted_or_defined_by(*m_animation, closing_host)) {
        // The targets are going away with the scene, so the animated layer
        // (D5) goes with them; the player only has to let go of its own
        // references.
        m_animation.reset();
        m_key_marks.on_channels_changed();
        m_playing         = false;
        m_apply_requested = false;
        m_pose_shown      = false;
    }
}

void Animation_player::update(const float dt_s)
{
    ERHE_PROFILE_FUNCTION();

    if (!m_animation) {
        return;
    }

    if (m_playing) {
        const float length = m_end_time - m_start_time;
        if (length <= 0.0f) {
            set_time(m_start_time);
            m_playing = false;
        } else {
            float time = m_time + (dt_s * m_speed);
            if (m_looping) {
                while (time < m_start_time) {
                    time += length;
                }
                while (time > m_end_time) {
                    time -= length;
                }
            } else {
                if (time <= m_start_time) {
                    time = m_start_time;
                    m_playing = false;
                }
                if (time >= m_end_time) {
                    time = m_end_time;
                    m_playing = false;
                }
            }
            set_time(time);
        }
        m_apply_requested = true;
    }

    if (m_apply_requested) {
        m_apply_requested = false;
        m_pose_shown      = true;
        apply();
    }
}

void Animation_player::set_animation(const std::shared_ptr<erhe::scene::Animation>& animation)
{
    if (m_animation == animation) {
        return;
    }
    // The previous animation's targets go back to the pose they authored:
    // a player that just lets go would leave them frozen in the last
    // sampled pose (D5).
    clear_applied();
    m_animation  = animation;
    m_key_marks.on_channels_changed();
    m_playing    = false;
    refresh_time_range();
    // Keep the playhead where it is (the timeline range is independent of the
    // animation): Create Key on a fresh animation must not jump time back to
    // the start.
    set_time(std::clamp(m_time, m_start_time, m_end_time));
    if (m_animation) {
        m_apply_requested = true;
    }
}

void Animation_player::set_time(const float time)
{
    if (m_time != time) {
        m_time = time;
        m_key_marks.on_playhead_moved();
    }
}

auto Animation_player::get_key_mark(const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> Key_mark
{
    return m_key_marks.get(m_animation.get(), m_time, item, property);
}

void Animation_player::show_pose(erhe::Item_base& item, const std::vector<const erhe::property::Dependency_property*>& properties)
{
    if (!m_animation || !m_pose_shown) {
        return;
    }
    bool is_moved = false;
    for (erhe::scene::Animation_channel& channel : m_animation->channels) {
        if ((channel.target.get() != &item) || (std::find(properties.begin(), properties.end(), channel.property) == properties.end())) {
            continue;
        }
        static_cast<void>(m_animation->samplers.at(channel.sampler_index).apply(channel, m_time));
        is_moved = is_moved || (erhe::scene::get_animation_path(channel) != erhe::scene::Animation_path::INVALID);
    }
    if (is_moved && erhe::is<erhe::scene::Node>(&item)) {
        erhe::scene::Node& node = static_cast<erhe::scene::Node&>(item);
        node.update_world_from_node();
        node.handle_transform_update(erhe::scene::Node_transforms::get_next_serial());
    }
}

void Animation_player::clear_applied()
{
    const bool was_shown = m_pose_shown;
    m_pose_shown = false;
    if (!m_animation) {
        return;
    }
    m_animation->clear_applied();
    if (was_shown) {
        m_context.app_message_bus->animation_update.send_message(Animation_update_message{});
    }
}

auto Animation_player::get_animation() const -> const std::shared_ptr<erhe::scene::Animation>&
{
    return m_animation;
}

void Animation_player::play()
{
    if (!m_animation) {
        return;
    }
    if (!m_looping && (m_time >= m_end_time)) {
        set_time(m_start_time);
    }
    m_playing = true;
}

void Animation_player::pause()
{
    m_playing = false;
}

auto Animation_player::stop_if_targeting(const std::function<bool(const erhe::scene::Node&)>& is_affected) -> bool
{
    if (!m_animation) {
        return false;
    }
    for (const erhe::scene::Animation_channel& channel : m_animation->channels) {
        const std::shared_ptr<erhe::scene::Node> target = erhe::scene::get_target_node(channel);
        if (target && is_affected(*target)) {
            stop();
            return true;
        }
    }
    return false;
}

void Animation_player::stop()
{
    m_playing         = false;
    set_time(m_start_time);
    m_apply_requested = false;
    // Stopping rewinds AND drops the animated layer (D5): the targets hold
    // the transform they authored again, which is also what an edit made
    // while playing changed and what a save writes.
    clear_applied();
}

void Animation_player::seek(const float time)
{
    set_time(std::clamp(time, m_start_time, m_end_time));
    m_apply_requested = true;
}

void Animation_player::set_start_time(const float time)
{
    m_start_time = time;
    if (m_end_time < m_start_time) {
        m_end_time = m_start_time;
    }
    set_time(std::clamp(m_time, m_start_time, m_end_time));
    m_apply_requested = true;
}

void Animation_player::set_end_time(const float time)
{
    m_end_time = time;
    if (m_start_time > m_end_time) {
        m_start_time = m_end_time;
    }
    set_time(std::clamp(m_time, m_start_time, m_end_time));
    m_apply_requested = true;
}

void Animation_player::set_speed(const float speed)
{
    m_speed = speed;
}

void Animation_player::set_looping(const bool looping)
{
    m_looping = looping;
}

auto Animation_player::is_playing() const -> bool
{
    return m_playing;
}

auto Animation_player::is_looping() const -> bool
{
    return m_looping;
}

auto Animation_player::get_speed() const -> float
{
    return m_speed;
}

auto Animation_player::get_time() const -> float
{
    return m_time;
}

auto Animation_player::get_start_time() const -> float
{
    return m_start_time;
}

auto Animation_player::get_end_time() const -> float
{
    return m_end_time;
}

void Animation_player::set_autokey_mode(const Autokey_mode mode)
{
    m_autokey_mode = mode;
}

auto Animation_player::get_autokey_mode() const -> Autokey_mode
{
    return m_autokey_mode;
}

void Animation_player::on_animation_edited(const std::shared_ptr<erhe::scene::Animation>& animation, const Pose_after_edit pose)
{
    if (!m_animation || (m_animation != animation)) {
        return;
    }
    m_key_marks.on_channels_changed();
    if ((m_context.animation_window != nullptr) && (m_context.animation_window->get_animation() == animation)) {
        m_context.animation_window->on_channels_changed();
    }
    refresh_time_range();
    set_time(std::clamp(m_time, m_start_time, m_end_time));
    m_apply_requested = m_apply_requested || m_pose_shown || (pose == Pose_after_edit::sample);
}

void Animation_player::refresh_time_range()
{
    // The timeline range is user-editable; animation keys only ever extend it
    // so that every key stays visible and reachable. Never shrink it here -
    // shrinking is a user action (set_start_time() / set_end_time()).
    if (!m_animation || m_animation->channels.empty()) {
        return;
    }
    const float first_time = m_animation->get_first_time();
    const float last_time  = m_animation->get_last_time();
    if (last_time < first_time) {
        return;
    }
    m_start_time = std::min(m_start_time, first_time);
    m_end_time   = std::max(m_end_time, last_time);
}

void Animation_player::apply()
{
    if (!m_animation || m_animation->channels.empty()) {
        return;
    }

    m_animation->apply(m_time);

    m_context.app_message_bus->animation_update.send_message(Animation_update_message{});

    // All channel targets are expected to live in the same scene; update the
    // node transforms of every distinct scene encountered to be safe.
    erhe::scene::Scene* last_scene = nullptr;
    for (const erhe::scene::Animation_channel& channel : m_animation->channels) {
        const std::shared_ptr<erhe::scene::Node> target = erhe::scene::get_target_node(channel);
        if (!target) {
            continue;
        }
        erhe::scene::Scene* scene = target->get_scene();
        if ((scene != nullptr) && (scene != last_scene)) {
            scene->update_node_transforms();
            last_scene = scene;
        }
    }
}

}
