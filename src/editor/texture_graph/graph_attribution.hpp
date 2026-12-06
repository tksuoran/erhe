#pragma once

#include <nlohmann/json.hpp>

#include <string>

namespace editor {

// Where a graph came from (doc/plans/material_maker_import.md D10); kept in the graph JSON as "attribution".
class Graph_attribution
{
public:
    std::string name;
    std::string author;
    std::string license;
    std::string url;

    [[nodiscard]] auto is_empty() const -> bool
    {
        return name.empty() && author.empty() && license.empty() && url.empty();
    }

    [[nodiscard]] auto to_json() const -> nlohmann::json
    {
        return nlohmann::json{{"name", name}, {"author", author}, {"license", license}, {"url", url}};
    }

    // Non-object JSON and non-string fields read as empty.
    [[nodiscard]] static auto from_json(const nlohmann::json& json) -> Graph_attribution
    {
        Graph_attribution result;
        if (!json.is_object()) {
            return result;
        }
        const auto field = [&json](const char* key) -> std::string {
            const nlohmann::json::const_iterator i = json.find(key);
            return ((i != json.end()) && i->is_string()) ? i->get<std::string>() : std::string{};
        };
        result.name    = field("name");
        result.author  = field("author");
        result.license = field("license");
        result.url     = field("url");
        return result;
    }
};

} // namespace editor
