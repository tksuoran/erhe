#include "host_silence.hpp"

#include <fmt/format.h>

namespace hextiles {

Host_silence::Host_silence(const std::chrono::milliseconds limit)
    : m_limit      {limit}
    , m_last_answer{std::chrono::steady_clock::now()}
{
}

void Host_silence::on_answer()
{
    m_last_answer = std::chrono::steady_clock::now();
}

auto Host_silence::is_over_limit() const -> bool
{
    return (std::chrono::steady_clock::now() - m_last_answer) >= m_limit;
}

auto Host_silence::get_text() const -> std::string
{
    return fmt::format("The host gave no answer for {} seconds", std::chrono::duration_cast<std::chrono::seconds>(m_limit).count());
}

} // namespace hextiles
