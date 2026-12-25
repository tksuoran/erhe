#include "erhe_codegen/deserialize_problems.hpp"

namespace erhe::codegen {

namespace {

thread_local Deserialize_problems* t_current{nullptr};

constexpr std::size_t c_shown_key_count = 8;

}

Deserialize_problems::Deserialize_problems()
    : m_previous{t_current}
{
    t_current = this;
}

Deserialize_problems::~Deserialize_problems() noexcept
{
    t_current = m_previous;
}

auto Deserialize_problems::is_empty() const -> bool
{
    return m_count == 0;
}

auto Deserialize_problems::get_text() const -> std::string
{
    std::string text = m_keys;
    if (m_count > c_shown_key_count) {
        text += " and " + std::to_string(m_count - c_shown_key_count) + " more";
    }
    return text;
}

void Deserialize_problems::set_current_key(const std::string_view key)
{
    if (t_current != nullptr) {
        t_current->m_current_key = key;
    }
}

void Deserialize_problems::add_wrong_value()
{
    if (t_current == nullptr) {
        return;
    }
    if (t_current->m_count < c_shown_key_count) {
        if (!t_current->m_keys.empty()) {
            t_current->m_keys += ", ";
        }
        t_current->m_keys += t_current->m_current_key;
    }
    ++t_current->m_count;
}

} // namespace erhe::codegen
