#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace erhe::window { class Context_window; }

namespace bfxr {

enum class File_dialog_type : unsigned int {
    open = 0,        // .bfxr or .bcol
    save_sound,      // .bfxr
    save_collection  // .bcol
};

[[nodiscard]] auto c_str(File_dialog_type type) -> const char*;

// With the dot; empty for File_dialog_type::open, which has two
[[nodiscard]] auto get_extension(File_dialog_type type) -> std::string_view;

class File_dialog_request
{
public:
    File_dialog_type type{File_dialog_type::open};
    std::string      file_name; // proposed; empty for File_dialog_type::open
};

class File_dialog_answer
{
public:
    File_dialog_type type{File_dialog_type::open};
    std::string      path;  // empty when the user has cancelled
    std::string      error; // not empty when there was no dialog
};

// The file dialog of the system, one at a time (doc/bfxr.md "File dialogs"). Main thread, but for the answer of the system.
class File_dialog
{
public:
    explicit File_dialog(erhe::window::Context_window& context_window);
    ~File_dialog() noexcept;

    File_dialog   (const File_dialog&) = delete;
    File_dialog   (File_dialog&&)      = delete;
    void operator=(const File_dialog&) = delete;
    void operator=(File_dialog&&)      = delete;

    // The sound name can hold any text; it is made a file name. Not while a dialog is open.
    void show(File_dialog_type type, std::string_view name);

    [[nodiscard]] auto get_request() const -> const std::optional<File_dialog_request>&; // while a dialog is open
    [[nodiscard]] auto take_answer() -> std::optional<File_dialog_answer>;               // once, for the open dialog

    // For a script: answers in place of the user, on a thread of its own as the system can. An empty path cancels.
    // False without a dialog; only a headless run, which shows none, has one that waits for this.
    [[nodiscard]] auto answer_for_script(const std::string& path, const std::string& error) -> bool;

private:
    class Mailbox;

    erhe::window::Context_window&             m_context_window;
    std::shared_ptr<Mailbox>                  m_mailbox; // shared with the open dialog, which can outlive this
    std::unique_ptr<std::shared_ptr<Mailbox>> m_script_dialog;
    std::optional<File_dialog_request>        m_request;
    std::string                               m_folder;  // of the last chosen file, with a separator at its end
};

} // namespace bfxr
