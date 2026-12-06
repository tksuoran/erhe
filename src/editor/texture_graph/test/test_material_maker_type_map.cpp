#include "texture_graph/material_maker_type_map.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

namespace {

constexpr const char* c_builtin_types[] = {
    "output", "material_output", "buffer", "image", "sdf_render", "group", "group_input", "group_output", "iterate_begin", "iterate_end"
};

// The pins and parameters of an erhe type: a descriptor, a built-in type or a library group.
class Erhe_type_info
{
public:
    bool                     found       {false};
    bool                     has_pins    {false}; // false for a built-in type: its pins are not checked
    int                      input_count {0};
    int                      output_count{0};
    std::vector<std::string> parameters  {};
};

auto library_group_info(const std::string& name) -> Erhe_type_info
{
    Erhe_type_info info;
    std::ifstream file{std::string{ERHE_TEXTURE_LIBRARY_DIR} + "/" + name + ".json"};
    if (!file) {
        return info;
    }
    const nlohmann::json asset = nlohmann::json::parse(file);
    info.found    = true;
    info.has_pins = true;
    for (const nlohmann::json& node : asset.at("nodes")) {
        const std::string type = node.at("type").get<std::string>();
        info.input_count  += (type == "group_input") ? 1 : 0;
        info.output_count += (type == "group_output") ? 1 : 0;
    }
    for (const nlohmann::json& parameter : asset.at("parameters")) {
        info.parameters.push_back(parameter.at("name").get<std::string>());
    }
    return info;
}

// A geometry row's type is an erhe::sdf descriptor: its function inputs and one output.
auto erhe_type_info(const std::string& name, const Material_maker_graph graph = Material_maker_graph::texture) -> Erhe_type_info
{
    Erhe_type_info info;
    if (graph == Material_maker_graph::geometry) {
        const erhe::sdf::Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(name);
        if (descriptor != nullptr) {
            info.found        = true;
            info.has_pins     = true;
            info.input_count  = static_cast<int>(descriptor->inputs.size());
            info.output_count = 1;
            for (const erhe::sdf::Sdf_parameter_descriptor& parameter : descriptor->parameters) {
                info.parameters.push_back(parameter.name);
            }
        }
        return info;
    }
    const erhe::texgen::Node_descriptor* descriptor = get_texture_node_descriptor(name);
    if (descriptor != nullptr) {
        info.found        = true;
        info.has_pins     = true;
        info.input_count  = static_cast<int>(descriptor->inputs.size());
        info.output_count = static_cast<int>(descriptor->outputs.size());
        for (const erhe::texgen::Parameter_descriptor& parameter : descriptor->parameters) {
            info.parameters.push_back(parameter.name);
        }
        return info;
    }
    if (std::find(std::begin(c_builtin_types), std::end(c_builtin_types), name) != std::end(c_builtin_types)) {
        info.found = true;
        return info;
    }
    return library_group_info(name);
}

auto has_parameter(const Erhe_type_info& info, const std::string_view name) -> bool
{
    return std::find(info.parameters.begin(), info.parameters.end(), name) != info.parameters.end();
}

} // namespace

TEST(Material_maker_type_map, rows_are_sorted_and_unique)
{
    const std::span<const Material_maker_type_row> rows = get_material_maker_type_rows();
    ASSERT_FALSE(rows.empty());
    for (std::size_t i = 1; i < rows.size(); ++i) {
        EXPECT_LT(rows[i - 1].mm_type, rows[i].mm_type);
    }
}

TEST(Material_maker_type_map, every_erhe_type_exists)
{
    for (const Material_maker_type_row& row : get_material_maker_type_rows()) {
        EXPECT_TRUE(erhe_type_info(std::string{row.erhe_type}, row.graph).found) << row.mm_type << " -> " << row.erhe_type;
        for (const Material_maker_output_map& output : row.outputs) {
            if (!output.inserted_type.empty()) {
                EXPECT_TRUE(erhe_type_info(std::string{output.inserted_type}).found) << row.mm_type << " inserts " << output.inserted_type;
            }
        }
    }
}

TEST(Material_maker_type_map, port_indices_are_in_range)
{
    for (const Material_maker_type_row& row : get_material_maker_type_rows()) {
        const Erhe_type_info info = erhe_type_info(std::string{row.erhe_type}, row.graph);
        if (!info.has_pins) {
            continue;
        }
        for (const Material_maker_input_map& input : row.inputs) {
            EXPECT_GE(input.to, 0) << row.mm_type;
            EXPECT_LT(input.to, info.input_count) << row.mm_type;
        }
        for (const Material_maker_output_map& output : row.outputs) {
            EXPECT_GE(output.slot, 0) << row.mm_type;
            EXPECT_LT(output.slot, info.output_count) << row.mm_type;
            if (!output.inserted_type.empty()) {
                const Erhe_type_info inserted = erhe_type_info(std::string{output.inserted_type});
                ASSERT_TRUE(inserted.has_pins) << row.mm_type;
                EXPECT_LT(output.inserted_input, inserted.input_count) << row.mm_type;
                EXPECT_LT(output.inserted_output, inserted.output_count) << row.mm_type;
            }
        }
    }
}

TEST(Material_maker_type_map, parameter_names_exist)
{
    for (const Material_maker_type_row& row : get_material_maker_type_rows()) {
        const Erhe_type_info info = erhe_type_info(std::string{row.erhe_type}, row.graph);
        if (!info.has_pins) {
            continue;
        }
        for (const Material_maker_parameter_rename& rename : row.parameters) {
            if (!rename.to.empty()) {
                EXPECT_TRUE(has_parameter(info, rename.to)) << row.mm_type << " renames " << rename.from << " to " << rename.to;
            }
        }
        for (const Material_maker_added_value& added : row.added) {
            EXPECT_TRUE(has_parameter(info, added.parameter)) << row.mm_type << " adds " << added.parameter;
        }
    }
}

TEST(Material_maker_type_map, value_maps_reach_enum_values)
{
    for (const Material_maker_type_row& row : get_material_maker_type_rows()) {
        const erhe::texgen::Node_descriptor* descriptor = get_texture_node_descriptor(std::string{row.erhe_type});
        if ((descriptor == nullptr) || row.values.empty()) {
            continue;
        }
        for (const Material_maker_value_map& value_map : row.values) {
            std::string_view erhe_name = value_map.parameter;
            for (const Material_maker_parameter_rename& rename : row.parameters) {
                if (rename.from == value_map.parameter) {
                    erhe_name = rename.to;
                }
            }
            const std::vector<erhe::texgen::Parameter_descriptor>::const_iterator parameter = std::find_if(
                descriptor->parameters.begin(), descriptor->parameters.end(),
                [erhe_name](const erhe::texgen::Parameter_descriptor& candidate) { return candidate.name == erhe_name; }
            );
            ASSERT_NE(parameter, descriptor->parameters.end()) << row.mm_type << " maps values of " << value_map.parameter;
            for (const Material_maker_value_entry& entry : value_map.entries) {
                EXPECT_GE(entry.index, 0) << row.mm_type << " " << value_map.parameter;
                EXPECT_LT(static_cast<std::size_t>(entry.index), parameter->enum_values.size()) << row.mm_type << " " << value_map.parameter;
            }
        }
    }
}

TEST(Material_maker_type_map, float_values_and_one_to_many_parameters_exist)
{
    for (const Material_maker_type_row& row : get_material_maker_type_rows()) {
        const Erhe_type_info info = erhe_type_info(std::string{row.erhe_type}, row.graph);
        if (!info.has_pins) {
            continue;
        }
        for (const Material_maker_float_map& float_map : row.float_values) {
            bool renamed = false;
            for (const Material_maker_parameter_rename& rename : row.parameters) {
                if (rename.from == float_map.parameter) {
                    renamed = true;
                    EXPECT_TRUE(has_parameter(info, rename.to)) << row.mm_type << " " << float_map.parameter;
                }
            }
            EXPECT_TRUE(renamed || has_parameter(info, float_map.parameter)) << row.mm_type << " " << float_map.parameter;
        }
    }
    const Material_maker_type_row* row = find_material_maker_type_row("warp_dilation");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->erhe_type, "warp_dilation3");
    ASSERT_EQ(row->float_values.size(), 1u);
    EXPECT_EQ(row->float_values[0].entries.size(), 3u);
    row = find_material_maker_type_row("weave");
    ASSERT_NE(row, nullptr);
    std::size_t width_targets = 0;
    for (const Material_maker_parameter_rename& rename : row->parameters) {
        width_targets += (rename.from == "width") ? 1u : 0u;
    }
    EXPECT_EQ(width_targets, 2u);
}

TEST(Material_maker_type_map, approximate_rows_state_a_reason)
{
    for (const Material_maker_type_row& row : get_material_maker_type_rows()) {
        EXPECT_EQ(row.fidelity == Material_maker_fidelity::approximate, !row.reason.empty()) << row.mm_type;
    }
}

TEST(Material_maker_type_map, lookup)
{
    const Material_maker_type_row* row = find_material_maker_type_row("bricks3");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->erhe_type, "bricks");
    EXPECT_EQ(row->fidelity, Material_maker_fidelity::exact);

    row = find_material_maker_type_row("blend");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->inputs.size(), 3u);

    row = find_material_maker_type_row("bricks");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->fidelity, Material_maker_fidelity::approximate);

    row = find_material_maker_type_row("fbm3");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->erhe_type, "fbm");
    EXPECT_EQ(row->fidelity, Material_maker_fidelity::exact);
    ASSERT_EQ(row->added.size(), 1u);
    EXPECT_EQ(row->added[0].parameter, "lacunarity");

    row = find_material_maker_type_row("fill_to_uv");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->erhe_type, "fill_to_uv2");

    EXPECT_EQ(find_material_maker_type_row("no_such_type"), nullptr);
    EXPECT_EQ(find_material_maker_type_row(""), nullptr);
}

} // namespace editor
