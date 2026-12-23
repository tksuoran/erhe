#include "erhe_version/version.hpp"

namespace erhe::version {

auto get_version_line(const std::string_view program) -> std::string
{
    std::string line{program};
    line += ' ';
    line += get_project_version();
    const std::string_view git_describe = get_git_describe();
    if (git_describe != "unknown") {
        line += " (";
        line += git_describe;
        line += ')';
    }
    return line;
}

} // namespace erhe::version
