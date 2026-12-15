#pragma once

#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"

#include <memory>
#include <span>

namespace erhe::scene {

// The arrangement that plays one animation alone: one clip at time zero, so the sequence time is the animation time.
// It holds on both sides, as the sampler does outside its keys. Without an animation there is no clip.
[[nodiscard]] auto make_preview_arrangement(const std::shared_ptr<Animation>& animation) -> Animation_arrangement;

// Shows an arrangement at a time on the targets of its clips (doc/erhe/scene.md "Animation evaluator"). Main thread.
class Animation_evaluator
{
public:
    // Takes a copy. Called after each change of the arrangement or of the channels or keys of an animation it places;
    // a property that no clip drives any more shows its authored value again.
    void set_arrangement(const Animation_arrangement& arrangement);

    // Every lane takes its value at the time, and the scenes of the moved nodes are brought up to date.
    void evaluate(float time);

    // The same for some properties of one item; its descendants follow with the next update of the scene.
    void evaluate_properties(const erhe::Item_base& item, std::span<const erhe::property::Dependency_property* const> properties, float time);

    // Every target shows its authored values; the lanes stay.
    void clear();

    [[nodiscard]] auto get_lanes() const -> const Animation_lanes&;

private:
    // The clip of the lane that gives the value at the time, null for the authored value.
    [[nodiscard]] auto find_writer(const Animation_lane& lane, float time) const -> const Animation_lane_clip*;

    void evaluate_lane(const Animation_lane& lane, float time);

    Animation_arrangement m_arrangement;
    Animation_lanes       m_lanes;
    Animation_lanes       m_previous_lanes; // empty outside set_arrangement(); capacity kept
    Animated_layer_batch  m_layers;
};

} // namespace erhe::scene
