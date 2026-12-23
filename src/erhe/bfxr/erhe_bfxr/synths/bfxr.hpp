#pragma once

#include "erhe_bfxr/synth.hpp"

#include <initializer_list>

namespace erhe::bfxr {

class Bfxr final : public Synth
{
public:
    Bfxr();

    void               randomize_params (Random& math_random) override;
    void               mutate_params    (Random& math_random) override;
    [[nodiscard]] auto param_is_disabled(std::string_view name) const -> bool override;
    [[nodiscard]] auto render           (Random& math_random) const -> std::vector<float> override;

private:
    // The Pickup/Coin template is data/templates/Bfxr/pickup_coin.bcol
    void generate_sin         ();
    void generate_laser_shoot (Random& math_random);
    void generate_explosion   (Random& math_random);
    void generate_powerup     (Random& math_random);
    void generate_hit_hurt    (Random& math_random);
    void generate_jump        (Random& math_random);
    void generate_blip_select (Random& math_random);
    void rectify_params       (Random& math_random);

    [[nodiscard]] static auto select_random_wave_type(std::initializer_list<std::string_view> names, Random& math_random) -> int;
    [[nodiscard]] static auto generate_random_centered_around_x(double min, double max, double centre, Random& math_random) -> double;
};

} // namespace erhe::bfxr
