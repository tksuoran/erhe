#pragma once

#include <optional>
#include <string_view>

namespace editor {

// The value from 0 to last whose c_str() is the name.
template <typename T>
[[nodiscard]] auto parse_kit_enum_name(const std::string_view name, const T last) -> std::optional<T>
{
    for (unsigned int i = 0, end = static_cast<unsigned int>(last); i <= end; ++i) {
        if (name == c_str(static_cast<T>(i))) {
            return static_cast<T>(i);
        }
    }
    return {};
}

} // namespace editor
