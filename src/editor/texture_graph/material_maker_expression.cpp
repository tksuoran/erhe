#include "texture_graph/material_maker_expression.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <utility>

namespace editor {

namespace {

// gen_shader.gd WORD_LETTERS: the characters of a $<name>.
[[nodiscard]] auto is_word_letter(const char c) -> bool
{
    return
        ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '_') || (c == '?');
}

// gen_base.gd find_matching_parenthesis(): the index of the ')' closing the '(' at start, -1 when none.
[[nodiscard]] auto find_matching_parenthesis(const std::string& text, const long long start) -> long long
{
    const long long length = static_cast<long long>(text.size());
    long long       level  = 0;
    long long       i      = start;
    while (i < length) {
        const char c = text[static_cast<std::size_t>(i)];
        if (c == '(') {
            ++level;
        } else if (c == ')') {
            --level;
            if (level == 0) {
                return i;
            }
        }
        ++i;
        const std::size_t next_open  = text.find('(', static_cast<std::size_t>(i));
        const std::size_t next_close = text.find(')', static_cast<std::size_t>(i));
        const long long   open       = (next_open  == std::string::npos) ? -1 : static_cast<long long>(next_open);
        const long long   close      = (next_close == std::string::npos) ? -1 : static_cast<long long>(next_close);
        const long long   max_p      = std::max(open, close);
        if (max_p < 0) {
            return -1;
        }
        const long long min_p = std::min(open, close);
        i = (min_p < 0) ? max_p : min_p;
    }
    return i;
}

enum class Keyword_call : unsigned int
{
    none,
    found,
    error
};

// gen_shader.gd find_keyword_call(): the argument text of the first $<keyword>(.
[[nodiscard]] auto find_keyword_call(const std::string& text, const std::string_view keyword, std::string& out_arguments) -> Keyword_call
{
    const std::string search   = fmt::format("${}(", keyword);
    const std::size_t position = text.find(search);
    if (position == std::string::npos) {
        return Keyword_call::none;
    }
    const std::size_t begin = position + search.size();
    const long long   end   = find_matching_parenthesis(text, static_cast<long long>(begin) - 1);
    if (end <= 0) {
        return Keyword_call::error;
    }
    out_arguments = text.substr(begin, static_cast<std::size_t>(end) - begin);
    return out_arguments.empty() ? Keyword_call::none : Keyword_call::found;
}

// Godot's String.replace(): every occurrence, left to right.
void replace_all(std::string& text, const std::string& from, const std::string& to)
{
    std::size_t position = 0;
    while ((position = text.find(from, position)) != std::string::npos) {
        text.replace(position, from.size(), to);
        position += to.size();
    }
}

enum class Rnd_keyword : unsigned int
{
    rnd, // gen_shader.gd replace_rnd()
    rndi // gen_shader.gd replace_rndi()
};

void replace_keyword_calls(std::string& text, const int rnd_offset, const Rnd_keyword which)
{
    const bool             rndi     = (which == Rnd_keyword::rndi);
    const std::string_view keyword  = rndi ? "rndi" : "rnd";
    const std::string_view function = rndi ? "param_rndi" : "param_rnd";
    std::string arguments;
    while (find_keyword_call(text, keyword, arguments) == Keyword_call::found) {
        const std::string call = fmt::format("${}({})", keyword, arguments);
        for (std::size_t position = text.find(call); position != std::string::npos; position = text.find(call)) {
            const double where  = static_cast<double>(position);
            // Godot's "%f": six decimals. replace_rndi() adds its offset outside sin().
            const double offset = rndi ? (std::sin(where) + static_cast<double>(rnd_offset)) : ((std::sin(where + static_cast<double>(rnd_offset)) * 0.5) + 0.5);
            replace_all(text, call, fmt::format("{}({}, $seed+{:.6f})", function, arguments, offset));
        }
    }
}

// --- Formula parsing ---

enum class Token_kind : unsigned int
{
    number,
    identifier,
    variable,
    symbol,
    end
};

class Token
{
public:
    Token_kind  kind{Token_kind::end};
    std::string text;
    bool        integer{false}; // a number without '.' or exponent: GLSL divides two of them as integers
};

[[nodiscard]] auto tokenize(const std::string_view text, std::vector<Token>& out_tokens, std::string& out_error) -> bool
{
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if ((c == ' ') || (c == '\t') || (c == '\n') || (c == '\r')) {
            ++i;
            continue;
        }
        if (((c >= '0') && (c <= '9')) || ((c == '.') && ((i + 1) < text.size()) && (text[i + 1] >= '0') && (text[i + 1] <= '9'))) {
            const std::size_t begin   = i;
            bool              integer = true;
            while ((i < text.size()) && (text[i] >= '0') && (text[i] <= '9')) {
                ++i;
            }
            if ((i < text.size()) && (text[i] == '.')) {
                integer = false;
                ++i;
                while ((i < text.size()) && (text[i] >= '0') && (text[i] <= '9')) {
                    ++i;
                }
            }
            if ((i < text.size()) && ((text[i] == 'e') || (text[i] == 'E'))) {
                std::size_t exponent = i + 1;
                if ((exponent < text.size()) && ((text[exponent] == '+') || (text[exponent] == '-'))) {
                    ++exponent;
                }
                if ((exponent < text.size()) && (text[exponent] >= '0') && (text[exponent] <= '9')) {
                    integer = false;
                    i = exponent;
                    while ((i < text.size()) && (text[i] >= '0') && (text[i] <= '9')) {
                        ++i;
                    }
                }
            }
            if ((i < text.size()) && is_word_letter(text[i])) {
                out_error = fmt::format("the number '{}' has a suffix", text.substr(begin, i + 1 - begin));
                return false;
            }
            std::string number{text.substr(begin, i - begin)};
            if (number.front() == '.') {
                number.insert(number.begin(), '0');
            }
            if (number.back() == '.') {
                number.push_back('0');
            }
            out_tokens.push_back(Token{.kind = Token_kind::number, .text = std::move(number), .integer = integer});
            continue;
        }
        if (((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || (c == '_')) {
            const std::size_t begin = i;
            while ((i < text.size()) && (is_word_letter(text[i]) && (text[i] != '?'))) {
                ++i;
            }
            out_tokens.push_back(Token{.kind = Token_kind::identifier, .text = std::string{text.substr(begin, i - begin)}});
            continue;
        }
        if (c == '$') {
            std::string name;
            if (((i + 1) < text.size()) && (text[i + 1] == '(')) {
                const std::size_t close = text.find(')', i + 2);
                if (close == std::string_view::npos) {
                    out_error = "a $( has no closing parenthesis";
                    return false;
                }
                name = std::string{text.substr(i + 2, close - (i + 2))};
                i    = close + 1;
            } else {
                const std::size_t begin = i + 1;
                i = begin;
                while ((i < text.size()) && is_word_letter(text[i])) {
                    ++i;
                }
                name = std::string{text.substr(begin, i - begin)};
            }
            if (name.empty()) {
                out_error = "a $ names no variable";
                return false;
            }
            out_tokens.push_back(Token{.kind = Token_kind::variable, .text = std::move(name)});
            continue;
        }
        static constexpr std::string_view two_character_symbols[] = {"&&", "||", "==", "!=", "<=", ">="};
        bool two = false;
        for (const std::string_view symbol : two_character_symbols) {
            if (text.substr(i, 2) == symbol) {
                out_tokens.push_back(Token{.kind = Token_kind::symbol, .text = std::string{symbol}});
                i  += 2;
                two = true;
                break;
            }
        }
        if (two) {
            continue;
        }
        if (std::string_view{"+-*/%()<>,?:!."}.find(c) != std::string_view::npos) {
            out_tokens.push_back(Token{.kind = Token_kind::symbol, .text = std::string(1, c)});
            ++i;
            continue;
        }
        std::size_t end = i + 1; // of the whole UTF-8 character
        while ((end < text.size()) && ((static_cast<unsigned char>(text[end]) & 0xc0u) == 0x80u)) {
            ++end;
        }
        out_error = fmt::format("the character '{}' has no counterpart", text.substr(i, end - i));
        return false;
    }
    out_tokens.push_back(Token{});
    return true;
}

enum class Formula_kind : unsigned int
{
    number,
    variable,
    constant, // a Godot constant (PI, TAU)
    call,
    unary,
    binary,
    ternary
};

class Formula
{
public:
    Formula_kind                          kind{Formula_kind::number};
    std::string                           text;  // number, variable or constant name, function name, operator
    bool                                  integer{false};
    std::vector<std::unique_ptr<Formula>> children;
};

class Parser
{
public:
    explicit Parser(std::vector<Token>&& tokens) : m_tokens{std::move(tokens)} {}

    auto parse(std::string& out_error) -> std::unique_ptr<Formula>
    {
        std::unique_ptr<Formula> formula = ternary();
        if (m_error.empty() && (peek().kind != Token_kind::end)) {
            m_error = fmt::format("unexpected '{}'", peek().text);
        }
        if (!m_error.empty()) {
            out_error = m_error;
            return {};
        }
        return formula;
    }

private:
    [[nodiscard]] auto peek() const -> const Token& { return m_tokens[m_position]; }

    [[nodiscard]] auto is_symbol(const std::string_view symbol) const -> bool
    {
        return (peek().kind == Token_kind::symbol) && (peek().text == symbol);
    }

    auto expect(const std::string_view symbol) -> bool
    {
        if (!is_symbol(symbol)) {
            if (m_error.empty()) {
                m_error = fmt::format("expected '{}'", symbol);
            }
            return false;
        }
        ++m_position;
        return true;
    }

    [[nodiscard]] static auto make(const Formula_kind kind, std::string text) -> std::unique_ptr<Formula>
    {
        std::unique_ptr<Formula> formula = std::make_unique<Formula>();
        formula->kind = kind;
        formula->text = std::move(text);
        return formula;
    }

    auto ternary() -> std::unique_ptr<Formula>
    {
        std::unique_ptr<Formula> condition = binary(0);
        if (!m_error.empty() || !is_symbol("?")) {
            return condition;
        }
        ++m_position;
        std::unique_ptr<Formula> when_true = ternary();
        if (!expect(":")) {
            return {};
        }
        std::unique_ptr<Formula> when_false = ternary();
        std::unique_ptr<Formula> formula = make(Formula_kind::ternary, "?");
        formula->children.push_back(std::move(condition));
        formula->children.push_back(std::move(when_true));
        formula->children.push_back(std::move(when_false));
        return formula;
    }

    // GLSL precedence, lowest first.
    static constexpr std::string_view c_levels[][4] = {
        {"||", "", "", ""},
        {"&&", "", "", ""},
        {"==", "!=", "", ""},
        {"<", "<=", ">", ">="},
        {"+", "-", "", ""},
        {"*", "/", "%", ""}
    };

    [[nodiscard]] auto level_operator(const std::size_t level) const -> std::string_view
    {
        if (peek().kind != Token_kind::symbol) {
            return {};
        }
        for (const std::string_view op : c_levels[level]) {
            if (!op.empty() && (peek().text == op)) {
                return op;
            }
        }
        return {};
    }

    auto binary(const std::size_t level) -> std::unique_ptr<Formula>
    {
        if (level == std::size(c_levels)) {
            return unary();
        }
        std::unique_ptr<Formula> left = binary(level + 1);
        while (m_error.empty()) {
            const std::string_view op = level_operator(level);
            if (op.empty()) {
                break;
            }
            ++m_position;
            std::unique_ptr<Formula> right = binary(level + 1);
            std::unique_ptr<Formula> node  = make(Formula_kind::binary, std::string{op});
            node->children.push_back(std::move(left));
            node->children.push_back(std::move(right));
            left = std::move(node);
        }
        return left;
    }

    auto unary() -> std::unique_ptr<Formula>
    {
        if (is_symbol("-") || is_symbol("+") || is_symbol("!")) {
            std::unique_ptr<Formula> node = make(Formula_kind::unary, peek().text);
            ++m_position;
            node->children.push_back(unary());
            return node;
        }
        return primary();
    }

    auto primary() -> std::unique_ptr<Formula>
    {
        const Token& token = peek();
        std::unique_ptr<Formula> result;
        if (token.kind == Token_kind::number) {
            result = make(Formula_kind::number, token.text);
            result->integer = token.integer;
            ++m_position;
        } else if (token.kind == Token_kind::variable) {
            result = make(Formula_kind::variable, token.text);
            ++m_position;
            if (is_symbol("(")) {
                m_error = fmt::format("${}( calls an input or keyword", token.text);
                return {};
            }
        } else if (token.kind == Token_kind::identifier) {
            const std::string name = token.text;
            ++m_position;
            if (is_symbol("(")) {
                ++m_position;
                result = make(Formula_kind::call, name);
                if (!is_symbol(")")) {
                    for (;;) {
                        result->children.push_back(ternary());
                        if (!m_error.empty() || !is_symbol(",")) {
                            break;
                        }
                        ++m_position;
                    }
                }
                if (!expect(")")) {
                    return {};
                }
            } else {
                result = make(Formula_kind::constant, name);
            }
        } else if ((token.kind == Token_kind::symbol) && (token.text == "(")) {
            ++m_position;
            result = ternary();
            if (!expect(")")) {
                return {};
            }
        } else {
            if (m_error.empty()) {
                m_error = (token.kind == Token_kind::end) ? std::string{"the formula ends early"} : fmt::format("unexpected '{}'", token.text);
            }
            return {};
        }
        if (is_symbol(".")) {
            m_error = "a member or swizzle ('.') has no counterpart";
            return {};
        }
        return result;
    }

    std::vector<Token> m_tokens;
    std::size_t        m_position{0};
    std::string        m_error;
};

// --- Emission as a tinyexpr formula ---

// Binding strength of an emitted text: additive < multiplicative < unary < primary.
enum class Precedence : int
{
    additive       = 1,
    multiplicative = 2,
    unary          = 3,
    primary        = 4
};

class Emitted
{
public:
    std::string text;
    Precedence  precedence{Precedence::primary};
};

[[nodiscard]] auto at_least(const Emitted& emitted, const Precedence precedence) -> std::string
{
    return (static_cast<int>(emitted.precedence) >= static_cast<int>(precedence)) ? emitted.text : fmt::format("({})", emitted.text);
}

class Function_map
{
public:
    std::string_view from;
    std::string_view to;
    std::size_t      arity;
};

// GLSL and Godot names whose erhe::property function takes the same arguments (doc/editor/texture_graph.md).
constexpr Function_map c_function_map[] = {
    {"abs",   "abs",   1}, {"acos", "acos", 1}, {"asin", "asin", 1}, {"atan", "atan", 1}, {"atan2", "atan2", 2},
    {"ceil",  "ceil",  1}, {"cos",  "cos",  1}, {"cosh", "cosh", 1}, {"exp",  "exp",  1}, {"floor", "floor", 1},
    {"pow",   "pow",   2}, {"sin",  "sin",  1}, {"sinh", "sinh", 1}, {"sqrt", "sqrt", 1}, {"tan",   "tan",   1},
    {"tanh",  "tanh",  1}, {"min",  "min",  2}, {"max",  "max",  2}, {"clamp", "clamp", 3}, {"step", "step", 2},
    {"smoothstep", "smoothstep", 3}, {"sign", "sign", 1}, {"round", "round", 1},
    {"fract", "frac", 1}, {"mix", "lerp", 3}, {"lerp", "lerp", 3},
    {"radians", "rad", 1}, {"deg_to_rad", "rad", 1}, {"deg2rad", "rad", 1},
    {"degrees", "deg", 1}, {"rad_to_deg", "deg", 1}, {"rad2deg", "deg", 1},
    {"log", "ln", 1}, {"exp2", "", 1}, {"log2", "", 1}, {"inversesqrt", "", 1}, {"trunc", "", 1}, {"int", "", 1},
    {"float", "", 1}, {"mod", "", 2}, {"fposmod", "", 2}, {"fmod", "", 2},
    {"param_rnd", "rnd", 3}, {"param_rndi", "rndi", 3}
};

class Emitter
{
public:
    explicit Emitter(const Material_maker_variable_text& variable) : m_variable{variable} {}

    auto emit(const Formula& formula, std::string& out_error) -> std::optional<Emitted>
    {
        std::optional<Emitted> result = emit_node(formula);
        if (!result.has_value()) {
            out_error = m_error;
        }
        return result;
    }

private:
    auto fail(std::string error) -> std::optional<Emitted>
    {
        if (m_error.empty()) {
            m_error = std::move(error);
        }
        return std::nullopt;
    }

    auto emit_node(const Formula& formula) -> std::optional<Emitted>
    {
        switch (formula.kind) {
            case Formula_kind::number: {
                return Emitted{.text = formula.text, .precedence = Precedence::primary};
            }
            case Formula_kind::variable: {
                std::string error;
                const std::optional<std::string> text = m_variable(formula.text, error);
                if (!text.has_value()) {
                    return fail(std::move(error));
                }
                return Emitted{.text = text.value(), .precedence = Precedence::primary};
            }
            case Formula_kind::constant: {
                if (formula.text == "PI") {
                    return Emitted{.text = "pi", .precedence = Precedence::primary};
                }
                if (formula.text == "TAU") {
                    return Emitted{.text = "2 * pi", .precedence = Precedence::multiplicative};
                }
                return fail(fmt::format("the name '{}' has no counterpart", formula.text));
            }
            case Formula_kind::unary: {
                std::optional<Emitted> operand = emit_node(*formula.children[0]);
                if (!operand.has_value()) {
                    return std::nullopt;
                }
                if (formula.text == "!") {
                    return Emitted{.text = fmt::format("not({})", operand->text), .precedence = Precedence::primary};
                }
                if (formula.text == "+") {
                    return operand;
                }
                return Emitted{.text = "-" + at_least(operand.value(), Precedence::primary), .precedence = Precedence::unary};
            }
            case Formula_kind::ternary: {
                std::optional<Emitted> condition  = emit_node(*formula.children[0]);
                std::optional<Emitted> when_true  = condition.has_value() ? emit_node(*formula.children[1]) : std::nullopt;
                std::optional<Emitted> when_false = when_true.has_value() ? emit_node(*formula.children[2]) : std::nullopt;
                if (!when_false.has_value()) {
                    return std::nullopt;
                }
                return Emitted{.text = fmt::format("select({}, {}, {})", condition->text, when_true->text, when_false->text), .precedence = Precedence::primary};
            }
            case Formula_kind::binary: {
                return emit_binary(formula);
            }
            case Formula_kind::call: {
                return emit_call(formula);
            }
            default: {
                return fail("an unknown formula node");
            }
        }
    }

    // GLSL types a subexpression int when it is integer literals under + - * / % and unary - or +.
    [[nodiscard]] static auto is_integer(const Formula& formula) -> bool
    {
        switch (formula.kind) {
            case Formula_kind::number: return formula.integer;
            case Formula_kind::unary:  return ((formula.text == "-") || (formula.text == "+")) && is_integer(*formula.children[0]);
            case Formula_kind::binary: {
                const std::string& op = formula.text;
                const bool arithmetic = (op == "+") || (op == "-") || (op == "*") || (op == "/") || (op == "%");
                return arithmetic && is_integer(*formula.children[0]) && is_integer(*formula.children[1]);
            }
            default: return false;
        }
    }

    // The value of an is_integer() subexpression in GLSL's 32-bit int arithmetic; division truncates toward zero.
    auto integer_value(const Formula& formula) -> std::optional<long long>
    {
        constexpr long long int_min = std::numeric_limits<std::int32_t>::min();
        constexpr long long int_max = std::numeric_limits<std::int32_t>::max();
        std::optional<long long> result;
        if (formula.kind == Formula_kind::number) {
            result = std::strtoll(formula.text.c_str(), nullptr, 10);
        } else if (formula.kind == Formula_kind::unary) {
            const std::optional<long long> operand = integer_value(*formula.children[0]);
            if (!operand.has_value()) {
                return std::nullopt;
            }
            result = (formula.text == "-") ? -operand.value() : operand.value();
        } else {
            const std::optional<long long> left  = integer_value(*formula.children[0]);
            const std::optional<long long> right = left.has_value() ? integer_value(*formula.children[1]) : std::nullopt;
            if (!right.has_value()) {
                return std::nullopt;
            }
            const std::string& op = formula.text;
            if (((op == "/") || (op == "%")) && (right.value() == 0)) {
                static_cast<void>(fail("an integer division by zero"));
                return std::nullopt;
            }
            result =
                (op == "+") ? (left.value() + right.value()) :
                (op == "-") ? (left.value() - right.value()) :
                (op == "*") ? (left.value() * right.value()) :
                (op == "/") ? (left.value() / right.value()) : (left.value() % right.value());
        }
        if ((result.value() < int_min) || (result.value() > int_max)) {
            static_cast<void>(fail("an integer outside GLSL's int range"));
            return std::nullopt;
        }
        return result;
    }

    auto emit_binary(const Formula& formula) -> std::optional<Emitted>
    {
        const Formula& left_node  = *formula.children[0];
        const Formula& right_node = *formula.children[1];
        const std::string& op = formula.text;
        if ((op == "/") && is_integer(left_node) && is_integer(right_node)) {
            // GLSL and Godot divide two ints as ints; erhe's expressions divide floats, so the quotient is written.
            const std::optional<long long> quotient = integer_value(formula);
            if (!quotient.has_value()) {
                return std::nullopt;
            }
            return Emitted{.text = material_maker_formula_number(static_cast<double>(quotient.value())), .precedence = Precedence::primary};
        }
        std::optional<Emitted> left  = emit_node(left_node);
        std::optional<Emitted> right = left.has_value() ? emit_node(right_node) : std::nullopt;
        if (!right.has_value()) {
            return std::nullopt;
        }
        if ((op == "+") || (op == "-")) {
            return Emitted{.text = fmt::format("{} {} {}", at_least(left.value(), Precedence::additive), op, at_least(right.value(), Precedence::multiplicative)), .precedence = Precedence::additive};
        }
        if ((op == "*") || (op == "/") || (op == "%")) {
            return Emitted{.text = fmt::format("{} {} {}", at_least(left.value(), Precedence::multiplicative), op, at_least(right.value(), Precedence::unary)), .precedence = Precedence::multiplicative};
        }
        const char* function =
            (op == "<")  ? "lt" : (op == "<=") ? "le" : (op == ">")  ? "gt" : (op == ">=") ? "ge" :
            (op == "==") ? "eq" : (op == "!=") ? "ne" : (op == "&&") ? "and" : "or";
        return Emitted{.text = fmt::format("{}({}, {})", function, left->text, right->text), .precedence = Precedence::primary};
    }

    auto emit_call(const Formula& formula) -> std::optional<Emitted>
    {
        const std::string& name = formula.text;
        const Function_map* map = nullptr;
        for (const Function_map& entry : c_function_map) {
            if ((entry.from == name) && ((entry.arity == formula.children.size()) || ((name == "atan") && (formula.children.size() == 2)))) {
                map = &entry;
                break;
            }
        }
        if (map == nullptr) {
            const bool known = std::any_of(std::begin(c_function_map), std::end(c_function_map), [&name](const Function_map& entry) { return entry.from == name; });
            return fail(known
                ? fmt::format("function '{}' takes another number of arguments", name)
                : fmt::format("function '{}' has no counterpart in erhe's expression functions", name));
        }
        std::vector<Emitted> arguments;
        for (const std::unique_ptr<Formula>& child : formula.children) {
            if (((map->to == "rnd") || (map->to == "rndi")) && (arguments.size() == 2)) {
                std::optional<Emitted> seed = emit_rnd_seed(*child);
                if (!seed.has_value()) {
                    return std::nullopt;
                }
                arguments.push_back(std::move(seed.value()));
                continue;
            }
            std::optional<Emitted> argument = emit_node(*child);
            if (!argument.has_value()) {
                return std::nullopt;
            }
            arguments.push_back(std::move(argument.value()));
        }
        if ((name == "atan") && (arguments.size() == 2)) {
            return Emitted{.text = fmt::format("atan2({}, {})", arguments[0].text, arguments[1].text), .precedence = Precedence::primary};
        }
        if (!map->to.empty()) {
            std::string text = fmt::format("{}(", map->to);
            for (std::size_t i = 0; i < arguments.size(); ++i) {
                text += (i == 0) ? arguments[i].text : (", " + arguments[i].text);
            }
            text += ")";
            return Emitted{.text = std::move(text), .precedence = Precedence::primary};
        }
        const std::string x = at_least(arguments[0], Precedence::primary);
        if (name == "exp2") {
            return Emitted{.text = fmt::format("pow(2, {})", arguments[0].text), .precedence = Precedence::primary};
        }
        if (name == "log2") {
            return Emitted{.text = fmt::format("ln({}) / ln(2)", arguments[0].text), .precedence = Precedence::multiplicative};
        }
        if (name == "inversesqrt") {
            return Emitted{.text = fmt::format("1 / sqrt({})", arguments[0].text), .precedence = Precedence::multiplicative};
        }
        if ((name == "trunc") || (name == "int")) {
            return Emitted{.text = fmt::format("sign({0}) * floor(abs({0}))", arguments[0].text), .precedence = Precedence::multiplicative};
        }
        if (name == "float") {
            return arguments[0];
        }
        const std::string y = at_least(arguments[1], Precedence::primary);
        if (name == "fmod") {
            return Emitted{.text = fmt::format("{} % {}", x, y), .precedence = Precedence::multiplicative};
        }
        // GLSL mod() and Godot fposmod(): x - y * floor(x / y).
        return Emitted{.text = fmt::format("{0} - {1} * floor({0} / {1})", x, y), .precedence = Precedence::additive};
    }

    // param_rnd's seed $seed+<offset>: GLSL adds the float32 offset, so the formula holds its exact value.
    // replace_rndi() writes a negative offset as $seed+-<number>, a negated literal.
    auto emit_rnd_seed(const Formula& formula) -> std::optional<Emitted>
    {
        const bool seed_plus =
            (formula.kind == Formula_kind::binary) && (formula.text == "+") &&
            (formula.children[0]->kind == Formula_kind::variable) && (formula.children[0]->text == "seed");
        const Formula* const addend  = seed_plus ? formula.children[1].get() : nullptr;
        const bool           negated = (addend != nullptr) && (addend->kind == Formula_kind::unary) && (addend->text == "-") && (addend->children[0]->kind == Formula_kind::number);
        const Formula* const number  = negated ? addend->children[0].get() : addend;
        if ((number == nullptr) || (number->kind != Formula_kind::number)) {
            return emit_node(formula);
        }
        std::optional<Emitted> seed = emit_node(*formula.children[0]);
        if (!seed.has_value()) {
            return std::nullopt;
        }
        const float magnitude = std::strtof(number->text.c_str(), nullptr);
        const float offset    = negated ? -magnitude : magnitude;
        return Emitted{.text = fmt::format("{} + {}", seed->text, material_maker_formula_number(static_cast<double>(offset))), .precedence = Precedence::additive};
    }

    const Material_maker_variable_text& m_variable;
    std::string                         m_error;
};

} // anonymous namespace

auto material_maker_replace_rnd(const std::string_view text, const int rnd_offset) -> std::string
{
    std::string result{text};
    replace_keyword_calls(result, rnd_offset, Rnd_keyword::rnd);
    replace_keyword_calls(result, rnd_offset, Rnd_keyword::rndi);
    return result;
}

auto material_maker_variables(const std::string_view text) -> std::vector<Material_maker_variable_use>
{
    std::vector<Material_maker_variable_use> uses;
    for (std::size_t i = text.find('$'); i != std::string_view::npos; i = text.find('$', i + 1)) {
        std::string name;
        std::size_t end = i + 1;
        if ((end < text.size()) && (text[end] == '(')) {
            const std::size_t close = text.find(')', end + 1);
            if (close == std::string_view::npos) {
                break;
            }
            name = std::string{text.substr(end + 1, close - (end + 1))};
            end  = close + 1;
        } else {
            while ((end < text.size()) && is_word_letter(text[end])) {
                ++end;
            }
            name = std::string{text.substr(i + 1, end - (i + 1))};
        }
        if (!name.empty()) {
            uses.push_back(Material_maker_variable_use{.name = std::move(name), .call = (end < text.size()) && (text[end] == '(')});
        }
    }
    return uses;
}

auto replace_material_maker_variable(const std::string_view text, const std::string_view name, const std::string_view replacement) -> std::string
{
    std::string result;
    std::size_t copied = 0;
    for (std::size_t i = text.find('$'); i != std::string_view::npos; i = text.find('$', i + 1)) {
        std::size_t      end = i + 1;
        std::string_view found;
        if ((end < text.size()) && (text[end] == '(')) {
            const std::size_t close = text.find(')', end + 1);
            if (close == std::string_view::npos) {
                break;
            }
            found = text.substr(end + 1, close - (end + 1));
            end   = close + 1;
        } else {
            while ((end < text.size()) && is_word_letter(text[end])) {
                ++end;
            }
            found = text.substr(i + 1, end - (i + 1));
        }
        if (found != name) {
            continue;
        }
        result.append(text.substr(copied, i - copied));
        result.append(replacement);
        copied = end;
        i      = end - 1;
    }
    result.append(text.substr(copied));
    return result;
}

auto translate_material_maker_formula(const std::string_view text, const Material_maker_variable_text& variable, std::string& out_error) -> std::string
{
    std::vector<Token> tokens;
    if (!tokenize(text, tokens, out_error)) {
        return {};
    }
    if (tokens.size() == 1) {
        out_error = "the formula is empty";
        return {};
    }
    Parser parser{std::move(tokens)};
    const std::unique_ptr<Formula> formula = parser.parse(out_error);
    if (!formula) {
        return {};
    }
    Emitter emitter{variable};
    const std::optional<Emitted> emitted = emitter.emit(*formula, out_error);
    return emitted.has_value() ? emitted->text : std::string{};
}

auto material_maker_formula_number(const double value) -> std::string
{
    const std::string text = fmt::format("{}", value);
    return (value < 0.0) ? fmt::format("({})", text) : text;
}

} // namespace editor
