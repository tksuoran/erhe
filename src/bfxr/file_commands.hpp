#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace bfxr {

class Collection_model;

// Reads and writes the files at paths that are known, and has the text of the status line. Main thread.
class File_commands
{
public:
    explicit File_commands(Collection_model& model);

    // The extension, .bfxr or .bcol, tells what is read or written. False changes nothing, and the status line has the reason.
    auto open_path(const std::string& path) -> bool;
    auto save_path(const std::string& path) -> bool;

    // Writes to a path from a file dialog, which gets the extension when it has another or none
    void save_chosen_path(const std::string& path, std::string_view extension, std::string_view text);

    // The files of one drop: one .bcol, or any number of .bfxr
    void open_dropped(const std::vector<std::filesystem::path>& paths);

    // The text of the status line
    [[nodiscard]] auto get_status() const -> const std::string&;
    void set_status(std::string status);

private:
    [[nodiscard]] auto write (const std::string& path, std::string_view text) -> bool;
    [[nodiscard]] auto refuse(const std::string& path, const std::string& reason) -> bool; // always false

    Collection_model& m_model;
    std::string       m_status;
};

} // namespace bfxr
