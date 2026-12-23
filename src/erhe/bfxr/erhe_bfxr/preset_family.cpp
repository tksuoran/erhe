#include "erhe_bfxr/preset_family.hpp"

#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/js_math.hpp"

#include "erhe_verify/verify.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace erhe::bfxr {

namespace {

[[nodiscard]] auto pick_index(const std::size_t size, Random& math_random) -> std::size_t
{
    return static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(size)));
}

[[nodiscard]] auto get_curve(const Params& params, const std::string_view name) -> const std::string*
{
    const Transition* const transition = params.find_transition(name);
    return (transition != nullptr) ? &transition->curve : nullptr;
}

[[nodiscard]] auto compatible(const Params& a, const Params& b) -> bool
{
    if (a.get_number("waveType") != b.get_number("waveType")) {
        return false;
    }
    if (a.get_number("waveTo") != b.get_number("waveTo")) {
        return false;
    }
    for (const std::string_view name : {"pitch", "tone", "vibrato", "level", "morph"}) {
        const std::string* const a_curve = get_curve(a, name);
        const std::string* const b_curve = get_curve(b, name);
        if ((a_curve != nullptr) && (b_curve != nullptr) && (*a_curve != *b_curve)) {
            return false;
        }
    }
    return true;
}

// set() of PresetFamily.constrain()
void set_limit(Params& params, const Preset_limit& limit)
{
    const auto apply = [&limit](const double x) -> double {
        return js::max(limit.low, js::min(limit.high, x));
    };
    if (limit.field.empty()) {
        params.set(limit.name, limit.is_range ? Parameter_value{apply(params.get_number(limit.name))} : limit.value);
        return;
    }
    const Transition* const current    = params.find_transition(limit.name);
    Transition              transition = (current != nullptr) ? *current : Transition{};
    if (limit.field == "curve") {
        const std::string* const curve = limit.value.find_text();
        ERHE_VERIFY(curve != nullptr);
        transition.curve = *curve;
    } else {
        double& side = (limit.field == "start") ? transition.start : transition.end;
        side = limit.is_range ? apply(side) : limit.value.as_number();
    }
    params.set(limit.name, std::move(transition));
}

void constrain(Params& params, const Preset_family& family)
{
    for (const Preset_limit& limit : family.limits) {
        set_limit(params, limit);
    }
    for (const Preset_interval& interval : family.intervals) {
        const Transition* const current = params.find_transition(interval.name);
        ERHE_VERIFY(current != nullptr);
        Transition row = *current;
        row.end = row.start + js::max(interval.low, js::min(interval.high, row.end - row.start));
        params.set(interval.name, std::move(row));
        for (const Preset_limit& limit : family.limits) {
            // The JavaScript tests the limit for truth, so an end fixed at 0 is not applied again
            if ((limit.name == interval.name) && (limit.field == "end") && (limit.is_range || (limit.value.as_number() != 0.0))) {
                set_limit(params, limit);
            }
        }
    }
}

} // anonymous namespace

auto Preset_family::sample(Random& math_random) const -> Params
{
    ERHE_VERIFY(!exemplars.empty());
    const Params& anchor = exemplars[pick_index(exemplars.size(), math_random)];
    Params        p      = anchor;

    std::vector<const Params*> partners;
    for (const Params& candidate : exemplars) {
        if ((&candidate != &anchor) && compatible(anchor, candidate)) {
            partners.push_back(&candidate);
        }
    }
    if (!partners.empty()) {
        const Params& partner = *partners[pick_index(partners.size(), math_random)];
        const double  amount  = math_random() * 0.3;
        for (const Params::Entry& entry : anchor) {
            if ((entry.name == "masterVolume") || (entry.name == "waveType")) {
                continue;
            }
            const Parameter_value* const other = partner.find(entry.name);
            if (other == nullptr) {
                continue;
            }
            const double* const     number     = entry.value.find_number();
            const Transition* const transition = entry.value.find_transition();
            if ((number != nullptr) && (other->find_number() != nullptr)) {
                p.set(entry.name, *number + ((*other->find_number() - *number) * amount));
            } else if ((transition != nullptr) && (other->find_transition() != nullptr)) {
                // Keep the anchor's curve; its discrete trajectory is part of its identity
                const Transition& target = *other->find_transition();
                Transition        value  = *transition;
                value.start += (target.start - value.start) * amount;
                value.end   += (target.end   - value.end  ) * amount;
                p.set(entry.name, std::move(value));
            }
        }
    }
    const auto offset = [&math_random](const double extent) -> double { return (math_random() - 0.5) * extent; };
    const auto clamp  = [](const double value) -> double { return js::max(0.0, js::min(1.0, value)); };

    const double time = 0.85 + (math_random() * 0.3);
    for (const std::string_view parameter_name : {"duration", "attack", "release"}) {
        if (p.contains(parameter_name)) {
            p.set(parameter_name, p.get_number(parameter_name) * time);
        }
    }
    constexpr std::array<std::pair<std::string_view, double>, 5> standard_extents{{
        {"pitch", 0.07}, {"tone", 0.1}, {"vibrato", 0.1}, {"level", 0.1}, {"morph", 0.06}
    }};
    for (const auto& [parameter_name, standard_extent] : standard_extents) {
        const Transition* const current = p.find_transition(parameter_name);
        if (current == nullptr) {
            continue;
        }
        const double* const given  = variation.find(parameter_name);
        const double        extent = (given != nullptr) ? *given : standard_extent;
        const double        shift  = offset(extent);
        Transition          value  = *current;
        value.start = clamp(value.start + shift);
        value.end   = clamp(value.end   + shift);
        p.set(parameter_name, std::move(value));
    }
    for (const std::string_view parameter_name : {"resonance", "echo"}) {
        if (p.contains(parameter_name)) {
            // Even a little echo adds a long tail to a dry click or static fleck
            const bool is_dry = (parameter_name == "echo") && (anchor.get_number("echo") == 0.0);
            p.set(parameter_name, is_dry ? 0.0 : clamp(p.get_number(parameter_name) + offset(0.08)));
        }
    }
    constrain(p, *this);
    return p;
}

auto load_preset_families(const nlohmann::ordered_json& families) -> std::vector<Preset_family>
{
    std::vector<Preset_family> result;
    for (const nlohmann::ordered_json& json : families) {
        Preset_family& family = result.emplace_back();
        family.id   = json.at("id"  ).get<std::string>();
        family.name = json.at("name").get<std::string>();
        for (const auto& [path, value] : json.at("limits").items()) {
            Preset_limit&     limit = family.limits.emplace_back();
            const std::size_t dot   = path.find('.');
            limit.name     = path.substr(0, dot);
            limit.field    = (dot != std::string::npos) ? path.substr(dot + 1) : std::string{};
            limit.is_range = value.is_array();
            if (limit.is_range) {
                limit.low  = value.at(0).get<double>();
                limit.high = value.at(1).get<double>();
            } else {
                limit.value = value_from_json(value);
            }
        }
        for (const auto& [name, range] : json.at("intervals").items()) {
            family.intervals.push_back(Preset_interval{.name = name, .low = range.at(0).get<double>(), .high = range.at(1).get<double>()});
        }
        if (json.contains("variation")) {
            for (const auto& [name, extent] : json.at("variation").items()) {
                family.variation.set(name, extent.get<double>());
            }
        }
        for (const nlohmann::ordered_json& exemplar : json.at("exemplars")) {
            family.exemplars.push_back(params_from_json(exemplar));
        }
    }
    return result;
}

} // namespace erhe::bfxr
