#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"
#include "texture_graph/nodes/texture_node_includes.hpp"
#include "texture_graph/texture_graph_expressions.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <regex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace editor {

namespace {

using erhe::texgen::Value_type;
using erhe::texgen::Parameter_kind;
using erhe::texgen::Parameter_descriptor;
using json = nlohmann::json;

// mmg_convert.py UNSUPPORTED_MODEL_FIELDS.
constexpr std::string_view c_unsupported_model_fields[] = {"custom", "exports", "preview_shader", "template"};

// Python truthiness of a JSON value, as mmg_convert.py tests a field.
[[nodiscard]] auto is_truthy(const json& value) -> bool
{
    switch (value.type()) {
        case json::value_t::null:            return false;
        case json::value_t::boolean:         return value.get<bool>();
        case json::value_t::string:          return !value.get_ref<const std::string&>().empty();
        case json::value_t::number_integer:  return value.get<std::int64_t>() != 0;
        case json::value_t::number_unsigned: return value.get<std::uint64_t>() != 0;
        case json::value_t::number_float:    return value.get<double>() != 0.0;
        case json::value_t::array:           return !value.empty();
        case json::value_t::object:          return !value.empty();
        default:                             return true;
    }
}

[[nodiscard]] auto member(const json& object, const std::string_view key) -> const json*
{
    if (!object.is_object()) {
        return nullptr;
    }
    const json::const_iterator i = object.find(std::string{key});
    return (i != object.end()) ? &*i : nullptr;
}

[[nodiscard]] auto string_member(const json& object, const std::string_view key) -> std::string
{
    const json* value = member(object, key);
    return ((value != nullptr) && value->is_string()) ? value->get<std::string>() : std::string{};
}

[[nodiscard]] auto number_of(const json* value) -> std::optional<double>
{
    if ((value == nullptr) || !value->is_number()) {
        return std::nullopt;
    }
    const double number = value->get<double>();
    return std::isfinite(number) ? std::optional<double>{number} : std::nullopt;
}

[[nodiscard]] auto float_member(const json& object, const std::string_view key, const float fallback) -> float
{
    const std::optional<double> number = number_of(member(object, key));
    return number.has_value() ? static_cast<float>(number.value()) : fallback;
}

[[nodiscard]] auto int_member(const json& object, const std::string_view key, const int fallback) -> int
{
    const std::optional<double> number = number_of(member(object, key));
    if (!number.has_value()) {
        return fallback;
    }
    return static_cast<int>(std::clamp(number.value(), -1.0e9, 1.0e9));
}

// loader.gd replace_arrays_with_multiline_strings: a list of lines joins with newlines.
[[nodiscard]] auto multiline(const json* value, std::string& out) -> bool
{
    out.clear();
    if ((value == nullptr) || value->is_null()) {
        return true;
    }
    if (value->is_string()) {
        out = value->get<std::string>();
        return true;
    }
    if (!value->is_array()) {
        return true; // mmg_convert.py multiline(): any other value is ""
    }
    for (std::size_t i = 0, end = value->size(); i < end; ++i) {
        const json& line = value->at(i);
        if (!line.is_string()) {
            return false;
        }
        if (i > 0) {
            out.push_back('\n');
        }
        out += line.get_ref<const std::string&>();
    }
    return true;
}

[[nodiscard]] auto value_type_of(const std::string_view name) -> std::optional<Value_type>
{
    if (name == "f")     { return Value_type::grayscale; }
    if (name == "rgb")   { return Value_type::rgb; }
    if (name == "rgba")  { return Value_type::rgba; }
    if (name == "sdf2d") { return Value_type::sdf2d; }
    if (name == "fill")  { return Value_type::fill; }
    return std::nullopt;
}

[[nodiscard]] auto find_include(const std::string_view name) -> const erhe::texgen::Global_chunk*
{
    for (const erhe::texgen::Global_chunk* chunk : all_mm_include_chunks()) {
        if (chunk->name == name) {
            return chunk;
        }
    }
    return nullptr;
}

void replace_all(std::string& text, const std::string_view from, const std::string_view to)
{
    std::size_t position = 0;
    while ((position = text.find(from, position)) != std::string::npos) {
        text.replace(position, from.size(), to);
        position += to.size();
    }
}

// GLSL 4.60 keywords and reserved words that Godot's shading language takes as identifiers.
constexpr std::string_view c_glsl_reserved_words[] = {
    "active", "asm", "atomic_uint", "attribute", "buffer", "cast", "centroid", "class", "coherent", "common",
    "enum", "extern", "external", "filter", "fixed", "fvec2", "fvec3", "fvec4", "goto", "half", "hvec2", "hvec3",
    "hvec4", "inline", "input", "interface", "invariant", "layout", "long", "namespace", "noinline",
    "noperspective", "output", "partition", "patch", "precise", "public", "readonly", "resource", "restrict",
    "sample", "sampler3DRect", "shared", "short", "sizeof", "static", "subroutine", "superp", "template", "this",
    "typedef", "union", "unsigned", "using", "volatile", "writeonly"
};

[[nodiscard]] auto is_glsl_reserved_word(const std::string_view word) -> bool
{
    return std::find(std::begin(c_glsl_reserved_words), std::end(c_glsl_reserved_words), word) != std::end(c_glsl_reserved_words);
}

[[nodiscard]] auto is_word_char(const char c) -> bool
{
    return (std::isalnum(static_cast<unsigned char>(c)) != 0) || (c == '_');
}

// The position after the comment that starts at position, or position when none starts there.
[[nodiscard]] auto skip_comment(const std::string_view text, const std::size_t position) -> std::size_t
{
    if (((position + 1) >= text.size()) || (text[position] != '/')) {
        return position;
    }
    if (text[position + 1] == '/') {
        const std::size_t end = text.find('\n', position);
        return (end == std::string_view::npos) ? text.size() : end;
    }
    if (text[position + 1] == '*') {
        const std::size_t end = text.find("*/", position + 2);
        return (end == std::string_view::npos) ? text.size() : (end + 2);
    }
    return position;
}

// Calls visit(position, length) for each identifier token of GLSL text that is no
// $placeholder ($name, $(name)), no part of a number literal and not inside a comment.
template <typename Visit>
void for_each_plain_identifier(const std::string_view text, Visit&& visit)
{
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (const std::size_t after = skip_comment(text, i); after != i) {
            i = after;
            continue;
        }
        if (!is_word_char(c)) {
            ++i;
            continue;
        }
        std::size_t end = i;
        while ((end < text.size()) && is_word_char(text[end])) {
            ++end;
        }
        const bool number      = (std::isdigit(static_cast<unsigned char>(c)) != 0);
        const bool placeholder = ((i >= 1) && (text[i - 1] == '$')) || ((i >= 2) && (text[i - 1] == '(') && (text[i - 2] == '$'));
        if (!number && !placeholder) {
            visit(i, end - i);
        }
        i = end;
    }
}

// GLSL built-in functions a Material Maker model may shadow with a variable or parameter of that name.
constexpr std::string_view c_glsl_builtin_functions[] = {
    "abs", "acos", "acosh", "all", "any", "asin", "asinh", "atan", "atanh", "bitCount", "bitfieldExtract",
    "bitfieldInsert", "bitfieldReverse", "ceil", "clamp", "cos", "cosh", "cross", "dFdx", "dFdy", "degrees",
    "determinant", "distance", "dot", "equal", "exp", "exp2", "faceforward", "findLSB", "findMSB",
    "floatBitsToInt", "floatBitsToUint", "floor", "fma", "fract", "frexp", "fwidth", "greaterThan",
    "greaterThanEqual", "intBitsToFloat", "inverse", "inversesqrt", "isinf", "isnan", "ldexp", "length",
    "lessThan", "lessThanEqual", "log", "log2", "matrixCompMult", "max", "min", "mix", "mod", "modf",
    "normalize", "not", "notEqual", "outerProduct", "pow", "radians", "reflect", "refract", "round",
    "roundEven", "sign", "sin", "sinh", "smoothstep", "sqrt", "step", "tan", "tanh", "texelFetch", "texture",
    "textureGrad", "textureLod", "textureSize", "transpose", "trunc", "uintBitsToFloat"
};

[[nodiscard]] auto is_glsl_builtin_function(const std::string_view word) -> bool
{
    return std::find(std::begin(c_glsl_builtin_functions), std::end(c_glsl_builtin_functions), word) != std::end(c_glsl_builtin_functions);
}

// A scalar, vector or matrix type name: what precedes a declared variable or parameter.
[[nodiscard]] auto is_glsl_type_word(const std::string_view word) -> bool
{
    if ((word == "float") || (word == "int") || (word == "uint") || (word == "bool") || (word == "double")) {
        return true;
    }
    for (const std::string_view prefix : {std::string_view{"vec"}, std::string_view{"ivec"}, std::string_view{"uvec"}, std::string_view{"bvec"}, std::string_view{"dvec"}, std::string_view{"mat"}, std::string_view{"dmat"}}) {
        if (word.starts_with(prefix) && (word.size() > prefix.size()) && (std::isdigit(static_cast<unsigned char>(word[prefix.size()])) != 0)) {
            return true;
        }
    }
    return false;
}

// A token followed by '(' is a call (or a definition).
[[nodiscard]] auto is_call(const std::string_view text, const std::size_t end) -> bool
{
    std::size_t i = end;
    while ((i < text.size()) && (std::isspace(static_cast<unsigned char>(text[i])) != 0)) {
        ++i;
    }
    return (i < text.size()) && (text[i] == '(');
}

[[nodiscard]] auto is_member(const std::string_view text, const std::size_t position) -> bool
{
    return (position >= 1) && (text[position - 1] == '.');
}

[[nodiscard]] auto previous_word(const std::string_view text, const std::size_t position) -> std::string_view
{
    std::size_t end = position;
    while ((end > 0) && (std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)) {
        --end;
    }
    std::size_t begin = end;
    while ((begin > 0) && is_word_char(text[begin - 1])) {
        --begin;
    }
    return text.substr(begin, end - begin);
}

[[nodiscard]] auto collect_identifiers(const std::vector<std::string*>& texts) -> std::unordered_set<std::string>
{
    std::unordered_set<std::string> identifiers;
    for (const std::string* text : texts) {
        for_each_plain_identifier(*text, [&](const std::size_t position, const std::size_t length) {
            identifiers.emplace(std::string_view{*text}.substr(position, length));
        });
    }
    return identifiers;
}

// Replaces each plain identifier token for which new_name(text, position, length) is not empty.
template <typename New_name>
void rename_tokens(const std::vector<std::string*>& texts, New_name&& new_name)
{
    for (std::string* text : texts) {
        std::string renamed;
        renamed.reserve(text->size());
        std::size_t copied = 0;
        for_each_plain_identifier(*text, [&](const std::size_t position, const std::size_t length) {
            const std::string replacement = new_name(std::string_view{*text}, position, length);
            if (!replacement.empty()) {
                renamed.append(*text, copied, position - copied);
                renamed += replacement;
                copied = position + length;
            }
        });
        renamed.append(*text, copied, std::string::npos);
        *text = std::move(renamed);
    }
}

// Renames each GLSL reserved word used as an identifier to mm_<word>; Godot accepts them.
// Returns a refusal when mm_<word> is an identifier of the model already.
[[nodiscard]] auto rename_glsl_reserved_words(const std::vector<std::string*>& texts) -> std::string
{
    const std::unordered_set<std::string> identifiers = collect_identifiers(texts);
    bool any = false;
    for (const std::string& word : identifiers) {
        if (is_glsl_reserved_word(word)) {
            any = true;
            if (identifiers.contains("mm_" + word)) {
                return fmt::format("the GLSL reserved word '{}' is an identifier and its rename 'mm_{}' is taken", word, word);
            }
        }
    }
    if (any) {
        rename_tokens(texts, [](const std::string_view text, const std::size_t position, const std::size_t length) -> std::string {
            const std::string_view token = text.substr(position, length);
            return is_glsl_reserved_word(token) ? ("mm_" + std::string{token}) : std::string{};
        });
    }
    return {};
}

// A variable or parameter named after a built-in function hides the function in GLSL, not in
// Godot (which renames user identifiers): when the model also calls that function, the
// variable becomes mm_<name> at its declaration and every use that is no call.
[[nodiscard]] auto rename_shadowed_builtins(const std::vector<std::string*>& texts) -> std::string
{
    std::unordered_set<std::string> declared;
    std::unordered_set<std::string> called;
    for (const std::string* text : texts) {
        const std::string_view view{*text};
        for_each_plain_identifier(view, [&](const std::size_t position, const std::size_t length) {
            const std::string_view token = view.substr(position, length);
            if (!is_glsl_builtin_function(token) || is_member(view, position)) {
                return;
            }
            if (is_call(view, position + length)) {
                called.emplace(token);
            } else if (is_glsl_type_word(previous_word(view, position))) {
                declared.emplace(token);
            }
        });
    }
    std::unordered_set<std::string> shadowed;
    for (const std::string& word : declared) {
        if (called.contains(word)) {
            shadowed.insert(word);
        }
    }
    if (shadowed.empty()) {
        return {};
    }
    const std::unordered_set<std::string> identifiers = collect_identifiers(texts);
    for (const std::string& word : shadowed) {
        if (identifiers.contains("mm_" + word)) {
            return fmt::format("the variable '{}' hides the GLSL built-in function and its rename 'mm_{}' is taken", word, word);
        }
    }
    rename_tokens(texts, [&](const std::string_view text, const std::size_t position, const std::size_t length) -> std::string {
        const std::string token{text.substr(position, length)};
        const bool rename = shadowed.contains(token) && !is_member(text, position) && !is_call(text, position + length);
        return rename ? ("mm_" + token) : std::string{};
    });
    return {};
}

// The text with each comment replaced by spaces (newlines kept), for scans that read code only.
[[nodiscard]] auto blank_comments(const std::string_view text) -> std::string
{
    std::string result{text};
    for (std::size_t i = 0; i < result.size();) {
        const std::size_t after = skip_comment(result, i);
        if (after == i) {
            ++i;
            continue;
        }
        for (std::size_t j = i; j < after; ++j) {
            if (result[j] != '\n') {
                result[j] = ' ';
            }
        }
        i = after;
    }
    return result;
}

// Words that precede '(' without naming a function.
[[nodiscard]] auto is_control_word(const std::string_view word) -> bool
{
    static constexpr std::string_view c_control_words[] = {
        "if", "for", "while", "switch", "return", "else", "do", "case", "default", "break", "continue", "discard", "define"
    };
    return std::find(std::begin(c_control_words), std::end(c_control_words), word) != std::end(c_control_words);
}

// The functions GLSL text defines or declares, by name.
[[nodiscard]] auto function_definitions(const std::string& text) -> std::unordered_set<std::string>
{
    static const std::regex definition{R"((\w+)\s+(\w+)\s*\([^()]*\)\s*[{;])"};
    const std::string code = blank_comments(text);
    std::unordered_set<std::string> names;
    for (std::sregex_iterator i{code.begin(), code.end(), definition}, end{}; i != end; ++i) {
        if (!is_control_word((*i).str(1)) && !is_control_word((*i).str(2))) {
            names.insert((*i).str(2));
        }
    }
    return names;
}

// The name of the placeholder whose '$' is at dollar ($name, $(name), a generic $name#); empty for none.
[[nodiscard]] auto placeholder_name(const std::string_view text, const std::size_t dollar) -> std::string_view
{
    std::size_t begin = dollar + 1;
    const bool parenthesized = (begin < text.size()) && (text[begin] == '(');
    if (parenthesized) {
        ++begin;
    }
    std::size_t end = begin;
    while ((end < text.size()) && is_word_char(text[end])) {
        ++end;
    }
    if (!parenthesized && (end < text.size()) && (text[end] == '#')) {
        ++end;
    }
    if (parenthesized && ((end >= text.size()) || (text[end] != ')'))) {
        return {};
    }
    return text.substr(begin, end - begin);
}

[[nodiscard]] auto find_enum_parameter(erhe::texgen::Node_descriptor& descriptor, const std::string_view name) -> Parameter_descriptor*
{
    for (Parameter_descriptor& parameter : descriptor.parameters) {
        if ((parameter.name == name) && (parameter.kind == Parameter_kind::enum_parameter) && !parameter.enum_values.empty()) {
            return &parameter;
        }
    }
    return nullptr;
}

// How many of the names stem + <enum value> the global defines.
[[nodiscard]] auto count_global_expansions(const std::string_view stem, const Parameter_descriptor& parameter, const std::unordered_set<std::string>& functions) -> std::size_t
{
    return static_cast<std::size_t>(std::count_if(parameter.enum_values.begin(), parameter.enum_values.end(), [&](const erhe::texgen::Enum_value& value) {
        return functions.contains(std::string{stem} + value.code);
    }));
}

// A call name stem$P whose enum P expands to functions of both the global and an include (blend_$blend_type)
// becomes $P with each value stem + <value>, so the rename reaches exactly the global's expanded names.
[[nodiscard]] auto split_mixed_composed_calls(
    erhe::texgen::Node_descriptor&         descriptor,
    const std::vector<std::string*>&       texts,
    const std::unordered_set<std::string>& functions
) -> std::string
{
    std::vector<std::pair<std::string, std::string>> mixed; // (stem, placeholder)
    for (const std::string* text : texts) {
        for_each_plain_identifier(*text, [&](const std::size_t position, const std::size_t length) {
            const std::size_t end = position + length;
            if ((text->at(end - 1) != '_') || (end >= text->size()) || ((*text)[end] != '$') || is_member(*text, position)) {
                return;
            }
            const std::string_view       name      = placeholder_name(*text, end);
            const Parameter_descriptor*  parameter = find_enum_parameter(descriptor, name);
            if (parameter == nullptr) {
                return;
            }
            const std::string_view stem   = std::string_view{*text}.substr(position, length);
            const std::size_t      global = count_global_expansions(stem, *parameter, functions);
            const std::pair<std::string, std::string> entry{std::string{stem}, std::string{name}};
            if ((global > 0) && (global < parameter->enum_values.size()) && (std::find(mixed.begin(), mixed.end(), entry) == mixed.end())) {
                mixed.push_back(entry);
            }
        });
    }
    for (const auto& [stem, name] : mixed) {
        // Every use of the placeholder must be the call name: its values change.
        for (std::string* text : texts) {
            std::string result;
            result.reserve(text->size());
            std::size_t copied = 0;
            for (std::size_t dollar = text->find('$'); dollar != std::string::npos; dollar = text->find('$', dollar + 1)) {
                if (placeholder_name(*text, dollar) != name) {
                    continue;
                }
                const bool after_stem =
                    (dollar >= stem.size()) && (std::string_view{*text}.substr(dollar - stem.size(), stem.size()) == stem) &&
                    ((dollar == stem.size()) || !is_word_char((*text)[dollar - stem.size() - 1]));
                if (!after_stem) {
                    return fmt::format(
                        "the call name '{}${}' expands to functions of the global and of the includes, and '${}' has another use",
                        stem, name, name
                    );
                }
                result.append(*text, copied, dollar - stem.size() - copied);
                copied = dollar;
            }
            result.append(*text, copied, std::string::npos);
            *text = std::move(result);
        }
        for (erhe::texgen::Enum_value& value : find_enum_parameter(descriptor, name)->enum_values) {
            value.code = stem + value.code;
        }
    }
    return {};
}

// Renames the global's functions <descriptor name>_<function> (doc/editor/texture_graph.md "Embedded
// descriptors"); a prefix, so a call name built from a placeholder (uvmirror_$direction) takes it too.
[[nodiscard]] auto rename_global_functions(erhe::texgen::Node_descriptor& descriptor, const std::vector<std::string*>& texts) -> std::string
{
    std::unordered_set<std::string> functions = function_definitions(descriptor.global);
    for (const erhe::texgen::Global_chunk* chunk : descriptor.includes) {
        for (const std::string& include_function : function_definitions(chunk->code)) {
            functions.erase(include_function);
        }
    }
    std::erase_if(functions, [](const std::string& function) { return is_glsl_builtin_function(function); });
    if (functions.empty()) {
        return {};
    }
    std::string infix = descriptor.name;
    std::replace_if(infix.begin(), infix.end(), [](const char c) { return !is_word_char(c); }, '_');
    const std::string prefix = (std::isdigit(static_cast<unsigned char>(infix.front())) != 0) ? fmt::format("mm_{}_", infix) : (infix + "_");
    const std::unordered_set<std::string> identifiers = collect_identifiers(texts);
    for (const std::string& function : functions) {
        if (identifiers.contains(prefix + function)) {
            return fmt::format("the global function '{}' cannot be renamed '{}{}', which is taken", function, prefix, function);
        }
    }
    if (std::string reason = split_mixed_composed_calls(descriptor, texts, functions); !reason.empty()) {
        return reason;
    }
    // A call name built from an enum is renamed when the global defines every expanded name; one built
    // from another placeholder, whose expansions are unknown here, when it is the start of a global function.
    const auto is_global_composition = [&](const std::string& stem, const std::string_view text, const std::size_t dollar) -> bool {
        if (const Parameter_descriptor* parameter = find_enum_parameter(descriptor, placeholder_name(text, dollar)); parameter != nullptr) {
            return count_global_expansions(stem, *parameter, functions) == parameter->enum_values.size();
        }
        return std::any_of(functions.begin(), functions.end(), [&stem](const std::string& function) { return function.starts_with(stem); });
    };
    rename_tokens(texts, [&](const std::string_view text, const std::size_t position, const std::size_t length) -> std::string {
        const std::string token{text.substr(position, length)};
        if (is_member(text, position)) {
            return {};
        }
        const std::size_t end      = position + length;
        const bool        function = functions.contains(token);
        const bool        composed = token.ends_with('_') && (end < text.size()) && (text[end] == '$') && is_global_composition(token, text, end);
        return (function || composed) ? (prefix + token) : std::string{};
    });
    return {};
}

// Function name to the parameter types of each overload.
using Function_parameter_types = std::unordered_map<std::string, std::vector<std::vector<std::string>>>;

// The parameter types of each function GLSL text defines.
[[nodiscard]] auto function_parameter_types(const std::string& text) -> Function_parameter_types
{
    static const std::regex definition{R"((\w+)\s+(\w+)\s*\(([^()]*)\)\s*\{)"};
    static const std::regex word{R"(\w+)"};
    const std::string code = blank_comments(text);
    Function_parameter_types functions;
    for (std::sregex_iterator i{code.begin(), code.end(), definition}, end{}; i != end; ++i) {
        if (is_control_word((*i).str(1)) || is_control_word((*i).str(2))) {
            continue;
        }
        std::vector<std::string> types;
        const std::string parameters = (*i).str(3);
        std::size_t begin = 0;
        while (begin <= parameters.size()) {
            const std::size_t comma = std::min(parameters.find(',', begin), parameters.size());
            const std::string declaration = parameters.substr(begin, comma - begin);
            std::vector<std::string> words;
            for (std::sregex_iterator w{declaration.begin(), declaration.end(), word}, w_end{}; w != w_end; ++w) {
                words.push_back((*w).str());
            }
            if (words.size() >= 2) {
                types.push_back(words[words.size() - 2]); // the word before the parameter name
            }
            begin = comma + 1;
        }
        functions[(*i).str(2)].push_back(std::move(types));
    }
    return functions;
}

// The top-level arguments of the call whose '(' is at open, trimmed.
[[nodiscard]] auto call_arguments(const std::string_view text, const std::size_t open) -> std::vector<std::string_view>
{
    std::vector<std::string_view> arguments;
    int         depth = 0;
    std::size_t begin = open + 1;
    const auto add = [&](const std::size_t end) -> void {
        std::string_view argument = text.substr(begin, end - begin);
        while (!argument.empty() && (std::isspace(static_cast<unsigned char>(argument.front())) != 0)) {
            argument.remove_prefix(1);
        }
        while (!argument.empty() && (std::isspace(static_cast<unsigned char>(argument.back())) != 0)) {
            argument.remove_suffix(1);
        }
        arguments.push_back(argument);
        begin = end + 1;
    };
    for (std::size_t i = open; i < text.size(); ++i) {
        const char c = text[i];
        if ((c == '(') || (c == '[')) {
            ++depth;
        } else if ((c == ')') || (c == ']')) {
            --depth;
            if (depth == 0) {
                add(i);
                return arguments;
            }
        } else if ((c == ',') && (depth == 1)) {
            add(i);
        }
    }
    return {};
}

// Material Maker's $seed was an int (uniform int seed_<node>) from 2020-03 until 2021-09; a model of that
// time passes $seed to an int parameter of a function of its global (voronoi_$(algo)(..., $seed) included).
[[nodiscard]] auto uses_int_seed(const erhe::texgen::Node_descriptor& descriptor, const std::vector<std::string*>& texts) -> bool
{
    const Function_parameter_types functions = function_parameter_types(descriptor.global);
    if (functions.empty()) {
        return false;
    }
    const auto passes_int_seed = [](const std::vector<std::vector<std::string>>& overloads, const std::vector<std::string_view>& arguments) -> bool {
        for (const std::vector<std::string>& types : overloads) {
            for (std::size_t i = 0; (types.size() == arguments.size()) && (i < arguments.size()); ++i) {
                if (((arguments[i] == "$seed") || (arguments[i] == "$(seed)")) && (types[i] == "int")) {
                    return true;
                }
            }
        }
        return false;
    };
    bool found = false;
    for (const std::string* text : texts) {
        for_each_plain_identifier(*text, [&](const std::size_t position, const std::size_t length) {
            const std::string_view view{*text};
            const std::string      token{view.substr(position, length)};
            std::size_t            end = position + length;
            if (found || is_member(view, position)) {
                return;
            }
            // The functions the call may name: the token, or each a call name built from a placeholder may expand to.
            std::vector<std::string> names;
            if ((end < view.size()) && (view[end] == '$')) {
                const std::string_view placeholder   = placeholder_name(view, end);
                const bool             parenthesized = ((end + 1) < view.size()) && (view[end + 1] == '(');
                const Parameter_descriptor* parameter = nullptr;
                for (const Parameter_descriptor& candidate : descriptor.parameters) {
                    if ((candidate.name == placeholder) && (candidate.kind == Parameter_kind::enum_parameter)) {
                        parameter = &candidate;
                    }
                }
                for (const auto& [name, overloads] : functions) {
                    const bool expansion = (parameter != nullptr)
                        ? std::any_of(parameter->enum_values.begin(), parameter->enum_values.end(), [&](const erhe::texgen::Enum_value& value) { return name == (token + value.code); })
                        : name.starts_with(token);
                    if (expansion) {
                        names.push_back(name);
                    }
                }
                end += 1 + placeholder.size() + (parenthesized ? 2 : 0);
            } else {
                names.push_back(token);
            }
            if (!is_call(view, end)) {
                return;
            }
            const std::vector<std::string_view> arguments = call_arguments(view, view.find('(', end));
            for (const std::string& name : names) {
                const Function_parameter_types::const_iterator function = functions.find(name);
                found = found || ((function != functions.end()) && passes_int_seed(function->second, arguments));
            }
        });
    }
    return found;
}

// The model's $seed and $(seed) become int($seed): erhe's seed is a float, as Material Maker's is since 2021-09.
void make_seed_int(const std::vector<std::string*>& texts)
{
    for (std::string* text : texts) {
        std::string result;
        result.reserve(text->size());
        std::size_t copied = 0;
        for (std::size_t dollar = text->find('$'); dollar != std::string::npos; dollar = text->find('$', dollar + 1)) {
            if (placeholder_name(*text, dollar) != "seed") {
                continue;
            }
            const bool        parenthesized = ((dollar + 1) < text->size()) && ((*text)[dollar + 1] == '(');
            const std::size_t end           = dollar + (parenthesized ? std::string_view{"$(seed)"}.size() : std::string_view{"$seed"}.size());
            result.append(*text, copied, dollar - copied);
            result += "int(";
            result.append(*text, dollar, end - dollar);
            result += ")";
            copied = end;
        }
        result.append(*text, copied, std::string::npos);
        *text = std::move(result);
    }
}

// Godot's shading language has the constants PI, TAU and E; Material Maker's shaders use them and GLSL has none.
// One include chunk per constant a model uses and does not declare; a composition holds each once.
void add_godot_constants(const std::vector<std::string*>& texts, erhe::texgen::Node_descriptor& descriptor)
{
    class Constant
    {
    public:
        std::string_view            name;
        erhe::texgen::Global_chunk  chunk;
    };
    static const Constant constants[] = {
        {"PI",  {.name = "mm_godot_PI",  .code = "const float PI = 3.14159265358979323846;\n"}},
        {"TAU", {.name = "mm_godot_TAU", .code = "const float TAU = 6.28318530717958647692;\n"}},
        {"E",   {.name = "mm_godot_E",   .code = "const float E = 2.71828182845904523536;\n"}}
    };
    for (const Constant& constant : constants) {
        bool used     = false;
        bool declared = false;
        for (const std::string* text : texts) {
            const std::string_view view{*text};
            for_each_plain_identifier(view, [&](const std::size_t position, const std::size_t length) {
                if ((view.substr(position, length) != constant.name) || is_member(view, position)) {
                    return;
                }
                (is_glsl_type_word(previous_word(view, position)) ? declared : used) = true;
            });
        }
        if (used && !declared) {
            descriptor.includes.push_back(&constant.chunk);
        }
    }
}

// The working copy of a shader_model (mmg_convert.py Node_model).
class Model
{
public:
    std::vector<json> inputs;
    std::vector<json> outputs;
    std::vector<json> parameters;
    std::string       global_text;
    std::string       code;
    std::string       instance;
};

[[nodiscard]] auto read_items(const json& model, const std::string_view key, std::vector<json>& out) -> std::string
{
    const json* items = member(model, key);
    if ((items == nullptr) || items->is_null()) {
        return {};
    }
    if (!items->is_array()) {
        return fmt::format("shader_model '{}' is not an array", key);
    }
    for (const json& item : *items) {
        if (!item.is_object()) {
            return fmt::format("an entry of shader_model '{}' is not an object", key);
        }
        const json* name = member(item, "name");
        if ((key != "outputs") && ((name == nullptr) || !name->is_string())) {
            return fmt::format("an entry of shader_model '{}' has no name", key);
        }
        out.push_back(item);
    }
    return {};
}

// mmg_convert.py item_label(): "N:" is a row position, an empty label falls back to shortdesc.
[[nodiscard]] auto item_label(const json& item) -> std::string
{
    std::string label = string_member(item, "label");
    std::size_t digits = 0;
    while ((digits < label.size()) && (std::isdigit(static_cast<unsigned char>(label[digits])) != 0)) {
        ++digits;
    }
    if ((digits > 0) && (digits < label.size()) && (label[digits] == ':')) {
        label.erase(0, digits + 1);
    }
    const auto trim = [](std::string text) {
        const std::size_t begin = text.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) {
            return std::string{};
        }
        const std::size_t end = text.find_last_not_of(" \t\r\n");
        return text.substr(begin, end - begin + 1);
    };
    label = trim(label);
    if (label.empty()) {
        label = trim(string_member(item, "shortdesc"));
    }
    return label.empty() ? string_member(item, "name") : label;
}

[[nodiscard]] auto is_number_text(const std::string_view text) -> bool
{
    const std::size_t begin = text.find_first_not_of(" \t");
    if (begin == std::string_view::npos) {
        return false;
    }
    const std::size_t end = text.find_last_not_of(" \t");
    std::string_view body = text.substr(begin, end - begin + 1);
    if (!body.empty() && ((body.front() == '-') || (body.front() == '+'))) {
        body.remove_prefix(1);
    }
    return !body.empty() && std::all_of(body.begin(), body.end(), [](const char c) { return (std::isdigit(static_cast<unsigned char>(c)) != 0) || (c == '.'); });
}

[[nodiscard]] auto trimmed(const std::string_view text) -> std::string
{
    const std::size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos) {
        return {};
    }
    const std::size_t end = text.find_last_not_of(" \t\r\n");
    return std::string{text.substr(begin, end - begin + 1)};
}

// "vecN(number)" with N the given digit.
[[nodiscard]] auto is_vector_literal(const std::string_view text, const char digit) -> bool
{
    const std::string body = trimmed(text);
    if ((body.size() < 6) || (body.compare(0, 3, "vec") != 0) || (body[3] != digit) || (body[4] != '(') || (body.back() != ')')) {
        return false;
    }
    const std::string inner = trimmed(std::string_view{body}.substr(5, body.size() - 6));
    return !inner.empty() && std::all_of(inner.begin(), inner.end(), [](const char c) {
        return (std::isdigit(static_cast<unsigned char>(c)) != 0) || (c == '.') || (c == '-') || (c == '+') || (c == 'e') || (c == 'E');
    });
}

// mmg_convert.py input_records() and the default rewrites of emit_descriptor().
[[nodiscard]] auto read_input(const json& item, erhe::texgen::Node_descriptor& descriptor) -> std::string
{
    const std::string name      = string_member(item, "name");
    const std::string type_name = string_member(item, "type");
    const std::optional<Value_type> type = value_type_of(type_name);
    if (!type.has_value()) {
        return fmt::format("input '{}' has type '{}', which erhe lacks", name, type_name);
    }
    std::string default_text;
    if (!multiline(member(item, "default"), default_text)) {
        return fmt::format("input '{}' has a default that is no text", name);
    }
    if (((type.value() == Value_type::rgb) || (type.value() == Value_type::rgba)) && is_number_text(default_text)) {
        default_text = fmt::format("{}({})", (type.value() == Value_type::rgb) ? "vec3" : "vec4", trimmed(default_text));
    } else if ((type.value() == Value_type::rgb) && is_vector_literal(default_text, '4')) {
        default_text = "vec3" + trimmed(default_text).substr(4);
    } else if ((type.value() == Value_type::rgba) && is_vector_literal(default_text, '3')) {
        default_text = "vec4" + trimmed(default_text).substr(4);
    }
    const json* function = member(item, "function");
    descriptor.inputs.push_back(
        erhe::texgen::Input_descriptor{
            .name               = name,
            .type               = type.value(),
            .default_expression = default_text,
            .function           = (function != nullptr) && is_truthy(*function)
        }
    );
    return {};
}

[[nodiscard]] auto read_points(const json* value, const std::string_view key) -> std::vector<erhe::texgen::Point_2d>
{
    std::vector<erhe::texgen::Point_2d> points;
    const json* items = (value != nullptr) ? member(*value, key) : nullptr;
    if ((items == nullptr) || !items->is_array()) {
        return points;
    }
    for (const json& point : *items) {
        points.push_back(erhe::texgen::Point_2d{.x = float_member(point, "x", 0.0f), .y = float_member(point, "y", 0.0f)});
    }
    return points;
}

// mmg_convert.py parameter_records(): the value is the instance block's, else the shader_model default.
[[nodiscard]] auto read_parameter(const json& item, const json& instance_values, erhe::texgen::Node_descriptor& descriptor) -> std::string
{
    const std::string name      = string_member(item, "name");
    const std::string type_name = string_member(item, "type");
    const json*       model_default = member(item, "default");
    std::string       instance_name = name;
    replace_all(instance_name, "#", "1"); // a template's generic parameter takes the instance value of index 1
    const json*       instance  = member(instance_values, instance_name);
    const json*       value     = (instance != nullptr) ? instance : model_default;
    const json        null_value{};
    const json&       value_ref = (value != nullptr) ? *value : null_value;

    Parameter_descriptor parameter{};
    parameter.name  = name;
    parameter.label = item_label(item);
    if (type_name == "float") {
        parameter.kind = Parameter_kind::float_parameter;
        // A string instance value is an expression; the shader_model default is taken.
        const std::optional<double> number = number_of(value);
        const std::optional<double> fallback = number_of(model_default);
        parameter.default_float = static_cast<float>(number.has_value() ? number.value() : (fallback.has_value() ? fallback.value() : 0.0));
        parameter.min_value     = float_member(item, "min", 0.0f);
        parameter.max_value     = float_member(item, "max", 1.0f);
        parameter.step          = float_member(item, "step", 0.01f);
    } else if (type_name == "color") {
        parameter.kind = Parameter_kind::color_parameter;
        const json& color = value_ref.is_object() ? value_ref : ((model_default != nullptr) ? *model_default : null_value);
        parameter.default_color = {
            float_member(color, "r", 0.0f), float_member(color, "g", 0.0f), float_member(color, "b", 0.0f), float_member(color, "a", 1.0f)
        };
    } else if (type_name == "enum") {
        parameter.kind = Parameter_kind::enum_parameter;
        const json* values = member(item, "values");
        if ((values == nullptr) || !values->is_array() || values->empty()) {
            return fmt::format("enum parameter '{}' has no values", name);
        }
        for (const json& entry : *values) {
            parameter.enum_values.push_back(erhe::texgen::Enum_value{.label = string_member(entry, "name"), .code = string_member(entry, "value")});
        }
        const std::optional<double> index = number_of(value);
        const double last = static_cast<double>(parameter.enum_values.size() - 1);
        parameter.default_enum_index = static_cast<std::size_t>(std::clamp(index.has_value() ? index.value() : 0.0, 0.0, last));
    } else if (type_name == "boolean") {
        parameter.kind         = Parameter_kind::bool_parameter;
        parameter.default_bool = is_truthy(value_ref);
    } else if (type_name == "size") {
        parameter.kind                  = Parameter_kind::size_parameter;
        parameter.min_size_exponent     = std::clamp(int_member(item, "first", 4), 0, 16);
        parameter.max_size_exponent     = std::clamp(int_member(item, "last", 12), parameter.min_size_exponent, 16);
        const std::optional<double> exponent = number_of(value);
        parameter.default_size_exponent = std::clamp(exponent.has_value() ? static_cast<int>(exponent.value()) : parameter.min_size_exponent, parameter.min_size_exponent, parameter.max_size_exponent);
    } else if (type_name == "gradient") {
        parameter.kind = Parameter_kind::gradient_parameter;
        const json& gradient = value_ref.is_object() ? value_ref : ((model_default != nullptr) ? *model_default : null_value);
        parameter.default_gradient_interpolation = static_cast<erhe::texgen::Gradient_interpolation>(std::clamp(int_member(gradient, "interpolation", 1), 0, 3));
        const json* points = member(gradient, "points");
        if ((points != nullptr) && points->is_array()) {
            for (const json& point : *points) {
                parameter.default_gradient_stops.push_back(
                    erhe::texgen::Gradient_stop{
                        .position = float_member(point, "pos", 0.0f),
                        .color    = {float_member(point, "r", 0.0f), float_member(point, "g", 0.0f), float_member(point, "b", 0.0f), float_member(point, "a", 1.0f)}
                    }
                );
            }
        }
    } else if (type_name == "curve") {
        parameter.kind = Parameter_kind::curve_parameter;
        const json& curve = value_ref.is_object() ? value_ref : ((model_default != nullptr) ? *model_default : null_value);
        const json* points = member(curve, "points");
        if ((points != nullptr) && points->is_array()) {
            for (const json& point : *points) {
                parameter.default_curve_points.push_back(
                    erhe::texgen::Curve_point{
                        .x           = float_member(point, "x", 0.0f),
                        .y           = float_member(point, "y", 0.0f),
                        .left_slope  = float_member(point, "ls", 0.0f),
                        .right_slope = float_member(point, "rs", 0.0f)
                    }
                );
            }
        }
    } else if ((type_name == "polygon") || (type_name == "polyline")) {
        parameter.kind                   = Parameter_kind::polygon_parameter;
        parameter.polygon_closed         = (type_name == "polygon");
        parameter.default_polygon_points = read_points(value_ref.is_object() ? &value_ref : model_default, "points");
    } else if (type_name == "splines") {
        parameter.kind = Parameter_kind::splines_parameter;
        // types/splines.gd deserialize(): 16 floats per bezier, a trailing partial bezier is dropped.
        const json& splines = value_ref.is_object() ? value_ref : ((model_default != nullptr) ? *model_default : null_value);
        const json* values  = member(splines, "values");
        if ((values != nullptr) && values->is_array()) {
            std::vector<float> numbers;
            for (const json& number : *values) {
                const std::optional<double> v = number_of(&number);
                numbers.push_back(v.has_value() ? static_cast<float>(v.value()) : 0.0f);
            }
            const std::size_t count = 16 * (numbers.size() / 16);
            for (std::size_t i = 0; i < count; i += 4) {
                parameter.default_splines_points.push_back(
                    erhe::texgen::Spline_point{.x = numbers[i], .y = numbers[i + 1], .width = numbers[i + 2], .offset = numbers[i + 3]}
                );
            }
        }
    } else if (type_name == "lattice") {
        parameter.kind = Parameter_kind::lattice_parameter;
        const json& lattice = value_ref.is_object() ? value_ref : ((model_default != nullptr) ? *model_default : null_value);
        const json* size    = member(lattice, "size");
        parameter.default_lattice_size_x = std::clamp((size != nullptr) ? int_member(*size, "x", 1) : 1, 1, 64);
        parameter.default_lattice_size_y = std::clamp((size != nullptr) ? int_member(*size, "y", 1) : 1, 1, 64);
        parameter.default_lattice_points = read_points(&lattice, "points");
    } else {
        return fmt::format("parameter '{}' has type '{}', which erhe lacks", name, type_name);
    }
    descriptor.parameters.push_back(std::move(parameter));
    return {};
}

// An input or parameter name goes into GLSL identifiers (p_<genname>_<name>) and keys the node's values.
[[nodiscard]] auto is_identifier(const std::string_view name) -> bool
{
    if (name.empty() || (std::isdigit(static_cast<unsigned char>(name.front())) != 0)) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](const char c) {
        return (std::isalnum(static_cast<unsigned char>(c)) != 0) || (c == '_');
    });
}

// Refuses a name that is no identifier or that an earlier input or parameter holds ($a and $a(uv) resolve inputs first).
template <typename T>
[[nodiscard]] auto check_item_names(const std::vector<T>& items, const std::string_view what, std::unordered_set<std::string_view>& seen) -> std::string
{
    for (const T& item : items) {
        if (!is_identifier(item.name)) {
            return fmt::format("{} name '{}' is not an identifier (a letter or _, then letters, digits or _)", what, item.name);
        }
        if ((what == "parameter") && (item.name == "arity")) {
            return "the parameter name 'arity' is reserved for the node's arity";
        }
        if ((what == "parameter") && (item.name == texture_expressions_key)) {
            return "the parameter name 'expressions' is reserved for the node's parameter expressions";
        }
        if (!seen.insert(item.name).second) {
            return fmt::format("the {} name '{}' is taken by an earlier input or parameter", what, item.name);
        }
    }
    return {};
}

[[nodiscard]] auto check_name(const std::string_view name) -> std::string
{
    if (name.empty()) {
        return "the descriptor name is empty";
    }
    if (name.size() > embedded_descriptor_max_name_bytes) {
        return fmt::format("the descriptor name is over {} bytes", embedded_descriptor_max_name_bytes);
    }
    for (const char c : name) {
        const bool allowed = (std::isalnum(static_cast<unsigned char>(c)) != 0) || (c == '_') || (c == '-') || (c == '.') || (c == ':') || (c == '/');
        if (!allowed) {
            return fmt::format("the descriptor name '{}' has a character other than a letter, digit or _-.:/", name);
        }
    }
    return {};
}

[[nodiscard]] auto glsl_bytes(const erhe::texgen::Node_descriptor& descriptor) -> std::size_t
{
    std::size_t bytes = descriptor.global.size() + descriptor.instance.size() + descriptor.code.size();
    for (const erhe::texgen::Input_descriptor& input : descriptor.inputs) {
        bytes += input.default_expression.size();
    }
    for (const erhe::texgen::Output_descriptor& output : descriptor.outputs) {
        bytes += output.expression.size();
    }
    for (const Parameter_descriptor& parameter : descriptor.parameters) {
        for (const erhe::texgen::Enum_value& value : parameter.enum_values) {
            bytes += value.code.size();
        }
    }
    return bytes;
}

[[nodiscard]] auto refused(std::string_view name, std::string reason) -> Embedded_descriptor_result
{
    return Embedded_descriptor_result{.embedded = {}, .refusal = fmt::format("embedded descriptor '{}': {}", name, reason)};
}

} // anonymous namespace

auto make_embedded_descriptor(const std::string_view name, const json& shader_node) -> Embedded_descriptor_result
{
    if (std::string reason = check_name(name); !reason.empty()) {
        return refused(name, std::move(reason));
    }
    const json* model_json = member(shader_node, "shader_model");
    if ((model_json == nullptr) || !model_json->is_object()) {
        return refused(name, "no shader_model object");
    }
    const json& model_object = *model_json;
    for (const std::string_view field : c_unsupported_model_fields) {
        const json* value = member(model_object, field);
        if ((value != nullptr) && is_truthy(*value)) {
            return refused(name, fmt::format("shader_model field '{}' has no descriptor equivalent", field));
        }
    }
    const json* instance_json = member(shader_node, "parameters");
    const json  instance_values = ((instance_json != nullptr) && instance_json->is_object()) ? *instance_json : json::object();

    Model model;
    for (const std::string_view key : {std::string_view{"inputs"}, std::string_view{"outputs"}, std::string_view{"parameters"}}) {
        std::vector<json>& items = (key == "inputs") ? model.inputs : ((key == "outputs") ? model.outputs : model.parameters);
        if (std::string reason = read_items(model_object, key, items); !reason.empty()) {
            return refused(name, std::move(reason));
        }
    }
    if (
        !multiline(member(model_object, "global"),   model.global_text) ||
        !multiline(member(model_object, "code"),     model.code) ||
        !multiline(member(model_object, "instance"), model.instance)
    ) {
        return refused(name, "global, code or instance is an array holding a non-string");
    }

    // Node_model: an output's type is its "type" when it holds that key, else the type key it holds.
    for (json& output : model.outputs) {
        std::string type_name = string_member(output, "type");
        if (type_name.empty() || !output.contains(type_name)) {
            for (const char* key : {"f", "rgb", "rgba", "sdf2d", "fill", "sdf3d", "sdf3dc", "tex3d", "tex3d_gs"}) {
                if (output.contains(key)) {
                    type_name = key;
                }
            }
        }
        output["type"] = type_name;
    }

    Embedded_descriptor embedded{};
    embedded.name = std::string{name};
    // The template keeps the generic ports and #for blocks; embedded.descriptor is its arity 1 expansion.
    erhe::texgen::Node_descriptor descriptor{};
    descriptor.name     = embedded.name;
    descriptor.label    = string_member(model_object, "name").empty() ? embedded.name : string_member(model_object, "name");
    descriptor.category = "Embedded";

    const json* includes = member(model_object, "includes");
    if ((includes != nullptr) && !includes->is_null()) {
        if (!includes->is_array()) {
            return refused(name, "shader_model 'includes' is not an array");
        }
        for (const json& include : *includes) {
            if (!include.is_string()) {
                return refused(name, "an include is not a name");
            }
            const std::string& include_name = include.get_ref<const std::string&>();
            if (include_name.empty()) {
                continue;
            }
            const erhe::texgen::Global_chunk* chunk = find_include(include_name);
            if (chunk == nullptr) {
                return refused(name, fmt::format("include '{}' has no chunk in texture_node_includes", include_name));
            }
            descriptor.includes.push_back(chunk);
        }
    }
    for (const json& item : model.inputs) {
        if (std::string reason = read_input(item, descriptor); !reason.empty()) {
            return refused(name, std::move(reason));
        }
    }
    for (const json& item : model.parameters) {
        if (std::string reason = read_parameter(item, instance_values, descriptor); !reason.empty()) {
            return refused(name, std::move(reason));
        }
    }
    // The names of every arity: those of the largest hold those of each smaller one.
    for (const std::size_t arity : {std::size_t{1}, erhe::texgen::max_generic_arity}) {
        const erhe::texgen::Node_descriptor expanded = erhe::texgen::expand_generic(descriptor, arity);
        std::unordered_set<std::string_view> item_names;
        item_names.reserve(expanded.inputs.size() + expanded.parameters.size());
        if (std::string reason = check_item_names(expanded.inputs, "input", item_names); !reason.empty()) {
            return refused(name, std::move(reason));
        }
        if (std::string reason = check_item_names(expanded.parameters, "parameter", item_names); !reason.empty()) {
            return refused(name, std::move(reason));
        }
        if (!descriptor.is_generic()) {
            break;
        }
    }
    for (const json& item : model.outputs) {
        const std::string type_name = string_member(item, "type");
        const std::optional<Value_type> type = value_type_of(type_name);
        if (!type.has_value()) {
            return refused(name, fmt::format("an output has type '{}', which erhe lacks", type_name));
        }
        std::string expression;
        if (!multiline(member(item, type_name), expression)) {
            return refused(name, "an output expression is an array holding a non-string");
        }
        descriptor.outputs.push_back(erhe::texgen::Output_descriptor{.type = type.value(), .expression = expression});
    }
    if (descriptor.outputs.empty()) {
        return refused(name, "the shader_model has no output");
    }
    descriptor.global   = model.global_text;
    descriptor.code     = model.code;
    descriptor.instance = model.instance;
    std::vector<std::string*> glsl_texts{&descriptor.global, &descriptor.code, &descriptor.instance};
    for (erhe::texgen::Input_descriptor& input : descriptor.inputs) {
        glsl_texts.push_back(&input.default_expression);
    }
    for (erhe::texgen::Output_descriptor& output : descriptor.outputs) {
        glsl_texts.push_back(&output.expression);
    }
    for (Parameter_descriptor& parameter : descriptor.parameters) {
        for (erhe::texgen::Enum_value& value : parameter.enum_values) {
            glsl_texts.push_back(&value.code);
        }
    }
    if (uses_int_seed(descriptor, glsl_texts)) {
        make_seed_int(glsl_texts);
    }
    if (std::string reason = rename_glsl_reserved_words(glsl_texts); !reason.empty()) {
        return refused(name, std::move(reason));
    }
    if (std::string reason = rename_shadowed_builtins(glsl_texts); !reason.empty()) {
        return refused(name, std::move(reason));
    }
    if (std::string reason = rename_global_functions(descriptor, glsl_texts); !reason.empty()) {
        return refused(name, std::move(reason));
    }
    add_godot_constants(glsl_texts, descriptor);
    // A #for block repeats per arity: the limit is measured on the largest expansion.
    if (const std::size_t bytes = glsl_bytes(erhe::texgen::expand_generic(descriptor, texture_node_max_arity(descriptor))); bytes > embedded_descriptor_max_glsl_bytes) {
        return refused(name, fmt::format("{} bytes of GLSL, over the limit of {}", bytes, embedded_descriptor_max_glsl_bytes));
    }
    embedded.descriptor = erhe::texgen::expand_generic(descriptor, 1);
    if (descriptor.is_generic()) {
        embedded.generic_template = std::move(descriptor);
    }

    embedded.source = json::object();
    embedded.source["shader_model"] = model_object;
    if (!instance_values.empty()) {
        embedded.source["parameters"] = instance_values;
    }
    return Embedded_descriptor_result{.embedded = std::make_shared<const Embedded_descriptor>(std::move(embedded)), .refusal = {}};
}

auto make_shader_model_json(const erhe::texgen::Node_descriptor& descriptor, std::string& out_refusal) -> json
{
    const auto type_name = [](const Value_type type) -> const char* {
        switch (type) {
            case Value_type::grayscale: return "f";
            case Value_type::rgb:       return "rgb";
            case Value_type::rgba:      return "rgba";
            case Value_type::sdf2d:     return "sdf2d";
            case Value_type::fill:      return "fill";
            default:                    return nullptr;
        }
    };
    json model = json::object();
    model["name"] = descriptor.label;
    json includes = json::array();
    for (const erhe::texgen::Global_chunk* chunk : descriptor.includes) {
        if (find_include(chunk->name) == nullptr) {
            out_refusal = fmt::format("include '{}' has no chunk in texture_node_includes", chunk->name);
            return json{};
        }
        includes.push_back(chunk->name);
    }
    model["includes"] = std::move(includes);
    json inputs = json::array();
    for (const erhe::texgen::Input_descriptor& input : descriptor.inputs) {
        const char* type = type_name(input.type);
        if (type == nullptr) {
            out_refusal = fmt::format("input '{}' has a type a shader_model cannot name", input.name);
            return json{};
        }
        json item = {{"name", input.name}, {"type", type}, {"default", input.default_expression}};
        if (input.function) {
            item["function"] = true;
        }
        inputs.push_back(std::move(item));
    }
    model["inputs"] = std::move(inputs);
    json outputs = json::array();
    for (const erhe::texgen::Output_descriptor& output : descriptor.outputs) {
        const char* type = type_name(output.type);
        if (type == nullptr) {
            out_refusal = "an output has a type a shader_model cannot name";
            return json{};
        }
        outputs.push_back({{"type", type}, {type, output.expression}});
    }
    model["outputs"] = std::move(outputs);
    json parameters = json::array();
    for (const Parameter_descriptor& parameter : descriptor.parameters) {
        json item = {{"name", parameter.name}, {"label", parameter.label}};
        switch (parameter.kind) {
            case Parameter_kind::float_parameter: {
                item["type"]    = "float";
                item["default"] = parameter.default_float;
                item["min"]     = parameter.min_value;
                item["max"]     = parameter.max_value;
                item["step"]    = parameter.step;
                break;
            }
            case Parameter_kind::color_parameter: {
                item["type"]    = "color";
                item["default"] = {{"r", parameter.default_color[0]}, {"g", parameter.default_color[1]}, {"b", parameter.default_color[2]}, {"a", parameter.default_color[3]}};
                break;
            }
            case Parameter_kind::enum_parameter: {
                json values = json::array();
                for (const erhe::texgen::Enum_value& value : parameter.enum_values) {
                    values.push_back({{"name", value.label}, {"value", value.code}});
                }
                item["type"]    = "enum";
                item["values"]  = std::move(values);
                item["default"] = parameter.default_enum_index;
                break;
            }
            case Parameter_kind::bool_parameter: {
                item["type"]    = "boolean";
                item["default"] = parameter.default_bool;
                break;
            }
            case Parameter_kind::size_parameter: {
                item["type"]    = "size";
                item["first"]   = parameter.min_size_exponent;
                item["last"]    = parameter.max_size_exponent;
                item["default"] = parameter.default_size_exponent;
                break;
            }
            case Parameter_kind::gradient_parameter: {
                json points = json::array();
                for (const erhe::texgen::Gradient_stop& stop : parameter.default_gradient_stops) {
                    points.push_back({{"pos", stop.position}, {"r", stop.color[0]}, {"g", stop.color[1]}, {"b", stop.color[2]}, {"a", stop.color[3]}});
                }
                item["type"]    = "gradient";
                item["default"] = {{"interpolation", static_cast<int>(parameter.default_gradient_interpolation)}, {"points", std::move(points)}};
                break;
            }
            case Parameter_kind::curve_parameter: {
                json points = json::array();
                for (const erhe::texgen::Curve_point& point : parameter.default_curve_points) {
                    points.push_back({{"x", point.x}, {"y", point.y}, {"ls", point.left_slope}, {"rs", point.right_slope}});
                }
                item["type"]    = "curve";
                item["default"] = {{"points", std::move(points)}};
                break;
            }
            case Parameter_kind::polygon_parameter: {
                json points = json::array();
                for (const erhe::texgen::Point_2d& point : parameter.default_polygon_points) {
                    points.push_back({{"x", point.x}, {"y", point.y}});
                }
                item["type"]    = parameter.polygon_closed ? "polygon" : "polyline";
                item["default"] = {{"points", std::move(points)}};
                break;
            }
            case Parameter_kind::splines_parameter: {
                json values = json::array();
                for (const erhe::texgen::Spline_point& point : parameter.default_splines_points) {
                    values.push_back(point.x);
                    values.push_back(point.y);
                    values.push_back(point.width);
                    values.push_back(point.offset);
                }
                item["type"]    = "splines";
                item["default"] = {{"values", std::move(values)}};
                break;
            }
            case Parameter_kind::lattice_parameter: {
                json points = json::array();
                for (const erhe::texgen::Point_2d& point : parameter.default_lattice_points) {
                    points.push_back({{"x", point.x}, {"y", point.y}});
                }
                item["type"]    = "lattice";
                item["default"] = {{"size", {{"x", parameter.default_lattice_size_x}, {"y", parameter.default_lattice_size_y}}}, {"points", std::move(points)}};
                break;
            }
            default: {
                out_refusal = fmt::format("parameter '{}' has a kind a shader_model cannot name", parameter.name);
                return json{};
            }
        }
        parameters.push_back(std::move(item));
    }
    model["parameters"] = std::move(parameters);
    model["global"]     = descriptor.global;
    model["code"]       = descriptor.code;
    model["instance"]   = descriptor.instance;
    return model;
}

auto embedded_descriptor_json(const Embedded_descriptor& embedded) -> json
{
    json entry = embedded.source;
    entry["name"] = embedded.name;
    return entry;
}

auto Embedded_descriptor_table::get_graph_kind() const -> std::string_view
{
    return "texture graph";
}

auto Embedded_descriptor_table::get_group_name_prefix() const -> std::string_view
{
    return group_name_prefix;
}

auto Embedded_descriptor_table::find_group_descriptor(const std::string_view name) const -> std::shared_ptr<const Embedded_group_descriptor>
{
    return find(name);
}

auto Embedded_descriptor_table::read_asset_descriptor_names(const json& asset, std::vector<std::string>& out_names) const -> std::string
{
    if (!asset.contains("descriptors")) {
        return {};
    }
    if (!asset["descriptors"].is_array()) {
        return "the asset's 'descriptors' is not an array";
    }
    for (const json& entry : asset["descriptors"]) {
        if (entry.is_object() && entry.contains("name") && entry["name"].is_string()) {
            out_names.push_back(entry["name"].get<std::string>());
        }
    }
    return {};
}

auto Embedded_descriptor_table::find(const std::string_view name) const -> std::shared_ptr<const Embedded_descriptor>
{
    for (const std::shared_ptr<const Embedded_descriptor>& entry : m_entries) {
        if (entry->name == name) {
            return entry;
        }
    }
    return {};
}

auto Embedded_descriptor_table::add(const std::shared_ptr<const Embedded_descriptor>& embedded, std::string& out_refusal) -> std::shared_ptr<const Embedded_descriptor>
{
    const std::shared_ptr<const Embedded_descriptor> held = find(embedded->name);
    if (!held) {
        m_entries.push_back(embedded);
        return embedded;
    }
    if (held->source == embedded->source) {
        return held;
    }
    out_refusal = fmt::format("embedded descriptor '{}' differs from the one of that name the graph holds", embedded->name);
    return {};
}

auto Embedded_descriptor_table::read_json(const json& descriptors) -> std::string
{
    if (!descriptors.is_array()) {
        return "'descriptors' is not an array";
    }
    if (descriptors.size() > embedded_descriptor_max_count) {
        return fmt::format("'descriptors' holds {} entries, over the limit of {}", descriptors.size(), embedded_descriptor_max_count);
    }
    Embedded_descriptor_table table = *this;
    for (const json& entry : descriptors) {
        const json* name = member(entry, "name");
        if ((name == nullptr) || !name->is_string()) {
            return "a 'descriptors' entry has no name";
        }
        const Embedded_descriptor_result result = make_embedded_descriptor(name->get_ref<const std::string&>(), entry);
        if (!result.embedded) {
            return result.refusal;
        }
        std::string refusal;
        if (!table.add(result.embedded, refusal)) {
            return refusal;
        }
    }
    *this = std::move(table);
    return {};
}

auto Embedded_descriptor_table::get_entries() const -> const std::vector<std::shared_ptr<const Embedded_descriptor>>&
{
    return m_entries;
}

} // namespace editor
