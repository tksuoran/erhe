#pragma once

#include "level/kit_shape.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// What a group input may state beside its pin (doc/editor/geometry_nodes.md "Groups"); a level kit shape makes a
// Kit_parameter of it. The numbers of an int input are whole.
class Geometry_group_parameter
{
public:
    class Range
    {
    public:
        double min_value{0.0};
        double max_value{0.0};
        [[nodiscard]] auto operator==(const Range&) const -> bool = default;
    };
    class Derive
    {
    public:
        std::optional<Range> range; // empty: that of the labels
        double               step          {0.0};
        Kit_value_source     default_source{Kit_value_source::explicit_value};
        [[nodiscard]] auto operator==(const Derive&) const -> bool = default;
    };

    [[nodiscard]] auto operator==(const Geometry_group_parameter&) const -> bool = default;

    std::string              description;
    Kit_unit                 unit         {Kit_unit::none};
    std::optional<Range>     range;          // where the widget of a value runs, no limit
    Kit_default_scale        default_scale{Kit_default_scale::meters};
    std::optional<Derive>    derive;
    std::vector<std::string> labels;         // of an int input: the names of its values from 0
    Kit_text_presence        text_presence{Kit_text_presence::always};
};

// The JSON keys, beside those of the pin.
[[nodiscard]] auto get_geometry_group_parameter_keys() -> const std::vector<std::string>&;

// A key that is null counts as absent. Returns the refusal, else empty.
[[nodiscard]] auto read_geometry_group_parameter (const nlohmann::json& in, std::string_view pin_name, std::size_t pin_key, Geometry_group_parameter& out) -> std::string;
// Writes what is stated alone, so a group without any saves as before.
void               write_geometry_group_parameter(const Geometry_group_parameter& parameter, std::size_t pin_key, nlohmann::json& out);
// The edit that gives an int input the labels of a text with commas; an empty text takes them away.
[[nodiscard]] auto make_geometry_group_label_edit(const Geometry_group_parameter& parameter, std::string_view text) -> nlohmann::json;

} // namespace editor
