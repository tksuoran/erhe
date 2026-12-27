#pragma once

#include <string>

namespace hextiles {

// Opens the list of programs that the text can be sent with; false where the system has none (all but Android). The text is not logged.
[[nodiscard]] auto share_text(const std::string& text) -> bool;

} // namespace hextiles
