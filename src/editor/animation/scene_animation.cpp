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
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <utility>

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

Scene_animation::Scene_animation(App_message_bus* const app_message_bus, erhe::scene::Scene& scene)
    : m_app_message_bus{app_message_bus}
    , m_scene          {scene}
{
    m_scene_observer = scene.add_observer(
        erhe::scene::Scene::sequence_property.get(),
        [this](erhe::property::Dependency_object&, const erhe::property::Property_changed_args&) { read_scene_sequence(); }
    );
}

Scene_animation::~Scene_animation() noexcept
{
    if (m_sequence) { // which may outlive its scene
        m_sequence->set_arrangement_changed_callback({});
    }
}

void Scene_animation::release()
{
    set_sequence({});
    set_animation({});
}

void Scene_animation::read_scene_sequence()
{
    set_sequence(std::dynamic_pointer_cast<erhe::scene::Animation_sequence>(m_scene.get_value(erhe::scene::Scene::sequence_property).object.lock()));
}

void Scene_animation::set_sequence(const std::shared_ptr<erhe::scene::Animation_sequence>& sequence)
{
    if (m_sequence == sequence) {
        return;
    }
    const bool was_source = (m_source == Playback_source::sequence);
    if (was_source) {
        stop();
    }
    if (m_sequence) {
        m_sequence->set_arrangement_changed_callback({});
    }
    m_sequence_observer.release();
    m_edit_clip.reset();
    m_sequence = sequence;
    if (m_sequence) {
        m_sequence->set_arrangement_changed_callback([this]() { on_sequence_edited(); });
        m_sequence_observer = m_sequence->add_observer(
            [this](erhe::property::Dependency_object&, const erhe::property::Property_changed_args&) { on_sequence_edited(); }
        );
    } else {
        m_source = Playback_source::animation;
    }
    if (was_source) {
        on_source_changed();
        set_time(get_start_time_ns());
    }
}

auto Scene_animation::get_sequence() const -> const std::shared_ptr<erhe::scene::Animation_sequence>&
{
    return m_sequence;
}

void Scene_animation::on_sequence_edited()
{
    if (m_source == Playback_source::sequence) {
        on_animation_edited(Pose_after_edit::as_shown);
    }
}

auto Scene_animation::set_source(const Playback_source source) -> bool
{
    if (m_source == source) {
        return true;
    }
    if ((source == Playback_source::sequence) && !m_sequence) {
        return false;
    }
    stop();
    m_source = source;
    on_source_changed();
    set_time(get_start_time_ns());
    return true;
}

auto Scene_animation::get_source() const -> Playback_source
{
    return m_source;
}

auto Scene_animation::has_source() const -> bool
{
    return (m_source == Playback_source::sequence) || m_animation;
}

auto Scene_animation::plays(const erhe::scene::Animation& animation) const -> bool
{
    if (m_source == Playback_source::animation) {
        return m_animation.get() == &animation;
    }
    const std::vector<erhe::scene::Animation_clip>& clips = m_sequence->get_arrangement().clips;
    return std::any_of(
        clips.begin(), clips.end(),
        [&animation](const erhe::scene::Animation_clip& clip) -> bool { return clip.animation.lock().get() == &animation; }
    );
}

auto Scene_animation::drives(const std::function<bool(const erhe::scene::Node&)>& is_affected) const -> bool
{
    const std::vector<erhe::scene::Animation_lane>& lanes = m_evaluator.get_lanes().lanes;
    return std::any_of(
        lanes.begin(), lanes.end(),
        [&is_affected](const erhe::scene::Animation_lane& lane) -> bool {
            const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(lane.target.get());
            return (node != nullptr) && is_affected(*node);
        }
    );
}

auto Scene_animation::set_edit_clip(const std::optional<std::size_t> clip_index) -> bool
{
    if (clip_index.has_value() && (!m_sequence || (clip_index.value() >= m_sequence->get_arrangement().clips.size()))) {
        return false;
    }
    m_edit_clip = clip_index;
    m_key_marks.on_channels_changed();
    return true;
}

auto Scene_animation::get_edit_clip() const -> std::optional<std::size_t>
{
    return m_edit_clip;
}

void Scene_animation::on_clips_changed(const std::span<const std::size_t> removed, const std::span<const std::size_t> added)
{
    if (!m_edit_clip.has_value()) {
        return;
    }
    std::size_t index = m_edit_clip.value();
    if (std::find(removed.begin(), removed.end(), index) != removed.end()) {
        static_cast<void>(set_edit_clip({}));
        return;
    }
    index -= static_cast<std::size_t>(std::count_if(removed.begin(), removed.end(), [index](const std::size_t i) -> bool { return i < index; }));
    for (const std::size_t i : added) {
        if (i <= index) {
            ++index;
        }
    }
    static_cast<void>(set_edit_clip(index));
}

auto Scene_animation::find_edit_clip() const -> const erhe::scene::Animation_clip*
{
    return ((m_source == Playback_source::sequence) && m_edit_clip.has_value()) ? &m_sequence->get_arrangement().clips.at(m_edit_clip.value()) : nullptr;
}

auto Scene_animation::get_edit_animation() const -> std::shared_ptr<erhe::scene::Animation>
{
    if (m_source == Playback_source::animation) {
        return m_animation;
    }
    const erhe::scene::Animation_clip* const clip = find_edit_clip();
    return (clip != nullptr) ? clip->animation.lock() : std::shared_ptr<erhe::scene::Animation>{};
}

auto Scene_animation::get_edit_time(const float time) const -> std::optional<float>
{
    if (m_source == Playback_source::animation) {
        return time;
    }
    const erhe::scene::Animation_clip* const clip = find_edit_clip();
    return (clip != nullptr) ? erhe::scene::find_clip_local_time(*clip, time) : std::optional<float>{};
}

auto Scene_animation::get_extended_edit_time(const float time) const -> std::optional<float>
{
    const erhe::scene::Animation_clip* const clip = find_edit_clip();
    return (clip != nullptr) ? erhe::scene::find_extended_source_out(*clip, time) : std::optional<float>{};
}

auto Scene_animation::get_edit_time_refusal(const float time) const -> std::string
{
    const erhe::scene::Animation_clip* const clip = find_edit_clip();
    if (clip == nullptr) {
        return "no clip of the sequence is chosen to take the keys";
    }
    return fmt::format(
        "{:.3f} s is outside the clip '{}' ({:.3f} s to {:.3f} s)",
        time, m_sequence->get_property_sub_object_label(m_edit_clip.value()), clip->start, clip->get_end_time()
    );
}

void Scene_animation::on_items_removed(const Removed_items& removed)
{
    if (m_animation && removed.lookup.contains(m_animation.get())) {
        set_animation({});
    }
    if (m_sequence && removed.lookup.contains(m_sequence.get())) {
        m_scene.clear_value(erhe::scene::Scene::sequence_property); // runs read_scene_sequence()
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
    const int64_t start_time_ns = get_start_time_ns();
    const int64_t end_time_ns   = get_end_time_ns();
    if (end_time_ns <= start_time_ns) {
        set_time(start_time_ns);
        m_state = Playback_state::paused;
    } else {
        const int64_t step_ns = get_playback_step_ns(advance_ns, m_speed);
        const int64_t time_ns = m_time_ns + step_ns;
        if (get_loop() == Playback_loop::repeat) {
            set_time(wrap_playback_time(time_ns, start_time_ns, end_time_ns));
        } else {
            set_time(std::clamp(time_ns, start_time_ns, end_time_ns));
            if (((step_ns > 0) && (time_ns >= end_time_ns)) || ((step_ns < 0) && (time_ns <= start_time_ns))) {
                m_state = Playback_state::paused;
            }
        }
    }
    m_apply_requested = true;
}

void Scene_animation::set_animation(const std::shared_ptr<erhe::scene::Animation>& animation)
{
    if (m_source == Playback_source::sequence) {
        m_animation = animation;
        if (animation) {
            static_cast<void>(set_source(Playback_source::animation));
        }
        return;
    }
    if (m_animation == animation) {
        return;
    }
    clear_applied();
    m_animation = animation;
    on_source_changed();
    // The playhead stays: the first key of a new animation goes where the playhead is.
    clamp_time();
    request_apply();
}

auto Scene_animation::get_animation() const -> const std::shared_ptr<erhe::scene::Animation>&
{
    return m_animation;
}

auto Scene_animation::get_start_time_ns() const -> int64_t
{
    return (m_source == Playback_source::sequence) ? 0 : m_start_time_ns;
}

auto Scene_animation::get_end_time_ns() const -> int64_t
{
    return (m_source == Playback_source::sequence) ? m_sequence_end_ns : m_end_time_ns;
}

void Scene_animation::clamp_time()
{
    set_time(std::clamp(m_time_ns, get_start_time_ns(), get_end_time_ns()));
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
    return m_key_marks.get(get_edit_animation().get(), get_edit_time(get_time()), item, property);
}

void Scene_animation::show_pose(erhe::Item_base& item, const std::vector<const erhe::property::Dependency_property*>& properties)
{
    if (m_state == Playback_state::stopped) {
        return;
    }
    m_evaluator.evaluate_properties(item, properties, get_time());
}

void Scene_animation::clear_applied()
{
    const bool was_shown = (m_state != Playback_state::stopped);
    m_state           = Playback_state::stopped;
    m_apply_requested = false;
    m_evaluator.clear();
    if (was_shown && (m_app_message_bus != nullptr)) {
        m_app_message_bus->animation_update.send_message(Animation_update_message{});
    }
}

void Scene_animation::play()
{
    if (!has_source()) {
        return;
    }
    if (get_loop() == Playback_loop::once) { // from the end it stands on, over the whole range again
        if ((m_speed >= 0.0f) && (m_time_ns >= get_end_time_ns())) {
            set_time(get_start_time_ns());
        } else if ((m_speed < 0.0f) && (m_time_ns <= get_start_time_ns())) {
            set_time(get_end_time_ns());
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
    set_time(get_start_time_ns());
    clear_applied();
}

void Scene_animation::request_apply()
{
    if (!has_source()) {
        return;
    }
    if (m_state == Playback_state::stopped) {
        m_state = Playback_state::paused;
    }
    m_apply_requested = true;
}

void Scene_animation::seek(const float time)
{
    set_time(std::clamp(to_playback_ns(time), get_start_time_ns(), get_end_time_ns()));
    request_apply();
}

void Scene_animation::set_range(const int64_t start_ns, const int64_t end_ns)
{
    m_start_time_ns = start_ns;
    m_end_time_ns   = end_ns;
    if (m_source == Playback_source::animation) {
        clamp_time();
        request_apply();
    }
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
    if (m_source == Playback_source::animation) {
        return m_loop;
    }
    return (m_sequence->get_value(erhe::scene::Animation_sequence::loop_property) == erhe::scene::Sequence_loop::repeat) ? Playback_loop::repeat : Playback_loop::once;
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
    return to_playback_seconds(get_start_time_ns());
}

auto Scene_animation::get_end_time() const -> float
{
    return to_playback_seconds(get_end_time_ns());
}

void Scene_animation::on_animation_edited(const Pose_after_edit pose)
{
    on_source_changed();
    clamp_time();
    if ((pose == Pose_after_edit::sample) || (m_state != Playback_state::stopped)) {
        request_apply();
    }
}

void Scene_animation::on_source_changed()
{
    m_key_marks.on_channels_changed();
    if (m_source == Playback_source::sequence) {
        m_evaluator.set_arrangement(m_sequence->get_arrangement());
        m_sequence_end_ns = to_playback_ns(m_sequence->get_end_time());
    } else {
        m_evaluator.set_arrangement(erhe::scene::make_preview_arrangement(m_animation));
        refresh_time_range();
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

    if ((m_source == Playback_source::animation) && (!m_animation || m_animation->channels.empty())) {
        return;
    }

    m_evaluator.evaluate(get_time());

    if (m_app_message_bus != nullptr) {
        m_app_message_bus->animation_update.send_message(Animation_update_message{});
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
        if (playback.plays(animation)) {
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
        Scene_animation& playback = scene_root->get_scene_animation();
        if (playback.drives(is_affected)) {
            playback.stop();
        }
    }
}

} // namespace editor
