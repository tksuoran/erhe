#include "erhe_bfxr/synth.hpp"

#include "erhe_bfxr/bfxr_log.hpp"
#include "erhe_bfxr/js_json.hpp"

#include "erhe_verify/verify.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <utility>

namespace erhe::bfxr {

Synth::Synth(const std::string_view name)
    : m_definition{get_definitions().get_synth(name)}
    , m_params    {default_params()}
{
    for (const Parameter_definition& info : m_definition.parameters) {
        m_locked_params.set(info.name, false);
    }
    for (const std::string& permalocked : m_definition.permalocked) {
        m_locked_params.set(permalocked, true);
    }
}

Synth::~Synth() noexcept = default;

auto Synth::is_ported() const -> bool
{
    return true;
}

void Synth::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    const Parameter_definition* const info = get_param_info(name);
    if ((info == nullptr) || !m_params.contains(name)) {
        log_synth->error("{}: could not set parameter (not found): {}", get_name(), name);
        return;
    }
    if ((locks == Locks::respect) && is_lock_set(name)) {
        return;
    }
    switch (info->type) {
        case Parameter_type::text: {
            const std::string* const text = value.find_text();
            write_param(name, (text != nullptr) ? Parameter_value{js::slice(*text, info->max_length)} : info->default_value);
            break;
        }
        case Parameter_type::transition: {
            const Transition* const given = value.find_transition();
            const Transition        input = (given != nullptr) ? *given : Transition{.start = value.as_number(), .end = js::nan, .curve = {}};
            const Transition&       other = *info->default_value.find_transition();
            const auto endpoint = [info](const double x, const double fallback) -> double {
                return js::is_finite(x) ? js::clamp(x, info->min, info->max) : fallback;
            };
            const bool has_curve = std::ranges::find(info->curves, input.curve) != info->curves.end();
            write_param(
                name,
                Transition{
                    .start = endpoint(input.start, other.start),
                    .end   = endpoint(input.end,   other.end),
                    .curve = has_curve ? input.curve : other.curve
                }
            );
            break;
        }
        case Parameter_type::button_select: {
            const double number    = value.as_number();
            const bool   is_choice = std::ranges::find(info->choices, number, &Parameter_choice::value) != info->choices.end();
            write_param(name, is_choice ? Parameter_value{number} : info->default_value);
            break;
        }
        case Parameter_type::range: {
            const double number = value.as_number();
            write_param(name, js::is_finite(number) ? Parameter_value{js::clamp(number, info->min, info->max)} : info->default_value);
            break;
        }
    }
}

void Synth::apply_params(const Params& params, const Locks locks)
{
    for (const Params::Entry& entry : params) {
        if ((locks == Locks::respect) && locked_param(entry.name)) {
            continue;
        }
        const Parameter_definition* const info = m_definition.find_parameter(entry.name);
        if ((info != nullptr) && (info->type == Parameter_type::transition)) {
            set_param(entry.name, entry.value, Locks::ignore);
        } else {
            write_param(entry.name, entry.value);
        }
    }
    m_sound_params.reset();
}

auto Synth::accepts_unknown_params() const -> bool
{
    return true;
}

void Synth::reset_params(const Locks locks)
{
    apply_params(default_params(), locks);
}

void Synth::set_params(Params params)
{
    m_params = std::move(params);
}

void Synth::sanitize_params(const Params& params)
{
    if (accepts_unknown_params()) {
        Params known;
        for (const Parameter_definition& info : m_definition.parameters) {
            if (const Parameter_value* const value = params.find(info.name); value != nullptr) {
                known.set(info.name, *value);
            }
        }
        apply_params(known, Locks::ignore);
    } else {
        // Migrations read former parameters
        apply_params(params, Locks::ignore);
    }
    const Params migrated = m_params;
    m_params = default_params();
    // Texts come last: other parameters can replace the phrase of Jinglr
    for (const bool is_text : {false, true}) {
        for (const Parameter_definition& info : m_definition.parameters) {
            if ((info.type == Parameter_type::text) == is_text) {
                set_param(info.name, *migrated.find(info.name), Locks::ignore);
            }
        }
    }
}

void Synth::lerp_params(const Params& params, const double amount)
{
    for (const Params::Entry& entry : params) {
        const Parameter_definition* const info = get_param_info(entry.name);
        if ((info == nullptr) || (info->type != Parameter_type::range)) {
            continue;
        }
        const double value = get_number(entry.name);
        set_param(entry.name, value + ((entry.value.as_number() - value) * amount), Locks::respect);
    }
}

void Synth::randomize_params(Random& math_random)
{
    reset_params(Locks::respect);
    for (const Parameter_definition& info : m_definition.parameters) {
        if (info.type == Parameter_type::text) {
            continue;
        }
        const double extent = info.max - info.min;
        double       value  = (math_random() * extent) + info.min;
        if (info.type == Parameter_type::transition) {
            const double      end   = (math_random() * extent) + info.min;
            const std::size_t curve = static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(info.curves.size())));
            set_param(info.name, Transition{.start = value, .end = end, .curve = info.curves[curve]}, Locks::respect);
            continue;
        }
        if (info.type == Parameter_type::button_select) {
            value = js::floor(value);
            if (value >= info.max) {
                value = info.max - 1.0;
            }
        }
        set_param(info.name, value, Locks::respect);
    }
}

void Synth::mutate_params(Random& math_random)
{
    for (const Parameter_definition& info : m_definition.parameters) {
        if (math_random() < 0.5) {
            continue;
        }
        const double extent = info.max - info.min;
        const auto   delta  = [&math_random, extent]() -> double { return (math_random() - 0.5) * 0.1 * extent; };
        if (info.type == Parameter_type::transition) {
            Transition value = *m_params.find_transition(info.name);
            value.start = value.start + delta();
            value.end   = value.end   + delta();
            set_param(info.name, value, Locks::respect);
        } else if (info.type == Parameter_type::range) {
            const double diff = delta();
            set_param(info.name, get_number(info.name) + diff, Locks::respect);
        }
    }
}

auto Synth::create_random_template(Random& math_random) -> std::string
{
    reset_params(Locks::ignore);
    const std::vector<Template_definition>& templates = m_definition.templates;
    const Template_definition& picked = templates[static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(templates.size())))];
    call_generator(picked.generator, math_random);
    return picked.file_name;
}

auto Synth::has_generator(const std::string_view name) const -> bool
{
    return
        (name == "randomize_params") || (name == "mutate_params") ||
        (find_template_bounds(name) != nullptr) || (find_generator(name) != nullptr);
}

auto Synth::call_generator(const std::string_view name, Random& math_random) -> bool
{
    if (name == "randomize_params") {
        randomize_params(math_random);
        return true;
    }
    if (name == "mutate_params") {
        mutate_params(math_random);
        return true;
    }
    if (const Template_bounds* const bounds = find_template_bounds(name); bounds != nullptr) {
        generate_from_bounds(*bounds, math_random);
        return true;
    }
    if (const Named_generator* const generator = find_generator(name); generator != nullptr) {
        generator->function(math_random);
        return true;
    }
    log_synth->error("{}: no generator {}", get_name(), name);
    return false;
}

auto Synth::param_is_disabled(const std::string_view) const -> bool
{
    return false;
}

auto Synth::param_is_hidden(const std::string_view) const -> bool
{
    return false;
}

auto Synth::get_custom_editor() const -> Custom_editor
{
    return Custom_editor::none;
}

auto Synth::get_phrase_synth() -> IPhrase_synth*
{
    return nullptr;
}

auto Synth::get_mix_synth() -> IMix_synth*
{
    return nullptr;
}

auto Synth::format_transition_value(const std::string_view, double) const -> std::string
{
    ERHE_FATAL("%s has no format_transition_value()", get_name().c_str());
}

auto Synth::evaluate_transition_curve(const std::string_view, double) const -> double
{
    ERHE_FATAL("%s has no transition curves", get_name().c_str());
}

auto Synth::locked_param(const std::string_view name) const -> bool
{
    const std::vector<std::string>& permalocked = m_definition.permalocked;
    return (std::ranges::find(permalocked, name) != permalocked.end()) || is_lock_set(name);
}

void Synth::set_locked_param(const std::string_view name, const bool value)
{
    const std::vector<std::string>& permalocked = m_definition.permalocked;
    m_locked_params.set(name, value || (std::ranges::find(permalocked, name) != permalocked.end()));
}

auto Synth::get_locked_params() const -> const Locked_params&
{
    return m_locked_params;
}

void Synth::set_locked_params(Locked_params locked_params)
{
    m_locked_params = std::move(locked_params);
}

void Synth::generate_sound(Random& math_random)
{
    m_sound        = std::make_shared<const std::vector<float>>(render(math_random));
    m_sound_params = js::stringify(m_params);
}

auto Synth::get_sound() const -> const std::shared_ptr<const std::vector<float>>&
{
    return m_sound;
}

auto Synth::is_sound_current() const -> bool
{
    return m_sound && m_sound_params.has_value() && (m_sound_params.value() == js::stringify(m_params));
}

auto Synth::get_definition() const -> const Synth_definition&
{
    return m_definition;
}

auto Synth::get_name() const -> const std::string&
{
    return m_definition.name;
}

auto Synth::get_params() const -> const Params&
{
    return m_params;
}

auto Synth::get_number(const std::string_view name) const -> double
{
    return m_params.get_number(name);
}

auto Synth::default_params() const -> Params
{
    Params params;
    for (const Parameter_definition& info : m_definition.parameters) {
        params.set(info.name, info.default_value);
    }
    return params;
}

auto Synth::get_param_info(const std::string_view name) const -> const Parameter_definition*
{
    const Parameter_definition* const info = m_definition.find_parameter(name);
    if (info == nullptr) {
        log_synth->error("{}: could not find param: {}", get_name(), name);
    }
    return info;
}

auto Synth::param_min(const std::string_view name) const -> double
{
    const Parameter_definition* const info = get_param_info(name);
    return (info != nullptr) ? info->min : 0.0;
}

auto Synth::param_max(const std::string_view name) const -> double
{
    const Parameter_definition* const info = get_param_info(name);
    return (info != nullptr) ? info->max : 1.0;
}

auto Synth::param_default(const std::string_view name) const -> Parameter_value
{
    const Parameter_definition* const info = get_param_info(name);
    return (info != nullptr) ? info->default_value : Parameter_value{0.0};
}

void Synth::add_generator(const std::string_view name, Generator generator)
{
    m_generators.push_back(Named_generator{.name = std::string{name}, .function = std::move(generator)});
}

auto Synth::find_generator(const std::string_view name) const -> const Named_generator*
{
    const auto i = std::ranges::find(m_generators, name, &Named_generator::name);
    return (i != m_generators.end()) ? &*i : nullptr;
}

void Synth::write_param(const std::string_view name, Parameter_value value)
{
    m_params.set(name, std::move(value));
    m_sound_params.reset();
}

auto Synth::is_lock_set(const std::string_view name) const -> bool
{
    const bool* const locked = m_locked_params.find(name);
    return (locked != nullptr) && *locked;
}

auto Synth::pick_variety(const std::span<const Template_variety> varieties, Random& math_random) -> const Template_variety&
{
    // A name of digits only is the weight of its variety, any other name weighs 1
    const auto get_weight = [](const Template_variety& variety) -> double {
        const bool is_number =
            !variety.name.empty() &&
            std::ranges::all_of(variety.name, [](const char c) { return (c >= '0') && (c <= '9'); });
        return is_number ? std::stod(variety.name) : 1.0;
    };
    double total_weight = 0.0;
    for (const Template_variety& variety : varieties) {
        total_weight += get_weight(variety);
    }
    const double random_value      = math_random() * total_weight;
    double       cumulative_weight = 0.0;
    for (const Template_variety& variety : varieties) {
        cumulative_weight += get_weight(variety);
        if (random_value <= cumulative_weight) {
            return variety;
        }
    }
    return varieties.front();
}

auto Synth::find_template_bounds(const std::string_view generator_name) const -> const Template_bounds*
{
    constexpr std::string_view prefix = "generate_";
    if (!generator_name.starts_with(prefix)) {
        return nullptr;
    }
    const std::vector<Template_bounds>& all = m_definition.template_bounds;
    const auto i = std::ranges::find(all, generator_name.substr(prefix.size()), &Template_bounds::name);
    return (i != all.end()) ? &*i : nullptr;
}

// generate_template_function_from_bounds_dictionary()
void Synth::generate_from_bounds(const Template_bounds& bounds, Random& math_random)
{
    const Template_variety& variety = pick_variety(bounds.varieties, math_random);
    for (const Ordered_map<std::vector<Parameter_value>>::Entry& entry : variety.values) {
        const std::vector<Parameter_value>& values = entry.value;
        const Parameter_definition* const   info   = get_param_info(entry.name);
        if (info == nullptr) {
            continue;
        }
        const auto pick = [&values, &math_random]() -> const Parameter_value& {
            return values[static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(values.size())))];
        };
        const auto sample = [&values, &math_random](const auto& get_field) -> double {
            double smallest = get_field(values.front());
            double largest  = smallest;
            for (const Parameter_value& value : values) {
                smallest = js::min(smallest, get_field(value));
                largest  = js::max(largest,  get_field(value));
            }
            return (math_random() * (largest - smallest)) + smallest;
        };
        switch (info->type) {
            case Parameter_type::transition: {
                const auto get_start = [](const Parameter_value& value) -> double {
                    const Transition* const transition = value.find_transition();
                    return (transition != nullptr) ? transition->start : js::nan;
                };
                const auto get_end = [](const Parameter_value& value) -> double {
                    const Transition* const transition = value.find_transition();
                    return (transition != nullptr) ? transition->end : js::nan;
                };
                const Transition* const picked = pick().find_transition();
                Transition              value;
                value.curve = (picked != nullptr) ? picked->curve : std::string{};
                value.start = sample(get_start);
                value.end   = sample(get_end);
                set_param(entry.name, value, Locks::respect);
                break;
            }
            case Parameter_type::button_select: {
                set_param(entry.name, pick(), Locks::respect);
                break;
            }
            case Parameter_type::range: {
                set_param(entry.name, sample([](const Parameter_value& value) { return value.as_number(); }), Locks::respect);
                break;
            }
            case Parameter_type::text: {
                log_synth->error("{}: a template cannot set {}", get_name(), entry.name);
                break;
            }
        }
    }
}

} // namespace erhe::bfxr
