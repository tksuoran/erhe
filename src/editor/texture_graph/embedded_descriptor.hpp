#pragma once

#include "graph_editor/embedded_group.hpp"

#include "erhe_texgen/node_descriptor.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// Limits of doc/plans/material_maker_import.md D9 that a graph's own descriptors are held to.
inline constexpr std::size_t embedded_descriptor_max_glsl_bytes = 64 * 1024;
inline constexpr std::size_t embedded_descriptor_max_count      = 20000;
inline constexpr std::size_t embedded_descriptor_max_name_bytes = 256;

// A node descriptor owned by one Graph Texture, built from a Material Maker
// inline shader node (doc/editor/texture_graph.md "Embedded descriptors").
class Embedded_descriptor : public Embedded_group_descriptor
{
public:
    std::string                                  name;             // the factory type name of its nodes within the graph
    nlohmann::json                               source;           // {"shader_model", "parameters"}: what the graph JSON saves
    erhe::texgen::Node_descriptor                descriptor;       // at arity 1
    std::optional<erhe::texgen::Node_descriptor> generic_template; // what a node at another arity expands; none when not generic
};

class Embedded_descriptor_result
{
public:
    std::shared_ptr<const Embedded_descriptor> embedded; // null when refused
    std::string                                refusal;
};

// The C++ port of mmg_convert.py Node_model, parameter_records(), input_records()
// and output_records() for one Material Maker shader node (its "shader_model" and
// its instance "parameters"); generic ports stay a template (erhe::texgen::expand_generic()).
[[nodiscard]] auto make_embedded_descriptor(std::string_view name, const nlohmann::json& shader_node) -> Embedded_descriptor_result;

// The Material Maker shader_model a descriptor reads back from through make_embedded_descriptor(), its parameter
// values as defaults; null with out_refusal for a pin type or include a shader_model cannot name.
[[nodiscard]] auto make_shader_model_json(const erhe::texgen::Node_descriptor& descriptor, std::string& out_refusal) -> nlohmann::json;

// One entry of a graph JSON "descriptors" array.
[[nodiscard]] auto embedded_descriptor_json(const Embedded_descriptor& embedded) -> nlohmann::json;

// The embedded descriptors of one graph, by name.
class Embedded_descriptor_table : public Embedded_group_lookup
{
public:
    static constexpr std::string_view group_name_prefix{"mm_group_"};

    // Implements Embedded_group_lookup
    [[nodiscard]] auto get_graph_kind       () const -> std::string_view override;
    [[nodiscard]] auto get_group_name_prefix() const -> std::string_view override;
    [[nodiscard]] auto find_group_descriptor(std::string_view name) const -> std::shared_ptr<const Embedded_group_descriptor> override;
    [[nodiscard]] auto read_asset_descriptor_names(const nlohmann::json& asset, std::vector<std::string>& out_names) const -> std::string override;

    [[nodiscard]] auto find(std::string_view name) const -> std::shared_ptr<const Embedded_descriptor>;

    // Returns the entry of that name: the added one, or the one held when its
    // source is the same. A different source under a held name is refused (null).
    [[nodiscard]] auto add(const std::shared_ptr<const Embedded_descriptor>& embedded, std::string& out_refusal) -> std::shared_ptr<const Embedded_descriptor>;

    // Adds every entry of a graph JSON "descriptors" array; returns the refusal
    // of the first entry that fails, else empty. The table is unchanged on refusal.
    [[nodiscard]] auto read_json(const nlohmann::json& descriptors) -> std::string;

    [[nodiscard]] auto get_entries() const -> const std::vector<std::shared_ptr<const Embedded_descriptor>>&;

private:
    std::vector<std::shared_ptr<const Embedded_descriptor>> m_entries;
};

} // namespace editor
