#include "parity.hpp"

#include "erhe_bfxr/js_json.hpp"
#include "erhe_bfxr/synth_interfaces.hpp"
#include "erhe_bfxr/synth_registry.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <bit>
#include <limits>
#include <stdexcept>

namespace erhe::bfxr::test {

namespace {

[[nodiscard]] auto describe(const Parameter_value& value) -> std::string
{
    if (const double* const number = value.find_number(); number != nullptr) {
        return fmt::format("{} ({})", *number, to_hex_float(*number));
    }
    return js::stringify(value_to_json(value));
}

[[nodiscard]] auto is_same_number(const double expected, const double actual, const double relative_tolerance) -> bool
{
    if (js::is_nan(expected) || js::is_nan(actual)) {
        return js::is_nan(expected) && js::is_nan(actual);
    }
    return (expected == actual) || (js::abs(expected - actual) <= (relative_tolerance * js::max(js::abs(expected), js::abs(actual))));
}

[[nodiscard]] auto is_same_value(const Parameter_value& expected, const Parameter_value& actual, const double relative_tolerance) -> bool
{
    if ((expected.find_number() != nullptr) && (actual.find_number() != nullptr)) {
        return is_same_number(expected.as_number(), actual.as_number(), relative_tolerance);
    }
    const Transition* const a = expected.find_transition();
    const Transition* const b = actual.find_transition();
    if ((a != nullptr) && (b != nullptr)) {
        return
            is_same_number(a->start, b->start, relative_tolerance) &&
            is_same_number(a->end,   b->end,   relative_tolerance) &&
            (a->curve == b->curve);
    }
    return expected == actual;
}

// 0 (exact), except where Randomize or Mutate of Bfxr calls Math.pow
[[nodiscard]] auto get_parameter_tolerance(const Synth_definition& definition, const Golden_case& golden) -> double
{
    if (definition.name != "Bfxr") {
        return 0.0;
    }
    const bool uses_pow = std::ranges::any_of(
        golden.steps,
        [](const nlohmann::ordered_json& step) {
            // The random template can be Randomize or Mutate
            const std::string name = step.value("call", std::string{});
            return (name == "randomize_params") || (name == "mutate_params") || (name == "create_random_template");
        }
    );
    return uses_pow ? pow_tolerance : 0.0;
}

// The calls that only the editors of two synths make
[[nodiscard]] auto run_editor_call(Synth& synth, const std::string& name, const nlohmann::ordered_json& args, Random& math_random) -> bool
{
    if (IPhrase_synth* const phrase = synth.get_phrase_synth(); phrase != nullptr) {
        if ((name == "generate_phrase") && (args.at(0) == true)) {
            phrase->generate_fresh_phrase(math_random);
            return true;
        }
        if (name == "generate_instrument") {
            phrase->generate_instrument(args.at(0).get<double>(), math_random);
            return true;
        }
    }
    if (IMix_synth* const mix = synth.get_mix_synth(); mix != nullptr) {
        if (name == "set_generator") {
            mix->set_generator(args.at(0).get<int>(), args.at(1).get<std::string>(), args.at(2).get<std::string>(), math_random);
            return true;
        }
        if (name == "regenerate_source") {
            mix->regenerate_source(args.at(0).get<int>(), math_random);
            return true;
        }
        if (name == "regenerate_both") {
            mix->regenerate_both(math_random);
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto get_rms(const std::span<const float> samples) -> float
{
    double sum = 0.0;
    for (const float sample : samples) {
        const double square = static_cast<double>(sample) * static_cast<double>(sample);
        sum += square;
    }
    return js::fround(js::sqrt(sum / js::max(1.0, static_cast<double>(samples.size()))));
}

} // anonymous namespace

void Sample_statistics::add(const std::string& case_id, const std::span<const float> expected, const std::span<const float> actual)
{
    m_count += std::max(expected.size(), actual.size());
    for (std::size_t i = 0; i < std::min(expected.size(), actual.size()); ++i) {
        if (std::bit_cast<std::uint32_t>(expected[i]) == std::bit_cast<std::uint32_t>(actual[i])) {
            ++m_equal_count;
            continue;
        }
        const double difference = js::abs(static_cast<double>(expected[i]) - static_cast<double>(actual[i]));
        const double extent     = js::is_nan(difference) ? std::numeric_limits<double>::infinity() : difference;
        if (extent > m_largest) {
            m_largest      = extent;
            m_largest_case = case_id;
        }
    }
}

auto Sample_statistics::describe() const -> std::string
{
    const double share = (m_count > 0) ? ((100.0 * static_cast<double>(m_equal_count)) / static_cast<double>(m_count)) : 100.0;
    return fmt::format(
        "largest sample difference {:.3g}{}; {:.3f} % bit-equal, {} of {} samples differ",
        m_largest, m_largest_case.empty() ? std::string{} : (" in " + m_largest_case), share, m_count - m_equal_count, m_count
    );
}

namespace {

// Gives the template name when a step picks one
auto run_steps_on(Synth& synth, const nlohmann::ordered_json& steps, Random& math_random) -> std::optional<std::string>
{
    const Synth_definition&    definition = synth.get_definition();
    std::optional<std::string> template_name;
    for (const nlohmann::ordered_json& step : steps) {
        if (step.contains("set")) {
            const std::string                 name = step.at("set").get<std::string>();
            const Parameter_definition* const info = definition.find_parameter(name);
            if (info == nullptr) {
                throw std::runtime_error{definition.name + " has no parameter " + name};
            }
            synth.set_param(name, decode_parameter(*info, step.at("value")), Locks::ignore);
        } else if (step.contains("lock")) {
            for (const nlohmann::ordered_json& name : step.at("lock")) {
                synth.set_locked_param(name.get<std::string>(), true);
            }
        } else {
            const std::string            name = step.at("call").get<std::string>();
            const nlohmann::ordered_json args = step.value("args", nlohmann::ordered_json::array());
            if (name == "create_random_template") {
                template_name = synth.create_random_template(math_random);
            } else if ((name == "set_source") && (synth.get_mix_synth() != nullptr)) {
                // "Mix this sound": the steps of the other synth draw from the same stream
                const nlohmann::ordered_json& other = args.at(1);
                std::unique_ptr<Synth>        source;
                if (!other.is_null()) {
                    source = make_synth(other.at("synth").get<std::string>());
                    run_steps_on(*source, other.at("steps"), math_random);
                }
                synth.get_mix_synth()->set_source(args.at(0).get<int>(), source.get(), (args.size() > 2) ? args.at(2).get<std::string>() : std::string{});
            } else if (!run_editor_call(synth, name, args, math_random)) {
                if (!args.empty()) {
                    throw std::runtime_error{"the parity test cannot run the step " + step.dump()};
                }
                if (!synth.call_generator(name, math_random)) {
                    throw std::runtime_error{definition.name + " has no generator " + name + " (Synth::add_generator())"};
                }
            }
        }
    }
    return template_name;
}

} // anonymous namespace

auto run_steps(const Synth_definition& definition, const Golden_case& golden) -> Generated_case
{
    Generated_case result;
    Random         math_random{golden.seed};
    result.synth         = make_synth(definition.name);
    result.template_name = run_steps_on(*result.synth, golden.steps, math_random);
    result.draws         = math_random.get_draw_count();
    return result;
}

auto render_case(const Synth& synth, const Golden_case& golden) -> Rendered_case
{
    Random        math_random{golden.seed};
    Rendered_case result;
    result.samples = synth.render(math_random);
    result.draws   = math_random.get_draw_count();
    return result;
}

auto compare_params(const Params& expected, const Params& actual, const double relative_tolerance) -> std::optional<std::string>
{
    std::string text;
    int         count = 0;
    for (const Params::Entry& entry : expected) {
        const Parameter_value* const value = actual.find(entry.name);
        if ((value != nullptr) && is_same_value(entry.value, *value, relative_tolerance)) {
            continue;
        }
        ++count;
        if (count <= 4) {
            text += fmt::format("\n    {}: JavaScript {}, C++ {}", entry.name, describe(entry.value), (value != nullptr) ? describe(*value) : "nothing");
        }
    }
    if (count > 0) {
        return fmt::format("{} parameters differ:{}", count, text);
    }
    if (!std::ranges::equal(expected, actual, {}, &Params::Entry::name, &Params::Entry::name)) {
        return "the parameters are not the same ones in the same order";
    }
    return {};
}

auto compare_generated(const Synth_definition& definition, const Golden_case& golden, const Generated_case& actual) -> std::optional<std::string>
{
    std::string text;
    if (actual.draws != golden.generate_draws) {
        text += fmt::format("\n    random numbers drawn: JavaScript {}, C++ {}", golden.generate_draws, actual.draws);
    }
    if (actual.template_name != golden.template_name) {
        text += fmt::format("\n    template: JavaScript {}, C++ {}", golden.template_name.value_or("none"), actual.template_name.value_or("none"));
    }
    const std::optional<std::string> params = compare_params(golden.params, actual.synth->get_params(), get_parameter_tolerance(definition, golden));
    if (params.has_value()) {
        text += "\n    " + params.value();
    }
    if (text.empty()) {
        return {};
    }
    return text;
}

auto compare_samples(const std::span<const float> expected, const std::span<const float> actual) -> std::optional<std::string>
{
    std::string text;
    if (expected.size() != actual.size()) {
        text = fmt::format("length: JavaScript {}, C++ {}; ", expected.size(), actual.size());
    }
    const std::size_t count         = std::min(expected.size(), actual.size());
    std::size_t       differ_count  = 0;
    std::size_t       first         = 0;
    std::size_t       largest_index = 0;
    double            largest       = -1.0;
    for (std::size_t i = 0; i < count; ++i) {
        const double a = expected[i];
        const double b = actual[i];
        if ((a == b) || (js::is_nan(a) && js::is_nan(b))) {
            continue;
        }
        const double difference = js::abs(a - b);
        if (difference <= sample_tolerance) {
            continue;
        }
        if (differ_count == 0) {
            first = i;
        }
        ++differ_count;
        // A NaN on one side only is the largest difference
        const double extent = js::is_nan(difference) ? std::numeric_limits<double>::infinity() : difference;
        if (extent > largest) {
            largest       = extent;
            largest_index = i;
        }
    }
    if (differ_count > 0) {
        text += fmt::format(
            "{} of {} samples differ by more than {}; first at {}: JavaScript {:.9g}, C++ {:.9g}; largest difference {:.3g} at {}",
            differ_count, count, sample_tolerance, first, expected[first], actual[first], largest, largest_index
        );
    }
    if (text.empty()) {
        return {};
    }
    return text;
}

auto compare_fingerprint(const Golden_case& golden, const std::span<const float> actual) -> std::optional<std::string>
{
    if (actual.size() != golden.length) {
        return fmt::format("length: JavaScript {}, C++ {}", golden.length, actual.size());
    }
    if (actual.empty()) {
        return {};
    }
    const std::size_t sample_count = golden.samples.size();
    const std::size_t rms_count    = golden.rms.size();
    if ((sample_count == 0) || (rms_count == 0)) {
        return "the golden file has no samples";
    }
    std::vector<float> samples;
    for (std::size_t i = 0; i < sample_count; ++i) {
        samples.push_back(actual[(((2 * i) + 1) * actual.size()) / (2 * sample_count)]);
    }
    std::vector<float> rms;
    for (std::size_t i = 0; i < rms_count; ++i) {
        const std::size_t begin = (i * actual.size()) / rms_count;
        const std::size_t end   = ((i + 1) * actual.size()) / rms_count;
        rms.push_back(get_rms(actual.subspan(begin, end - begin)));
    }

    std::string text;
    if (const std::optional<std::string> difference = compare_samples(golden.samples, samples); difference.has_value()) {
        text += fmt::format("\n    {} samples in the middle of segments of {}: {}", sample_count, actual.size() / sample_count, difference.value());
    }
    if (const std::optional<std::string> difference = compare_samples(golden.rms, rms); difference.has_value()) {
        text += fmt::format("\n    RMS values of segments of {} samples: {}", actual.size() / rms_count, difference.value());
    }
    if (text.empty()) {
        return {};
    }
    return text;
}

} // namespace erhe::bfxr::test
