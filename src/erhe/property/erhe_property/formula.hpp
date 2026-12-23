#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct te_expr;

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
    // The result can be a NaN or infinite.
    [[nodiscard]] auto evaluate(std::span<const double> values) -> double;

    // Whether the result can depend on the variable.
    [[nodiscard]] auto uses(std::size_t variable) const -> bool;

private:
    Formula() = default;

    std::vector<double> m_values; // what the tree reads; never resized after compile
    te_expr*            m_tree{nullptr};
};

} // namespace erhe::property
