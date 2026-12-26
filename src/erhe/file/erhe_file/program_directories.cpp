#include "erhe_file/program_directories.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/file_log.hpp"

#include <fmt/format.h>

#include <cstdio>
#include <cstdlib>
#include <system_error>
#include <utility>

#if defined(ERHE_OS_ANDROID)
#   include "erhe_file/android_program_files.hpp"
#   include <SDL3/SDL_error.h>
#   include <SDL3/SDL_system.h>
#   include <android/log.h>
#endif

#if defined(ERHE_OS_WINDOWS)
#   include <Windows.h>
#else
#   include <unistd.h>
#endif

#if defined(ERHE_OS_MACOS)
#   include <mach-o/dyld.h>
#   include <cstdint>
#endif

namespace erhe::file {

namespace {

constexpr const char* c_package_marker = "erhe_package.txt"; // written by the install rules, never in a clone

Program_directories s_program_directories; // written by enter_program_directories() only
std::string         s_enter_failure;       // too
#if defined(ERHE_OS_ANDROID)
std::string         s_install_report;      // too
#endif

enum class Search_start : unsigned int { working_directory = 0, executable };

enum class Root_requirement : unsigned int { any = 0, package };

[[nodiscard]] auto is_package(const std::filesystem::path& resource_root) -> bool
{
    std::error_code error_code;
    return std::filesystem::is_regular_file(resource_root / c_package_marker, error_code);
}

[[nodiscard]] auto is_resource_root(const std::filesystem::path& directory, const std::string& program, const Root_requirement requirement) -> bool
{
    // No program writes res/fonts/, so a user root is never taken for a resource root
    std::error_code error_code;
    return
        std::filesystem::is_directory(directory / "res" / "fonts", error_code) &&
        std::filesystem::is_directory(directory / "config" / program, error_code) &&
        ((requirement == Root_requirement::any) || is_package(directory));
}

// Empty when the path is not below the root; both are absolute
[[nodiscard]] auto get_path_below(const std::filesystem::path& path, const std::filesystem::path& root) -> std::filesystem::path
{
    const std::filesystem::path relative = path.lexically_normal().lexically_relative(root);
    return (relative.empty() || (*relative.begin() == "..") || (relative == ".")) ? std::filesystem::path{} : relative;
}

[[nodiscard]] auto find_resource_root(
    const Search_start     start,
    std::filesystem::path  directory,
    const std::string&     program,
    const Root_requirement requirement
) -> std::filesystem::path
{
    while (!directory.empty()) {
        if (is_resource_root(directory, program, requirement)) {
            return directory;
        }
        if ((start == Search_start::executable) && (directory.filename() == "Contents")) { // of a macOS bundle
            const std::filesystem::path bundle_resources = directory / "Resources";
            if (is_resource_root(bundle_resources, program, requirement)) {
                return bundle_resources;
            }
        }
        const std::filesystem::path parent = directory.parent_path();
        if (parent == directory) {
            break;
        }
        directory = parent;
    }
    return {};
}

[[nodiscard]] auto find_resource_root(const Program_directory_search& search) -> std::filesystem::path
{
    const std::filesystem::path executable_directory = search.executable.parent_path();
    std::filesystem::path root = find_resource_root(Search_start::executable, executable_directory, search.program, Root_requirement::package);
    if (root.empty()) {
        root = find_resource_root(Search_start::working_directory, search.working_directory, search.program, Root_requirement::any);
    }
    if (root.empty()) {
        root = find_resource_root(Search_start::executable, executable_directory, search.program, Root_requirement::any);
    }
    return root;
}

[[nodiscard]] auto find_user_root(const Program_directory_search& search, const std::filesystem::path& resource_root) -> std::filesystem::path
{
    if (!search.user_directory.empty()) {
        const std::filesystem::path named = (search.working_directory / search.user_directory).lexically_normal();
        return named.has_filename() ? named : named.parent_path(); // without a separator at the end
    }
    if (!is_package(resource_root)) {
        return resource_root;
    }
    return search.user_data_directory.empty() ? std::filesystem::path{} : (search.user_data_directory / "erhe" / search.program);
}

#if !defined(ERHE_OS_ANDROID)
#if defined(ERHE_OS_WINDOWS)
[[nodiscard]] auto get_environment_path(const wchar_t* const name) -> std::filesystem::path
{
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0); // with the terminating zero
    if (size == 0) {
        return {};
    }
    std::wstring value(size, L'\0');
    value.resize(GetEnvironmentVariableW(name, value.data(), size));
    return std::filesystem::path{value};
}

[[nodiscard]] auto get_executable_path() -> std::filesystem::path
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length < path.size()) {
            path.resize(length);
            return std::filesystem::path{path};
        }
        path.resize(2 * path.size());
    }
}

[[nodiscard]] auto get_user_data_directory() -> std::filesystem::path
{
    return get_environment_path(L"LOCALAPPDATA");
}

[[nodiscard]] auto get_named_user_directory() -> std::filesystem::path
{
    return get_environment_path(L"ERHE_USER_DIRECTORY");
}
#else
[[nodiscard]] auto get_environment_path(const char* const name) -> std::filesystem::path
{
    const char* const value = std::getenv(name);
    return (value != nullptr) ? std::filesystem::path{value} : std::filesystem::path{};
}

[[nodiscard]] auto get_executable_path() -> std::filesystem::path
{
    std::error_code error_code;
#   if defined(ERHE_OS_MACOS)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size); // tells the size
    std::string path(size, '\0');
    if (_NSGetExecutablePath(path.data(), &size) != 0) {
        return {};
    }
    return std::filesystem::canonical(std::filesystem::path{path.c_str()}, error_code);
#   else
    return std::filesystem::read_symlink("/proc/self/exe", error_code);
#   endif
}

[[nodiscard]] auto get_user_data_directory() -> std::filesystem::path
{
    const std::filesystem::path home = get_environment_path("HOME");
#   if defined(ERHE_OS_MACOS)
    return home.empty() ? home : (home / "Library" / "Application Support");
#   else
    const std::filesystem::path data_home = get_environment_path("XDG_DATA_HOME");
    if (data_home.is_absolute()) { // the XDG specification: a relative one is ignored
        return data_home;
    }
    return home.empty() ? home : (home / ".local" / "share");
#   endif
}

[[nodiscard]] auto get_named_user_directory() -> std::filesystem::path
{
    return get_environment_path("ERHE_USER_DIRECTORY");
}
#endif
#endif

// Tries it: on Windows the attributes of a directory do not tell
[[nodiscard]] auto can_write_to_working_directory() -> bool
{
#if defined(ERHE_OS_WINDOWS)
    const unsigned long process_id = static_cast<unsigned long>(GetCurrentProcessId());
#else
    const unsigned long process_id = static_cast<unsigned long>(getpid());
#endif
    const std::filesystem::path path{"erhe_write_test." + std::to_string(process_id) + ".tmp"};
    const bool                  is_written = write_file_via_temp(path, "erhe");
    std::error_code             error_code;
    std::filesystem::remove(path, error_code);
    return is_written;
}

} // anonymous namespace

auto Program_directories::get_resource_path(const std::filesystem::path& path) const -> std::filesystem::path
{
    return (resource_root == user_root) ? path : (resource_root / path);
}

auto Program_directories::get_path_in_root(const std::filesystem::path& path) const -> std::filesystem::path
{
    if (path.is_relative()) {
        return path;
    }
    // One root can be inside the other: the inner one says what the path is
    const bool                   is_user_inner = !get_path_below(user_root, resource_root).empty();
    const std::filesystem::path& inner         = is_user_inner ? user_root     : resource_root;
    const std::filesystem::path& outer         = is_user_inner ? resource_root : user_root;
    const std::filesystem::path  inner_path    = get_path_below(path, inner);
    return inner_path.empty() ? get_path_below(path, outer) : inner_path;
}

auto Program_directories::get_configuration_path(const std::filesystem::path& path) const -> std::filesystem::path
{
    if (resource_root == user_root) {
        return path;
    }
    const std::filesystem::path path_in_root = get_path_in_root(path);
    if (path_in_root.empty()) {
        return path;
    }
    std::error_code             error_code;
    const std::filesystem::path user_path = user_root / path_in_root;
    return std::filesystem::exists(user_path, error_code) ? user_path : (resource_root / path_in_root);
}

auto Program_directories::get_user_path(const std::filesystem::path& path) const -> std::filesystem::path
{
    if ((resource_root == user_root) || path.is_relative()) {
        return path;
    }
    const std::filesystem::path path_in_root = get_path_in_root(path);
    return path_in_root.empty() ? path : (user_root / path_in_root);
}

auto Program_directories::get_command_line_path(const std::filesystem::path& path, const Command_line_path_use use) const -> std::filesystem::path
{
    if (path.empty() || start_directory.empty()) {
        return path;
    }
    const std::filesystem::path started = (start_directory / path).lexically_normal(); // an absolute path stays
    std::error_code             error_code;
    if ((use == Command_line_path_use::input) && !std::filesystem::exists(started, error_code)) {
        return path;
    }
    return ((user_root / path).lexically_normal() == started) ? path : started;
}

auto find_program_directories(const Program_directory_search& search) -> std::optional<Program_directories>
{
    const std::filesystem::path resource_root = find_resource_root(search);
    if (resource_root.empty()) {
        return std::nullopt;
    }
    return Program_directories{
        .resource_root      = resource_root,
        .user_root          = find_user_root(search, resource_root),
        .executable         = search.executable,
        .start_directory    = search.working_directory,
        .resource_root_kind = is_package(resource_root) ? Resource_root_kind::package : Resource_root_kind::clone
    };
}

auto get_enter_failure() -> const std::string&
{
    return s_enter_failure;
}

auto enter_program_directories(const std::string_view program) -> Enter_result
{
    const auto fail = [](const Enter_result result, std::string reason) -> Enter_result {
        s_enter_failure = std::move(reason);
#if defined(ERHE_OS_ANDROID)
        __android_log_write(ANDROID_LOG_ERROR, "erhe", s_enter_failure.c_str()); // the log is not open yet, and stderr goes nowhere
#else
        std::fprintf(stderr, "%s\n", s_enter_failure.c_str());
#endif
        return result;
    };
    std::error_code error_code;
#if defined(ERHE_OS_ANDROID)
    const char* const internal_storage = SDL_GetAndroidInternalStoragePath();
    if (internal_storage == nullptr) {
        return fail(Enter_result::no_user_root, fmt::format("There is no internal storage: {}", SDL_GetError()));
    }
    const std::filesystem::path  storage        = from_string(internal_storage);
    const std::filesystem::path  resource_root  = storage / "program";
    const Program_files_result   install_result = install_android_program_files(resource_root, s_install_report);
    if (install_result == Program_files_result::none_in_package) {
        return Enter_result::entered; // the editor: main() has set the working directory, and res/ is in the APK
    }
    if ((install_result == Program_files_result::failed) || !is_resource_root(resource_root, std::string{program}, Root_requirement::package)) {
        return fail(Enter_result::no_resource_root, fmt::format("The files of the program are not in '{}'. {}", to_string(resource_root), s_install_report));
    }
    const std::optional<Program_directories> found = Program_directories{
        .resource_root      = resource_root,
        .user_root          = storage,
        .executable         = {},
        .start_directory    = storage,
        .resource_root_kind = Resource_root_kind::package
    };
    const std::string program_name{program};
#else
    const Program_directory_search search{
        .program             = std::string{program},
        .working_directory   = std::filesystem::current_path(error_code),
        .executable          = get_executable_path(),
        .user_directory      = get_named_user_directory(),
        .user_data_directory = get_user_data_directory()
    };
    s_program_directories.start_directory = search.working_directory; // for a program that goes on without a resource root
    const std::optional<Program_directories> found = find_program_directories(search);
    if (!found.has_value()) {
        return fail(
            Enter_result::no_resource_root,
            fmt::format(
                "The files of the program are missing. Unpack the whole archive, and keep the program in the directory that it came in.\n"
                "\nNo directory with res/fonts/ and config/{}/ is at or above\nthe working directory '{}'\nor the executable '{}'", // short lines: a message box may not wrap them
                search.program, to_string(search.working_directory), to_string(search.executable)
            )
        );
    }
    const std::string program_name = search.program;
#endif
    Program_directories directories = found.value();
    if (directories.user_root.empty()) {
        return fail(Enter_result::no_user_root, "The system names no directory for the files of the user; ERHE_USER_DIRECTORY can name one");
    }
    const std::string user_root = to_string(directories.user_root);
    std::filesystem::create_directories(directories.user_root / "config" / program_name, error_code); // the settings are written there
    if (error_code) {
        return fail(Enter_result::no_user_root, fmt::format("The directory '{}' cannot be made: {}", user_root, error_code.message()));
    }
    // Canonical, as the working directory and the paths of files are that a program compares with them
    for (std::filesystem::path* const directory : {&directories.resource_root, &directories.user_root, &directories.start_directory}) {
        const std::filesystem::path canonical = std::filesystem::canonical(*directory, error_code);
        if (!error_code) {
            *directory = canonical;
        }
    }
    std::filesystem::current_path(directories.user_root, error_code);
    if (error_code) {
        return fail(Enter_result::no_user_root, fmt::format("The directory '{}' cannot be entered: {}", user_root, error_code.message()));
    }
    if ((directories.user_root != directories.resource_root) && !can_write_to_working_directory()) {
        return fail(Enter_result::no_user_root, fmt::format("The directory '{}' cannot be written to; ERHE_USER_DIRECTORY can name another one", user_root));
    }
    s_program_directories = directories;
    return Enter_result::entered;
}

void log_program_directories(const std::string_view version_line)
{
    log_file->info(
        "{}: resource root '{}', user root '{}', executable '{}'",
        version_line,
        to_string(s_program_directories.resource_root),
        to_string(s_program_directories.user_root),
        to_string(s_program_directories.executable)
    );
#if defined(ERHE_OS_ANDROID)
    if (!s_install_report.empty()) {
        log_file->info("{}", s_install_report);
    }
#endif
}

auto get_resource_path(const std::filesystem::path& path) -> std::filesystem::path
{
    return s_program_directories.get_resource_path(path);
}

auto get_configuration_path(const std::filesystem::path& path) -> std::filesystem::path
{
    return s_program_directories.get_configuration_path(path);
}

auto get_user_path(const std::filesystem::path& path) -> std::filesystem::path
{
    return s_program_directories.get_user_path(path);
}

auto get_command_line_path(const std::string& text, const Command_line_path_use use) -> std::filesystem::path
{
    const std::filesystem::path path = from_string(text);
    if (path.empty() && !text.empty()) {
        std::fprintf(stderr, "The path '%s' of the command line can not be read\n", text.c_str());
    }
    return s_program_directories.get_command_line_path(path, use);
}

auto get_resource_root_kind() -> Resource_root_kind
{
    return s_program_directories.resource_root_kind;
}

} // namespace erhe::file
