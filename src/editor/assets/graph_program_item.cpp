#include "assets/graph_program_item.hpp"

#include "assets/item_keys.hpp"
#include "assets/zstd_payload.hpp"
#include "editor_log.hpp"
#include "json_read.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_asset_store/item_kind.hpp"
#include "erhe_graphics/zstd_codec.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstring>
#include <span>
#include <string_view>

namespace editor {

using erhe::asset_store::Item_kind;
using erhe::asset_store::Key;
using erhe::graphics::Shader_stage_module;
using erhe::graphics::Shader_type;

namespace {

// Written once per Export and downloaded: the smallest.
constexpr int c_program_zstd_level = 19;

// Rejects a damaged meta before its size is allocated.
constexpr std::uint64_t c_max_module_word_count = 16u * 1024u * 1024u;

[[nodiscard]] auto get_stage_name(const Shader_type type) -> const char*
{
    switch (type) {
        case Shader_type::vertex_shader:   return "vertex";
        case Shader_type::fragment_shader: return "fragment";
        default:                           return nullptr; // a texture graph program has no other stage
    }
}

[[nodiscard]] auto find_stage_type(const std::string_view name) -> std::optional<Shader_type>
{
    for (const Shader_type type : {Shader_type::vertex_shader, Shader_type::fragment_shader}) {
        if (name == get_stage_name(type)) {
            return type;
        }
    }
    return std::nullopt;
}

class Stage_size
{
public:
    Shader_type   type;
    std::uint64_t word_count;
};

[[nodiscard]] auto parse_meta(const std::string& text, std::vector<Stage_size>& out_stages) -> bool
{
    const nlohmann::json meta = parse_json(text);
    if (!meta.is_object() || !meta.contains("stages") || !meta["stages"].is_array() || (meta["stages"].size() != 2)) {
        return false;
    }
    for (const nlohmann::json& stage : meta["stages"]) {
        if (!stage.is_object() || !stage.contains("type") || !stage["type"].is_string() || !stage.contains("word_count") || !stage["word_count"].is_number_unsigned()) {
            return false;
        }
        const std::optional<Shader_type> type       = find_stage_type(stage["type"].get<std::string>());
        const std::uint64_t              word_count = stage["word_count"].get<std::uint64_t>();
        if (!type.has_value() || (word_count == 0) || (word_count > c_max_module_word_count)) {
            return false;
        }
        out_stages.push_back(Stage_size{.type = type.value(), .word_count = word_count});
    }
    return true;
}

} // anonymous namespace

auto make_graph_program_key(const erhe::hash::Content_hash& program_hash) -> Key
{
    erhe::asset_store::Key_builder builder{Item_kind::graph_program};
    builder.add_code_version(c_graph_program_code_version);
    builder.add_content_hash(to_key(program_hash));
    return builder.finish();
}

auto make_graph_program_item(
    const erhe::hash::Content_hash&         program_hash,
    const std::vector<Shader_stage_module>& modules
) -> std::optional<Graph_program_item>
{
    nlohmann::json            stages = nlohmann::json::array();
    std::vector<std::uint8_t> data;
    for (const Shader_stage_module& module : modules) {
        const std::size_t offset     = data.size();
        const std::size_t byte_count = module.spirv.size() * sizeof(unsigned int);
        data.resize(offset + byte_count);
        std::memcpy(data.data() + offset, module.spirv.data(), byte_count);
        stages.push_back({{"type", get_stage_name(module.type)}, {"word_count", module.spirv.size()}});
    }
    if (data.empty()) {
        return std::nullopt;
    }
    Graph_program_item item{
        .key     = make_graph_program_key(program_hash),
        .meta    = nlohmann::json{{"stages", std::move(stages)}}.dump(),
        .payload = erhe::graphics::zstd_compress(data, c_program_zstd_level)
    };
    if (item.payload.empty()) {
        return std::nullopt;
    }
    return item;
}

auto put_graph_program_item(erhe::asset_store::Write_transaction& transaction, const Graph_program_item& item) -> bool
{
    return transaction.put(erhe::asset_store::Item_data{
        .key     = item.key,
        .kind    = Item_kind::graph_program,
        .target  = {}, // the module is the same for every target
        .stamp   = "zstd",
        .meta    = item.meta,
        .info    = {},
        .payload = std::as_bytes(std::span<const std::uint8_t>{item.payload})
    });
}

auto read_graph_program_item(
    const erhe::asset_store::Asset_store& store,
    const erhe::hash::Content_hash&       program_hash
) -> std::vector<Shader_stage_module>
{
    const Key key = make_graph_program_key(program_hash);
    const std::optional<erhe::asset_store::Item_info> info = store.get_info(key);
    if (!info.has_value()) {
        return {};
    }
    std::vector<Stage_size>   stages;
    std::vector<std::uint8_t> data;
    const bool                is_known   = (info->kind == Item_kind::graph_program) && parse_meta(info->meta, stages);
    std::uint64_t             word_count = 0;
    for (const Stage_size& stage : stages) {
        word_count += stage.word_count;
    }
    if (!is_known || !read_zstd_payload(store, info.value(), word_count * sizeof(unsigned int), data)) {
        log_textures->warn("Texture graph program item {} of '{}' cannot be read; the program is compiled", key.to_hex(), store.get_path().string());
        return {};
    }
    std::vector<Shader_stage_module> modules;
    std::size_t                      offset = 0;
    for (const Stage_size& stage : stages) {
        Shader_stage_module module{.type = stage.type, .spirv = std::vector<unsigned int>(static_cast<std::size_t>(stage.word_count))};
        const std::size_t   byte_count = module.spirv.size() * sizeof(unsigned int);
        std::memcpy(module.spirv.data(), data.data() + offset, byte_count);
        offset += byte_count;
        modules.push_back(std::move(module));
    }
    return modules;
}

}
