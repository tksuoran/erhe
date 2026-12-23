#pragma once

#include "erhe_bfxr/synth.hpp"

namespace erhe::bfxr {

class Transfxr final : public Synth
{
public:
    Transfxr();

    void               apply_params             (const Params& params, Locks locks) override;
    void               randomize_params         (Random& math_random) override;
    auto               create_random_template   (Random& math_random) -> std::string override;
    [[nodiscard]] auto render                   (Random& math_random) const -> std::vector<float> override;
    [[nodiscard]] auto get_custom_editor        () const -> Custom_editor override;
    [[nodiscard]] auto format_transition_value  (std::string_view name, double value) const -> std::string override;
    [[nodiscard]] auto evaluate_transition_curve(std::string_view curve, double t) const -> double override;

protected:
    [[nodiscard]] auto accepts_unknown_params() const -> bool override;

private:
    void generate_example(std::string_view id, Random& math_random);
    void generate_family (std::string_view id, Random& math_random);
    void generate_morph  (Random& math_random);
};

} // namespace erhe::bfxr
