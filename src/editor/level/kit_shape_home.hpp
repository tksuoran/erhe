#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace editor {

// The file of a kit shape (doc/editor/level_kit_graph_shapes.md "Shape files"): its id says which directory it is in.
inline constexpr std::string_view c_user_kit_shape_prefix       {"user."}; // no shipped shape has it
inline constexpr const char*      c_kit_shape_directory              = "res/editor/kit_shapes";
inline constexpr const char*      c_default_user_kit_shape_directory = "config/editor/kit_shapes";
inline constexpr const char*      c_new_kit_shape_file               = "res/editor/kit_shape_templates/box.json";

enum class Kit_shape_home : unsigned int {
    shipped = 0,
    user
};

[[nodiscard]] auto get_kit_shape_home(std::string_view id) -> Kit_shape_home;

// Lower case letters, digits and '_', the first a letter: what follows "user." in an id, and the name of a kit, which "user" is not.
[[nodiscard]] auto is_kit_name           (std::string_view name) -> bool;
// Why no shape can state the kit; empty: one can.
[[nodiscard]] auto refuse_kit_name       (std::string_view name) -> std::string;
// The name in that form; empty when nothing of it is left.
[[nodiscard]] auto make_kit_name         (std::string_view text) -> std::string;
[[nodiscard]] auto make_user_kit_shape_id(std::string_view text) -> std::string;
[[nodiscard]] auto make_kit_display_name (std::string_view kit_name) -> std::string;
// The id, else the first of id_2, id_3, ... that is not taken.
[[nodiscard]] auto find_free_kit_shape_id(const std::string& id, const std::function<bool(const std::string& id)>& is_taken) -> std::string;

class Kit_shape_homes
{
public:
    Kit_shape_homes(); // no user directory
    explicit Kit_shape_homes(std::string user_directory);

    [[nodiscard]] auto get_user_directory() const -> const std::string&; // empty: there is none
    // As the startup names it, so that a definition states one path however it was made. Empty: a user shape without a directory.
    [[nodiscard]] auto get_file(std::string_view id) const -> std::string;
    // Where the files of deleted shapes go, which the startup does not read; a name in it that no file has.
    [[nodiscard]] auto get_deleted_directory() const -> std::string;
    [[nodiscard]] auto find_deleted_file    (std::string_view id) const -> std::string;
    // The shape a group file is of by its place; empty: of none.
    [[nodiscard]] auto find_id (const std::string& path) const -> std::string;
    // Whether the file is a JSON file of one of the two directories, and which one it is.
    [[nodiscard]] auto is_in   (const std::string& path, Kit_shape_home home) const -> bool;

private:
    std::string m_user_directory;
};

} // namespace editor
