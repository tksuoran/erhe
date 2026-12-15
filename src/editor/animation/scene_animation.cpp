#include "animation/scene_animation.hpp"

#include "animation/animation_window.hpp"
#include "animation/playback_time.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "scene/item_lookup.hpp"
#include "scene/scene_root.hpp"

#include "erhe_profile/profile.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

#include <algorithm>

namespace editor {

auto c_str(const Playback_state state) -> const char*
{
    switch (state) {
        case Playback_state::stopped: return "stopped";
        case Playback_state::paused:  return "paused";
        case Playback_state::playing: return "playing";
        default:                      return "?";
    }
}

Scene_animation::Scene_animation(App_message_bus* const app_message_bus)
    : m_app_message_bus{app_message_bus}
{
}

void Scene_animation::on_items_removed(const Removed_items& removed)
{
    if (m_animation && removed.lookup.contains(m_animation.get())) {
        set_animation({});
    }
}

void Scene_animation::update(const int64_t advance_ns)
{
    if (m_state == Playback_state::playing) {
        advance(advance_ns);
    }
    if (m_apply_requested) {
        m_apply_requested = false;
        apply();
    }
}

void Scene_animation::advance(const int64_t advance_ns)
{
    if (m_end_time_ns <= m_start_time_ns) {
        set_time(m_start_time_ns);
        m_state = Playback_state::paused;
    } else {
        const int64_t step_ns = get_playback_step_ns(advance_ns, m_speed);
        const int64_t time_ns = m_time_ns + step_ns;
        if (m_loop == Playback_loop::repeat) {
            set_time(wrap_playback_time(time_ns, m_start_time_ns, m_end_time_ns));
        } else {
            set_time(std::clamp(time_ns, m_start_time_ns, m_end_time_ns));
            if (((step_ns > 0) && (time_ns >= m_end_time_ns)) || ((step_ns < 0) && (time_ns <= m_start_time_ns))) {
                m_state = Playback_state::paused;
            }
        }
    }
    m_apply_requested = true;
}

void Scene_animation::set_animation(const std::shared_ptr<erhe::scene::Animation>& animation)
{
    if (m_animation == animation) {
        return;
    }
    clear_applied();
    m_animation = animation;
    m_key_marks.on_channels_changed();
    refresh_time_range();
    // The playhead stays: the first key of a new animation goes where the playhead is.
    set_time(std::clamp(m_time_ns, m_start_time_ns, m_end_time_ns));
    request_apply();
}

auto Scene_animation::get_animation() const -> const std::shared_ptr<erhe::scene::Animation>&
{
    return m_animation;
}

void Scene_animation::set_time(const int64_t time_ns)
{
    if (m_time_ns != time_ns) {
        m_time_ns = time_ns;
        m_key_marks.on_playhead_moved();
    }
}

auto Scene_animation::get_key_mark(const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> Key_mark
{
    return m_key_marks.get(m_animation.get(), get_time(), item, property);
}

void Scene_animation::show_pose(erhe::Item_base& item, const std::vector<const erhe::property::Dependency_property*>& properties)
{
    if (!m_animation || (m_state == Playback_state::stopped)) {
        return;
    }
    bool is_moved = false;
    for (erhe::scene::Animation_channel& channel : m_animation->channels) {
        if ((channel.target.get() != &item) || (std::find(properties.begin(), properties.end(), channel.property) == properties.end())) {
            continue;
        }
        static_cast<void>(m_animation->samplers.at(channel.sampler_index).apply(channel, get_time()));
        is_moved = is_moved || (erhe::scene::get_animation_path(channel) != erhe::scene::Animation_path::INVALID);
    }
    if (is_moved && erhe::is<erhe::scene::Node>(&item)) {
        erhe::scene::Node& node = static_cast<erhe::scene::Node&>(item);
        node.update_world_from_node();
        node.handle_transform_update(erhe::scene::Node_transforms::get_next_serial());
    }
}

void Scene_animation::clear_applied()
{
    const bool was_shown = (m_state != Playback_state::stopped);
    m_state           = Playback_state::stopped;
    m_apply_requested = false;
    if (!m_animation) {
        return;
    }
    m_animation->clear_applied();
    if (was_shown && (m_app_message_bus != nullptr)) {
        m_app_message_bus->animation_update.send_message(Animation_update_message{});
    }
}

void Scene_animation::play()
{
    if (!m_animation) {
        return;
    }
    if (m_loop == Playback_loop::once) { // from the end it stands on, over the whole range again
        if ((m_speed >= 0.0f) && (m_time_ns >= m_end_time_ns)) {
            set_time(m_start_time_ns);
        } else if ((m_speed < 0.0f) && (m_time_ns <= m_start_time_ns)) {
            set_time(m_end_time_ns);
        }
    }
    m_state           = Playback_state::playing;
    m_apply_requested = true;
}

void Scene_animation::pause()
{
    if (m_state == Playback_state::playing) {
        m_state = Playback_state::paused;
    }
}

void Scene_animation::stop()
{
    set_time(m_start_time_ns);
    clear_applied();
}

void Scene_animation::request_apply()
{
    if (!m_animation) {
        return;
    }
    if (m_state == Playback_state::stopped) {
        m_state = Playback_state::paused;
    }
    m_apply_requested = true;
}

void Scene_animation::seek(const float time)
{
    set_time(std::clamp(to_playback_ns(time), m_start_time_ns, m_end_time_ns));
    request_apply();
}

void Scene_animation::set_range(const int64_t start_ns, const int64_t end_ns)
{
    m_start_time_ns = start_ns;
    m_end_time_ns   = end_ns;
    set_time(std::clamp(m_time_ns, m_start_time_ns, m_end_time_ns));
    request_apply();
}

void Scene_animation::set_start_time(const float time)
{
    const int64_t start_ns = to_playback_ns(time);
    set_range(start_ns, std::max(start_ns, m_end_time_ns));
}

void Scene_animation::set_end_time(const float time)
{
    const int64_t end_ns = to_playback_ns(time);
    set_range(std::min(m_start_time_ns, end_ns), end_ns);
}

void Scene_animation::set_speed(const float speed)
{
    m_speed = speed;
}

void Scene_animation::set_loop(const Playback_loop loop)
{
    m_loop = loop;
}

auto Scene_animation::get_state() const -> Playback_state
{
    return m_state;
}

auto Scene_animation::is_playing() const -> bool
{
    return m_state == Playback_state::playing;
}

auto Scene_animation::get_loop() const -> Playback_loop
{
    return m_loop;
}

auto Scene_animation::get_speed() const -> float
{
    return m_speed;
}

auto Scene_animation::get_time() const -> float
{
    return to_playback_seconds(m_time_ns);
}

auto Scene_animation::get_start_time() const -> float
{
    return to_playback_seconds(m_start_time_ns);
}

auto Scene_animation::get_end_time() const -> float
{
    return to_playback_seconds(m_end_time_ns);
}

void Scene_animation::on_animation_edited(const Pose_after_edit pose)
{
    m_key_marks.on_channels_changed();
    refresh_time_range();
    set_time(std::clamp(m_time_ns, m_start_time_ns, m_end_time_ns));
    if ((pose == Pose_after_edit::sample) || (m_state != Playback_state::stopped)) {
        request_apply();
    }
}

void Scene_animation::refresh_time_range()
{
    // Every key stays in reach; only the user shrinks the range.
    if (!m_animation || m_animation->channels.empty()) {
        return;
    }
    const float first_time = m_animation->get_first_time();
    const float last_time  = m_animation->get_last_time();
    if (last_time < first_time) {
        return;
    }
    m_start_time_ns = std::min(m_start_time_ns, to_playback_ns(first_time));
    m_end_time_ns   = std::max(m_end_time_ns,   to_playback_ns(last_time));
}

void Scene_animation::apply()
{
    ERHE_PROFILE_FUNCTION();

    if (!m_animation || m_animation->channels.empty()) {
        return;
    }

    m_animation->apply(get_time());

    if (m_app_message_bus != nullptr) {
        m_app_message_bus->animation_update.send_message(Animation_update_message{});
    }

    // A pasted animation keeps its targets, so they may be in another scene than the animation.
    erhe::scene::Scene* last_scene = nullptr;
    for (const erhe::scene::Animation_channel& channel : m_animation->channels) {
        const std::shared_ptr<erhe::scene::Node> target = erhe::scene::get_target_node(channel);
        if (!target) {
            continue;
        }
        erhe::scene::Scene* const scene = target->get_scene();
        if ((scene != nullptr) && (scene != last_scene)) {
            scene->update_node_transforms();
            last_scene = scene;
        }
    }
}

auto find_scene_animation(const App_context& context, const erhe::Item_base& item) -> Scene_animation*
{
    Scene_root* const scene_root = find_scene_root_for_item(context, item);
    return (scene_root != nullptr) ? &scene_root->get_scene_animation() : nullptr;
}

auto find_playback_of(const App_context& context, const erhe::scene::Animation& animation) -> Scene_animation*
{
    if (context.app_scenes == nullptr) {
        return nullptr;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        Scene_animation& playback = scene_root->get_scene_animation();
        if (playback.get_animation().get() == &animation) {
            return &playback;
        }
    }
    return nullptr;
}

void on_animation_edited(const App_context& context, const std::shared_ptr<erhe::scene::Animation>& animation, const Pose_after_edit pose)
{
    if (!animation) {
        return;
    }
    if ((context.animation_window != nullptr) && (context.animation_window->get_animation() == animation)) {
        context.animation_window->on_channels_changed();
    }
    Scene_animation* const playback = find_playback_of(context, *animation);
    if (playback != nullptr) {
        playback->on_animation_edited(pose);
    }
}

void stop_playback_targeting(const App_context& context, const std::function<bool(const erhe::scene::Node&)>& is_affected)
{
    if (context.app_scenes == nullptr) {
        return;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        Scene_animation&                               playback  = scene_root->get_scene_animation();
        const std::shared_ptr<erhe::scene::Animation>& animation = playback.get_animation();
        if (!animation) {
            continue;
        }
        for (const erhe::scene::Animation_channel& channel : animation->channels) {
            const std::shared_ptr<erhe::scene::Node> target = erhe::scene::get_target_node(channel);
            if (target && is_affected(*target)) {
                playback.stop();
                break;
            }
        }
    }
}

} // namespace editor
