#include "file_dialog.hpp"
#include "bfxr_log.hpp"

#include "erhe_file/file.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_window/window.hpp"

#include <spdlog/spdlog.h>

#if defined(ERHE_WINDOW_LIBRARY_SDL)
#   include <SDL3/SDL_dialog.h>
#   include <SDL3/SDL_error.h>
#   include <SDL3/SDL_filesystem.h>
#endif

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <thread>
#include <utility>

namespace bfxr {

// Where the answer waits for the main thread
class File_dialog::Mailbox
{
public:
    class Content
    {
    public:
        std::string path;
        std::string error;
    };

    void put(Content&& content)
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_content = std::move(content);
    }

    [[nodiscard]] auto take() -> std::optional<Content>
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        return std::exchange(m_content, std::nullopt);
    }

private:
    std::mutex             m_mutex;
    std::optional<Content> m_content;
};

namespace {

constexpr std::size_t c_max_name_length = 100; // bytes; file systems allow 255 with the extension

// The name of a sound from a file is any text: no part of it may become a folder or something that Windows refuses
[[nodiscard]] auto make_file_name(const std::string_view name, const std::string_view extension) -> std::string
{
    constexpr std::string_view reserved = "<>:\"/\\|?*";
    std::string result;
    for (const char c : name) {
        const bool is_control = (static_cast<unsigned char>(c) < 0x20u) || (c == 0x7f);
        result += (is_control || (reserved.find(c) != std::string_view::npos)) ? '_' : c;
    }
    if (result.size() > c_max_name_length) {
        std::size_t end = c_max_name_length;
        while ((end > 0) && ((static_cast<unsigned char>(result[end]) & 0xc0u) == 0x80u)) {
            --end; // not inside a character
        }
        result.resize(end);
    }
    const std::size_t begin = result.find_first_not_of(". "); // no hidden file
    result.erase(0, std::min(begin, result.size()));
    if (result.empty()) {
        result = "sound";
    }
    return result.append(extension);
}

#if defined(ERHE_WINDOW_LIBRARY_SDL)
[[nodiscard]] auto get_documents_folder() -> std::string
{
    const char* folder = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
    if (folder == nullptr) {
        folder = SDL_GetUserFolder(SDL_FOLDER_HOME);
    }
    return (folder != nullptr) ? std::string{folder} : std::string{}; // SDL ends it with a separator
}
#endif

} // anonymous namespace

auto c_str(const File_dialog_type type) -> const char*
{
    switch (type) {
        case File_dialog_type::open:            return "open";
        case File_dialog_type::save_sound:      return "save_sound";
        case File_dialog_type::save_collection: return "save_collection";
        default:                                return "?";
    }
}

auto get_extension(const File_dialog_type type) -> std::string_view
{
    switch (type) {
        case File_dialog_type::save_sound:      return ".bfxr";
        case File_dialog_type::save_collection: return ".bcol";
        default:                                return {};
    }
}

File_dialog::File_dialog(erhe::window::Context_window& context_window)
    : m_context_window{context_window}
    , m_mailbox       {std::make_shared<Mailbox>()}
{
}

File_dialog::~File_dialog() noexcept = default;

void File_dialog::show(const File_dialog_type type, const std::string_view name)
{
    ERHE_VERIFY(!m_request.has_value());
    const bool is_save = (type != File_dialog_type::open);
    m_request = File_dialog_request{.type = type, .file_name = is_save ? make_file_name(name, get_extension(type)) : std::string{}};

    std::unique_ptr<std::shared_ptr<Mailbox>> dialog = std::make_unique<std::shared_ptr<Mailbox>>(m_mailbox);
    if (m_context_window.is_headless()) {
        log_files->info("A headless run shows no file dialog");
        m_script_dialog = std::move(dialog);
        return;
    }

#if defined(ERHE_WINDOW_LIBRARY_SDL)
    // Any thread, also inside of the call that shows the dialog. It is called once, and not when the program ends first.
    const auto on_answer = [](void* const user_data, const char* const* const files, const int) -> void {
        const std::unique_ptr<std::shared_ptr<Mailbox>> answered{static_cast<std::shared_ptr<Mailbox>*>(user_data)};
        Mailbox::Content content;
        if (files == nullptr) {
            const std::string_view reason = SDL_GetError(); // of this thread
            content.error = reason.empty() ? "no reason given" : reason;
        } else if (*files != nullptr) {
            content.path = *files; // empty when zenity was cancelled
        }
        (*answered)->put(std::move(content));
    };
    // SDL reads the filters until it answers
    static constexpr SDL_DialogFileFilter open_filters[] = {
        {"Bfxr sounds and collections", "bfxr;bcol"},
        {"Bfxr sounds",                 "bfxr"},
        {"Bfxr collections",            "bcol"}
    };
    static constexpr SDL_DialogFileFilter sound_filter     {"Bfxr sounds",      "bfxr"};
    static constexpr SDL_DialogFileFilter collection_filter{"Bfxr collections", "bcol"};
    if (m_folder.empty()) {
        m_folder = get_documents_folder();
    }
    SDL_Window* const window   = static_cast<SDL_Window*>(m_context_window.get_sdl_window());
    const std::string location = m_folder + m_request->file_name;
    if (is_save) {
        const SDL_DialogFileFilter* const filter = (type == File_dialog_type::save_sound) ? &sound_filter : &collection_filter;
        SDL_ShowSaveFileDialog(on_answer, dialog.release(), window, filter, 1, location.c_str());
    } else {
        const char* const folder = location.empty() ? nullptr : location.c_str();
        SDL_ShowOpenFileDialog(on_answer, dialog.release(), window, open_filters, static_cast<int>(std::size(open_filters)), folder, false);
    }
#else
    m_mailbox->put(Mailbox::Content{.path = {}, .error = "this build has none"});
#endif
}

auto File_dialog::get_request() const -> const std::optional<File_dialog_request>&
{
    return m_request;
}

auto File_dialog::take_answer() -> std::optional<File_dialog_answer>
{
    if (!m_request.has_value()) {
        return {};
    }
    std::optional<Mailbox::Content> content = m_mailbox->take();
    if (!content.has_value()) {
        return {};
    }
    const File_dialog_type type = m_request->type;
    m_request.reset();
    if (!content->path.empty()) {
        const std::filesystem::path folder = erhe::file::from_string(content->path).parent_path() / "";
        m_folder = erhe::file::to_string(folder);
    }
    return File_dialog_answer{.type = type, .path = std::move(content->path), .error = std::move(content->error)};
}

auto File_dialog::answer_for_script(const std::string& path, const std::string& error) -> bool
{
    if (m_script_dialog == nullptr) {
        return false;
    }
    std::thread system_thread{
        [dialog = std::move(m_script_dialog), &path, &error]() -> void {
            (*dialog)->put(Mailbox::Content{.path = path, .error = error});
        }
    };
    system_thread.join();
    return true;
}

} // namespace bfxr
