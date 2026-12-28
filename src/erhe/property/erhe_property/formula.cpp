#include "erhe_property/formula.hpp"

#include "erhe_utility/seeded_random.hpp"
#include "erhe_verify/verify.hpp"

#include "tinyexpr/tinyexpr.h"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace erhe::property {

namespace {

// Functions beyond tinyexpr's own (abs, ceil, floor, sqrt, pow, exp, ln,
// log10, the trigonometric set, fmod, pi, e): the vector-math and logic
// helpers a formula needs, with comparisons as functions because tinyexpr
// has no comparison operators. Logic values are 0 and 1.
auto fn_min       (const double a, const double b) -> double { return (a < b) ? a : b; }
auto fn_max       (const double a, const double b) -> double { return (a > b) ? a : b; }
auto fn_clamp     (const double x, const double lo, const double hi) -> double { return (x < lo) ? lo : (x > hi) ? hi : x; }
auto fn_lerp      (const double a, const double b, const double t) -> double { return a + (b - a) * t; }
auto fn_step      (const double edge, const double x) -> double { return (x < edge) ? 0.0 : 1.0; }
auto fn_smoothstep(const double e0, const double e1, const double x) -> double
{
    const double t = fn_clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
auto fn_sign  (const double x) -> double { return (x > 0.0) ? 1.0 : (x < 0.0) ? -1.0 : 0.0; }
auto fn_round (const double x) -> double { return std::round(x); }
auto fn_single(const double x) -> double { return static_cast<double>(static_cast<float>(x)); }
// The functions of a float: their last bit is not always that of the double ones rounded.
auto fn_single_sin(const double x) -> double { return static_cast<double>(std::sin(static_cast<float>(x))); }
auto fn_single_cos(const double x) -> double { return static_cast<double>(std::cos(static_cast<float>(x))); }
auto fn_single_tan(const double x) -> double { return static_cast<double>(std::tan(static_cast<float>(x))); }
auto fn_frac  (const double x) -> double { return x - std::floor(x); }
auto fn_deg   (const double x) -> double { return x * 57.29577951308232; }
auto fn_rad   (const double x) -> double { return x * 0.017453292519943295; }
auto fn_lt    (const double a, const double b) -> double { return (a <  b) ? 1.0 : 0.0; }
auto fn_le    (const double a, const double b) -> double { return (a <= b) ? 1.0 : 0.0; }
auto fn_gt    (const double a, const double b) -> double { return (a >  b) ? 1.0 : 0.0; }
auto fn_ge    (const double a, const double b) -> double { return (a >= b) ? 1.0 : 0.0; }
auto fn_eq    (const double a, const double b) -> double { return (a == b) ? 1.0 : 0.0; }
auto fn_ne    (const double a, const double b) -> double { return (a != b) ? 1.0 : 0.0; }
auto fn_not   (const double a) -> double { return (a == 0.0) ? 1.0 : 0.0; }
auto fn_and   (const double a, const double b) -> double { return ((a != 0.0) && (b != 0.0)) ? 1.0 : 0.0; }
auto fn_or    (const double a, const double b) -> double { return ((a != 0.0) || (b != 0.0)) ? 1.0 : 0.0; }
auto fn_select(const double c, const double a, const double b) -> double { return (c != 0.0) ? a : b; }

// Material Maker's rand(vec2(s)) (shader_functions.tres) in float32, one rounding per statement as GLSL does;
// cos is the double one rounded to float, as GLSL leaves its precision to the implementation.
auto material_maker_rand(const float seed) -> float
{
    const float a        = seed * 13.9898f;
    const float b        = seed * 8.141f;
    const float dot      = a + b;
    const float quotient = dot / 3.14f;
    const float whole    = std::floor(quotient);
    const float multiple = 3.14f * whole;
    const float modulo   = dot - multiple;
    const float cosine   = static_cast<float>(std::cos(static_cast<double>(modulo)));
    const float scaled   = cosine * 43758.5f;
    return scaled - std::floor(scaled);
}

// param_rnd(minimum, maximum, seed) of shader_functions.tres.
auto material_maker_param_rnd(const float minimum, const float maximum, const float seed) -> float
{
    const float span   = maximum - minimum;
    const float random = material_maker_rand(seed);
    const float offset = span * random;
    return minimum + offset;
}

auto fn_rnd(const double minimum, const double maximum, const double seed) -> double
{
    return static_cast<double>(material_maker_param_rnd(static_cast<float>(minimum), static_cast<float>(maximum), static_cast<float>(seed)));
}

// param_rndi(minimum, maximum, seed): floor(param_rnd(minimum, maximum + 1.0, seed)).
auto fn_rndi(const double minimum, const double maximum, const double seed) -> double
{
    const float upper = static_cast<float>(maximum) + 1.0f;
    return static_cast<double>(std::floor(material_maker_param_rnd(static_cast<float>(minimum), upper, static_cast<float>(seed))));
}

const te_variable c_functions[] = {
    {"min",        reinterpret_cast<const void*>(&fn_min),        TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"max",        reinterpret_cast<const void*>(&fn_max),        TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"clamp",      reinterpret_cast<const void*>(&fn_clamp),      TE_FUNCTION3 | TE_FLAG_PURE, nullptr},
    {"lerp",       reinterpret_cast<const void*>(&fn_lerp),       TE_FUNCTION3 | TE_FLAG_PURE, nullptr},
    {"step",       reinterpret_cast<const void*>(&fn_step),       TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"smoothstep", reinterpret_cast<const void*>(&fn_smoothstep), TE_FUNCTION3 | TE_FLAG_PURE, nullptr},
    {"sign",       reinterpret_cast<const void*>(&fn_sign),       TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"round",      reinterpret_cast<const void*>(&fn_round),      TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"single",     reinterpret_cast<const void*>(&fn_single),     TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"single_sin", reinterpret_cast<const void*>(&fn_single_sin), TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"single_cos", reinterpret_cast<const void*>(&fn_single_cos), TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"single_tan", reinterpret_cast<const void*>(&fn_single_tan), TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"frac",       reinterpret_cast<const void*>(&fn_frac),       TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"deg",        reinterpret_cast<const void*>(&fn_deg),        TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"rad",        reinterpret_cast<const void*>(&fn_rad),        TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"lt",         reinterpret_cast<const void*>(&fn_lt),         TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"le",         reinterpret_cast<const void*>(&fn_le),         TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"gt",         reinterpret_cast<const void*>(&fn_gt),         TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"ge",         reinterpret_cast<const void*>(&fn_ge),         TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"eq",         reinterpret_cast<const void*>(&fn_eq),         TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"ne",         reinterpret_cast<const void*>(&fn_ne),         TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"not",        reinterpret_cast<const void*>(&fn_not),        TE_FUNCTION1 | TE_FLAG_PURE, nullptr},
    {"and",        reinterpret_cast<const void*>(&fn_and),        TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"or",         reinterpret_cast<const void*>(&fn_or),         TE_FUNCTION2 | TE_FLAG_PURE, nullptr},
    {"select",     reinterpret_cast<const void*>(&fn_select),     TE_FUNCTION3 | TE_FLAG_PURE, nullptr},
    {"rnd",        reinterpret_cast<const void*>(&fn_rnd),        TE_FUNCTION3 | TE_FLAG_PURE, nullptr},
    {"rndi",       reinterpret_cast<const void*>(&fn_rndi),       TE_FUNCTION3 | TE_FLAG_PURE, nullptr},
};

constexpr int c_call_flags = TE_FUNCTION0 | TE_CLOSURE0;

// Whether the predicate holds for a node of the tree.
[[nodiscard]] auto any_node(const te_expr* const tree, const auto& predicate) -> bool
{
    if (predicate(*tree)) {
        return true;
    }
    constexpr int c_arity_mask = 7;
    for (int i = 0, end = ((tree->type & c_call_flags) != 0) ? (tree->type & c_arity_mask) : 0; i < end; ++i) {
        if (any_node(static_cast<const te_expr*>(tree->parameters[i]), predicate)) {
            return true;
        }
    }
    return false;
}

// tinyexpr reads a comma outside of a call as "the last one", and gives characters outside of ASCII to isalpha().
[[nodiscard]] auto find_error(const std::string_view text) -> std::string
{
    int depth = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        depth += (c == '(') ? 1 : ((c == ')') ? -1 : 0);
        if ((c == ',') && (depth == 0)) {
            return fmt::format("more than one formula: a comma at position {}", i + 1);
        }
        const unsigned char code = static_cast<unsigned char>(c);
        if ((code == 0) || (code > 127)) {
            return fmt::format("a character that is not ASCII at position {}", i + 1);
        }
    }
    return {};
}

} // anonymous namespace

auto Formula::take_streams(std::string& io_text) -> std::string
{
    const auto is_name  = [](const char c) { return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '_'); };
    const auto get_char = [&io_text](const std::size_t i) { return (i < io_text.size()) ? io_text[i] : '\0'; };
    for (std::size_t i = 0; i < io_text.size(); ) {
        if (io_text[i] == '\'') {
            return fmt::format("a text in quotes at position {}: only stream_draw() and stream_draw_int() take one, as their first argument", i + 1);
        }
        std::size_t end = i;
        while (is_name(get_char(end))) {
            ++end;
        }
        const std::string word = io_text.substr(i, end - i);
        i = std::max(end, i + 1);
        if ((word != "stream_draw") && (word != "stream_draw_int")) {
            continue;
        }
        const auto skip_spaces = [&get_char](std::size_t position) {
            while (get_char(position) == ' ') {
                ++position;
            }
            return position;
        };
        const std::size_t parenthesis = skip_spaces(end);
        const std::size_t open        = skip_spaces(parenthesis + 1);
        const std::size_t close       = (open < io_text.size()) ? io_text.find('\'', open + 1) : std::string::npos;
        if ((get_char(parenthesis) != '(') || (get_char(open) != '\'') || (close == std::string::npos) || (close == (open + 1))) {
            return fmt::format("{}() takes the name of a stream in single quotes as its first argument", word);
        }
        const std::string index = fmt::format("{}", m_streams.size());
        m_streams.push_back(erhe::utility::Seeded_random::get_stream(std::string_view{io_text}.substr(open + 1, close - open - 1)));
        const std::size_t length = close + 1 - open;
        io_text.replace(open, length, fmt::format("{:<{}}", index, length)); // keeps the positions of what follows
        i = close + 1;
    }
    return {};
}

auto Formula::compile(const std::string_view text, const std::span<const std::string_view> variables, std::string& out_error) -> std::unique_ptr<Formula>
{
    std::unique_ptr<Formula> formula{new Formula{}};
    std::string              numbers{text};
    out_error = formula->take_streams(numbers);
    if (out_error.empty()) {
        out_error = find_error(numbers);
    }
    if (!out_error.empty()) {
        return nullptr;
    }
    formula->m_values.assign(variables.size(), 0.0);
    const std::vector<std::string> names{variables.begin(), variables.end()};
    std::vector<te_variable>       lookup;
    lookup.reserve(names.size() + std::size(c_functions) + 4);
    for (std::size_t i = 0; i < names.size(); ++i) {
        lookup.push_back(te_variable{.name = names[i].c_str(), .address = &formula->m_values[i], .type = TE_VARIABLE, .context = nullptr});
    }
    lookup.insert(lookup.end(), std::begin(c_functions), std::end(c_functions));
    const auto add_draw = [&lookup, &formula](const char* const name, const void* const address, const int type) {
        lookup.push_back(te_variable{.name = name, .address = address, .type = type | TE_FLAG_PURE, .context = formula.get()});
    };
    add_draw("draw",            reinterpret_cast<const void*>(&Formula::draw),            TE_CLOSURE2);
    add_draw("draw_int",        reinterpret_cast<const void*>(&Formula::draw_int),        TE_CLOSURE3);
    add_draw("stream_draw",     reinterpret_cast<const void*>(&Formula::stream_draw),     TE_CLOSURE3);
    add_draw("stream_draw_int", reinterpret_cast<const void*>(&Formula::stream_draw_int), TE_CLOSURE4);
    int position = 0;
    formula->m_tree = te_compile(numbers.c_str(), lookup.data(), static_cast<int>(lookup.size()), &position);
    if (formula->m_tree == nullptr) {
        out_error = fmt::format("syntax error near position {}", position);
        return nullptr;
    }
    out_error = formula->get_problem(); // a draw() of constants is made once, here
    if (!out_error.empty()) {
        return nullptr;
    }
    return formula;
}

auto Formula::make_random(const uint64_t stream, const double seed, const double number) -> std::optional<erhe::utility::Seeded_random>
{
    constexpr double c_seed_limit   = 2147483648.0;       // the seeds are the ints
    constexpr double c_number_limit = 9007199254740992.0; // beyond it a double skips whole numbers
    const bool is_seed   = (seed   >= -c_seed_limit) && (seed   < c_seed_limit)   && (seed   == std::floor(seed));
    const bool is_number = (number >= 0.0)           && (number < c_number_limit) && (number == std::floor(number));
    if (!is_seed || !is_number) {
        m_refused_draw = Refused_draw{.seed = seed, .number = number, .is_set = true};
        return std::nullopt;
    }
    erhe::utility::Seeded_random random{static_cast<int>(seed), stream};
    random.skip(static_cast<uint64_t>(number));
    return random;
}

auto Formula::make_draw(const uint64_t stream, const double seed, const double number) -> double
{
    std::optional<erhe::utility::Seeded_random> random = make_random(stream, seed, number);
    return random.has_value() ? static_cast<double>(random->next_unit()) : std::numeric_limits<double>::quiet_NaN();
}

auto Formula::make_draw_int(const uint64_t stream, const double seed, const double number, const double count) -> double
{
    std::optional<erhe::utility::Seeded_random> random = make_random(stream, seed, number);
    if (random.has_value() && !((count >= 1.0) && (count <= 4294967295.0) && (count == std::floor(count)))) {
        m_refused_draw = Refused_draw{.seed = seed, .number = number, .count = count, .is_set = true};
        random.reset();
    }
    return random.has_value() ? static_cast<double>(random->next_u32() % static_cast<uint32_t>(count)) : std::numeric_limits<double>::quiet_NaN();
}

auto Formula::draw(void* const context, const double seed, const double number) -> double
{
    return static_cast<Formula*>(context)->make_draw(0, seed, number);
}

auto Formula::draw_int(void* const context, const double seed, const double number, const double count) -> double
{
    return static_cast<Formula*>(context)->make_draw_int(0, seed, number, count);
}

auto Formula::stream_draw(void* const context, const double stream, const double seed, const double number) -> double
{
    Formula& formula = *static_cast<Formula*>(context);
    return formula.make_draw(formula.m_streams[static_cast<std::size_t>(stream)], seed, number);
}

auto Formula::stream_draw_int(void* const context, const double stream, const double seed, const double number, const double count) -> double
{
    Formula& formula = *static_cast<Formula*>(context);
    return formula.make_draw_int(formula.m_streams[static_cast<std::size_t>(stream)], seed, number, count);
}

auto Formula::get_problem() const -> std::string
{
    if (m_refused_draw.is_set && m_refused_draw.count.has_value()) {
        return fmt::format("the draw {1} of {0} below {2}: the count is a whole number from 1", m_refused_draw.seed, m_refused_draw.number, m_refused_draw.count.value());
    }
    return m_refused_draw.is_set
        ? fmt::format("draw({}, {}): a draw takes a whole number as its seed and a whole number from 0 as its number", m_refused_draw.seed, m_refused_draw.number)
        : std::string{};
}

auto Formula::has_name(const std::string_view name) -> bool
{
    // tinyexpr does not list its own names: one that is known compiles with the arguments it takes.
    const std::string text{name};
    std::string       error;
    return std::ranges::any_of(std::array{"", "(1)", "(1, 1)", "(1, 1, 1)", "('a', 1, 1)", "('a', 1, 1, 1)"}, [&text, &error](const char* const arguments) {
        return static_cast<bool>(compile(text + arguments, {}, error));
    });
}

Formula::~Formula() noexcept
{
    te_free(m_tree);
}

auto Formula::evaluate(const std::span<const double> values) -> double
{
    ERHE_VERIFY(values.size() == m_values.size());
    std::copy_n(values.data(), values.size(), m_values.data()); // pointers: one block copy, also in a debug build
    m_refused_draw.is_set = false;
    const double result = te_eval(m_tree);
    return m_refused_draw.is_set ? std::numeric_limits<double>::quiet_NaN() : result; // a comparison would hide the NaN
}

auto Formula::uses(const std::size_t variable) const -> bool
{
    const double* const value = &m_values.at(variable);
    return any_node(m_tree, [value](const te_expr& node) { return ((node.type & c_call_flags) == 0) && (node.type == TE_VARIABLE) && (node.bound == value); });
}

auto Formula::has_draw() const -> bool
{
    return any_node(m_tree, [](const te_expr& node) { return (node.type & TE_CLOSURE0) != 0; }); // the draws are the only closures
}

} // namespace erhe::property
