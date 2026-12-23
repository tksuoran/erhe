#pragma once

#include "erhe_bfxr/parameter_value.hpp"

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::bfxr {

enum class Parameter_type { range, button_select, text, transition };

// One button of a button_select
class Parameter_choice
{
public:
    std::string name;
    std::string tooltip;
    double      value{0.0};
};

class Parameter_definition
{
public:
    Parameter_type                type         {Parameter_type::range};
    std::string                   name;
    std::string                   display_name;
    std::string                   tooltip;
    Parameter_value               default_value{0.0};
    double                        min          {js::nan}; // 0 for a button_select, NaN for a text
    double                        max          {js::nan}; // the choice count for a button_select, NaN for a text
    bool                          header       {false};
    int                           columns      {0};       // button_select
    std::vector<Parameter_choice> choices;                // button_select
    std::size_t                   max_length   {0};       // text, in UTF-16 units
    std::vector<std::string>      curves;                 // transition
};

// A preset or template button
class Template_definition
{
public:
    std::string name;
    std::string tooltip;
    std::string generator; // for Synth::call_generator()
    std::string file_name;
};

class Recipe_value
{
public:
    std::string         name;
    std::vector<double> numbers;
    bool                is_array{false}; // the bounds of a range or the choices of a button_select
};

class Recipe
{
public:
    std::string               id;
    std::string               name;
    std::string               tip;
    std::vector<Recipe_value> values;
    std::vector<std::string>  pair; // Mixr: the two synths
};

// Values the sounds of one variety have; a generated value lies between or is one of them
class Template_variety
{
public:
    std::string                               name;
    Ordered_map<std::vector<Parameter_value>> values;
};

// A data/templates/<synth>/<name>.bcol file, for the generator "generate_<name>"
class Template_bounds
{
public:
    std::string                   name;
    std::vector<Template_variety> varieties;
};

// One data/definitions/<name>.json with the templates of the synth
class Synth_definition
{
public:
    std::string                                   name;
    std::string                                   display_name;
    std::string                                   version;
    std::string                                   tooltip;
    bool                                          loop_preview{false};
    std::vector<std::string>                      header_properties;
    std::vector<std::string>                      permalocked;
    std::vector<std::string>                      hide_params;
    std::vector<Parameter_definition>             parameters;
    std::vector<Template_definition>              templates;
    std::vector<Recipe>                           recipes;
    std::vector<Template_bounds>                  template_bounds;
    std::vector<std::string>                      methods; // what the synth has as code in bfxr2
    std::shared_ptr<const nlohmann::ordered_json> json;    // the whole file: preset_families and examples of Transfxr

    [[nodiscard]] auto find_parameter(std::string_view parameter_name) const -> const Parameter_definition*;
};

// What the data files in src/erhe/bfxr/data/ hold; they are compiled into the library
class Definitions
{
public:
    Definitions();

    [[nodiscard]] auto get_synths        () const -> const std::vector<Synth_definition>&; // in tab order
    [[nodiscard]] auto find_synth        (std::string_view name) const -> const Synth_definition*;
    [[nodiscard]] auto get_synth         (std::string_view name) const -> const Synth_definition&;
    [[nodiscard]] auto get_display_name  (std::string_view name) const -> std::string; // synth_display_name()
    [[nodiscard]] auto get_legacy_tabs   () const -> const std::vector<std::string>&;
    // The text of a PureData patch: snow, grass, dirt, gravel or wood
    [[nodiscard]] auto get_puredata_patch(std::string_view name) const -> std::string_view;

private:
    std::vector<Synth_definition> m_synths;
    std::vector<std::string>      m_legacy_tabs;
};

// Made at the first call, from any thread, and never changed
[[nodiscard]] auto get_definitions() -> const Definitions&;

} // namespace erhe::bfxr
