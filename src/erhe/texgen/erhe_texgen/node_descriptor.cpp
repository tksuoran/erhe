#include "erhe_texgen/node_descriptor.hpp"

#include "erhe_verify/verify.hpp"

#include <string>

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

void replace_all(std::string& text, const std::string_view from, const std::string_view to)
{
    std::size_t position = 0;
    while ((position = text.find(from, position)) != std::string::npos) {
        text.replace(position, from.size(), to);
        position += to.size();
    }
}

[[nodiscard]] auto with_index(std::string text, const std::size_t index) -> std::string
{
    replace_all(text, "#", std::to_string(index));
    return text;
}

// gen_shader.gd get_generic_range(): the first run of items whose text holds '#'; none when a second run follows.
template <typename T, typename Text_of>
[[nodiscard]] auto generic_range(const std::vector<T>& items, const Text_of& text_of) -> Generic_range
{
    std::size_t first = 0;
    std::size_t end   = 0;
    bool        found = false;
    bool        ended = false;
    for (std::size_t i = 0, count = items.size(); i < count; ++i) {
        const bool generic = (text_of(items[i]).find('#') != std::string::npos);
        if (generic) {
            if (!found) {
                found = true;
                first = i;
            } else if (ended) {
                return Generic_range{};
            }
        } else if (found && !ended) {
            ended = true;
            end   = i;
        }
    }
    if (!found) {
        return Generic_range{};
    }
    if (!ended) {
        end = items.size();
    }
    return Generic_range{.first = first, .count = end - first};
}

// The template's items with the range repeated arity times; expand(item, index) rewrites one repeat.
template <typename T, typename Expand>
[[nodiscard]] auto expand_items(const std::vector<T>& items, const Generic_range& range, const std::size_t arity, const Expand& expand) -> std::vector<T>
{
    if (range.count == 0) {
        return items;
    }
    std::vector<T> result;
    result.reserve(items.size() + (range.count * (arity - 1)));
    for (std::size_t i = 0; i < range.first; ++i) {
        result.push_back(items[i]);
    }
    for (std::size_t index = 1; index <= arity; ++index) {
        for (std::size_t i = range.first, end = range.first + range.count; i < end; ++i) {
            result.push_back(expand(items[i], index));
        }
    }
    for (std::size_t i = range.first + range.count, end = items.size(); i < end; ++i) {
        result.push_back(items[i]);
    }
    return result;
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
    const std::string& input_name = inputs[input_index].name;
    if (references_sampler_member(code, input_name) || references_sampler_member(instance, input_name)) {
        return true;
    }
    for (const Output_descriptor& output : outputs) {
        if (references_sampler_member(output.expression, input_name)) {
            return true;
        }
    }
    for (const Input_descriptor& input : inputs) {
        if (references_sampler_member(input.default_expression, input_name)) {
            return true;
        }
    }
    for (const Parameter_descriptor& parameter : parameters) {
        for (const Enum_value& enum_value : parameter.enum_values) {
            if (references_sampler_member(enum_value.code, input_name)) {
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

auto Node_descriptor::is_generic() const -> bool
{
    for (const Input_descriptor& input : inputs) {
        if (input.name.find('#') != std::string::npos) {
            return true;
        }
    }
    for (const Parameter_descriptor& parameter : parameters) {
        if (parameter.name.find('#') != std::string::npos) {
            return true;
        }
    }
    return false;
}

auto Generic_range::map_slot(const std::size_t slot, const std::size_t from_arity, const std::size_t to_arity) const -> std::optional<std::size_t>
{
    if ((count == 0) || (slot < first)) {
        return slot;
    }
    const std::size_t from_end = first + (count * from_arity);
    if (slot >= from_end) {
        return slot - from_end + first + (count * to_arity);
    }
    const std::size_t repeat = (slot - first) / count;
    if (repeat >= to_arity) {
        return std::nullopt;
    }
    return slot;
}

auto get_generic_layout(const Node_descriptor& generic_template) -> Generic_layout
{
    if (!generic_template.is_generic()) {
        return Generic_layout{};
    }
    return Generic_layout{
        .inputs     = generic_range(generic_template.inputs,     [](const Input_descriptor& input) -> const std::string& { return input.name; }),
        .parameters = generic_range(generic_template.parameters, [](const Parameter_descriptor& parameter) -> const std::string& { return parameter.name; }),
        .outputs    = generic_range(generic_template.outputs,    [](const Output_descriptor& output) -> const std::string& { return output.expression; })
    };
}

auto expand_generic_code(const std::string_view code, const std::size_t arity) -> std::string
{
    std::string text{code};
    replace_all(text, "#count", std::to_string(arity));
    std::string      result;
    std::string_view rest{text};
    while (!rest.empty()) {
        const std::size_t position = rest.find("#for");
        if (position == std::string_view::npos) {
            result += rest;
            break;
        }
        result += rest.substr(0, position);
        rest = rest.substr(position + 4);
        const std::size_t      end   = rest.find("#end");
        const std::string_view block = (end == std::string_view::npos) ? rest : rest.substr(0, end);
        rest = (end == std::string_view::npos) ? std::string_view{} : rest.substr(end + 4);
        for (std::size_t index = 1; index <= arity; ++index) {
            result += with_index(std::string{block}, index);
        }
    }
    return result;
}

auto expand_generic(const Node_descriptor& generic_template, const std::size_t arity) -> Node_descriptor
{
    ERHE_VERIFY((arity >= 1) && (arity <= max_generic_arity));
    if (!generic_template.is_generic()) {
        return generic_template;
    }
    const Generic_layout layout = get_generic_layout(generic_template);
    Node_descriptor result = generic_template;
    result.inputs = expand_items(generic_template.inputs, layout.inputs, arity, [](Input_descriptor input, const std::size_t index) {
        input.name = with_index(std::move(input.name), index);
        return input;
    });
    // Material Maker numbers a parameter's name and shortdesc; erhe's label is the shortdesc where the .mmg has no label.
    result.parameters = expand_items(generic_template.parameters, layout.parameters, arity, [](Parameter_descriptor parameter, const std::size_t index) {
        parameter.name  = with_index(std::move(parameter.name), index);
        parameter.label = with_index(std::move(parameter.label), index);
        return parameter;
    });
    result.outputs = expand_items(generic_template.outputs, layout.outputs, arity, [](Output_descriptor output, const std::size_t index) {
        output.expression = with_index(std::move(output.expression), index);
        return output;
    });
    result.code     = expand_generic_code(generic_template.code, arity);
    result.instance = expand_generic_code(generic_template.instance, arity);
    return result;
}

} // namespace erhe::texgen
