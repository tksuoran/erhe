#include "erhe_file/file.hpp"
#include "erhe_file/file_log.hpp"
#include "erhe_defer/defer.hpp"

#include <fmt/std.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(ERHE_OS_WINDOWS)
#   include <Windows.h>
#   include <io.h>
#   include <shobjidl.h>
#endif

#if !defined(ERHE_OS_WINDOWS)
#   include <fcntl.h>
#   include <sys/stat.h>
#   include <unistd.h>
#endif

#if defined(ERHE_OS_ANDROID)
#   include <SDL3/SDL_iostream.h>
#   include <SDL3/SDL_error.h>
#endif

namespace erhe::file {

auto to_string(const std::filesystem::path& path) -> std::string
{
    try {
        auto utf8 = path.u8string();
        // TODO This is undefined behavior.
        auto s = std::string(reinterpret_cast<char const*>(utf8.data()), utf8.size());
        return s;
    } catch (...) {
        if (log_file) log_file->error("Exception was thrown in erhe::file::to_string()");
        return {};
    }
}

auto from_string(const std::string& path) -> std::filesystem::path
{
    try {
        return std::filesystem::path((const char8_t*)&*path.c_str());
    } catch (...) {
        if (log_file) log_file->error("Exception was thrown in erhe::file::from_string()");
        return {};
    }
}

#if defined(ERHE_OS_ANDROID)
namespace {

// Set once by migrate_android_assets_to_writable(), before the program starts a thread.
std::vector<std::string> s_migrated_directories;

[[nodiscard]] auto is_migrated(const std::filesystem::path& path) -> bool
{
    const std::string generic_path = path.generic_string();
    return std::any_of(
        s_migrated_directories.begin(),
        s_migrated_directories.end(),
        [&generic_path](const std::string& directory) -> bool { return generic_path.starts_with(directory); }
    );
}

} // anonymous namespace
#endif

[[nodiscard]] auto check_is_existing_non_empty_regular_file(
    const std::string_view       description,
    const std::filesystem::path& path,
    const bool                   silent_if_not_exists
) -> bool
{
#if defined(ERHE_OS_ANDROID)
    // Filesystem-first for migrated paths: prefer a writable copy migrated
    // from the APK on first launch (see
    // migrate_android_assets_to_writable). For everything else (res/
    // shaders, etc.) keep the existing direct-to-APK behavior. If the
    // filesystem probe is inconclusive, fall back to SDL3's IO layer,
    // which routes relative paths to AAssetManager and absolute paths to
    // the filesystem.
    const std::string path_str = to_string(path);
    if (is_migrated(path)) {
        std::error_code error_code;
        if (std::filesystem::is_regular_file(path, error_code)) {
            const std::uintmax_t size = std::filesystem::file_size(path, error_code);
            if (!error_code && size > 0) {
                return true;
            }
        }
    }
    SDL_IOStream* io = SDL_IOFromFile(path_str.c_str(), "rb");
    if (io == nullptr) {
        if (!silent_if_not_exists && log_file) {
            log_file->warn("{}: SDL_IOFromFile('{}') failed: {}", description, to_string(path), SDL_GetError());
        }
        return false;
    }
    const Sint64 size = SDL_GetIOSize(io);
    SDL_CloseIO(io);
    if (size <= 0) {
        if (log_file) log_file->warn("{}: '{}' is empty or size unknown", description, to_string(path));
        return false;
    }
    return true;
#else
    try {
        std::error_code error_code;
        const bool exists = std::filesystem::exists(path, error_code);
        if (error_code) {
            if (log_file) log_file->warn(
                "{}: std::filesystem::exists('{}') returned error code {}: {}",
                description,
                to_string(path),
                error_code.value(),
                error_code.message()
            );
            return false;
        }
        if (!exists) {
            if (!silent_if_not_exists) {
                if (log_file) log_file->warn("{}: File '{}' not found", description, to_string(path));
            }
            return false;
        }
        const bool is_regular_file = std::filesystem::is_regular_file(path, error_code);
        if (error_code) {
            if (log_file) log_file->warn(
                "{}: std::filesystem::is_regular_file('{}') returned error code {}: {}",
                description,
                to_string(path),
                error_code.value(),
                error_code.message()
            );
            return false;
        }
        if (!is_regular_file) {
            if (log_file) log_file->warn("{}: File '{}' is not regular file", description, to_string(path));
            return false;
        }
        const bool is_empty = std::filesystem::is_empty(path, error_code);
        if (error_code) {
            if (log_file) log_file->warn(
                "{}: std::filesystem::is_empty('{}') returned error code {}",
                to_string(path),
                error_code.value(),
                error_code.message()
            );
            return {};
        }
        if (is_empty) {
            return false;
        }
        return true;
    } catch (...) {
        if (log_file) log_file->error("Exception was thrown in erhe::file::check_is_existing_non_empty_regular_file()");
        return false;
    }
#endif
}

auto read(const std::string_view description, const std::filesystem::path& path) -> std::optional<std::string>
{
#if defined(ERHE_OS_ANDROID)
    // Filesystem-first for migrated paths:
    // prefer the writable copy migrated from the APK on first launch. This
    // is what makes save_config -> load_config round-trip on Android, and
    // what makes editor asset edits persist: migrated files live in writable
    // storage after migrate_android_assets_to_writable, and subsequent saves
    // overwrite them in place. For all other paths (res/ shaders, anything we
    // deliberately did not migrate) skip the filesystem probe and go straight
    // to SDL_IOFromFile, which on Android routes relative paths to
    // AAssetManager (the bundled APK assets) and absolute paths to the
    // filesystem.
    const std::string path_str = to_string(path);
    if (is_migrated(path)) {
        std::FILE* fs = std::fopen(path_str.c_str(), "rb");
        if (fs != nullptr) {
            std::fseek(fs, 0, SEEK_END);
            const long size = std::ftell(fs);
            std::fseek(fs, 0, SEEK_SET);
            if (size > 0) {
                std::string result(static_cast<std::size_t>(size), '\0');
                const std::size_t got = std::fread(result.data(), 1, static_cast<std::size_t>(size), fs);
                std::fclose(fs);
                if (got == static_cast<std::size_t>(size)) {
                    return result;
                }
                if (log_file) log_file->warn("{}: short read from filesystem '{}' ({}/{}); falling back to APK assets", description, path_str, static_cast<long long>(got), size);
            } else {
                std::fclose(fs);
            }
        }
    }
    SDL_IOStream* io = SDL_IOFromFile(path_str.c_str(), "rb");
    if (io == nullptr) {
        if (log_file) log_file->error("{}: SDL_IOFromFile('{}') failed: {}", description, to_string(path), SDL_GetError());
        return {};
    }
    const Sint64 size = SDL_GetIOSize(io);
    if (size <= 0) {
        SDL_CloseIO(io);
        if (log_file) log_file->error("{}: SDL_GetIOSize('{}') returned {}", description, to_string(path), static_cast<long long>(size));
        return {};
    }
    std::string result(static_cast<std::size_t>(size), '\0');
    const std::size_t got = SDL_ReadIO(io, result.data(), static_cast<std::size_t>(size));
    SDL_CloseIO(io);
    if (got != static_cast<std::size_t>(size)) {
        if (log_file) log_file->error("{}: SDL_ReadIO('{}') got {} of {} bytes", description, to_string(path), static_cast<long long>(got), static_cast<long long>(size));
        return {};
    }
    return result;
#else
    try {
        const bool file_is_ok = check_is_existing_non_empty_regular_file(description, path);
        if (!file_is_ok) {
            return {};
        }

        const std::size_t file_length = std::filesystem::file_size(path); // throws for one that is gone now
        std::FILE* file =
    #if defined(_WIN32) // _MSC_VER
            _wfopen(path.c_str(), L"rb");
    #else
            std::fopen(path.c_str(), "rb");
    #endif
        if (file == nullptr) {
            if (log_file) log_file->error("{}: Could not open file '{}' for reading", description, to_string(path));
            return {};
        }
        ERHE_DEFER( std::fclose(file); );

        std::size_t bytes_to_read = file_length;
        std::size_t bytes_read = 0;
        std::string result(file_length, '\0');
        do {
            const auto read_byte_count = std::fread(result.data() + bytes_read, 1, bytes_to_read, file);
            if (read_byte_count == 0) {
                if (log_file) log_file->error("{}: Error reading file '{}'", description, to_string(path));
                return {};
            }
            bytes_read += read_byte_count;
            bytes_to_read -= read_byte_count;
        } while (bytes_to_read > 0);

        return std::optional<std::string>(result);
    } catch (...) {
        if (log_file) log_file->error("Exception was thrown in erhe::file::read()");
        return {};
    }
#endif
}

#if defined(ERHE_OS_WINDOWS)
auto select_file_for_read() -> std::optional<std::filesystem::path>
{
    try {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (!SUCCEEDED(hr)) {
            return {};
        }
        ERHE_DEFER( CoUninitialize(); );

        IFileOpenDialog* file_open_dialog{nullptr};
        hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void**>(&file_open_dialog));
        if (!SUCCEEDED(hr) || (file_open_dialog == nullptr)) {
            return {};
        }
        ERHE_DEFER( file_open_dialog->Release(); );

        FILEOPENDIALOGOPTIONS options{0};
        hr = file_open_dialog->GetOptions(&options);
        if (!SUCCEEDED(hr)) {
            return {};
        }
        options = options | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM;

        hr = file_open_dialog->SetOptions(options);
        if (!SUCCEEDED(hr)) {
            return {};
        }

        hr = file_open_dialog->Show(nullptr);
        if (!SUCCEEDED(hr)) {
            return {};
        }

        IShellItem* item{nullptr};
        hr = file_open_dialog->GetResult(&item);
        if (!SUCCEEDED(hr) || (item == nullptr)) {
            return {};
        }
        ERHE_DEFER( item->Release(); );

        PWSTR path{nullptr};
        hr = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
        if (!SUCCEEDED(hr) || (path == nullptr)) {
            return {};
        }
        ERHE_DEFER( CoTaskMemFree(path); );

        return std::filesystem::path(path);
    } catch (...) {
        if (log_file) log_file->error("Exception was thrown in erhe::file::select_file_for_read()");
        return {};
    }
}

auto select_file_for_write() -> std::optional<std::filesystem::path>
{
    try {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (!SUCCEEDED(hr)) {
            return {};
        }
        ERHE_DEFER( CoUninitialize(); );

        IFileSaveDialog* file_save_dialog{nullptr};
        hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL, IID_IFileSaveDialog, reinterpret_cast<void**>(&file_save_dialog));
        if (!SUCCEEDED(hr) || (file_save_dialog == nullptr)) {
            return {};
        }
        ERHE_DEFER( file_save_dialog->Release(); );

        FILEOPENDIALOGOPTIONS options{0};
        hr = file_save_dialog->GetOptions(&options);
        if (!SUCCEEDED(hr)) {
            return {};
        }
        options |= FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT;

        hr = file_save_dialog->SetOptions(options);
        if (!SUCCEEDED(hr)) {
            return {};
        }

        hr = file_save_dialog->Show(nullptr);
        if (!SUCCEEDED(hr)) {
            return {};
        }

        IShellItem* item{nullptr};
        hr = file_save_dialog->GetResult(&item);
        if (!SUCCEEDED(hr) || (item == nullptr)) {
            return {};
        }
        ERHE_DEFER( item->Release(); );

        PWSTR path{nullptr};
        hr = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
        if (!SUCCEEDED(hr) || (path == nullptr)) {
            return {};
        }
        ERHE_DEFER( CoTaskMemFree(path); );

        return std::filesystem::path(path);
    } catch (...) {
        if (log_file) log_file->error("Exception was thrown in erhe::file::select_file_for_write()");
        return {};
    }
}

auto select_folder(const std::filesystem::path& default_dir) -> std::optional<std::filesystem::path>
{
    try {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (!SUCCEEDED(hr)) {
            return {};
        }
        ERHE_DEFER( CoUninitialize(); );

        IFileOpenDialog* file_open_dialog{nullptr};
        hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void**>(&file_open_dialog));
        if (!SUCCEEDED(hr) || (file_open_dialog == nullptr)) {
            return {};
        }
        ERHE_DEFER( file_open_dialog->Release(); );

        FILEOPENDIALOGOPTIONS options{0};
        hr = file_open_dialog->GetOptions(&options);
        if (!SUCCEEDED(hr)) {
            return {};
        }
        options = options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM;

        hr = file_open_dialog->SetOptions(options);
        if (!SUCCEEDED(hr)) {
            return {};
        }

        if (!default_dir.empty()) {
            IShellItem* default_item{nullptr};
            const std::wstring default_dir_w = default_dir.wstring();
            const HRESULT default_hr = SHCreateItemFromParsingName(
                default_dir_w.c_str(), nullptr, IID_IShellItem, reinterpret_cast<void**>(&default_item)
            );
            if (SUCCEEDED(default_hr) && (default_item != nullptr)) {
                file_open_dialog->SetFolder(default_item);
                default_item->Release();
            }
        }

        hr = file_open_dialog->Show(nullptr);
        if (!SUCCEEDED(hr)) {
            return {};
        }

        IShellItem* item{nullptr};
        hr = file_open_dialog->GetResult(&item);
        if (!SUCCEEDED(hr) || (item == nullptr)) {
            return {};
        }
        ERHE_DEFER( item->Release(); );

        PWSTR path{nullptr};
        hr = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
        if (!SUCCEEDED(hr) || (path == nullptr)) {
            return {};
        }
        ERHE_DEFER( CoTaskMemFree(path); );

        return std::filesystem::path(path);
    } catch (...) {
        if (log_file) log_file->error("Exception was thrown in erhe::file::select_folder()");
        return {};
    }
}

#else

auto select_file_for_read() -> std::optional<std::filesystem::path>
{
    // TODO
    return {};
}

auto select_file_for_write() -> std::optional<std::filesystem::path>
{
    // TODO
    return {};
}
#endif

namespace {

[[nodiscard]] auto get_errno_text(const int error) -> std::string
{
    return std::generic_category().message(error);
}

// Logs why 'path' was not written, and hands the text to the caller
void set_write_error(const std::filesystem::path& path, const std::string_view reason, std::string* const out_error)
{
    std::string text = fmt::format("cannot write '{}': {}", to_string(path), reason);
    if (log_file) log_file->error("{}", text);
    if (out_error != nullptr) {
        *out_error = std::move(text);
    }
}

[[nodiscard]] auto make_temp_name(const std::filesystem::path& target) -> std::filesystem::path
{
    static std::mutex    s_counter_mutex;
    static std::uint64_t s_counter{0};
    std::uint64_t counter = 0;
    {
        std::lock_guard<std::mutex> lock{s_counter_mutex};
        counter = ++s_counter;
    }
#if defined(ERHE_OS_WINDOWS)
    const unsigned long process_id = static_cast<unsigned long>(GetCurrentProcessId());
#else
    const unsigned long process_id = static_cast<unsigned long>(getpid());
#endif
    std::filesystem::path temp_path = target;
    temp_path += std::filesystem::path{fmt::format(".{}.{}.tmp", process_id, counter)};
    return temp_path;
}

// 'path' with a symbolic link followed to its file, which need not exist
[[nodiscard]] auto follow_links(const std::filesystem::path& path, std::error_code& error_code) -> std::filesystem::path
{
    constexpr int max_link_count = 40;
    std::filesystem::path target = path;
    for (int i = 0; i < max_link_count; ++i) {
        std::error_code status_error; // the open reports a path that cannot be looked at
        if (!std::filesystem::is_symlink(std::filesystem::symlink_status(target, status_error))) {
            return target;
        }
        const std::filesystem::path link = std::filesystem::read_symlink(target, error_code);
        if (error_code) {
            return {};
        }
        target = link.is_absolute() ? link : (target.parent_path() / link);
    }
    error_code = std::make_error_code(std::errc::too_many_symbolic_link_levels);
    return {};
}

// The file that a write to 'path' replaces; empty with the reason when it must not be replaced
[[nodiscard]] auto find_write_target(const std::filesystem::path& path, std::string& out_reason) -> std::filesystem::path
{
    if (path.empty()) {
        out_reason = "the path is empty";
        return {};
    }
    std::error_code             error_code;
    const std::filesystem::path target = follow_links(path, error_code);
    if (error_code) {
        out_reason = error_code.message();
        return {};
    }
    std::error_code                    status_error;
    const std::filesystem::file_status status = std::filesystem::status(target, status_error);
    if (!std::filesystem::exists(status)) {
        return target;
    }
    if (!std::filesystem::is_regular_file(status)) {
        out_reason = "it exists and is not a regular file";
        return {};
    }
#if !defined(ERHE_OS_WINDOWS)
    // A rename would replace a write protected file (Windows refuses that itself)
    if (access(target.c_str(), W_OK) != 0) {
        out_reason = get_errno_text(errno);
        return {};
    }
#endif
    return target;
}

enum class File_access : unsigned int {
    like_target = 0, // the permissions of the target when that exists, else those of a new file
    owner_only
};

// Opens a new file beside 'target'; it never has wider permissions than it ends with
[[nodiscard]] auto open_temp(const std::filesystem::path& target, const File_access access, std::filesystem::path& out_temp_path) -> std::FILE*
{
#if defined(ERHE_OS_WINDOWS)
    static_cast<void>(access); // a new file has the access rights of its directory
    out_temp_path = make_temp_name(target);
    return _wfopen(out_temp_path.wstring().c_str(), L"wb");
#else
    struct stat  target_status{};
    const bool   is_private = (access == File_access::owner_only);
    const bool   has_target = !is_private && (stat(target.c_str(), &target_status) == 0);
    const mode_t mode       = is_private ? 0600 : has_target ? (target_status.st_mode & 0777) : 0666;
    int          fd         = -1;
    do {
        out_temp_path = make_temp_name(target);
        fd = open(out_temp_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, has_target ? (mode & 0600) : mode);
    } while ((fd < 0) && (errno == EEXIST)); // left by a program that ended in a write
    if (fd < 0) {
        return nullptr;
    }
    if (has_target) {
        static_cast<void>(fchmod(fd, mode)); // fails where a file system has no permissions; the file is then private
    }
    std::FILE* const file = fdopen(fd, "wb");
    if (file == nullptr) {
        const int fdopen_error = errno;
        close(fd);
        unlink(out_temp_path.c_str());
        errno = fdopen_error;
    }
    return file;
#endif
}

void remove_temp(const std::filesystem::path& temp_path)
{
    std::error_code error_code;
    std::filesystem::remove(temp_path, error_code);
    if (error_code && log_file) {
        log_file->error("failed to remove temporary file '{}': {}", to_string(temp_path), error_code.message());
    }
}

// The bytes of the file are on the disk before anything that is written later, such as the rename of the file
[[nodiscard]] auto sync_descriptor(const int fd) -> bool
{
#if defined(ERHE_OS_WINDOWS)
    return _commit(fd) == 0;
#else
#   if defined(ERHE_OS_MACOS)
    // fsync() leaves the bytes in the cache of the drive, in any order; not each file system has the barrier
    if (fcntl(fd, F_BARRIERFSYNC) == 0) {
        return true;
    }
#   endif
    int result = 0;
    do {
        result = fsync(fd);
    } while ((result != 0) && (errno == EINTR));
    return (result == 0) || (errno == EINVAL) || (errno == ENOTSUP); // a file system that can not do it
#endif
}

[[nodiscard]] auto sync_file(std::FILE* const file) -> bool
{
#if defined(ERHE_OS_WINDOWS)
    return sync_descriptor(_fileno(file));
#else
    return sync_descriptor(fileno(file));
#endif
}

// The same for a file that its writer has closed
[[nodiscard]] auto sync_closed_file(const std::filesystem::path& path, std::string& out_reason) -> bool
{
#if defined(ERHE_OS_WINDOWS)
    std::FILE* const file = _wfopen(path.wstring().c_str(), L"r+b"); // the system flushes only what is open for writing
#else
    std::FILE* const file = std::fopen(path.c_str(), "rb");
#endif
    if (file == nullptr) {
        out_reason = get_errno_text(errno);
        return false;
    }
    const bool is_synced  = sync_file(file);
    const int  sync_error = errno;
    std::fclose(file);
    if (!is_synced) {
        out_reason = get_errno_text(sync_error);
    }
    return is_synced;
}

// Fills a new temporary beside 'target'; empty with the reason when it could not be written (then it is removed)
[[nodiscard]] auto write_temp(
    const std::filesystem::path&           target,
    const File_access                      access,
    const std::function<bool(std::FILE*)>& write,
    std::string&                           out_reason
) -> std::filesystem::path
{
    std::filesystem::path temp_path;
    std::FILE*            file = open_temp(target, access, temp_path);
    if (file == nullptr) {
        out_reason = fmt::format("a temporary file beside it cannot be made: {}", get_errno_text(errno));
        return {};
    }
    bool is_complete = false;
    ERHE_DEFER(
        if (file != nullptr) { // 'write' threw
            std::fclose(file);
        }
        if (!is_complete) {
            remove_temp(temp_path);
        }
    );
    errno = 0;
    const bool written     = write(file) && (std::ferror(file) == 0) && (std::fflush(file) == 0) && sync_file(file);
    const int  write_error = errno;
    const bool closed      = (std::fclose(file) == 0); // also when the write failed
    const int  close_error = errno;
    file = nullptr;
    if (!written || !closed) {
        const int error = written ? close_error : write_error;
        out_reason = (error != 0) ? get_errno_text(error) : std::string{"the write failed"};
        return {};
    }
    is_complete = true;
    return temp_path;
}

[[nodiscard]] auto make_text_writer(const std::string_view text) -> std::function<bool(std::FILE*)>
{
    return [text](std::FILE* const file) -> bool {
        return std::fwrite(text.data(), 1, text.size(), file) == text.size();
    };
}

void sleep_for(const std::chrono::milliseconds time)
{
    std::this_thread::sleep_for(time);
}

[[nodiscard]] auto move_file(
    const std::filesystem::path&          from,
    const std::filesystem::path&          to,
    std::string&                          out_reason,
    [[maybe_unused]] const Wait_function& wait = sleep_for
) -> bool
{
#if defined(ERHE_OS_WINDOWS)
    // A virus scanner or an indexer can hold the target open for a moment (doc/erhe/file.md "Writing a file")
    constexpr int                       attempt_count = 6;
    constexpr std::chrono::milliseconds first_wait{10};
    for (int attempt = 0; attempt < attempt_count; ++attempt) {
        if (MoveFileExW(from.wstring().c_str(), to.wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
            return true;
        }
        const DWORD error = GetLastError();
        out_reason = std::system_category().message(static_cast<int>(error));
        const bool is_held = (error == ERROR_ACCESS_DENIED) || (error == ERROR_SHARING_VIOLATION);
        if (!is_held) {
            return false;
        }
        if ((attempt + 1) < attempt_count) {
            wait(first_wait * (1 << attempt));
        }
    }
    return false;
#else
    std::error_code error_code;
    std::filesystem::rename(from, to, error_code);
    if (error_code) {
        out_reason = error_code.message();
        return false;
    }
    return true;
#endif
}

[[nodiscard]] auto write_and_replace(
    const std::filesystem::path&           path,
    const File_access                      access,
    const std::function<bool(std::FILE*)>& write,
    std::string* const                     out_error
) -> bool
{
    std::string                 reason;
    const std::filesystem::path target    = find_write_target(path, reason);
    const std::filesystem::path temp_path = target.empty() ? std::filesystem::path{} : write_temp(target, access, write, reason);
    if (temp_path.empty()) {
        set_write_error(path, reason, out_error);
        return false;
    }
    if (!move_file(temp_path, target, reason)) {
        remove_temp(temp_path);
        set_write_error(path, reason, out_error);
        return false;
    }
    return true;
}

} // anonymous namespace

auto write_file_via_temp(const std::filesystem::path& path, const std::function<bool(std::FILE*)>& write, std::string* const out_error) -> bool
{
    return write_and_replace(path, File_access::like_target, write, out_error);
}

auto write_private_file(const std::filesystem::path& path, const std::string_view text, std::string* const out_error) -> bool
{
    return write_and_replace(path, File_access::owner_only, make_text_writer(text), out_error);
}

auto write_file_via_temp(const std::filesystem::path& path, const std::string_view text, std::string* const out_error) -> bool
{
    return write_file_via_temp(path, make_text_writer(text), out_error);
}

auto replace_file_with_temp(const std::filesystem::path& temp_path, const std::filesystem::path& path, std::string* const out_error) -> bool
{
    std::string                 reason;
    const std::filesystem::path target = find_write_target(path, reason);
    if (target.empty() || !sync_closed_file(temp_path, reason)) {
        remove_temp(temp_path);
        set_write_error(path, reason, out_error);
        return false;
    }
#if !defined(ERHE_OS_WINDOWS)
    std::error_code                    error_code;
    const std::filesystem::file_status status = std::filesystem::status(target, error_code);
    if (std::filesystem::exists(status)) {
        std::filesystem::permissions(temp_path, status.permissions(), error_code); // not on each file system
    }
#endif
    if (!move_file(temp_path, target, reason)) {
        remove_temp(temp_path);
        set_write_error(path, reason, out_error);
        return false;
    }
    return true;
}

auto rename_file(const std::filesystem::path& from, const std::filesystem::path& to) -> bool
{
    return rename_file_with_wait(from, to, sleep_for);
}

auto rename_file_with_wait(const std::filesystem::path& from, const std::filesystem::path& to, const Wait_function& wait) -> bool
{
    std::string reason;
    if (!move_file(from, to, reason, wait)) {
        if (log_file) log_file->error("rename_file(): moving '{}' to '{}' failed: {}", to_string(from), to_string(to), reason);
        return false;
    }
    return true;
}

auto write_files_via_temp(const std::span<const File_write> files) -> bool
{
    return write_files_via_temp(files, rename_file);
}

auto write_files_via_temp(const std::span<const File_write> files, const Rename_function& rename) -> bool
{
    const std::size_t count = files.size();
    std::vector<std::filesystem::path> targets;
    targets.reserve(count);
    for (const File_write& file_write : files) {
        std::string reason;
        targets.push_back(find_write_target(file_write.path, reason));
        if (targets.back().empty()) {
            set_write_error(file_write.path, reason, nullptr);
            return false;
        }
    }
    std::vector<std::filesystem::path> temp_paths;
    temp_paths.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::span<const std::byte> bytes = files[i].bytes;
        const std::string_view           text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
        std::string                      reason;
        const std::filesystem::path      temp_path = write_temp(targets[i], File_access::like_target, make_text_writer(text), reason);
        if (temp_path.empty()) {
            set_write_error(files[i].path, reason, nullptr);
            for (const std::filesystem::path& written_temp_path : temp_paths) {
                remove_temp(written_temp_path);
            }
            return false;
        }
        temp_paths.push_back(temp_path);
    }

    // One file: one rename over the target, which is never absent.
    if (count == 1) {
        if (!rename(temp_paths[0], targets[0])) {
            remove_temp(temp_paths[0]);
            return false;
        }
        return true;
    }

    // Empty: the target did not exist.
    std::vector<std::filesystem::path> old_paths(count);
    const auto restore_old_files = [&targets, &old_paths, &rename]() {
        for (std::size_t i = 0, end = old_paths.size(); i < end; ++i) {
            if (!old_paths[i].empty() && !rename(old_paths[i], targets[i])) {
                if (log_file) log_file->error("write_files_via_temp(): restoring '{}' failed; its old content is in '{}'", targets[i], old_paths[i]);
            }
        }
    };
    const auto remove_temps_from = [&temp_paths](const std::size_t first) {
        for (std::size_t i = first, end = temp_paths.size(); i < end; ++i) {
            remove_temp(temp_paths[i]);
        }
    };

    // Every old file moves aside before any new one moves in: a target that
    // cannot be renamed (Windows: held open) fails here, with nothing replaced.
    for (std::size_t i = 0; i < count; ++i) {
        std::error_code error_code;
        if (!std::filesystem::exists(targets[i], error_code)) {
            continue;
        }
        const std::filesystem::path old_path = make_temp_name(targets[i]);
        if (!rename(targets[i], old_path)) {
            if (log_file) log_file->error("write_files_via_temp(): moving '{}' aside failed; no file is replaced", targets[i]);
            restore_old_files();
            remove_temps_from(0);
            return false;
        }
        old_paths[i] = old_path;
    }

    for (std::size_t i = 0; i < count; ++i) {
        if (!rename(temp_paths[i], targets[i])) {
            if (log_file) log_file->error("write_files_via_temp(): moving '{}' in failed; the old files are restored", targets[i]);
            for (std::size_t j = 0; j < i; ++j) {
                remove_temp(targets[j]);
            }
            remove_temps_from(i);
            restore_old_files();
            return false;
        }
    }

    for (const std::filesystem::path& old_path : old_paths) {
        if (!old_path.empty()) {
            remove_temp(old_path);
        }
    }
    return true;
}

auto list_directory(const std::filesystem::path& path, std::error_code& out_error) -> std::vector<std::filesystem::directory_entry>
{
    std::vector<std::filesystem::directory_entry> entries;
    out_error.clear();
    std::filesystem::directory_iterator i{path, out_error};
    for (const std::filesystem::directory_iterator end; !out_error && (i != end); i.increment(out_error)) {
        entries.push_back(*i);
    }
    return entries;
}

auto ensure_directory_exists(std::filesystem::path path) -> bool
{
    std::error_code error_code{};
    const bool exists = std::filesystem::exists(path, error_code);
    if (error_code) {
        if (log_file) log_file->warn(
            "std::filesystem::exists('{}') returned error code {}: {}",
            to_string(path),
            error_code.value(),
            error_code.message()
        );
        return false;
    }
    if (exists) {
        return std::filesystem::is_directory(path, error_code);
    }

    std::filesystem::create_directories(path, error_code);
    if (error_code) {
        if (log_file) log_file->warn(
            "std::filesystem::create_directories('{}') returned error code {}: {}",
            to_string(path),
            error_code.value(),
            error_code.message()
        );
        return false;
    }
    return std::filesystem::is_directory(path, error_code);
}

#if defined(ERHE_OS_ANDROID)
auto migrate_android_assets_to_writable(
    const std::string&                      manifest_asset_path,
    const std::span<const std::string_view> migrated_directories
) -> int
{
    s_migrated_directories.assign(migrated_directories.begin(), migrated_directories.end());

    // Read the manifest directly from APK assets via SDL_IOFromFile.
    // Bypassing erhe::file::read here is deliberate: the migrator must not
    // pick up a stale, previously-migrated copy of the manifest from
    // writable storage. Each launch reads the bundled manifest fresh, so
    // a build that adds new config files will migrate them on next launch
    // (without re-touching anything already present at the destination).
    SDL_IOStream* manifest_io = SDL_IOFromFile(manifest_asset_path.c_str(), "rb");
    if (manifest_io == nullptr) {
        if (log_file) log_file->error(
            "migrate_android_assets_to_writable: manifest '{}' not found in APK assets: {}",
            manifest_asset_path, SDL_GetError()
        );
        return -1;
    }
    const Sint64 manifest_size = SDL_GetIOSize(manifest_io);
    if (manifest_size <= 0) {
        SDL_CloseIO(manifest_io);
        if (log_file) log_file->error(
            "migrate_android_assets_to_writable: manifest '{}' empty or unreadable",
            manifest_asset_path
        );
        return -1;
    }
    std::string manifest_text(static_cast<std::size_t>(manifest_size), '\0');
    const std::size_t manifest_got = SDL_ReadIO(manifest_io, manifest_text.data(), static_cast<std::size_t>(manifest_size));
    SDL_CloseIO(manifest_io);
    if (manifest_got != static_cast<std::size_t>(manifest_size)) {
        if (log_file) log_file->error(
            "migrate_android_assets_to_writable: short read on manifest '{}' ({}/{} bytes)",
            manifest_asset_path, static_cast<long long>(manifest_got), static_cast<long long>(manifest_size)
        );
        return -1;
    }

    int copied = 0;
    int already_present = 0;
    int failed = 0;

    std::size_t pos = 0;
    while (pos < manifest_text.size()) {
        std::size_t newline = manifest_text.find('\n', pos);
        if (newline == std::string::npos) {
            newline = manifest_text.size();
        }
        std::string line = manifest_text.substr(pos, newline - pos);
        pos = newline + 1;

        // Trim CR (CRLF endings) and surrounding whitespace.
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        std::size_t start = 0;
        while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) {
            ++start;
        }
        if (start > 0) {
            line.erase(0, start);
        }
        if (line.empty()) {
            continue;
        }

        const std::filesystem::path dest{line};

        // No-overwrite policy: any existing entry at the destination wins,
        // whether it is the prior-migration copy, a user save, or a stale
        // file the user never wanted touched.
        std::error_code error_code;
        if (std::filesystem::exists(dest, error_code)) {
            ++already_present;
            continue;
        }

        // Read source from APK assets via SDL.
        SDL_IOStream* src = SDL_IOFromFile(line.c_str(), "rb");
        if (src == nullptr) {
            if (log_file) log_file->warn(
                "migrate_android_assets_to_writable: source '{}' missing in APK assets: {}",
                line, SDL_GetError()
            );
            ++failed;
            continue;
        }
        const Sint64 src_size = SDL_GetIOSize(src);
        if (src_size < 0) {
            SDL_CloseIO(src);
            ++failed;
            continue;
        }
        std::string content(static_cast<std::size_t>(src_size), '\0');
        if (src_size > 0) {
            const std::size_t got = SDL_ReadIO(src, content.data(), static_cast<std::size_t>(src_size));
            if (got != static_cast<std::size_t>(src_size)) {
                SDL_CloseIO(src);
                if (log_file) log_file->warn(
                    "migrate_android_assets_to_writable: short read on '{}' ({}/{} bytes)",
                    line, static_cast<long long>(got), static_cast<long long>(src_size)
                );
                ++failed;
                continue;
            }
        }
        SDL_CloseIO(src);

        // Make sure the parent directory exists in writable storage.
        const std::filesystem::path parent = dest.parent_path();
        if (!parent.empty()) {
            std::filesystem::create_directories(parent, error_code);
            if (error_code) {
                if (log_file) log_file->warn(
                    "migrate_android_assets_to_writable: create_directories('{}') failed: {} ({})",
                    to_string(parent), error_code.value(), error_code.message()
                );
                ++failed;
                continue;
            }
        }

        if (!write_file_via_temp(dest, content)) {
            ++failed;
            continue;
        }
        ++copied;
    }

    if (log_file) log_file->info(
        "migrate_android_assets_to_writable('{}'): {} copied, {} already present, {} failed",
        manifest_asset_path, copied, already_present, failed
    );
    return copied;
}
#endif

} // namespace erhe::file
