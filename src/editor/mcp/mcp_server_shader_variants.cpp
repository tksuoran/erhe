// get_shader_variants: the entries of the Shader_variant_cache and the variant axes
// (doc/agents/mcp_server_usage.md "get_shader_variants").

#include "mcp/mcp_server.hpp"
#include "mcp/mcp_server_shared.hpp"
#include "app_context.hpp"

#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace editor {

using json = nlohmann::json;
using namespace mcp_server_detail;

namespace {

constexpr std::size_t c_default_entry_limit = 100;

[[nodiscard]] auto format_key_hash(const uint64_t hash) -> std::string
{
    return fmt::format("{:016x}", hash);
}

[[nodiscard]] auto make_axis_json(const char* const name, const char* const type, const erhe::scene_renderer::Shader_axis_info& info) -> json
{
    const char* axis_class = "compile_time";
    if (info.axis_class == erhe::scene_renderer::Shader_axis_class::primitive) {
        axis_class = "primitive";
    } else if (info.axis_class == erhe::scene_renderer::Shader_axis_class::environment) {
        axis_class = "environment";
    }
    return json{{"name", name}, {"type", type}, {"class", axis_class}, {"value_count", info.value_count}};
}

[[nodiscard]] auto make_axes_json() -> json
{
    using erhe::scene_renderer::Shader_bool;
    using erhe::scene_renderer::Shader_int;
    using erhe::scene_renderer::c_shader_axis_table;
    json axes = json::array();
#define ERHE_X(PARAM, CLASS) axes.push_back(make_axis_json(#PARAM, "bool", c_shader_axis_table.get(Shader_bool::PARAM)));
    ERHE_SHADER_BOOL(ERHE_X)
#undef ERHE_X
#define ERHE_X(PARAM, CLASS, VALUE_COUNT) axes.push_back(make_axis_json(#PARAM, "int", c_shader_axis_table.get(Shader_int::PARAM)));
    ERHE_SHADER_INT(ERHE_X)
#undef ERHE_X
    return axes;
}

[[nodiscard]] auto parse_state(const std::string& name) -> std::optional<erhe::scene_renderer::Shader_variant_state>
{
    for (std::size_t i = 0; i < erhe::scene_renderer::shader_variant_state_count; ++i) {
        const erhe::scene_renderer::Shader_variant_state state = static_cast<erhe::scene_renderer::Shader_variant_state>(i);
        if (name == erhe::scene_renderer::c_str(state)) {
            return state;
        }
    }
    return std::nullopt;
}

// Sorted by key hash, so a limit cuts the same entries every time.
[[nodiscard]] auto to_json_array(std::vector<std::pair<uint64_t, json>>& items, const std::size_t limit) -> json
{
    std::sort(items.begin(), items.end(), [](const std::pair<uint64_t, json>& lhs, const std::pair<uint64_t, json>& rhs) { return lhs.first < rhs.first; });
    json array = json::array();
    for (std::size_t i = 0; (i < items.size()) && (i < limit); ++i) {
        array.push_back(std::move(items[i].second));
    }
    return array;
}

} // anonymous namespace

auto Mcp_server::query_shader_variants(const json& args) -> std::string
{
    erhe::scene_renderer::Shader_variant_cache* const cache = m_context.shader_variant_cache;
    if (cache == nullptr) {
        return make_error_content("get_shader_variants: no shader variant cache");
    }
    std::optional<erhe::scene_renderer::Shader_variant_state> state_filter{};
    if (args.contains("state")) {
        const json& value = args["state"];
        if (value.is_string()) {
            state_filter = parse_state(value.get<std::string>());
        }
        if (!state_filter.has_value()) {
            return make_error_content("state must be one of: unbuilt, queued, building, built, published, failed");
        }
    }
    std::size_t limit = c_default_entry_limit;
    if (args.contains("limit")) {
        const json& value = args["limit"];
        if (!value.is_number_integer() || (value.get<int64_t>() < 0)) {
            return make_error_content("limit must be a non-negative integer");
        }
        limit = static_cast<std::size_t>(value.get<int64_t>());
    }
    bool describe = false;
    if (args.contains("describe")) {
        const json& value = args["describe"];
        if (!value.is_boolean()) {
            return make_error_content("describe must be a boolean");
        }
        describe = value.get<bool>();
    }

    // The need reads the draw stamps the render phase writes.
    if (m_context.join_render_phase) {
        m_context.join_render_phase();
    }

    std::vector<std::pair<uint64_t, json>> entries;
    cache->for_each_variant(
        erhe::scene_renderer::Shader_variant_need_report::evaluate,
        [&entries, &state_filter, describe](const erhe::scene_renderer::Shader_variant_info& info) {
            if (state_filter.has_value() && (info.status.state != state_filter.value())) {
                return;
            }
            json entry = {
                {"key_hash",         format_key_hash(info.key_hash)},
                {"generic_key_hash", info.generic_key_hash.has_value() ? json(format_key_hash(info.generic_key_hash.value())) : json(nullptr)},
                {"state",            erhe::scene_renderer::c_str(info.status.state)},
                {"path",             erhe::scene_renderer::c_str(info.status.draw)},
                {"need",             erhe::scene_renderer::c_str(info.need.value_or(erhe::scene_renderer::Shader_variant_need::none))},
                {"used_frame",       info.used_frame.has_value() ? json(info.used_frame.value()) : json(nullptr)},
                {"build_ms",         info.build_ms}
            };
            if (describe) {
                entry["describe"] = info.key->describe();
            }
            entries.emplace_back(info.key_hash, std::move(entry));
        }
    );

    std::vector<std::pair<uint64_t, json>> generics;
    cache->for_each_generic(
        [&generics, describe](const erhe::scene_renderer::Shader_variant_generic_info& info) {
            json uses = json::array();
            for (const erhe::scene_renderer::Shader_variant_pipeline_use& use : info.pipeline_uses) {
                uses.push_back({
                    {"pipeline",       std::string{use.create_info.base.debug_label.string_view()}},
                    {"blend",          erhe::scene_renderer::c_str(use.blend)},
                    {"hash",           format_key_hash(use.hash)}
                });
            }
            json generic = {
                {"key_hash",      format_key_hash(info.key_hash)},
                {"built",         info.built},
                {"variant_count", info.variant_count},
                {"pipeline_uses", std::move(uses)}
            };
            if (describe) {
                generic["describe"] = info.key->describe();
            }
            generics.emplace_back(info.key_hash, std::move(generic));
        }
    );

    const erhe::scene_renderer::Shader_variant_counts counts = cache->get_counts();
    const std::size_t entry_count   = entries.size();
    const std::size_t generic_count = generics.size();
    return make_json_content(json{
        {"shader_variant_path", erhe::scene_renderer::c_str(cache->get_path())},
        {"counts", {
            {"queued",    counts.queued},
            {"building",  counts.building},
            {"built",     counts.built},
            {"published", counts.published},
            {"failed",    counts.failed},
            {"generic",   counts.generic},
            {"stand_in",  counts.stand_in}
        }},
        {"entry_count",   entry_count},
        {"entries",       to_json_array(entries, limit)},
        {"generic_count", generic_count},
        {"generics",      to_json_array(generics, limit)},
        {"axes",          make_axes_json()}
    }).dump();
}

} // namespace editor
