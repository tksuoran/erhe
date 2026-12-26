#include "erhe_file/android_program_files.hpp"
#include "erhe_file/file.hpp"
#include "erhe_defer/defer.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>

#include <fmt/format.h>

#include <chrono>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <system_error>

namespace erhe::file {

namespace {

// Written by scripts/android_program_files.py: a line with the version, then "<SHA-256> <path>" for each file
constexpr const char* c_file_list = "program_files.txt";

[[nodiscard]] auto read_asset(const std::string& path) -> std::optional<std::string>
{
    std::size_t size = 0;
    void* const data = SDL_LoadFile(("assets://" + path).c_str(), &size); // the prefix: not a file of the same name in the storage
    if (data == nullptr) {
        return std::nullopt;
    }
    ERHE_DEFER( SDL_free(data); );
    return std::string{static_cast<const char*>(data), size};
}

[[nodiscard]] auto read_stamp(const std::filesystem::path& path) -> std::string
{
    std::ifstream stream{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

} // anonymous namespace

auto install_android_program_files(const std::filesystem::path& directory, std::string& out_report) -> Program_files_result
{
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();

    const std::optional<std::string> file_list = read_asset(c_file_list);
    if (!file_list.has_value()) {
#if defined(ERHE_ANDROID_PACKAGE_HAS_PROGRAM_FILES)
        out_report = fmt::format("The package has no '{}', so it is damaged: {}", c_file_list, SDL_GetError());
        return Program_files_result::failed;
#else
        return Program_files_result::none_in_package;
#endif
    }
    const std::string_view      text       = file_list.value();
    const std::string_view      version    = text.substr(0, text.find('\n'));
    const std::filesystem::path stamp_path = directory / c_file_list;
    if (read_stamp(stamp_path) == text) {
        out_report = fmt::format("Program files of {}: up to date, none copied", version);
        return Program_files_result::up_to_date;
    }

    // The stamp goes first and comes last, so a copy that was interrupted has none
    std::error_code error_code;
    std::filesystem::remove(stamp_path, error_code);
    if (!error_code) {
        std::filesystem::remove_all(directory, error_code);
    }
    if (error_code) {
        out_report = fmt::format("The old files cannot be removed: {}", error_code.message());
        return Program_files_result::failed;
    }

    int         file_count = 0;
    std::size_t byte_count = 0;
    std::size_t position   = version.size() + 1;
    while (position < text.size()) {
        const std::string_view line       = text.substr(position, text.find('\n', position) - position);
        const std::string      path       {line.substr(line.find(' ') + 1)};
        position += line.size() + 1;

        const std::optional<std::string> content = read_asset("program/" + path);
        if (!content.has_value()) {
            out_report = fmt::format("'{}' cannot be read from the package: {}", path, SDL_GetError());
            return Program_files_result::failed;
        }
        const std::filesystem::path target = directory / from_string(path);
        std::filesystem::create_directories(target.parent_path(), error_code);
        if (error_code) {
            out_report = fmt::format("The directory of '{}' cannot be made: {}", path, error_code.message());
            return Program_files_result::failed;
        }
        std::string error;
        if (!write_file_via_temp(target, content.value(), &error)) {
            out_report = error;
            return Program_files_result::failed;
        }
        ++file_count;
        byte_count += content->size();
    }

    std::string error;
    if (!write_file_via_temp(stamp_path, text, &error)) {
        out_report = error;
        return Program_files_result::failed;
    }
    const std::chrono::milliseconds duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_time);
    out_report = fmt::format("Program files of {}: {} files, {} bytes copied in {} ms", version, file_count, byte_count, duration.count());
    return Program_files_result::installed;
}

} // namespace erhe::file
