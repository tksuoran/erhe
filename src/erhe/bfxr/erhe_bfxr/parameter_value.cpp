#include "erhe_bfxr/parameter_value.hpp"

namespace erhe::bfxr {

auto Parameter_value::as_number() const -> double
{
    const double* const number = find_number();
    return (number != nullptr) ? *number : js::nan;
}

auto Parameter_value::find_number() const -> const double*
{
    return std::get_if<double>(&m_value);
}

auto Parameter_value::find_text() const -> const std::string*
{
    return std::get_if<std::string>(&m_value);
}

auto Parameter_value::find_transition() const -> const Transition*
{
    return std::get_if<Transition>(&m_value);
}

auto Parameter_value::find_other() const -> const Other_value*
{
    return std::get_if<Other_value>(&m_value);
}

auto Params::get_number(const std::string_view name) const -> double
{
    const Parameter_value* const value = find(name);
    return (value != nullptr) ? value->as_number() : js::nan;
}

auto Params::get_text(const std::string_view name) const -> std::string_view
{
    const Parameter_value* const value = find(name);
    const std::string* const     text  = (value != nullptr) ? value->find_text() : nullptr;
    return (text != nullptr) ? std::string_view{*text} : std::string_view{};
}

auto Params::find_transition(const std::string_view name) const -> const Transition*
{
    const Parameter_value* const value = find(name);
    return (value != nullptr) ? value->find_transition() : nullptr;
}

} // namespace erhe::bfxr
