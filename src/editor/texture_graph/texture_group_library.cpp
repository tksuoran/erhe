#include "texture_graph/texture_group_library.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"
#include "editor_log.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"

#include <fmt/format.h>

#if defined(ERHE_OS_ANDROID)
#   include <SDL3/SDL_filesystem.h>
#endif

#include <algorithm>
#include <filesystem>
#include <optional>

namespace editor {

namespace {

constexpr std::string_view c_json_extension{".json"};

[[nodiscard]] auto ends_with_json(const std::string& file_name) -> bool
{
    return (file_name.size() > c_json_extension.size()) && file_name.ends_with(c_json_extension);
}

// The .json file names of the library directory; on Android the directory is in the APK's assets.
[[nodiscard]] auto list_library_file_names() -> std::vector<std::string>
{
    std::vector<std::string> names;
#if defined(ERHE_OS_ANDROID)
    // SDL resolves a relative path against the internal storage, not the APK's assets.
    const std::string directory = fmt::format("assets://{}", texture_group_library_directory);
    const bool listed = SDL_EnumerateDirectory(
        directory.c_str(),
        [](void* userdata, const char*, const char* file_name) -> SDL_EnumerationResult {
            std::vector<std::string>& out = *static_cast<std::vector<std::string>*>(userdata);
            out.emplace_back(file_name);
            return SDL_ENUM_CONTINUE;
        },
        &names
    );
    if (!listed) {
        log_graph_editor->warn("Texture group library: cannot list '{}': {}", directory, SDL_GetError());
        names.clear();
    }
#else
    std::error_code error_code;
    std::filesystem::directory_iterator iterator{erhe::file::get_resource_path(texture_group_library_directory), error_code};
    if (error_code) {
        log_graph_editor->warn("Texture group library: cannot list '{}': {}", texture_group_library_directory, error_code.message());
        return names;
    }
    for (const std::filesystem::directory_entry& entry : iterator) {
        if (entry.is_regular_file(error_code)) {
            names.push_back(erhe::file::to_string(entry.path().filename()));
        }
    }
#endif
    names.erase(std::remove_if(names.begin(), names.end(), [](const std::string& name) { return !ends_with_json(name); }), names.end());
    std::sort(names.begin(), names.end());
    return names;
}

// Factory type names a library file cannot take.
[[nodiscard]] auto is_reserved_type_name(const std::string_view name) -> bool
{
    static constexpr std::string_view c_bespoke_types[] = {
        "output", "material_output", "buffer", "image", "sdf_render",
        texture_group_type, texture_group_input_type, texture_group_output_type,
        texture_iterate_palette_type, texture_iterate_begin_type, texture_iterate_end_type
    };
    for (const std::string_view bespoke : c_bespoke_types) {
        if (name == bespoke) {
            return true;
        }
    }
    return get_texture_node_descriptor(name) != nullptr;
}

class Library_slot
{
public:
    Texture_group_library_entry entry;
    nlohmann::json              root;
    std::string                 error; // why the asset cannot be used; empty when root holds it
};

class Library
{
public:
    std::vector<Library_slot>                slots;
    std::vector<Texture_group_library_entry> entries;

    Library()
    {
        for (const std::string& file_name : list_library_file_names()) {
            const std::string name = file_name.substr(0, file_name.size() - c_json_extension.size());
            if (is_reserved_type_name(name)) {
                log_graph_editor->error("Texture group library: '{}' is the name of a built-in node type; the file is skipped", file_name);
                continue;
            }
            Library_slot slot{};
            slot.entry.name     = name;
            slot.entry.label    = name;
            slot.entry.category = "Library";
            slot.entry.path     = fmt::format("{}/{}", texture_group_library_directory, file_name);
            slot.entry.key      = fmt::format("library:{}", name);
            const std::optional<std::string> text = erhe::file::read("Texture group library", erhe::file::get_resource_path(erhe::file::from_string(slot.entry.path)));
            if (!text.has_value()) {
                slot.error = fmt::format("cannot read '{}'", slot.entry.path);
            } else {
                slot.root = nlohmann::json::parse(text.value(), nullptr, false);
                if (slot.root.is_discarded() || !slot.root.is_object()) {
                    slot.root  = nlohmann::json{};
                    slot.error = fmt::format("'{}' is not a JSON object", slot.entry.path);
                } else {
                    slot.entry.label    = slot.root.value("label",    slot.entry.label);
                    slot.entry.category = slot.root.value("category", slot.entry.category);
                    slot.entry.stem     = slot.root.value("stem",     std::string{});
                    if (slot.root.value("hidden", false)) {
                        slot.entry.visibility = Palette_visibility::hidden;
                    }
                }
            }
            if (!slot.error.empty()) {
                log_graph_editor->error("Texture group library: {}; nodes of type '{}' fail to load", slot.error, name);
            }
            slots.push_back(std::move(slot));
        }
        entries.reserve(slots.size());
        for (const Library_slot& slot : slots) {
            entries.push_back(slot.entry);
        }
        log_graph_editor->info("Texture group library: {} group assets in '{}'", entries.size(), texture_group_library_directory);
    }
};

[[nodiscard]] auto library() -> const Library&
{
    static const Library s_library;
    return s_library;
}

} // anonymous namespace

auto texture_group_library_entries() -> const std::vector<Texture_group_library_entry>&
{
    return library().entries;
}

auto find_texture_group_library_entry(const std::string_view name) -> const Texture_group_library_entry*
{
    for (const Texture_group_library_entry& entry : library().entries) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

auto read_texture_group_library_asset(const Texture_group_library_entry& entry, std::string& out_error) -> const nlohmann::json*
{
    for (const Library_slot& slot : library().slots) {
        if (slot.entry.name != entry.name) {
            continue;
        }
        if (!slot.error.empty()) {
            out_error = slot.error;
            return nullptr;
        }
        return &slot.root;
    }
    out_error = fmt::format("'{}' is not a library group", entry.name);
    return nullptr;
}

auto is_texture_group_reserved_type_name(const std::string_view name) -> bool
{
    return is_reserved_type_name(name);
}

auto is_texture_group_library_path(const std::string& path) -> bool
{
    std::error_code error_code;
    const std::filesystem::path directory = std::filesystem::weakly_canonical(std::filesystem::path{texture_group_library_directory}, error_code);
    if (error_code) {
        return false;
    }
    const std::filesystem::path file = std::filesystem::weakly_canonical(erhe::file::get_user_path(path), error_code);
    if (error_code) {
        return false;
    }
    const std::filesystem::path parent = file.parent_path();
    return parent == directory;
}

} // namespace editor
