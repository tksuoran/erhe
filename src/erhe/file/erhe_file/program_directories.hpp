#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace erhe::file {

// Where a program reads and writes (doc/erhe/file.md "Program directories")
class Program_directories
{
public:
    // Absolute, or the same relative path when both roots are one
    [[nodiscard]] auto get_resource_path     (const std::filesystem::path& path) const -> std::filesystem::path;
    [[nodiscard]] auto get_configuration_path(const std::filesystem::path& path) const -> std::filesystem::path;

    std::filesystem::path resource_root; // only read
    std::filesystem::path user_root;     // the working directory of the running program
    std::filesystem::path executable;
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
// Makes the user root the working directory. When it is not entered, stderr has the reason.
[[nodiscard]] auto enter_program_directories(std::string_view program) -> Enter_result;

// The first line of the log; after initialize_logging()
void log_program_directories();

// A file or directory that the program only reads, such as "res/shaders"
[[nodiscard]] auto get_resource_path(const std::filesystem::path& path) -> std::filesystem::path;

// For reading a file that the program also writes: the one of the user when there is one, else the shipped one
[[nodiscard]] auto get_configuration_path(const std::filesystem::path& path) -> std::filesystem::path;

} // namespace erhe::file
