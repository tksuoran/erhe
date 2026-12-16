#include "erhe_scene/animation_sequence.hpp"

#include "erhe_property/property_string.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace erhe::scene {

using erhe::property::Dependency_object;
using erhe::property::Dependency_property;
using erhe::property::Enum_entry;
using erhe::property::Enum_info;
using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;
using erhe::property::Property_value;

namespace {

constexpr Enum_entry c_clip_direction_entries[] = {
    { "Forward", static_cast<int32_t>(Clip_direction::forward) },
    { "Reverse", static_cast<int32_t>(Clip_direction::reverse) }
};
constexpr Enum_entry c_clip_hold_entries[] = {
    { "Hold",    static_cast<int32_t>(Clip_hold::hold)    },
    { "Release", static_cast<int32_t>(Clip_hold::release) }
};
constexpr Enum_entry c_sequence_loop_entries[] = {
    { "Once",   static_cast<int32_t>(Sequence_loop::once)   },
    { "Repeat", static_cast<int32_t>(Sequence_loop::repeat) }
};

const Enum_info c_clip_direction_enum_info{"Clip_direction", c_clip_direction_entries};
const Enum_info c_clip_hold_enum_info     {"Clip_hold",      c_clip_hold_entries};
const Enum_info c_sequence_loop_enum_info {"Sequence_loop",  c_sequence_loop_entries};

[[nodiscard]] auto get_clip_label(const Animation_clip& clip, const std::size_t index) -> std::string
{
    if (!clip.name.empty()) {
        return clip.name;
    }
    const std::shared_ptr<Animation> animation = clip.animation.lock();
    return animation ? animation->get_name() : fmt::format("Clip {}", index);
}

// Why the clip is no clip on any track; empty when it is one.
[[nodiscard]] auto get_clip_value_refusal(const Animation_clip& clip) -> std::string_view
{
    if (!std::isfinite(clip.start) || (clip.start < 0.0f)) {
        return "a clip starts at zero or later";
    }
    if (!std::isfinite(clip.source_in) || !std::isfinite(clip.source_out) || (clip.source_in > clip.source_out)) {
        return "the source range of a clip ends at its start or later";
    }
    if (!std::isfinite(clip.speed) || !(clip.speed > 0.0f)) {
        return "the speed of a clip is above zero";
    }
    if (!std::isfinite(clip.repeat_count) || (clip.repeat_count < 1.0f)) {
        return "a clip plays its source range at least once";
    }
    if (!std::isfinite(clip.get_end_time())) {
        return "the clip has no finite end";
    }
    return {};
}

[[nodiscard]] auto is_playing_channel(const Animation_channel& channel) -> bool
{
    return channel.target && (channel.property != nullptr) && is_animatable(*channel.target, *channel.property);
}

// The first channel of lhs whose property rhs drives too.
[[nodiscard]] auto find_shared_channel(const Animation& lhs, const Animation& rhs) -> const Animation_channel*
{
    for (const Animation_channel& lhs_channel : lhs.channels) {
        if (!is_playing_channel(lhs_channel)) {
            continue;
        }
        for (const Animation_channel& rhs_channel : rhs.channels) {
            if ((lhs_channel.target == rhs_channel.target) && (lhs_channel.property == rhs_channel.property)) {
                return &lhs_channel;
            }
        }
    }
    return nullptr;
}

[[nodiscard]] auto is_muted(const Animation_arrangement& arrangement, const Animation_clip& clip) -> bool
{
    return clip.muted || arrangement.tracks.at(clip.track).muted;
}

} // anonymous namespace

auto overlap_in_time(const Animation_clip& lhs, const Animation_clip& rhs) -> bool
{
    if (lhs.start == rhs.start) {
        return true;
    }
    return (lhs.start < rhs.start) ? (rhs.start < lhs.get_end_time()) : (lhs.start < rhs.get_end_time());
}

// Animation_clip

Animation_clip::Animation_clip() = default;

Animation_clip::Animation_clip(const std::shared_ptr<Animation>& animation_in, const std::size_t track_in, const float start_in)
    : animation{animation_in}
    , track    {track_in}
    , start    {start_in}
{
    if (!animation_in) {
        return;
    }
    const float first_time = animation_in->get_first_time();
    const float last_time  = animation_in->get_last_time();
    if (first_time <= last_time) { // false without a key
        source_in  = first_time;
        source_out = last_time;
    }
}

Animation_clip::Animation_clip(const Animation_clip& other)
    : Dependency_object{other}
    , animation        {other.animation}
    , name             {other.name}
    , track            {other.track}
    , start            {other.start}
    , source_in        {other.source_in}
    , source_out       {other.source_out}
    , speed            {other.speed}
    , direction        {other.direction}
    , repeat_count     {other.repeat_count}
    , before           {other.before}
    , after            {other.after}
    , muted            {other.muted}
{
}

Animation_clip& Animation_clip::operator=(const Animation_clip& other)
{
    if (this != &other) {
        Dependency_object::operator=(other);
        animation    = other.animation;
        name         = other.name;
        track        = other.track;
        start        = other.start;
        source_in    = other.source_in;
        source_out   = other.source_out;
        speed        = other.speed;
        direction    = other.direction;
        repeat_count = other.repeat_count;
        before       = other.before;
        after        = other.after;
        muted        = other.muted;
        // m_sequence / m_index stay: they describe this object's slot.
    }
    return *this;
}

Animation_clip::~Animation_clip() noexcept = default;

auto Animation_clip::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type id = erhe::property::allocate_owner_type(erhe::property::root_owner_type, "Animation_clip");
    return id;
}

auto Animation_clip::get_length() const -> float
{
    const double source_length = static_cast<double>(source_out) - static_cast<double>(source_in);
    return static_cast<float>(source_length * static_cast<double>(repeat_count) / static_cast<double>(speed));
}

auto Animation_clip::get_end_time() const -> float
{
    return start + get_length();
}

void Animation_clip::on_property_changed(const erhe::property::Property_changed_args&)
{
    if (m_sequence != nullptr) {
        m_sequence->on_arrangement_changed();
    }
}

auto Animation_clip::get_write_refusal(const Animation_clip& values) const -> std::string
{
    if (m_sequence == nullptr) {
        return std::string{get_clip_value_refusal(values)};
    }
    return get_placement_refusal(m_sequence->get_arrangement(), m_index, values);
}

namespace {

template <typename Member>
[[nodiscard]] auto make_clip_metadata(Member Animation_clip::* member, Property_value default_value, Property_ui ui) -> Property_metadata
{
    Property_metadata metadata{.default_value = std::move(default_value), .ui = std::move(ui)};
    metadata.ui.group = "Clip";
    metadata.bridge.validate = [member](const Dependency_object& object, const Property_value& value, std::string& out_error) -> bool {
        const Animation_clip& clip = static_cast<const Animation_clip&>(object);
        Animation_clip        values{clip};
        values.*member = erhe::property::Member_value_traits<Member>::from_value(value);
        out_error = clip.get_write_refusal(values);
        return out_error.empty();
    };
    return metadata;
}

[[nodiscard]] auto register_clip_float(const std::string_view name, float Animation_clip::* member, const float default_value, Property_ui ui) -> Property<float>
{
    return Property<float>::register_member(name, Animation_clip::property_owner_type(), member, make_clip_metadata(member, default_value, std::move(ui)));
}

template <typename T>
[[nodiscard]] auto register_clip_enum(const std::string_view name, const Enum_info& enum_info, T Animation_clip::* member, const T default_value, Property_ui ui) -> Property<T>
{
    return Property<T>::register_member(
        name, Animation_clip::property_owner_type(), enum_info, member,
        make_clip_metadata(member, erhe::property::make_value(default_value), std::move(ui))
    );
}

} // anonymous namespace

const Property<erhe::property::Weak_object_reference> Animation_clip::animation_property = Property<erhe::property::Weak_object_reference>::register_member(
    "animation", Animation_clip::property_owner_type(), &Animation_clip::animation,
    make_clip_metadata(
        &Animation_clip::animation, erhe::property::Weak_object_reference{},
        Property_ui{.tooltip = "The animation the clip plays; a clip without one drives nothing", .label = "Animation", .reference_item_types = erhe::Item_type::animation}
    )
);
const Property<std::string> Animation_clip::name_property = Property<std::string>::register_member(
    "name", Animation_clip::property_owner_type(), &Animation_clip::name,
    make_clip_metadata(&Animation_clip::name, std::string{}, Property_ui{.tooltip = "Empty: the name of the animation", .label = "Name"})
);
const Property<float> Animation_clip::start_property = register_clip_float(
    "start", &Animation_clip::start, 0.0f, Property_ui{.min = 0.0f, .step = 0.01f, .tooltip = "Where the clip starts on the sequence, in seconds", .label = "Start"}
);
const Property<float> Animation_clip::source_in_property = register_clip_float(
    "source_in", &Animation_clip::source_in, 0.0f, Property_ui{.step = 0.01f, .tooltip = "Where the played range of the animation starts, in seconds of the animation", .label = "Source In"}
);
const Property<float> Animation_clip::source_out_property = register_clip_float(
    "source_out", &Animation_clip::source_out, 0.0f, Property_ui{.step = 0.01f, .tooltip = "Where the played range of the animation ends, in seconds of the animation", .label = "Source Out"}
);
const Property<float> Animation_clip::speed_property = register_clip_float(
    "speed", &Animation_clip::speed, 1.0f, Property_ui{.step = 0.01f, .tooltip = "Animation seconds per sequence second, above zero", .label = "Speed"}
);
const Property<Clip_direction> Animation_clip::direction_property = register_clip_enum(
    "direction", c_clip_direction_enum_info, &Animation_clip::direction, Clip_direction::forward, Property_ui{.label = "Direction"}
);
const Property<float> Animation_clip::repeat_count_property = register_clip_float(
    "repeat_count", &Animation_clip::repeat_count, 1.0f, Property_ui{.min = 1.0f, .step = 0.01f, .tooltip = "How often the source range plays; the last time may be a part of it", .label = "Repeat"}
);
const Property<Clip_hold> Animation_clip::before_property = register_clip_enum(
    "before", c_clip_hold_enum_info, &Animation_clip::before, Clip_hold::hold, Property_ui{.tooltip = "In the gap before the clip: its first pose, or the authored value", .label = "Before"}
);
const Property<Clip_hold> Animation_clip::after_property = register_clip_enum(
    "after", c_clip_hold_enum_info, &Animation_clip::after, Clip_hold::hold, Property_ui{.tooltip = "In the gap after the clip: its last pose, or the authored value", .label = "After"}
);
const Property<bool> Animation_clip::muted_property = Property<bool>::register_member(
    "muted", Animation_clip::property_owner_type(), &Animation_clip::muted,
    make_clip_metadata(&Animation_clip::muted, false, Property_ui{.tooltip = "A muted clip drives nothing and keeps its place on the track", .label = "Muted"})
);

namespace {

template <typename F>
void for_each_clip_file_member(F&& f)
{
    f(Animation_clip::name_property.get(),         &Animation_clip::name);
    f(Animation_clip::start_property.get(),        &Animation_clip::start);
    f(Animation_clip::source_in_property.get(),    &Animation_clip::source_in);
    f(Animation_clip::source_out_property.get(),   &Animation_clip::source_out);
    f(Animation_clip::speed_property.get(),        &Animation_clip::speed);
    f(Animation_clip::direction_property.get(),    &Animation_clip::direction);
    f(Animation_clip::repeat_count_property.get(), &Animation_clip::repeat_count);
    f(Animation_clip::before_property.get(),       &Animation_clip::before);
    f(Animation_clip::after_property.get(),        &Animation_clip::after);
    f(Animation_clip::muted_property.get(),        &Animation_clip::muted);
}

} // anonymous namespace

void for_each_clip_file_value(const Animation_clip& clip, const std::function<void(const Dependency_property&, const Property_value&)>& callback)
{
    for_each_clip_file_member(
        [&clip, &callback](const Dependency_property& property, const auto) { callback(property, clip.get_value(property)); }
    );
}

auto set_clip_file_value(Animation_clip& clip, const std::string_view property_name, const std::string_view text) -> bool
{
    bool is_set = false;
    for_each_clip_file_member(
        [&clip, property_name, text, &is_set]<typename Member>(const Dependency_property& property, Member Animation_clip::* const member) {
            if (property.get_name() != property_name) {
                return;
            }
            const std::optional<Property_value> value = erhe::property::parse_value(clip, property, text);
            if (value.has_value()) {
                clip.*member = erhe::property::Member_value_traits<Member>::from_value(value.value());
                is_set = true;
            }
        }
    );
    return is_set;
}

auto get_clip_local_time(const Animation_clip& clip, const float time) -> float
{
    const double source_in     = static_cast<double>(clip.source_in);
    const double source_out    = static_cast<double>(clip.source_out);
    const double source_length = source_out - source_in;
    if (!(source_length > 0.0)) {
        return clip.source_in;
    }

    // Animation seconds into the repeat the time is in. A seam belongs to the repeat that starts there, the end to the last one.
    const double repeat_count = static_cast<double>(clip.repeat_count);
    const double total        = source_length * repeat_count;
    const double played       = std::max(0.0, (static_cast<double>(time) - static_cast<double>(clip.start)) * static_cast<double>(clip.speed));
    double       repeat_time  = 0.0;
    if ((time >= clip.get_end_time()) || (played >= total)) {
        const double last_part = repeat_count - std::floor(repeat_count);
        repeat_time = (last_part > 0.0) ? (last_part * source_length) : source_length;
    } else {
        repeat_time = std::fmod(played, source_length);
    }
    return static_cast<float>((clip.direction == Clip_direction::forward) ? (source_in + repeat_time) : (source_out - repeat_time));
}

namespace {

// Animation seconds the clip has played at a time, repeats counted on.
[[nodiscard]] auto get_played_time(const Animation_clip& clip, const float time) -> double
{
    return (static_cast<double>(time) - static_cast<double>(clip.start)) * static_cast<double>(clip.speed);
}

[[nodiscard]] auto get_source_length(const Animation_clip& clip) -> double
{
    return static_cast<double>(clip.source_out) - static_cast<double>(clip.source_in);
}

// Shortens the source range at the end the clip plays last until the rounded end time is not past max_end.
void fit_end_time(Animation_clip& clip, const float max_end)
{
    const bool  is_forward = (clip.direction == Clip_direction::forward);
    float&      source_end = is_forward ? clip.source_out : clip.source_in;
    const float origin     = is_forward ? clip.source_in  : clip.source_out;
    float       step       = std::abs(std::nextafter(source_end, origin) - source_end);
    while ((clip.get_end_time() > max_end) && (source_end != origin)) {
        const float moved = is_forward ? (source_end - step) : (source_end + step);
        source_end = is_forward ? std::max(moved, origin) : std::min(moved, origin);
        step *= 2.0f;
    }
}

} // anonymous namespace

auto find_clip_local_time(const Animation_clip& clip, const float time) -> std::optional<float>
{
    if (!(time >= clip.start)) {
        return {};
    }
    // Compared as source times: an extended clip then reaches the time it was extended to, whatever its end time rounds to.
    const double source_in = static_cast<double>(clip.source_in);
    const double total     = get_source_length(clip) * static_cast<double>(clip.repeat_count);
    if (static_cast<float>(source_in + get_played_time(clip, time)) > static_cast<float>(source_in + total)) {
        return {};
    }
    return get_clip_local_time(clip, time);
}

auto get_clip_sequence_time(const Animation_clip& clip, const float local_time) -> float
{
    const double source_length = get_source_length(clip);
    const double repeat_time   = (clip.direction == Clip_direction::forward)
        ? (static_cast<double>(local_time) - static_cast<double>(clip.source_in))
        : (static_cast<double>(clip.source_out) - static_cast<double>(local_time));
    if (!(repeat_time > 0.0)) {
        return clip.start;
    }
    if ((clip.repeat_count == 1.0f) && (repeat_time >= source_length)) {
        return clip.get_end_time();
    }
    const double played = std::min(repeat_time, source_length);
    float        time   = static_cast<float>(static_cast<double>(clip.start) + (played / static_cast<double>(clip.speed)));
    if (clip.repeat_count == 1.0f) {
        return std::min(time, clip.get_end_time());
    }
    while ((time > clip.start) && (get_played_time(clip, time) >= source_length)) { // the seam plays the next repeat
        time = std::nextafter(time, clip.start);
    }
    return time;
}

auto find_extended_source_out(const Animation_clip& clip, const float time) -> std::optional<float>
{
    const std::shared_ptr<Animation> animation = clip.animation.lock();
    if (
        !animation ||
        (clip.direction != Clip_direction::forward) ||
        (clip.repeat_count != 1.0f) ||
        (clip.source_out != animation->get_last_time())
    ) {
        return {};
    }
    const float source_out = static_cast<float>(static_cast<double>(clip.source_in) + get_played_time(clip, time));
    return (source_out > clip.source_out) ? std::optional<float>{source_out} : std::optional<float>{};
}

auto split_clip(const Animation_clip& clip, const float time, Animation_clip& out_first, Animation_clip& out_second) -> std::string
{
    if (!(time > clip.start) || !(time < clip.get_end_time())) {
        return fmt::format("the clip plays from {:.3f} s to {:.3f} s; it is split between the two", clip.start, clip.get_end_time());
    }
    Animation_clip first {clip};
    Animation_clip second{clip};
    second.start = time;

    const bool   is_forward    = (clip.direction == Clip_direction::forward);
    const double source_length = get_source_length(clip);
    const double repeat_count  = static_cast<double>(clip.repeat_count);
    if (repeat_count == 1.0) {
        const float cut = get_clip_local_time(clip, time);
        (is_forward ? first.source_out : first.source_in)  = cut;
        (is_forward ? second.source_in : second.source_out) = cut;
    } else {
        constexpr double epsilon = 1.0e-4; // of one repeat
        const double     repeats = get_played_time(clip, time) / source_length;
        const double     whole   = std::round(repeats);
        const double     rest    = repeat_count - whole;
        if ((whole < 1.0) || (std::abs(repeats - whole) > epsilon) || !(rest > 0.0)) {
            return "the clip repeats; it is split where a repeat ends";
        }
        first.repeat_count = static_cast<float>(whole);
        if (rest >= 1.0) {
            second.repeat_count = static_cast<float>(rest);
        } else {
            second.repeat_count = 1.0f;
            if (is_forward) {
                second.source_out = static_cast<float>(static_cast<double>(clip.source_in) + (rest * source_length));
            } else {
                second.source_in = static_cast<float>(static_cast<double>(clip.source_out) - (rest * source_length));
            }
        }
    }
    fit_end_time(first,  time);
    fit_end_time(second, clip.get_end_time());
    out_first  = first;
    out_second = second;
    return {};
}

auto have_same_values(const Animation_clip& lhs, const Animation_clip& rhs) -> bool
{
    return
        (lhs.animation.lock() == rhs.animation.lock()) &&
        (lhs.name             == rhs.name            ) &&
        (lhs.track            == rhs.track           ) &&
        (lhs.start            == rhs.start           ) &&
        (lhs.source_in        == rhs.source_in       ) &&
        (lhs.source_out       == rhs.source_out      ) &&
        (lhs.speed            == rhs.speed           ) &&
        (lhs.direction        == rhs.direction       ) &&
        (lhs.repeat_count     == rhs.repeat_count    ) &&
        (lhs.before           == rhs.before          ) &&
        (lhs.after            == rhs.after           ) &&
        (lhs.muted            == rhs.muted           );
}

auto find_exclusion(
    const Animation_arrangement& arrangement,
    const std::size_t            clip_index,
    const Animation_clip&        placement,
    const std::size_t            other_index
) -> std::optional<Clip_conflict>
{
    const Animation_clip& other = arrangement.clips.at(other_index);
    if (other.track == placement.track) {
        return Clip_conflict{.clip_index = clip_index, .other_index = other_index};
    }
    const std::shared_ptr<Animation> animation       = placement.animation.lock();
    const std::shared_ptr<Animation> other_animation = other.animation.lock();
    if (!animation || !other_animation || is_muted(arrangement, placement) || is_muted(arrangement, other)) {
        return {};
    }
    const Animation_channel* const shared = find_shared_channel(*animation, *other_animation);
    if (shared == nullptr) {
        return {};
    }
    return Clip_conflict{.clip_index = clip_index, .other_index = other_index, .target = shared->target, .property = shared->property};
}

auto get_conflict_text(const Animation_arrangement& arrangement, const Animation_clip& placement, const Clip_conflict& conflict) -> std::string
{
    const std::string label       = get_clip_label(placement, conflict.clip_index);
    const std::string other_label = get_clip_label(arrangement.clips.at(conflict.other_index), conflict.other_index);
    if (conflict.property == nullptr) {
        return fmt::format("'{}' and '{}' overlap on track '{}'", label, other_label, arrangement.tracks.at(placement.track).name);
    }
    return fmt::format(
        "'{}' and '{}' overlap and both drive '{}' of '{}'",
        label, other_label,
        erhe::property::Property_registry::get().qualified_name(*conflict.target, *conflict.property),
        conflict.target->get_name()
    );
}

auto get_placement_refusal(const Animation_arrangement& arrangement, const std::size_t clip_index, const Animation_clip& placement) -> std::string
{
    const std::string_view value_refusal = get_clip_value_refusal(placement);
    if (!value_refusal.empty()) {
        return fmt::format("'{}': {}", get_clip_label(placement, clip_index), value_refusal);
    }
    if (placement.track >= arrangement.tracks.size()) {
        return fmt::format("'{}': the sequence has no track {}", get_clip_label(placement, clip_index), placement.track);
    }
    for (std::size_t i = 0, end = arrangement.clips.size(); i < end; ++i) {
        if ((i == clip_index) || !overlap_in_time(placement, arrangement.clips[i])) {
            continue;
        }
        const std::optional<Clip_conflict> conflict = find_exclusion(arrangement, clip_index, placement, i);
        if (conflict.has_value()) {
            return get_conflict_text(arrangement, placement, conflict.value());
        }
    }
    return {};
}

auto get_channel_placement_refusal(
    const Animation_arrangement& arrangement,
    const Animation&             animation,
    const erhe::Item_base&       target,
    const Dependency_property&   property
) -> std::string
{
    const auto drives = [&target, &property](const Animation& candidate) -> bool {
        return std::any_of(
            candidate.channels.begin(), candidate.channels.end(),
            [&target, &property](const Animation_channel& channel) -> bool {
                return (channel.target.get() == &target) && (channel.property == &property) && is_playing_channel(channel);
            }
        );
    };
    if (drives(animation)) {
        return {}; // has the channel already
    }
    for (std::size_t i = 0, end = arrangement.clips.size(); i < end; ++i) {
        const Animation_clip& clip = arrangement.clips[i];
        if ((clip.animation.lock().get() != &animation) || is_muted(arrangement, clip)) {
            continue;
        }
        for (std::size_t j = 0; j < end; ++j) {
            const Animation_clip&            other           = arrangement.clips[j];
            const std::shared_ptr<Animation> other_animation = other.animation.lock();
            if (
                (i != j) && other_animation && !is_muted(arrangement, other) && overlap_in_time(clip, other) &&
                ((other_animation.get() == &animation) || drives(*other_animation))
            ) {
                return fmt::format(
                    "'{}' and '{}' overlap and would both drive '{}' of '{}'",
                    get_clip_label(clip, i), get_clip_label(other, j),
                    erhe::property::Property_registry::get().qualified_name(target, property),
                    target.get_name()
                );
            }
        }
    }
    return {};
}

// Lanes

auto Animation_lanes::get_clips(const Animation_lane& lane) const -> std::span<const Animation_lane_clip>
{
    return std::span<const Animation_lane_clip>{clips}.subspan(lane.first_clip, lane.clip_count);
}

void build_animation_lanes(const Animation_arrangement& arrangement, Animation_lanes& out_lanes)
{
    class Entry
    {
    public:
        const Animation_channel* channel;
        float                    start;
        Animation_lane_clip      lane_clip;
        // Ids, not addresses: the lane order is the same on every run.
        [[nodiscard]] auto get_sort_key() const
        {
            return std::make_tuple(channel->target->get_id(), channel->property->get_index(), start, lane_clip.clip_index, lane_clip.channel_index);
        }
    };

    out_lanes.lanes.clear();
    out_lanes.clips.clear();

    std::vector<std::shared_ptr<Animation>> animations; // keeps the channels of the entries alive
    std::vector<Entry>                      entries;
    for (std::size_t clip_index = 0, clip_end = arrangement.clips.size(); clip_index < clip_end; ++clip_index) {
        const Animation_clip&            clip      = arrangement.clips[clip_index];
        const std::shared_ptr<Animation> animation = clip.animation.lock();
        if (!animation || is_muted(arrangement, clip)) {
            continue;
        }
        animations.push_back(animation);
        for (std::size_t channel_index = 0, channel_end = animation->channels.size(); channel_index < channel_end; ++channel_index) {
            const Animation_channel& channel = animation->channels[channel_index];
            if (is_playing_channel(channel)) {
                entries.push_back(Entry{.channel = &channel, .start = clip.start, .lane_clip = Animation_lane_clip{.clip_index = clip_index, .channel_index = channel_index}});
            }
        }
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& lhs, const Entry& rhs) -> bool { return lhs.get_sort_key() < rhs.get_sort_key(); });

    for (const Entry& entry : entries) {
        const bool same_lane =
            !out_lanes.lanes.empty() &&
            (out_lanes.lanes.back().target   == entry.channel->target) &&
            (out_lanes.lanes.back().property == entry.channel->property);
        if (!same_lane) {
            out_lanes.lanes.push_back(
                Animation_lane{
                    .target     = entry.channel->target,
                    .property   = entry.channel->property,
                    .first_clip = out_lanes.clips.size(),
                    .clip_count = 0
                }
            );
        } else if (out_lanes.clips.back().clip_index == entry.lane_clip.clip_index) {
            out_lanes.clips.back() = entry.lane_clip; // two channels on one property: the last one wins, as in Animation::apply()
            continue;
        }
        out_lanes.clips.push_back(entry.lane_clip);
        ++out_lanes.lanes.back().clip_count;
    }
}

// Animation_sequence

namespace {

constexpr std::string_view c_sequence_group = "Sequence";

} // anonymous namespace

const Property<float> Animation_sequence::frame_rate_property = Property<float>::register_property(
    "frame_rate", Animation_sequence::property_owner_type(),
    Property_metadata{.default_value = 30.0f, .ui = Property_ui{.min = 1.0f, .step = 1.0f, .group = c_sequence_group, .tooltip = "Frames per second for display and snapping; times are stored in seconds", .label = "Frame Rate"}},
    [](const Property_value& value) -> bool { return std::isfinite(std::get<float>(value)) && (std::get<float>(value) > 0.0f); }
);
const Property<float> Animation_sequence::end_time_property = Property<float>::register_property(
    "end_time", Animation_sequence::property_owner_type(),
    Property_metadata{.default_value = 0.0f, .ui = Property_ui{.min = 0.0f, .step = 0.01f, .group = c_sequence_group, .tooltip = "The sequence ends here or at the end of its last clip, whichever is later, in seconds", .label = "End Time"}},
    [](const Property_value& value) -> bool { return std::isfinite(std::get<float>(value)) && (std::get<float>(value) >= 0.0f); }
);
const Property<Sequence_loop> Animation_sequence::loop_property = Property<Sequence_loop>::register_property(
    "loop", Animation_sequence::property_owner_type(), c_sequence_loop_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Sequence_loop::once), .ui = Property_ui{.group = c_sequence_group, .tooltip = "At the end: stay on the last frame, or start again", .label = "Loop"}}
);

Animation_sequence::Animation_sequence(const std::string_view name)
    : Item{name}
{
}

Animation_sequence::Animation_sequence(const Animation_sequence& src)
    : Item         {src}
    , m_arrangement{src.m_arrangement}
{
    on_clips_replaced();
}

Animation_sequence& Animation_sequence::operator=(const Animation_sequence& src)
{
    if (this != &src) {
        Item::operator=(src);
        m_arrangement = src.m_arrangement;
        on_clips_replaced();
        on_arrangement_changed();
    }
    return *this;
}

Animation_sequence::~Animation_sequence() noexcept = default;

auto Animation_sequence::get_property_sub_object_count() const -> std::size_t
{
    return m_arrangement.clips.size();
}

auto Animation_sequence::get_property_sub_object(const std::size_t index) -> Dependency_object*
{
    return (index < m_arrangement.clips.size()) ? &m_arrangement.clips[index] : nullptr;
}

auto Animation_sequence::get_property_sub_object(const std::size_t index) const -> const Dependency_object*
{
    return (index < m_arrangement.clips.size()) ? &m_arrangement.clips[index] : nullptr;
}

auto Animation_sequence::get_property_sub_object_label(const std::size_t index) const -> std::string
{
    return (index < m_arrangement.clips.size()) ? get_clip_label(m_arrangement.clips[index], index) : std::string{};
}

auto Animation_sequence::get_end_time() const -> float
{
    float end_time = get_value(end_time_property);
    for (const Animation_clip& clip : m_arrangement.clips) {
        end_time = std::max(end_time, clip.get_end_time());
    }
    return end_time;
}

auto Animation_sequence::get_arrangement() const -> const Animation_arrangement&
{
    return m_arrangement;
}

auto Animation_sequence::set_arrangement(Animation_arrangement arrangement) -> std::string
{
    // Every clip has to name a track before one clip is compared with the others.
    for (std::size_t i = 0, end = arrangement.clips.size(); i < end; ++i) {
        if (arrangement.clips[i].track >= arrangement.tracks.size()) {
            return get_placement_refusal(arrangement, i, arrangement.clips[i]);
        }
    }
    for (std::size_t i = 0, end = arrangement.clips.size(); i < end; ++i) {
        std::string refusal = get_placement_refusal(arrangement, i, arrangement.clips[i]);
        if (!refusal.empty()) {
            return refusal;
        }
    }
    m_arrangement = std::move(arrangement);
    on_clips_replaced();
    on_arrangement_changed();
    return {};
}

auto Animation_sequence::set_accepted_arrangement(const Animation_arrangement& arrangement) -> std::vector<std::string>
{
    std::vector<std::string> refusals;
    Animation_arrangement    accepted{.tracks = arrangement.tracks, .clips = {}};
    for (const Animation_clip& clip : arrangement.clips) {
        std::string refusal = get_placement_refusal(accepted, accepted.clips.size(), clip);
        if (refusal.empty()) {
            accepted.clips.push_back(clip);
        } else {
            refusals.push_back(std::move(refusal));
        }
    }
    m_arrangement = std::move(accepted);
    on_clips_replaced();
    on_arrangement_changed();
    return refusals;
}

void Animation_sequence::set_arrangement_changed_callback(std::function<void()> callback)
{
    m_arrangement_changed = std::move(callback);
}

void Animation_sequence::on_arrangement_changed()
{
    if (m_arrangement_changed) {
        m_arrangement_changed();
    }
}

void Animation_sequence::on_clips_replaced()
{
    for (std::size_t i = 0, end = m_arrangement.clips.size(); i < end; ++i) {
        m_arrangement.clips[i].m_sequence = this;
        m_arrangement.clips[i].m_index    = i;
    }
    // A copied expression follows no source until it is resolved, and a later read would be what changes the clip.
    for (Animation_clip& clip : m_arrangement.clips) {
        clip.resolve_expressions();
    }
}

} // namespace erhe::scene
