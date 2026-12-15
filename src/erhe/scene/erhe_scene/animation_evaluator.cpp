#include "erhe_scene/animation_evaluator.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

namespace erhe::scene {

namespace {

// The order build_animation_lanes() gives the lanes.
[[nodiscard]] auto get_lane_key(const Animation_lane& lane)
{
    return std::make_tuple(lane.target->get_id(), lane.property->get_index());
}

} // anonymous namespace

auto make_preview_arrangement(const std::shared_ptr<Animation>& animation) -> Animation_arrangement
{
    Animation_arrangement arrangement;
    if (!animation) {
        return arrangement;
    }
    arrangement.tracks.push_back(Animation_track{});
    Animation_clip clip{animation, 0, 0.0f};
    // Keys before zero start the clip earlier.
    clip.source_in = std::min(clip.source_in, 0.0f);
    clip.start     = clip.source_in;
    arrangement.clips.push_back(clip);
    return arrangement;
}

void Animation_evaluator::set_arrangement(const Animation_arrangement& arrangement)
{
    m_arrangement = arrangement;
    std::swap(m_lanes, m_previous_lanes);
    build_animation_lanes(m_arrangement, m_lanes);

    std::vector<Animation_lane>::const_iterator       kept = m_lanes.lanes.begin();
    const std::vector<Animation_lane>::const_iterator end  = m_lanes.lanes.end();
    for (const Animation_lane& previous : m_previous_lanes.lanes) {
        while ((kept != end) && (get_lane_key(*kept) < get_lane_key(previous))) {
            ++kept;
        }
        if ((kept == end) || (get_lane_key(*kept) != get_lane_key(previous))) {
            m_layers.release(*previous.target, *previous.property);
        }
    }
    m_layers.finish(Descendant_update::deferred);
    m_previous_lanes.lanes.clear(); // lets go of the targets
    m_previous_lanes.clips.clear();

    for (const Animation_clip& clip : m_arrangement.clips) {
        const std::shared_ptr<Animation> animation = clip.animation.lock();
        if (animation) {
            animation->report_refused_channels();
        }
    }
}

auto Animation_evaluator::find_writer(const Animation_lane& lane, const float time) const -> const Animation_lane_clip*
{
    const std::span<const Animation_lane_clip> clips = m_lanes.get_clips(lane);
    const std::span<const Animation_lane_clip>::iterator next = std::upper_bound(
        clips.begin(), clips.end(), time,
        [this](const float lhs, const Animation_lane_clip& rhs) -> bool { return lhs < m_arrangement.clips.at(rhs.clip_index).start; }
    );
    if (next != clips.begin()) {
        const Animation_lane_clip& previous = *(next - 1);
        const Animation_clip&      clip     = m_arrangement.clips.at(previous.clip_index);
        const bool                 is_in    = (time == clip.start) || (time < clip.get_end_time());
        if (is_in || (clip.after == Clip_hold::hold)) {
            return &previous;
        }
    }
    if ((next != clips.end()) && (m_arrangement.clips.at(next->clip_index).before == Clip_hold::hold)) {
        return &*next;
    }
    return nullptr;
}

void Animation_evaluator::evaluate_lane(const Animation_lane& lane, const float time)
{
    const Animation_lane_clip* const writer = find_writer(lane, time);
    if (writer == nullptr) {
        m_layers.release(*lane.target, *lane.property);
        return;
    }
    const Animation_clip&            clip      = m_arrangement.clips.at(writer->clip_index);
    const std::shared_ptr<Animation> animation = clip.animation.lock();
    if (!animation) { // the clip's animation is gone: it drives nothing
        m_layers.release(*lane.target, *lane.property);
        return;
    }
    // Written also when the sample is the one of the last time: an edit or an adopted pose may have changed the layer in between.
    Animation_channel& channel = animation->channels.at(writer->channel_index);
    static_cast<void>(m_layers.write(animation->samplers.at(channel.sampler_index), channel, get_clip_local_time(clip, time)));
}

void Animation_evaluator::evaluate(const float time)
{
    for (const Animation_lane& lane : m_lanes.lanes) {
        evaluate_lane(lane, time);
    }
    m_layers.finish(Descendant_update::immediate);
}

void Animation_evaluator::evaluate_properties(
    const erhe::Item_base&                                             item,
    const std::span<const erhe::property::Dependency_property* const> properties,
    const float                                                        time
)
{
    for (const Animation_lane& lane : m_lanes.lanes) {
        if ((lane.target.get() == &item) && (std::find(properties.begin(), properties.end(), lane.property) != properties.end())) {
            evaluate_lane(lane, time);
        }
    }
    m_layers.finish(Descendant_update::deferred);
}

void Animation_evaluator::clear()
{
    for (const Animation_lane& lane : m_lanes.lanes) {
        m_layers.release(*lane.target, *lane.property);
    }
    m_layers.finish(Descendant_update::deferred);
}

auto Animation_evaluator::get_lanes() const -> const Animation_lanes&
{
    return m_lanes;
}

} // namespace erhe::scene
