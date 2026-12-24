#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct te_expr;

namespace erhe::utility { class Seeded_random; }

namespace erhe::property {

// One tinyexpr formula over named variables, in the language of Expression (doc/erhe/property.md "Formula").
class Formula
{
public:
    // A variable goes before a function or constant of its name. Null with out_error when the text is not one formula.
    [[nodiscard]] static auto compile(std::string_view text, std::span<const std::string_view> variables, std::string& out_error) -> std::unique_ptr<Formula>;

    // Whether the language has a function or constant of the name, which a variable of that name would hide.
    [[nodiscard]] static auto has_name(std::string_view name) -> bool;

    Formula(const Formula&) = delete;
    Formula& operator=(const Formula&) = delete;
    ~Formula() noexcept;

    // values are of the variables in their order. Makes no allocation; one thread at a time for one Formula.
    // The result can be a NaN or infinite; it is a NaN where get_problem() says why.
    [[nodiscard]] auto evaluate(std::span<const double> values) -> double;

    // Of the last evaluation: a draw() whose seed or number is none, also one the result does not depend on; else empty.
    [[nodiscard]] auto get_problem() const -> std::string;

    // Whether the result can depend on the variable.
    [[nodiscard]] auto uses(std::size_t variable) const -> bool;

    // Whether an evaluation makes a draw(). One of constants is made at the compile and is none.
    [[nodiscard]] auto has_draw() const -> bool;

private:
    // The arguments of a draw() or draw_int() that has none.
    class Refused_draw
    {
    public:
        double                seed  {0.0};
        double                number{0.0};
        std::optional<double> count {}; // of a draw_int() that is refused for it
        bool                  is_set{false};
    };

    Formula() = default;

    // At the draw of that number; notes a refusal in context.
    static auto make_random(void* context, double seed, double number) -> std::optional<erhe::utility::Seeded_random>;
    static auto draw       (void* context, double seed, double number) -> double;
    static auto draw_int   (void* context, double seed, double number, double count) -> double;

    std::vector<double> m_values; // what the tree reads; never resized after compile
    Refused_draw        m_refused_draw; // its address is in the tree
    te_expr*            m_tree{nullptr};
};

} // namespace erhe::property
