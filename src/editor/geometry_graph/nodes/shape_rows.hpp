#pragma once

#include "graph_editor/graph_editor_widgets.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

// Rows of the kit shape nodes in Node Properties; true on a change.
namespace editor {

template <typename T>
[[nodiscard]] auto graph_enum_row(const char* const label, T& value, const std::span<const char* const> names, const float scale) -> bool
{
    int index = static_cast<int>(value);
    graph_parameter_row(label);
    if (!imgui_enum_combo(label, index, names.data(), static_cast<int>(names.size()), scale)) {
        return false;
    }
    value = static_cast<T>(index);
    return true;
}

[[nodiscard]] inline auto graph_text_row(const char* const label, const char* const id, std::string& value) -> bool
{
    graph_parameter_row(label);
    return ImGui::InputText(id, &value);
}

// The names as one text with commas.
[[nodiscard]] inline auto graph_names_row(const char* const label, const char* const id, std::vector<std::string>& names) -> bool
{
    std::string text;
    for (const std::string& name : names) {
        text += (text.empty() ? "" : ", ") + name;
    }
    if (!graph_text_row(label, id, text)) {
        return false;
    }
    names.clear();
    for (std::size_t begin = 0; begin <= text.size(); ) {
        const std::size_t end   = std::min(text.find(',', begin), text.size());
        const std::size_t first = text.find_first_not_of(' ', begin);
        if (first < end) {
            names.push_back(text.substr(first, text.find_last_not_of(' ', end - 1) + 1 - first));
        }
        begin = end + 1;
    }
    return true;
}

} // namespace editor
