#pragma once

#include "erhe_scene/animation.hpp"
#include "erhe_item/typed.hpp"
#include "erhe_property/dependency_object.hpp"
#include "erhe_property/dependency_property.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::scene {

class Animation_sequence;

enum class Clip_direction : int {
    forward = 0,
    reverse
};

// What a clip gives its lane in the gap beside it.
enum class Clip_hold : int {
    hold = 0, // the clip's first or last sample
    release   // the authored value
};

enum class Sequence_loop : int {
    once = 0,
    repeat
};

// One placement of an animation on a track: a property sub-object of its sequence (doc/erhe/scene.md "Animation sequence").
// Member-backed properties only, as the sequence holds its clips by value (doc/erhe/property_system.md section 4.32).
class Animation_clip : public erhe::property::Dependency_object
{
public:
    Animation_clip();
    // The source range is the keyed range the animation has now.
    Animation_clip(const std::shared_ptr<Animation>& animation, std::size_t track, float start);
    // The link to the owning sequence stays with the slot: a copy has none.
    Animation_clip(const Animation_clip& other);
    Animation_clip& operator=(const Animation_clip& other);
    ~Animation_clip() noexcept override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override { return property_owner_type(); }

    // A write get_write_refusal() has a text for is refused.
    static const erhe::property::Property<erhe::property::Weak_object_reference> animation_property;
    static const erhe::property::Property<std::string>                           name_property;
    static const erhe::property::Property<float>                                 start_property;
    static const erhe::property::Property<float>                                 source_in_property;
    static const erhe::property::Property<float>                                 source_out_property;
    static const erhe::property::Property<float>                                 speed_property;
    static const erhe::property::Property<Clip_direction>                        direction_property;
    static const erhe::property::Property<float>                                 repeat_count_property;
    static const erhe::property::Property<Clip_hold>                             before_property;
    static const erhe::property::Property<Clip_hold>                             after_property;
    static const erhe::property::Property<bool>                                  muted_property;

    // Why this clip may not take the values of `values`; empty when it may. A clip of a sequence answers for its place there.
    [[nodiscard]] auto get_write_refusal(const Animation_clip& values) const -> std::string;

    [[nodiscard]] auto get_length  () const -> float; // sequence seconds
    [[nodiscard]] auto get_end_time() const -> float; // a clip that starts here touches this one

    std::weak_ptr<Animation> animation;           // empty: a missing animation, the clip drives nothing
    std::string              name;
    std::size_t              track       {0};     // index in Animation_arrangement::tracks
    float                    start       {0.0f};  // sequence seconds
    float                    source_in   {0.0f};  // animation seconds
    float                    source_out  {0.0f};  // animation seconds
    float                    speed       {1.0f};
    Clip_direction           direction   {Clip_direction::forward};
    float                    repeat_count{1.0f};
    Clip_hold                before      {Clip_hold::hold};
    Clip_hold                after       {Clip_hold::hold};
    bool                     muted       {false};

protected:
    void on_property_changed(const erhe::property::Property_changed_args& args) override; // tells the sequence

private:
    friend class Animation_sequence;

    Animation_sequence* m_sequence{nullptr}; // null outside a sequence
    std::size_t         m_index   {0};
};

// Whether the two have the same values; expressions are not compared.
[[nodiscard]] auto have_same_values(const Animation_clip& lhs, const Animation_clip& rhs) -> bool;

// The values of a clip that a scene file carries: every property but the animation, which a file names in its own way.
// A value an expression drives is its result, as a file holds no expression.
void for_each_clip_file_value(
    const Animation_clip&                                                                                      clip,
    const std::function<void(const erhe::property::Dependency_property&, const erhe::property::Property_value&)>& callback
);

// Reads one of them from its text. False, the clip then unchanged: no such value, or the text is none. Asks no refusal, since
// the values of a file are judged together (Animation_sequence::set_accepted_arrangement()).
[[nodiscard]] auto set_clip_file_value(Animation_clip& clip, std::string_view property_name, std::string_view text) -> bool;

// The animation time the clip plays at a sequence time; outside the clip that of its first or last sample.
[[nodiscard]] auto get_clip_local_time(const Animation_clip& clip, float time) -> float;

// The same for a time from the clip's start to its end, both included; empty for any other time.
[[nodiscard]] auto find_clip_local_time(const Animation_clip& clip, float time) -> std::optional<float>;

// The inverse, for a scrub in animation time: the sequence time in the first repeat, counted from the clip's start in either
// direction. A time outside the source range gives the start or the end of the clip; of a repeated clip the last time of its
// first repeat, as the seam plays the next one.
[[nodiscard]] auto get_clip_sequence_time(const Animation_clip& clip, float local_time) -> float;

// The source_out with which the clip reaches a time past its end. Only a clip that ends at the last key of its animation,
// runs forward and plays once is extended so (doc/erhe/scene.md "Animation sequence"); empty for any other.
[[nodiscard]] auto find_extended_source_out(const Animation_clip& clip, float time) -> std::optional<float>;

// Cuts the clip at a time inside it into two clips that touch and play what it plays. Returns why it cannot be cut there,
// the outputs then unchanged; empty when it was cut.
[[nodiscard]] auto split_clip(const Animation_clip& clip, float time, Animation_clip& out_first, Animation_clip& out_second) -> std::string;

class Animation_track
{
public:
    std::string name;
    bool        muted{false};
};

// The content of a sequence, and the snapshot an undo entry holds. Clips are in placement order, which no clip edit changes.
class Animation_arrangement
{
public:
    std::vector<Animation_track> tracks;
    std::vector<Animation_clip>  clips;
};

// Two clips that may not overlap in time, and what they share.
class Clip_conflict
{
public:
    std::size_t                                clip_index {0};      // the clip that was asked about
    std::size_t                                other_index{0};      // the clip in its way
    std::shared_ptr<erhe::Item_base>           target     {};       // of the property both drive; null: they are on one track
    const erhe::property::Dependency_property* property   {nullptr};
};

// A clip owns [start, end), and always the moment it starts at, so no lane has two clips with one start.
[[nodiscard]] auto overlap_in_time(const Animation_clip& lhs, const Animation_clip& rhs) -> bool;

// What keeps `placement`, as clip `clip_index`, from overlapping clip `other_index`, wherever the two are in time; empty when
// they may overlap. Every track index has to name a track.
[[nodiscard]] auto find_exclusion(
    const Animation_arrangement& arrangement,
    std::size_t                  clip_index,
    const Animation_clip&        placement,
    std::size_t                  other_index
) -> std::optional<Clip_conflict>;

[[nodiscard]] auto get_conflict_text(const Animation_arrangement& arrangement, const Animation_clip& placement, const Clip_conflict& conflict) -> std::string;

// Why `placement` may not be clip `clip_index` of the arrangement (the clip count: a new one); empty when it may.
[[nodiscard]] auto get_placement_refusal(const Animation_arrangement& arrangement, std::size_t clip_index, const Animation_clip& placement) -> std::string;

// Why the animation may not get a channel of the property, since two clips that overlap would both drive it; empty when it may.
[[nodiscard]] auto get_channel_placement_refusal(
    const Animation_arrangement&               arrangement,
    const Animation&                           animation,
    const erhe::Item_base&                     target,
    const erhe::property::Dependency_property& property
) -> std::string;

class Animation_lane_clip
{
public:
    std::size_t clip_index   {0}; // in Animation_arrangement::clips
    std::size_t channel_index{0}; // in the clip's animation
};

// The clips that drive one property of one target, by start time.
class Animation_lane
{
public:
    std::shared_ptr<erhe::Item_base>           target    {};
    const erhe::property::Dependency_property* property  {nullptr};
    std::size_t                                first_clip{0}; // in Animation_lanes::clips
    std::size_t                                clip_count{0};
};

class Animation_lanes
{
public:
    [[nodiscard]] auto get_clips(const Animation_lane& lane) const -> std::span<const Animation_lane_clip>;

    std::vector<Animation_lane>      lanes;
    std::vector<Animation_lane_clip> clips;
};

// Derived state: whoever changes the arrangement or the channels of a placed animation builds it again.
void build_animation_lanes(const Animation_arrangement& arrangement, Animation_lanes& out_lanes);

// Clips on tracks, on one time axis that starts at zero (doc/erhe/scene.md "Animation sequence").
class Animation_sequence : public Item<Item_base, erhe::Typed, Animation_sequence>
{
public:
    explicit Animation_sequence(const Animation_sequence& src);
    Animation_sequence& operator=(const Animation_sequence& src);
    ~Animation_sequence() noexcept override;

    explicit Animation_sequence(std::string_view name);

    // Implements Item_base
    static constexpr std::string_view static_type_name{"Animation_sequence"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t { return erhe::Typed::get_static_type() | Item_type::animation_sequence; }

    // Implements Item_base (D29): the clips are the sub-objects.
    [[nodiscard]] auto get_property_sub_object_count() const -> std::size_t override;
    [[nodiscard]] auto get_property_sub_object      (std::size_t index) -> erhe::property::Dependency_object* override;
    [[nodiscard]] auto get_property_sub_object      (std::size_t index) const -> const erhe::property::Dependency_object* override;
    [[nodiscard]] auto get_property_sub_object_label(std::size_t index) const -> std::string override;

    // Overrides erhe::Typed: the class fixes the token.
    [[nodiscard]] auto get_class_type_name() const -> std::string_view override { return "Animation_sequence"; }

    static const erhe::property::Property<float>         frame_rate_property;
    static const erhe::property::Property<float>         end_time_property; // the authored end
    static const erhe::property::Property<Sequence_loop> loop_property;

    // The authored end, or the end of the last clip when that is later.
    [[nodiscard]] auto get_end_time   () const -> float;
    [[nodiscard]] auto get_arrangement() const -> const Animation_arrangement&;

    // Returns why the arrangement is refused, the sequence then unchanged; empty when it was taken.
    [[nodiscard]] auto set_arrangement(Animation_arrangement arrangement) -> std::string;

    // For the content of a file: takes the tracks and, in order, every clip that may join the ones before it. Returns the
    // refusal of each clip it leaves out.
    [[nodiscard]] auto set_accepted_arrangement(const Animation_arrangement& arrangement) -> std::vector<std::string>;

    // Runs after every change of the arrangement, a write of a clip property included. The sequence has one, that of its
    // player; empty: none. A copy of the sequence has none.
    void set_arrangement_changed_callback(std::function<void()> callback);

private:
    friend class Animation_clip;

    void on_clips_replaced(); // by copies
    void on_arrangement_changed();

    Animation_arrangement m_arrangement;
    std::function<void()> m_arrangement_changed;
};

// A sequence read from a scene file. The item has its own values and no track or clip yet: the arrangement is judged with
// set_accepted_arrangement() once the animations it places have all their channels.
class Loaded_animation_sequence
{
public:
    std::shared_ptr<Animation_sequence> sequence;
    Animation_arrangement               arrangement;
    std::string                         style_path; // the style of the item by reference path; empty: none
    std::string                         stage_path; // the prim of a USD file; empty in any other
};

} // namespace erhe::scene
