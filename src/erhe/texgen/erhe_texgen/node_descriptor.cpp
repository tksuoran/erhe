#include "erhe_texgen/node_descriptor.hpp"

namespace erhe::texgen {

namespace {

[[nodiscard]] auto contains_seed_reference(const std::string& text) -> bool
{
    return
        (text.find("$seed")   != std::string::npos) ||
        (text.find("$(seed)") != std::string::npos) ||
        (text.find("$rnd(")   != std::string::npos) ||
        (text.find("$rndi(")  != std::string::npos);
}

[[nodiscard]] auto is_word_letter(const char c) -> bool
{
    return
        ((c >= 'a') && (c <= 'z')) ||
        ((c >= 'A') && (c <= 'Z')) ||
        ((c >= '0') && (c <= '9')) ||
        (c == '_');
}

[[nodiscard]] auto is_space(const char c) -> bool
{
    return (c == ' ') || (c == '\t') || (c == '\r') || (c == '\n');
}

[[nodiscard]] auto references_sampler_member(const std::string& text, const std::string& input_name) -> bool
{
    return references_input_member(text, input_name, "texture") || references_input_member(text, input_name, "size");
}

} // anonymous namespace

auto references_input_member(const std::string_view text, const std::string_view input_name, const std::string_view member) -> bool
{
    std::size_t position = 0;
    while (true) {
        position = text.find('$', position);
        if (position == std::string_view::npos) {
            return false;
        }
        std::size_t p = position + 1;
        position = p;
        if (text.compare(p, input_name.length(), input_name) != 0) {
            continue;
        }
        p += input_name.length();
        if ((p < text.length()) && is_word_letter(text[p])) {
            continue;
        }
        while ((p < text.length()) && is_space(text[p])) {
            ++p;
        }
        if ((p >= text.length()) || (text[p] != '.')) {
            continue;
        }
        ++p;
        while ((p < text.length()) && is_space(text[p])) {
            ++p;
        }
        if (
            (text.compare(p, member.length(), member) == 0) &&
            (((p + member.length()) >= text.length()) || !is_word_letter(text[p + member.length()]))
        ) {
            return true;
        }
    }
}

auto Node_descriptor::input_needs_sampler_source(const std::size_t input_index) const -> bool
{
    if (input_index >= inputs.size()) {
        return false;
    }
    const std::string& name = inputs[input_index].name;
    if (references_sampler_member(code, name) || references_sampler_member(instance, name)) {
        return true;
    }
    for (const Output_descriptor& output : outputs) {
        if (references_sampler_member(output.expression, name)) {
            return true;
        }
    }
    for (const Input_descriptor& input : inputs) {
        if (references_sampler_member(input.default_expression, name)) {
            return true;
        }
    }
    for (const Parameter_descriptor& parameter : parameters) {
        for (const Enum_value& enum_value : parameter.enum_values) {
            if (references_sampler_member(enum_value.code, name)) {
                return true;
            }
        }
    }
    return false;
}

auto Node_descriptor::uses_seed() const -> bool
{
    if (contains_seed_reference(code) || contains_seed_reference(instance)) {
        return true;
    }
    for (const Output_descriptor& output : outputs) {
        if (contains_seed_reference(output.expression)) {
            return true;
        }
    }
    for (const Input_descriptor& input : inputs) {
        if (contains_seed_reference(input.default_expression)) {
            return true;
        }
    }
    // Any enum value's code fragment may be selected at compose time, so a
    // seed reference living only inside one of them still requires the
    // per-node seed uniform.
    for (const Parameter_descriptor& parameter : parameters) {
        for (const Enum_value& enum_value : parameter.enum_values) {
            if (contains_seed_reference(enum_value.code)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace erhe::texgen
