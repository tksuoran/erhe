#pragma once

#include "erhe_asset_store/key.hpp"
#include "erhe_graphics/shader_stages.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace erhe::asset_store { class Asset_store; class Write_transaction; }

// The compiled programs of the texture graphs of a prepared asset (doc/editor/prepared_assets.md "Graph programs").
namespace editor {

inline constexpr std::uint32_t c_graph_program_code_version = 1;

// program_hash: erhe::graphics::Portable_program_source::get_hash().
[[nodiscard]] auto make_graph_program_key(const erhe::hash::Content_hash& program_hash) -> erhe::asset_store::Key;

class Graph_program_item
{
public:
    erhe::asset_store::Key    key;
    std::string               meta;    // the type and size of each stage's module
    std::vector<std::uint8_t> payload; // one Zstandard frame of the modules, in order
};

// Nullopt when modules is empty or does not compress.
[[nodiscard]] auto make_graph_program_item(
    const erhe::hash::Content_hash&                         program_hash,
    const std::vector<erhe::graphics::Shader_stage_module>& modules
) -> std::optional<Graph_program_item>;

[[nodiscard]] auto put_graph_program_item(erhe::asset_store::Write_transaction& transaction, const Graph_program_item& item) -> bool;

// Empty when the store holds no such item or cannot read it (logged). Any thread.
[[nodiscard]] auto read_graph_program_item(
    const erhe::asset_store::Asset_store& store,
    const erhe::hash::Content_hash&       program_hash
) -> std::vector<erhe::graphics::Shader_stage_module>;

}
