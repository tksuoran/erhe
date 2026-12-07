#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// Material Maker parameter formulas (doc/editor/texture_graph.md "Material Maker import").

// gen_shader.gd replace_rnd() then replace_rndi(): each $rnd(a, b) becomes param_rnd(a, b, $seed+<offset>) and each
// $rndi(a, b) param_rndi(a, b, $seed+<offset>), every textually identical call taking the offset of the first.
[[nodiscard]] auto material_maker_replace_rnd(std::string_view text, int rnd_offset) -> std::string;

// A $<name> of a text: the longest run of Material Maker's word letters after '$', or the text of $(name).
class Material_maker_variable_use
{
public:
    std::string name;
    bool        call{false}; // $name( : an input sample or a keyword call
};

[[nodiscard]] auto material_maker_variables(std::string_view text) -> std::vector<Material_maker_variable_use>;

// text with every $<name> and $(<name>) of that name replaced.
[[nodiscard]] auto replace_material_maker_variable(std::string_view text, std::string_view name, std::string_view replacement) -> std::string;

// The text a $<name> of a formula becomes in the erhe::property expression; nullopt with out_error when none.
using Material_maker_variable_text = std::function<std::optional<std::string>(const std::string& name, std::string& out_error)>;

// A formula after material_maker_replace_rnd() as an erhe::property expression: GLSL and Godot functions map onto the
// expression functions, comparisons, logic and ?: onto lt ... select, param_rnd / param_rndi onto rnd / rndi (a seed
// offset becomes the double of its float32 value). Empty with out_error when it does not translate.
[[nodiscard]] auto translate_material_maker_formula(std::string_view text, const Material_maker_variable_text& variable, std::string& out_error) -> std::string;

// A double written so that tinyexpr reads it back: the shortest round-trip text, parenthesized when negative.
[[nodiscard]] auto material_maker_formula_number(double value) -> std::string;

} // namespace editor
