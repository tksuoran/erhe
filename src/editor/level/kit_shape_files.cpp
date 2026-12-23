#include "level/kit_shape_files.hpp"

#include "editor_log.hpp"
#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_group_file.hpp"
#include "graph_editor/embedded_group.hpp"
#include "level/kit_graph_shape.hpp"
#include "level/kit_shape_library.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_profile/profile.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#if defined(ERHE_OS_ANDROID)
#   include <SDL3/SDL_filesystem.h>
#endif

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>
#include <vector>

namespace editor {

namespace {

constexpr std::string_view c_json_extension{".json"};

#if defined(ERHE_OS_ANDROID)
void list_asset_names(const std::string& directory, std::vector<std::string>& names)
{
    const std::string asset_directory = fmt::format("assets://{}", directory);
    const bool listed = SDL_EnumerateDirectory(
        asset_directory.c_str(),
        [](void* userdata, const char*, const char* file_name) -> SDL_EnumerationResult {
            std::vector<std::string>& out = *static_cast<std::vector<std::string>*>(userdata);
            out.emplace_back(file_name);
            return SDL_ENUM_CONTINUE;
        },
        &names
    );
    if (!listed) {
        log_scene->info("Kit shape files: no directory '{}'", directory);
        names.clear();
    }
}
#endif

void list_directory_names(const std::filesystem::path& directory, std::vector<std::string>& names)
{
    std::error_code                     error;
    std::filesystem::directory_iterator i{directory, error};
    if (error) {
        log_scene->info("Kit shape files: no directory '{}'", erhe::file::to_string(directory));
        return;
    }
    for (const std::filesystem::directory_iterator end; !error && (i != end); i.increment(error)) {
        std::error_code type_error;
        if (i->is_regular_file(type_error)) {
            names.push_back(erhe::file::to_string(i->path().filename()));
        }
    }
    if (error) {
        log_scene->error("Kit shape files: '{}' is not listed to its end: {}", erhe::file::to_string(directory), error.message());
    }
}

[[nodiscard]] auto list_file_names(const std::string& directory, const Kit_shape_home home) -> std::vector<std::string>
{
    std::vector<std::string> names;
#if defined(ERHE_OS_ANDROID)
    if (home == Kit_shape_home::shipped) { // in the APK's assets
        list_asset_names(directory, names);
    } else {
        list_directory_names(erhe::file::from_string(directory), names);
    }
#else
    const std::filesystem::path path = erhe::file::from_string(directory);
    list_directory_names((home == Kit_shape_home::shipped) ? erhe::file::get_resource_path(path) : path, names);
#endif
    std::erase_if(names, [](const std::string& name) { return !name.ends_with(c_json_extension) || (name.size() == c_json_extension.size()); });
    std::ranges::sort(names); // the order of a listing is the file system's
    return names;
}

// Why the file is no shape of the home, by its id; empty: it may be.
[[nodiscard]] auto refuse_id_of_home(const std::string& id, const Kit_shape_home home, const Kit_shape_library& library) -> std::string
{
    if (get_kit_shape_home(id) == home) {
        return {};
    }
    if (home == Kit_shape_home::shipped) {
        return fmt::format("the id '{}' is one of a user's shape, which is not in this directory", id);
    }
    const Kit_shape_definition* const shape  = library.find(id);
    const Kit_failed_shape* const     failed = library.find_failed_shape(id);
    const std::string                 owner  =
        (failed != nullptr)      ? fmt::format("the id is that of '{}', which gives no shape; ", failed->file) :
        (shape == nullptr)       ? std::string{} :
        shape->file.empty()      ? fmt::format("the id is that of the shape '{}' made by code, which stays; ", shape->display_name) :
                                   fmt::format("the id is that of '{}', which stays; ", shape->file);
    const std::string_view name = std::string_view{id}.substr(id.find_last_of('.') + 1); // npos + 1 is 0
    return fmt::format(
        "{}the id of a shape in this directory starts with '{}': rename the file and the id of its shape_output node, for example to '{}'",
        owner, c_user_kit_shape_prefix, make_user_kit_shape_id(name)
    );
}

} // anonymous namespace

auto get_kit_shape_file_id(const std::string_view path) -> std::string
{
    std::string_view id = path.substr(path.find_last_of("/\\") + 1); // npos + 1 is 0
    if (id.ends_with(c_json_extension)) {
        id.remove_suffix(c_json_extension.size());
    }
    return std::string{id};
}

auto make_kit_file_shape(
    App_context&                                 context,
    const std::string&                           path,
    const std::shared_ptr<const Embedded_group>& group,
    const std::size_t                            instance_count,
    Kit_graph_shape&                             out_shape,
    std::optional<std::size_t>* const            out_problem_node_index
) -> std::string
{
    Kit_graph_shape shape;
    if (std::string refusal = make_kit_shape_definition(context, group, instance_count, shape, out_problem_node_index); !refusal.empty()) {
        return refusal;
    }
    if (shape.definition.id != get_kit_shape_file_id(path)) {
        if (out_problem_node_index != nullptr) {
            *out_problem_node_index = find_kit_shape_output_node(*group);
        }
        return fmt::format("it states the id '{}', which is not the name of the file", shape.definition.id);
    }
    shape.definition.file = path;
    out_shape = std::move(shape);
    return {};
}

// The file as a save of the Geometry Graph window writes it (doc/editor/geometry_nodes.md "Group files").
auto read_kit_shape_file(App_context& context, const std::string& path, const std::size_t instance_count, Kit_graph_shape& out_shape) -> std::string
{
    const std::optional<std::string> text = erhe::file::read("Kit shape file", erhe::file::get_configuration_path(erhe::file::from_string(path)));
    if (!text.has_value()) {
        return "the file cannot be read, or is empty";
    }
    Geometry_group_file file;
    if (std::string refusal = parse_geometry_group_file(context, path, text.value(), file); !refusal.empty()) {
        return refusal;
    }
    std::shared_ptr<const Embedded_group> group;
    try {
        Embedded_group_table table;
        if (std::string refusal = embed_group_asset(table, file.root, get_geometry_group_lookup(), group); !refusal.empty()) {
            return refusal;
        }
    } catch (const nlohmann::json::exception& exception) {
        return fmt::format("the asset is malformed: {}", exception.what());
    }
    return make_kit_file_shape(context, path, group, instance_count, out_shape);
}

auto make_kit_shape_copy(
    App_context&       context,
    const std::string& path,
    const std::string& id,
    const std::string& display_name,
    const std::string& kit,
    nlohmann::json&    out_asset
) -> std::string
{
    const std::optional<std::string> text = erhe::file::read("Kit shape file", erhe::file::get_configuration_path(erhe::file::from_string(path)));
    if (!text.has_value()) {
        return fmt::format("'{}' cannot be read, or is empty", path);
    }
    Geometry_group_file file;
    if (std::string refusal = parse_geometry_group_file(context, path, text.value(), file); !refusal.empty()) {
        return refusal;
    }
    try {
        for (nlohmann::json& node : file.root.at("nodes")) {
            if (node.at("type") == "shape_output") {
                nlohmann::json& parameters = node.at("parameters");
                parameters["id"]           = id;
                parameters["display_name"] = display_name;
                parameters["kit"]          = kit;
                file.root["label"]         = display_name;
                out_asset                  = std::move(file.root);
                return {};
            }
        }
    } catch (const nlohmann::json::exception& exception) {
        return fmt::format("'{}' is malformed: {}", path, exception.what());
    }
    return fmt::format("'{}' has no shape_output node", path);
}

auto load_kit_shape_file(App_context& context, const std::string& path, const std::size_t instance_count, Kit_shape_library& library) -> std::string
{
    ERHE_PROFILE_FUNCTION();
    const std::string id = get_kit_shape_file_id(path);
    Kit_graph_shape   shape;
    std::string       refusal = read_kit_shape_file(context, path, instance_count, shape);
    if (refusal.empty()) {
        library.add_graph_shape(std::move(shape));
    } else {
        log_scene->error("Kit shape file '{}': {}", path, refusal);
        library.add_failed_shape(Kit_failed_shape{.id = id, .file = path, .failure = refusal});
    }
    return refusal;
}

void load_kit_shape_files(App_context& context, const Kit_shape_home home, const std::string_view directory, const std::size_t instance_count, Kit_shape_library& library)
{
    ERHE_PROFILE_FUNCTION();
    const std::chrono::steady_clock::time_point begin        = std::chrono::steady_clock::now();
    const std::vector<std::string>              names        = list_file_names(std::string{directory}, home);
    std::size_t                                 failed_count = 0;
    for (const std::string& name : names) {
        const std::string path = fmt::format("{}/{}", directory, name);
        const std::string id   = get_kit_shape_file_id(path);
        if (std::string refusal = refuse_id_of_home(id, home, library); !refusal.empty()) {
            log_scene->error("Kit shape file '{}': {}", path, refusal);
            library.add_refused_file(Kit_failed_shape{.id = id, .file = path, .failure = std::move(refusal)});
            ++failed_count;
        } else if (!load_kit_shape_file(context, path, instance_count, library).empty()) {
            ++failed_count;
        }
    }
    if (!names.empty()) {
        const double milliseconds = std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - begin}.count();
        log_scene->info("Kit shape files: {} loaded, {} failed, {:.1f} ms, of '{}'", names.size() - failed_count, failed_count, milliseconds, directory);
    }
}

} // namespace editor
