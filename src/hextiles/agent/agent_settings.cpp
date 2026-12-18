#include "agent_settings.hpp"

#include <fmt/format.h>

#include <cstddef>
#include <cstdint>
#include <system_error>

namespace hextiles {

namespace {

constexpr std::size_t max_path_name_length = 48;

[[nodiscard]] auto is_safe(const char c) -> bool
{
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '-') || (c == '_');
}

[[nodiscard]] auto find_above(std::filesystem::path directory) -> std::filesystem::path
{
    std::error_code error;
    for (;;) {
        const std::filesystem::path candidate = directory / "res" / "hextiles";
        if (std::filesystem::is_directory(candidate, error)) {
            return candidate;
        }
        const std::filesystem::path parent = directory.parent_path();
        if (parent.empty() || (parent == directory)) {
            return {};
        }
        directory = parent;
    }
}

} // namespace

auto make_path_name(const std::string_view name) -> std::string
{
    std::string result;
    bool        is_changed = name.size() > max_path_name_length;
    for (const char c : name.substr(0, max_path_name_length)) {
        result += is_safe(c) ? c : '_';
        is_changed = is_changed || !is_safe(c);
    }
    if (result.empty()) {
        result     = "agent";
        is_changed = true;
    }
    if (is_changed) {
        uint32_t hash = 2166136261u; // FNV-1a
        for (const char c : name) {
            hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
        }
        result += fmt::format("_{:08x}", hash);
    }
    return result;
}

auto make_default_state_directory(const std::string_view name) -> std::filesystem::path
{
    return std::filesystem::path{"state"} / "hextiles" / "agents" / make_path_name(name);
}

auto make_log_path(const std::string_view name) -> std::filesystem::path
{
    return std::filesystem::path{"logs"} / ("agent_" + make_path_name(name) + ".txt");
}

auto find_definitions_directory(const std::filesystem::path& executable) -> std::filesystem::path
{
    std::error_code error;
    std::filesystem::path found = find_above(std::filesystem::current_path(error));
    if (found.empty() && !executable.empty()) {
        found = find_above(std::filesystem::absolute(executable, error).parent_path());
    }
    return found;
}

} // namespace hextiles
