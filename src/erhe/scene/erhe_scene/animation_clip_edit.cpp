#include "erhe_scene/animation_clip_edit.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace erhe::scene {

namespace {

constexpr float c_infinity = std::numeric_limits<float>::infinity();

[[nodiscard]] auto get_next_up(const float value) -> float
{
    return std::nextafter(value, c_infinity);
}

// Deltas at which a moving clip overlaps another one; the ends are free but for rounding.
class Blocked_span
{
public:
    double low {0.0};
    double high{0.0};
};

class Clip_group
{
public:
    class Member
    {
    public:
        std::size_t index{0};
        std::size_t track{0};
        float       start{0.0f};
    };

    Clip_group(Animation_arrangement& arrangement, const std::span<const std::size_t> clips)
        : m_arrangement{arrangement}
    {
        for (const std::size_t index : clips) {
            const Animation_clip& clip = arrangement.clips.at(index);
            m_members.push_back(Member{.index = index, .track = clip.track, .start = clip.start});
        }
        std::sort(m_members.begin(), m_members.end(), [](const Member& lhs, const Member& rhs) -> bool { return lhs.start < rhs.start; });
    }

    [[nodiscard]] auto get_first_start() const -> double
    {
        return static_cast<double>(m_members.front().start);
    }

    [[nodiscard]] auto clamp_track_delta(const std::ptrdiff_t delta) const -> std::ptrdiff_t
    {
        const auto [lowest, highest] = std::minmax_element(
            m_members.begin(), m_members.end(), [](const Member& lhs, const Member& rhs) -> bool { return lhs.track < rhs.track; }
        );
        const std::ptrdiff_t min_delta = -static_cast<std::ptrdiff_t>(lowest->track);
        const std::ptrdiff_t max_delta = static_cast<std::ptrdiff_t>(m_arrangement.tracks.size()) - 1 - static_cast<std::ptrdiff_t>(highest->track);
        return std::clamp(delta, min_delta, max_delta);
    }

    // Puts the members on their tracks at their own times and collects who may not overlap whom.
    void set_track_delta(const std::ptrdiff_t delta)
    {
        m_inside.clear();
        m_outside.clear();
        for (const Member& member : m_members) {
            Animation_clip& clip = m_arrangement.clips[member.index];
            clip.track = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(member.track) + delta);
            clip.start = member.start;
        }
        for (const Member& member : m_members) {
            for (std::size_t other = 0, end = m_arrangement.clips.size(); other < end; ++other) {
                if (other == member.index) {
                    continue;
                }
                std::optional<Clip_conflict> exclusion = find_exclusion(m_arrangement, member.index, m_arrangement.clips[member.index], other);
                if (exclusion.has_value()) {
                    (is_member(other) ? m_inside : m_outside).push_back(std::move(exclusion.value()));
                }
            }
        }
    }

    // Returns what the members overlap there; they are left at that place.
    [[nodiscard]] auto find_conflict_at(const double delta) -> std::optional<Clip_conflict>
    {
        for (const Member& member : m_members) {
            m_arrangement.clips[member.index].start = std::max(0.0f, static_cast<float>(static_cast<double>(member.start) + delta));
        }
        // Members that touched may overlap by a rounding: the later one starts where the earlier one ends.
        for (const Member& member : m_members) {
            Animation_clip& clip = m_arrangement.clips[member.index];
            for (const Clip_conflict& exclusion : m_inside) {
                const Animation_clip& other = m_arrangement.clips[exclusion.other_index];
                if ((exclusion.clip_index == member.index) && (get_start(exclusion.other_index) < member.start) && overlap_in_time(clip, other)) {
                    if ((other.get_end_time() - clip.start) > (4.0f * (get_next_up(other.get_end_time()) - other.get_end_time()))) {
                        return exclusion;
                    }
                    clip.start = other.get_end_time();
                }
            }
        }
        for (const std::vector<Clip_conflict>* const exclusions : {&m_inside, &m_outside}) {
            for (const Clip_conflict& exclusion : *exclusions) {
                if (overlap_in_time(m_arrangement.clips[exclusion.clip_index], m_arrangement.clips[exclusion.other_index])) {
                    return exclusion;
                }
            }
        }
        return {};
    }

    // Moves to the free place nearest to delta; returns the delta it took.
    [[nodiscard]] auto move_to_free_place(const double delta) -> std::optional<double>
    {
        std::vector<Blocked_span> blocked;
        for (const Clip_conflict& exclusion : m_outside) {
            const Animation_clip& other  = m_arrangement.clips[exclusion.other_index];
            const double          start  = static_cast<double>(get_start(exclusion.clip_index));
            const double          length = static_cast<double>(m_arrangement.clips[exclusion.clip_index].get_length());
            blocked.push_back(Blocked_span{.low = static_cast<double>(other.start) - length - start, .high = static_cast<double>(other.get_end_time()) - start});
        }
        std::sort(blocked.begin(), blocked.end(), [](const Blocked_span& lhs, const Blocked_span& rhs) -> bool { return lhs.low < rhs.low; });

        class Candidate
        {
        public:
            double delta    {0.0};
            double direction{0.0}; // out of the span it ends
        };
        std::vector<Candidate> candidates;
        for (std::size_t i = 0, end = blocked.size(); i < end;) {
            const double low  = blocked[i].low;
            double       high = blocked[i].high;
            for (++i; (i < end) && (blocked[i].low < high); ++i) {
                high = std::max(high, blocked[i].high);
            }
            candidates.push_back(Candidate{.delta = low,  .direction = -1.0});
            candidates.push_back(Candidate{.delta = high, .direction =  1.0});
        }
        std::sort(
            candidates.begin(), candidates.end(),
            [delta](const Candidate& lhs, const Candidate& rhs) -> bool { return std::abs(lhs.delta - delta) < std::abs(rhs.delta - delta); }
        );

        for (const Candidate& candidate : candidates) {
            float latest = 1.0f;
            for (const Member& member : m_members) {
                const double end = static_cast<double>(member.start) + candidate.delta + static_cast<double>(m_arrangement.clips[member.index].get_length());
                latest = std::max(latest, std::abs(static_cast<float>(end)));
            }
            const double rounding = static_cast<double>(get_next_up(latest) - latest);
            for (const double steps : {0.0, 1.0, 2.0, 4.0, 8.0}) {
                const double nudged = candidate.delta + (candidate.direction * steps * rounding);
                if (((get_first_start() + nudged) >= 0.0) && !find_conflict_at(nudged).has_value()) {
                    return nudged;
                }
            }
        }
        return {};
    }

private:
    [[nodiscard]] auto is_member(const std::size_t index) const -> bool
    {
        return std::any_of(m_members.begin(), m_members.end(), [index](const Member& member) -> bool { return member.index == index; });
    }
    [[nodiscard]] auto get_start(const std::size_t index) const -> float
    {
        return std::find_if(m_members.begin(), m_members.end(), [index](const Member& member) -> bool { return member.index == index; })->start;
    }

    Animation_arrangement&     m_arrangement;
    std::vector<Member>        m_members; // by start
    std::vector<Clip_conflict> m_inside;  // between two members
    std::vector<Clip_conflict> m_outside; // between a member and a clip that stays
};

[[nodiscard]] auto get_source_length(const Animation_clip& clip) -> double
{
    return static_cast<double>(clip.source_out) - static_cast<double>(clip.source_in);
}

// Moves one end of the source range towards the other until the rounded end of the clip is not past max_end.
void fit_end(Animation_clip& clip, float Animation_clip::* const member, const float max_end)
{
    const bool  is_in  = (member == &Animation_clip::source_in);
    const float origin = is_in ? clip.source_out : clip.source_in;
    float       step   = std::abs(std::nextafter(clip.*member, origin) - (clip.*member));
    while ((clip.get_end_time() > max_end) && (clip.*member != origin)) {
        clip.*member = is_in ? std::min(clip.*member + step, origin) : std::max(clip.*member - step, origin);
        step *= 2.0f;
    }
}

// The end of the source range that plays at the edge, and its sign: 1 when a later edge means a later source time.
class Source_edge
{
public:
    Source_edge(const Animation_clip& clip, const Clip_edge edge)
        : is_forward{clip.direction == Clip_direction::forward}
        , member    {((edge == Clip_edge::start) == is_forward) ? &Animation_clip::source_in : &Animation_clip::source_out}
        , sign      {is_forward ? 1.0 : -1.0}
        , limit     {clip.*member}
    {
        // A clip already longer than its animation may come back to where it was.
        const std::shared_ptr<Animation> animation = clip.animation.lock();
        if (animation && (animation->get_first_time() <= animation->get_last_time())) {
            limit = (member == &Animation_clip::source_in) ? std::min(limit, animation->get_first_time()) : std::max(limit, animation->get_last_time());
        }
    }

    bool                    is_forward;
    float Animation_clip::* member;
    double                  sign;
    float                   limit; // the last key on that side
};

// Both edges of a clip that plays its source range once.
[[nodiscard]] auto trim_single(const Animation_clip& from, const Free_time_range& free, const Clip_edge edge, const float time, const float min_length) -> Clip_edge_edit
{
    Clip_edge_edit    result{.clip = from};
    Animation_clip&   clip   = result.clip;
    const Source_edge source{from, edge};
    const double      start  = static_cast<double>(from.start);
    const double      end    = static_cast<double>(from.get_end_time());
    const double      speed  = static_cast<double>(from.speed);
    const double      rest   = std::abs(static_cast<double>(source.limit) - static_cast<double>(from.*source.member)) / speed; // the animation has beyond the edge
    const double      asked  = static_cast<double>(time);

    if (edge == Clip_edge::end) {
        const double source_end = end + rest;
        double       new_end    = std::max(asked, start + static_cast<double>(min_length));
        if ((new_end > static_cast<double>(free.end)) && (source_end > static_cast<double>(free.end))) {
            new_end         = static_cast<double>(free.end);
            result.conflict = free.after;
        } else if (new_end >= source_end) {
            result.is_at_source_end = (new_end > source_end);
            clip.*source.member     = source.limit;
            fit_end(clip, source.member, free.end);
            return result;
        }
        const double origin = static_cast<double>(source.is_forward ? from.source_in : from.source_out);
        clip.*source.member = static_cast<float>(origin + (source.sign * (new_end - start) * speed));
    } else {
        const double source_start = start - rest;
        const double lowest       = std::max(0.0, static_cast<double>(free.begin));
        double       new_start    = std::min(asked, end - static_cast<double>(min_length));
        if ((new_start < lowest) && (source_start < lowest)) {
            new_start = lowest;
            if (free.begin > 0.0f) {
                result.conflict = free.before;
            }
        } else if (new_start <= source_start) {
            result.is_at_source_end = (new_start < source_start);
            clip.*source.member     = source.limit;
            clip.start              = std::max(static_cast<float>(source_start), static_cast<float>(lowest));
            fit_end(clip, source.member, free.end);
            return result;
        }
        clip.*source.member = static_cast<float>(static_cast<double>(from.*source.member) + (source.sign * (new_start - start) * speed));
        clip.start          = static_cast<float>(new_start);
    }
    if (clip.source_in > clip.source_out) {
        clip.*source.member = (source.member == &Animation_clip::source_in) ? clip.source_out : clip.source_in;
    }
    fit_end(clip, source.member, free.end);
    return result;
}

[[nodiscard]] auto trim_repeated_end(const Animation_clip& from, const Free_time_range& free, const float time, const float min_length) -> Clip_edge_edit
{
    constexpr double epsilon = 1.0e-4; // of one repeat, as split_clip() takes
    Clip_edge_edit   result{.clip = from};
    const double     start   = static_cast<double>(from.start);
    double           new_end = std::max(static_cast<double>(time), start + static_cast<double>(min_length));
    if (new_end > static_cast<double>(free.end)) {
        new_end         = static_cast<double>(free.end);
        result.conflict = free.after;
    }
    const double source_length = get_source_length(from);
    const double played        = (new_end - start) * static_cast<double>(from.speed);
    const double repeats       = played / source_length;
    const double whole         = std::round(repeats);
    const bool   is_whole      = (whole >= 1.0) && (std::abs(repeats - whole) <= epsilon);
    const Source_edge source{from, Clip_edge::end};
    if (is_whole || (repeats > 1.0)) {
        result.clip.repeat_count = static_cast<float>(is_whole ? whole : repeats);
    } else {
        const double origin = static_cast<double>(source.is_forward ? from.source_in : from.source_out);
        result.clip.repeat_count   = 1.0f;
        result.clip.*source.member = static_cast<float>(origin + (source.sign * played));
    }
    fit_end(result.clip, source.member, free.end);
    return result;
}

[[nodiscard]] auto trim_repeated_start(const Animation_clip& from, const Free_time_range& free, const float time, const float min_length) -> Clip_edge_edit
{
    Clip_edge_edit unchanged{.clip = from};
    const double   start       = static_cast<double>(from.start);
    const double   repeat      = get_source_length(from) / static_cast<double>(from.speed); // sequence seconds of one
    const double   last_repeat = std::ceil(static_cast<double>(from.repeat_count)) - 1.0;
    const double   asked       = (static_cast<double>(time) - start) / repeat;

    // What a split leaves behind the cut.
    const auto cut = [&from, start, repeat](const double repeats) -> std::optional<Animation_clip> {
        Animation_clip first;
        Animation_clip second;
        return split_clip(from, static_cast<float>(start + (repeats * repeat)), first, second).empty() ? std::optional<Animation_clip>{second} : std::nullopt;
    };
    if (asked > last_repeat) {
        const std::optional<Animation_clip> last = cut(last_repeat);
        return last.has_value() ? trim_single(last.value(), free, Clip_edge::start, time, min_length) : unchanged;
    }

    constexpr double epsilon = 1.0e-6;
    const double     lowest  = std::ceil(((std::max(0.0, static_cast<double>(free.begin)) - start) / repeat) - epsilon); // repeats there is room for
    double           repeats = std::round(asked);
    if (repeats < lowest) {
        repeats = lowest;
        if (free.before.has_value()) {
            unchanged.conflict = free.before;
        }
    }
    if (repeats == 0.0) {
        return unchanged;
    }
    Clip_edge_edit result{.clip = from, .conflict = unchanged.conflict};
    if (repeats > 0.0) {
        result.clip = cut(repeats).value_or(from);
    } else {
        result.clip.start        = std::max({0.0f, free.begin, static_cast<float>(start + (repeats * repeat))});
        result.clip.repeat_count = static_cast<float>(static_cast<double>(from.repeat_count) - repeats);
    }
    fit_end(result.clip, Source_edge{from, Clip_edge::end}.member, free.end);
    return result;
}

void set_refusal(const Animation_arrangement& arrangement, const std::size_t clip_index, Clip_edge_edit& edit)
{
    if (edit.conflict.has_value()) {
        edit.refusal = get_conflict_text(arrangement, arrangement.clips[clip_index], edit.conflict.value());
    }
}

[[nodiscard]] auto get_edge_time(const Animation_clip& clip, const Clip_edge edge) -> float
{
    return (edge == Clip_edge::start) ? clip.start : clip.get_end_time();
}

} // anonymous namespace

auto get_free_time_range(const Animation_arrangement& arrangement, const std::size_t clip_index) -> Free_time_range
{
    const Animation_clip& clip = arrangement.clips.at(clip_index);
    Free_time_range       range{.begin = 0.0f, .end = c_infinity, .before = {}, .after = {}};
    for (std::size_t i = 0, end = arrangement.clips.size(); i < end; ++i) {
        if (i == clip_index) {
            continue;
        }
        const Animation_clip& other     = arrangement.clips[i];
        const bool            is_before = other.start < clip.start;
        const float           limit     = is_before ? std::max(other.get_end_time(), get_next_up(other.start)) : other.start; // not at the start of a clip without length
        if (is_before ? (limit < range.begin) : (limit >= range.end)) {
            continue;
        }
        std::optional<Clip_conflict> exclusion = find_exclusion(arrangement, clip_index, clip, i);
        if (exclusion.has_value()) {
            (is_before ? range.begin  : range.end)   = limit;
            (is_before ? range.before : range.after) = std::move(exclusion);
        }
    }
    return range;
}

auto move_clips(Animation_arrangement& arrangement, const std::span<const std::size_t> clips, const double time_delta, const std::ptrdiff_t track_delta) -> Clip_move
{
    Clip_move result;
    if (clips.empty()) {
        return result;
    }
    Clip_group   group{arrangement, clips};
    const double asked = std::max(time_delta, -group.get_first_start());
    for (std::ptrdiff_t tracks = group.clamp_track_delta(track_delta); ; tracks += (tracks > 0) ? -1 : 1) {
        group.set_track_delta(tracks);
        std::optional<Clip_conflict> conflict = group.find_conflict_at(asked);
        if (conflict.has_value() && !result.conflict.has_value()) {
            result.refusal  = get_conflict_text(arrangement, arrangement.clips[conflict.value().clip_index], conflict.value());
            result.conflict = conflict;
        }
        const std::optional<double> taken = conflict.has_value() ? group.move_to_free_place(asked) : std::optional<double>{asked};
        if (taken.has_value()) {
            result.time_delta  = taken.value();
            result.track_delta = tracks;
            return result;
        }
        if (tracks == 0) { // two of the clips overlap where they are: they stay
            static_cast<void>(group.find_conflict_at(0.0));
            return result;
        }
    }
}

auto trim_clip(const Animation_arrangement& arrangement, const std::size_t clip_index, const Clip_edge edge, const float time, const float min_length) -> Clip_edge_edit
{
    const Animation_clip& from = arrangement.clips.at(clip_index);
    if (time == get_edge_time(from, edge)) {
        return Clip_edge_edit{.clip = from}; // to the bit
    }
    const Free_time_range free        = get_free_time_range(arrangement, clip_index);
    const float           length      = std::min(min_length, from.get_length());
    const bool            is_repeated = (from.repeat_count > 1.0f) && (get_source_length(from) > 0.0);
    Clip_edge_edit        result      =
        !is_repeated               ? trim_single        (from, free, edge, time, length) :
        (edge == Clip_edge::start) ? trim_repeated_start(from, free,       time, length) :
                                     trim_repeated_end  (from, free,       time, length);
    set_refusal(arrangement, clip_index, result);
    return result;
}

auto retime_clip(const Animation_arrangement& arrangement, const std::size_t clip_index, const Clip_edge edge, const float time, const float min_length) -> Clip_edge_edit
{
    const Animation_clip& from = arrangement.clips.at(clip_index);
    Clip_edge_edit        result{.clip = from};
    if (time == get_edge_time(from, edge)) {
        return result;
    }
    const double played = get_source_length(from) * static_cast<double>(from.repeat_count);
    if (!(played > 0.0)) {
        result.refusal = "a clip without length plays the same at every speed";
        return result;
    }
    const Free_time_range free   = get_free_time_range(arrangement, clip_index);
    const double          length = static_cast<double>(std::min(min_length, from.get_length()));
    double                start  = static_cast<double>(from.start);
    double                end    = static_cast<double>(from.get_end_time());
    if (edge == Clip_edge::end) {
        end = std::max(static_cast<double>(time), start + length);
        if (end > static_cast<double>(free.end)) {
            end             = static_cast<double>(free.end);
            result.conflict = free.after;
        }
    } else {
        start = std::min(static_cast<double>(time), end - length);
        if (start < static_cast<double>(free.begin)) {
            start           = static_cast<double>(free.begin);
            result.conflict = free.before;
        }
    }
    result.clip.start = static_cast<float>(start);
    result.clip.speed = static_cast<float>(played / (end - start));
    for (float step = get_next_up(result.clip.speed) - result.clip.speed; result.clip.get_end_time() > free.end; step *= 2.0f) {
        result.clip.speed += step;
    }
    set_refusal(arrangement, clip_index, result);
    return result;
}

} // namespace erhe::scene
