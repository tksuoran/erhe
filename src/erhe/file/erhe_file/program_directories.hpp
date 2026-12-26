#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace erhe::file {

enum class Resource_root_kind : unsigned int
{
    clone = 0, // of the repository, or a scratch directory of a script
    package    // has erhe_package.txt
};

enum class Command_line_path_use : unsigned int
{
    input = 0,
    output
};

// Where a program reads and writes (doc/erhe/file.md "Program directories")
class Program_directories
{
public:
    // Absolute, or the same path when both roots are one
    [[nodiscard]] auto get_resource_path     (const std::filesystem::path& path) const -> std::filesystem::path;
    [[nodiscard]] auto get_configuration_path(const std::filesystem::path& path) const -> std::filesystem::path;
    [[nodiscard]] auto get_user_path         (const std::filesystem::path& path) const -> std::filesystem::path;
    [[nodiscard]] auto get_command_line_path (const std::filesystem::path& path, Command_line_path_use use) const -> std::filesystem::path;

    std::filesystem::path resource_root; // only read
    std::filesystem::path user_root;     // the working directory of the running program
    std::filesystem::path executable;
    std::filesystem::path start_directory; // the working directory at the start; empty before enter_program_directories()
    Resource_root_kind    resource_root_kind{Resource_root_kind::clone};

private:
    // The path relative to the root it is below; empty when it is below none
    [[nodiscard]] auto get_path_in_root(const std::filesystem::path& path) const -> std::filesystem::path;
};

// What find_program_directories() decides from
class Program_directory_search
{
public:
    std::string           program;             // as in config/<program>/
    std::filesystem::path working_directory;
    std::filesystem::path executable;          // empty when the system does not tell
    std::filesystem::path user_directory;      // ERHE_USER_DIRECTORY; empty when not set
    std::filesystem::path user_data_directory; // of the platform; empty when there is none
};

// Looks only; empty when there is no resource root. The user root is empty when the system names none
[[nodiscard]] auto find_program_directories(const Program_directory_search& search) -> std::optional<Program_directories>;

enum class Enter_result : unsigned int
{
    entered = 0,
    no_resource_root,
    no_user_root // none is known, or it can not be made, entered or written
};

// Once, at the start of a program: before its log is opened and before it has threads.
// Makes the user root the working directory. When it is not entered, stderr and get_enter_failure() have the reason.
[[nodiscard]] auto enter_program_directories(std::string_view program) -> Enter_result;
[[nodiscard]] auto get_enter_failure() -> const std::string&;

// The first line of the log, which starts with version_line; after initialize_logging()
void log_program_directories(std::string_view version_line);

// A file or directory that the program only reads, such as "res/shaders"
[[nodiscard]] auto get_resource_path(const std::filesystem::path& path) -> std::filesystem::path;

// For reading a file that the program also writes: the one of the user when there is one, else the shipped one.
// An absolute path below one of the roots names the same file as the relative path does
[[nodiscard]] auto get_configuration_path(const std::filesystem::path& path) -> std::filesystem::path;

// For writing a file, and for storing its path in one: an absolute path below the resource root becomes the one below the user root
[[nodiscard]] auto get_user_path(const std::filesystem::path& path) -> std::filesystem::path;

// A path of the command line, in UTF-8, after enter_program_directories(): a relative one names the file at the directory
// the program was started in. An input that is not there stays as given, for the lookup in both roots.
[[nodiscard]] auto get_command_line_path(const std::string& text, Command_line_path_use use) -> std::filesystem::path;

// Clone before enter_program_directories(), and on Android without program files in the package
[[nodiscard]] auto get_resource_root_kind() -> Resource_root_kind;

} // namespace erhe::file
