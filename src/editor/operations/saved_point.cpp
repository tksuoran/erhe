#include "operations/saved_point.hpp"

namespace editor {

void Saved_point::mark(const std::size_t position)
{
    m_position                  = position;
    m_is_changed_beyond_history = false;
}

void Saved_point::on_history_cleared(const std::size_t position_before)
{
    if (!m_position.has_value()) {
        return;
    }
    m_is_changed_beyond_history = is_changed(position_before);
    m_position                  = empty_history;
}

void Saved_point::note_change_beyond_history()
{
    m_is_changed_beyond_history = true;
}

auto Saved_point::is_changed(const std::size_t position) const -> bool
{
    return m_is_changed_beyond_history || (m_position.has_value() && (m_position.value() != position));
}

auto Saved_point::is_marked() const -> bool
{
    return m_position.has_value();
}

} // namespace editor
