#pragma once

#include <nlohmann/json.hpp>

namespace editor {

// The graph JSON's "time", Graph_texture::get_time(): written when not 0.
inline void write_graph_time_json(nlohmann::json& root, const float time)
{
    if (time != 0.0f) {
        root["time"] = time;
    }
}

// An absent or non-number "time" reads as 0.
[[nodiscard]] inline auto read_graph_time_json(const nlohmann::json& root) -> float
{
    if (!root.is_object()) {
        return 0.0f;
    }
    const nlohmann::json::const_iterator time = root.find("time");
    return ((time != root.end()) && time->is_number()) ? time->get<float>() : 0.0f;
}

} // namespace editor
