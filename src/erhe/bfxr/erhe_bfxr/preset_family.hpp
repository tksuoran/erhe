#pragma once

#include "erhe_bfxr/parameter_value.hpp"
#include "erhe_bfxr/random.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

namespace erhe::bfxr {

// A fixed value, or the bounds, of the parameter "name" or of its field "field" (start, end or curve)
class Preset_limit
{
public:
    std::string     name;
    std::string     field;
    bool            is_range{false};
    double          low     {0.0};
    double          high    {0.0};
    Parameter_value value   {0.0};
};

// Bounds of end - start of a transition
class Preset_interval
{
public:
    std::string name;
    double      low {0.0};
    double      high{0.0};
};

// One of the preset_families of a definition file, js/synths/PresetFamily.js
class Preset_family
{
public:
    std::string                  id;
    std::string                  name;
    std::vector<Preset_limit>    limits;
    std::vector<Preset_interval> intervals;
    Ordered_map<double>          variation;
    std::vector<Params>          exemplars;

    [[nodiscard]] auto sample(Random& math_random) const -> Params;
};

[[nodiscard]] auto load_preset_families(const nlohmann::ordered_json& families) -> std::vector<Preset_family>;

} // namespace erhe::bfxr
