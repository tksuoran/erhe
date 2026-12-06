#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/nodes/texture_node_includes.hpp"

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

// gen_shader.gd expand_generic_code at generic_size 1.
[[nodiscard]] auto expand_generic_code(std::string code) -> std::string
{
    replace_all(code, "#count", "1");
    std::string result;
    std::string_view rest{code};
    while (!rest.empty()) {
        const std::size_t position = rest.find("#for");
        if (position == std::string_view::npos) {
            result += rest;
            break;
        }
        result += rest.substr(0, position);
        rest = rest.substr(position + 4);
        const std::size_t end = rest.find("#end");
        std::string block{(end == std::string_view::npos) ? rest : rest.substr(0, end)};
        rest = (end == std::string_view::npos) ? std::string_view{} : rest.substr(end + 4);
        replace_all(block, "#", "1");
        result += block;
    }
    return result;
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

// Calls visit(position, length) for each identifier token of GLSL text that is no
// $placeholder ($name, $(name)) and no part of a number literal.
template <typename Visit>
void for_each_plain_identifier(const std::string_view text, Visit&& visit)
{
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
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

// The functions GLSL text defines or declares, by name.
[[nodiscard]] auto function_definitions(const std::string& text) -> std::unordered_set<std::string>
{
    static const std::regex definition{R"((\w+)\s+(\w+)\s*\([^()]*\)\s*[{;])"};
    std::unordered_set<std::string> names;
    for (std::sregex_iterator i{text.begin(), text.end(), definition}, end{}; i != end; ++i) {
        const std::string keyword = (*i).str(1);
        if ((keyword != "return") && (keyword != "else") && (keyword != "define")) {
            names.insert((*i).str(2));
        }
    }
    return names;
}

// Gives the functions the model's global defines the name <function>_<descriptor name>, so a
// copy of a function under the name another text defines differently (an old inline tones'
// adjust_levels beside erhe's tones) does not collide. Built-ins and include functions keep theirs.
[[nodiscard]] auto rename_global_functions(const erhe::texgen::Node_descriptor& descriptor, const std::vector<std::string*>& texts) -> std::string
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
    std::string suffix = descriptor.name;
    std::replace_if(suffix.begin(), suffix.end(), [](const char c) { return !is_word_char(c); }, '_');
    const std::unordered_set<std::string> identifiers = collect_identifiers(texts);
    for (const std::string& function : functions) {
        if (identifiers.contains(function + "_" + suffix)) {
            return fmt::format("the global function '{}' cannot be renamed '{}_{}', which is taken", function, function, suffix);
        }
    }
    rename_tokens(texts, [&](const std::string_view text, const std::size_t position, const std::size_t length) -> std::string {
        const std::string token{text.substr(position, length)};
        return (functions.contains(token) && !is_member(text, position)) ? (token + "_" + suffix) : std::string{};
    });
    return {};
}

// Which text of an item generic_range() reads.
enum class Generic_text : unsigned int
{
    name,       // inputs and parameters
    output_text // outputs: the text under the item's type key
};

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

    // The text an output item holds under its type key ("*type" in generic_range()).
    [[nodiscard]] static auto output_text(const json& item) -> std::string
    {
        return string_member(item, string_member(item, "type"));
    }

    // gen_shader.gd get_generic_range: the first run of items whose text holds '#'.
    [[nodiscard]] static auto generic_range(const std::vector<json>& items, const Generic_text generic_text) -> std::pair<int, int>
    {
        int first = -1;
        int last  = -1;
        for (std::size_t i = 0, end = items.size(); i < end; ++i) {
            const std::string text = (generic_text == Generic_text::output_text) ? output_text(items[i]) : string_member(items[i], "name");
            if (text.find('#') != std::string::npos) {
                if (first == -1) {
                    first = static_cast<int>(i);
                } else if (last != -1) {
                    return {-1, -1};
                }
            } else if ((first != -1) && (last == -1)) {
                last = static_cast<int>(i);
            }
        }
        if ((first != -1) && (last == -1)) {
            last = static_cast<int>(items.size());
        }
        return {first, last};
    }

    void expand_generic()
    {
        const std::pair<int, int> input_range     = generic_range(inputs, Generic_text::name);
        const std::pair<int, int> parameter_range = generic_range(parameters, Generic_text::name);
        const std::pair<int, int> output_range    = generic_range(outputs, Generic_text::output_text);
        if ((input_range.first == -1) && (parameter_range.first == -1)) {
            return;
        }
        const auto expand_keys = [](json& item, std::initializer_list<const char*> keys) {
            if (string_member(item, "name").find('#') == std::string::npos) {
                return;
            }
            for (const char* key : keys) {
                if (item.contains(key) && item[key].is_string()) {
                    std::string text = item[key].get<std::string>();
                    replace_all(text, "#", "1");
                    item[key] = text;
                }
            }
        };
        for (json& item : inputs) {
            expand_keys(item, {"name", "label", "shortdesc"});
        }
        for (json& item : parameters) {
            expand_keys(item, {"name", "shortdesc"});
        }
        if (output_range.first != -1) {
            for (int i = output_range.first; i < output_range.second; ++i) {
                json&             item = outputs[static_cast<std::size_t>(i)];
                const std::string key  = string_member(item, "type");
                std::string       text = output_text(item);
                replace_all(text, "#", "1");
                item[key] = text;
            }
        }
        code     = expand_generic_code(code);
        instance = expand_generic_code(instance);
    }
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
    const json*       instance  = member(instance_values, name);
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
    model.expand_generic();

    Embedded_descriptor embedded{};
    embedded.name = std::string{name};
    erhe::texgen::Node_descriptor& descriptor = embedded.descriptor;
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
    std::unordered_set<std::string_view> item_names;
    item_names.reserve(descriptor.inputs.size() + descriptor.parameters.size());
    if (std::string reason = check_item_names(descriptor.inputs, "input", item_names); !reason.empty()) {
        return refused(name, std::move(reason));
    }
    if (std::string reason = check_item_names(descriptor.parameters, "parameter", item_names); !reason.empty()) {
        return refused(name, std::move(reason));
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
    if (std::string reason = rename_glsl_reserved_words(glsl_texts); !reason.empty()) {
        return refused(name, std::move(reason));
    }
    if (std::string reason = rename_shadowed_builtins(glsl_texts); !reason.empty()) {
        return refused(name, std::move(reason));
    }
    if (std::string reason = rename_global_functions(descriptor, glsl_texts); !reason.empty()) {
        return refused(name, std::move(reason));
    }
    if (const std::size_t bytes = glsl_bytes(descriptor); bytes > embedded_descriptor_max_glsl_bytes) {
        return refused(name, fmt::format("{} bytes of GLSL, over the limit of {}", bytes, embedded_descriptor_max_glsl_bytes));
    }

    embedded.source = json::object();
    embedded.source["shader_model"] = model_object;
    if (!instance_values.empty()) {
        embedded.source["parameters"] = instance_values;
    }
    return Embedded_descriptor_result{.embedded = std::make_shared<const Embedded_descriptor>(std::move(embedded)), .refusal = {}};
}

auto embedded_descriptor_json(const Embedded_descriptor& embedded) -> json
{
    json entry = embedded.source;
    entry["name"] = embedded.name;
    return entry;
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
