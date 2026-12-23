#include "level/kit_shape_home.hpp"

#include "geometry_graph/geometry_group_file.hpp"
#include "level/kit_shape_files.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <system_error>
#include <utility>

namespace editor {

namespace {

[[nodiscard]] auto is_letter(const char c) -> bool
{
    return (c >= 'a') && (c <= 'z');
}

[[nodiscard]] auto is_digit(const char c) -> bool
{
    return (c >= '0') && (c <= '9');
}

} // anonymous namespace

auto get_kit_shape_home(const std::string_view id) -> Kit_shape_home
{
    return id.starts_with(c_user_kit_shape_prefix) ? Kit_shape_home::user : Kit_shape_home::shipped;
}

auto is_kit_name(const std::string_view name) -> bool
{
    return !name.empty() && is_letter(name.front()) && std::ranges::all_of(name, [](const char c) { return is_letter(c) || is_digit(c) || (c == '_'); });
}

auto refuse_kit_name(const std::string_view name) -> std::string
{
    if (is_kit_name(name) && (name != c_user_kit_shape_prefix.substr(0, c_user_kit_shape_prefix.size() - 1))) {
        return {};
    }
    return fmt::format("the kit '{}' is not a name of lower case letters, digits and '_', or is 'user'", name);
}

auto make_kit_name(const std::string_view text) -> std::string
{
    std::string name;
    for (char c : text) {
        c = ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
        if (is_letter(c) || (is_digit(c) && !name.empty())) {
            name.push_back(c);
        } else if (!name.empty() && (name.back() != '_')) {
            name.push_back('_');
        }
    }
    while (name.ends_with('_')) {
        name.pop_back();
    }
    return name;
}

auto make_user_kit_shape_id(const std::string_view text) -> std::string
{
    const std::string name = make_kit_name(text);
    return name.empty() ? std::string{} : fmt::format("{}{}", c_user_kit_shape_prefix, name);
}

auto make_kit_display_name(const std::string_view kit_name) -> std::string
{
    std::string text{kit_name};
    bool        is_start = true;
    for (char& c : text) {
        if (c == '_') {
            c = ' ';
        } else if (is_start && is_letter(c)) {
            c = static_cast<char>(c - 'a' + 'A');
        }
        is_start = (c == ' ');
    }
    return text;
}

auto find_free_kit_shape_id(const std::string& id, const std::function<bool(const std::string& id)>& is_taken) -> std::string
{
    std::string free_id = id;
    for (int i = 2; is_taken(free_id); ++i) {
        free_id = fmt::format("{}_{}", id, i);
    }
    return free_id;
}

Kit_shape_homes::Kit_shape_homes() = default;

Kit_shape_homes::Kit_shape_homes(std::string user_directory)
    : m_user_directory{std::move(user_directory)}
{
    std::ranges::replace(m_user_directory, '\\', '/');
    while ((m_user_directory.size() > 1) && m_user_directory.ends_with('/')) {
        m_user_directory.pop_back();
    }
}

auto Kit_shape_homes::get_user_directory() const -> const std::string&
{
    return m_user_directory;
}

auto Kit_shape_homes::get_file(const std::string_view id) const -> std::string
{
    if (get_kit_shape_home(id) == Kit_shape_home::shipped) {
        return fmt::format("{}/{}.json", c_kit_shape_directory, id);
    }
    return m_user_directory.empty() ? std::string{} : fmt::format("{}/{}.json", m_user_directory, id);
}

auto Kit_shape_homes::get_deleted_directory() const -> std::string
{
    return fmt::format("{}/deleted", m_user_directory);
}

auto Kit_shape_homes::find_deleted_file(const std::string_view id) const -> std::string
{
    const std::string directory = get_deleted_directory();
    std::string       file      = fmt::format("{}/{}.json", directory, id);
    std::error_code   error;
    for (int number = 2; std::filesystem::exists(erhe::file::from_string(file), error); ++number) {
        file = fmt::format("{}/{}_{}.json", directory, id, number);
    }
    return file;
}

auto Kit_shape_homes::find_id(const std::string& path) const -> std::string
{
    const std::string id = get_kit_shape_file_id(path);
    return (!id.empty() && is_in(path, get_kit_shape_home(id))) ? id : std::string{};
}

auto Kit_shape_homes::is_in(const std::string& path, const Kit_shape_home home) const -> bool
{
    const std::string directory = (home == Kit_shape_home::shipped) ? std::string{c_kit_shape_directory} : m_user_directory;
    if (directory.empty() || !path.ends_with(".json")) {
        return false;
    }
    const std::string id = get_kit_shape_file_id(path);
    return make_geometry_group_file_key(path) == make_geometry_group_file_key(fmt::format("{}/{}.json", directory, id));
}

} // namespace editor
