#pragma once

#include <cstddef>
#include <optional>

namespace editor {

// Where in the undo history a scene was last like its file (doc/editor/operations.md "Unsaved changes").
// A position is Operation_stack::get_position().
class Saved_point
{
public:
    void mark(std::size_t position);
    // The entries go, the changes they made stay.
    void on_history_cleared(std::size_t position_before);
    // A change that makes no undo entry.
    void note_change_beyond_history();
    // False before the first mark().
    [[nodiscard]] auto is_changed(std::size_t position) const -> bool;
    [[nodiscard]] auto is_marked () const -> bool;

    static constexpr std::size_t empty_history = 0;

private:
    std::optional<std::size_t> m_position;
    bool                       m_is_changed_beyond_history{false};
};

} // namespace editor
