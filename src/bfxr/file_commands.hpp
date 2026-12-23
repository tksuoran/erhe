#pragma once

#include <string>

namespace bfxr {

class Collection_model;

// What runs after a file dialog has given a path, also for --open and the script steps. Main thread.
class File_commands
{
public:
    explicit File_commands(Collection_model& model);

    // The extension, .bfxr or .bcol, tells what is read or written. False changes nothing, and the status line has the reason.
    auto open_path(const std::string& path) -> bool;
    auto save_path(const std::string& path) -> bool;

    // The text of the status line
    [[nodiscard]] auto get_status() const -> const std::string&;
    void set_status(std::string status);

private:
    [[nodiscard]] auto refuse(const std::string& path, const std::string& reason) -> bool; // always false

    Collection_model& m_model;
    std::string       m_status;
};

} // namespace bfxr
