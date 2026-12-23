#pragma once

#include "erhe_bfxr/parameter_value.hpp"
#include "erhe_bfxr/random.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::bfxr {

class Synth;

// What the phrase editor does with Jinglr
class IPhrase_synth
{
public:
    virtual ~IPhrase_synth() noexcept = default;

    virtual void generate_fresh_phrase(Random& math_random) = 0; // generate_phrase(true)
    virtual void generate_instrument  (double type, Random& math_random) = 0;
};

// An entry of the "sources" parameter of Mixr
class Mix_source
{
public:
    std::string                synth;
    std::string                name;
    Params                     params;
    std::optional<std::string> generator;          // "*" for any
    std::optional<std::string> selected_generator; // what "*" picked
    std::optional<double>      render_seed;
};

// What the mix editor and "Mix this sound" do with Mixr. A slot is 0 or 1.
class IMix_synth
{
public:
    virtual ~IMix_synth() noexcept = default;

    [[nodiscard]] virtual auto get_sources    () const -> std::vector<std::optional<Mix_source>> = 0; // parsed at each call; can be shorter than two
    [[nodiscard]] virtual auto get_synth_names() const -> const std::vector<std::string>& = 0;        // the choices for a slot
    // The synth of a source in these parameters that is_left_out(), which setting them would empty; else empty
    [[nodiscard]] virtual auto find_left_out_source(const Params& params) const -> std::string = 0;
    virtual auto set_source       (int slot, const Synth* synth, std::string_view name) -> bool = 0;  // nullptr empties the slot
    virtual auto set_generator    (int slot, std::string_view synth_name, std::string_view generator, Random& math_random) -> bool = 0;
    virtual auto regenerate_source(int slot, Random& math_random) -> bool = 0;
    virtual void regenerate_both  (Random& math_random) = 0;
};

} // namespace erhe::bfxr
