#pragma once

#include "operations/live_edit.hpp"

#include "erhe_scene/animation_sequence.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace editor {

class App_context;

// An edit of the clips of a sequence that shows every step in the sequence itself and is one undo entry at its end
// (doc/editor/operations.md "Sequence edits"). Main thread.
class Sequence_live_edit
{
public:
    explicit Sequence_live_edit(App_context& context);
    ~Sequence_live_edit() noexcept;
    Sequence_live_edit(const Sequence_live_edit&) = delete;
    auto operator=(const Sequence_live_edit&) -> Sequence_live_edit& = delete;

    // Returns why it does not begin; empty when it did. `reason` is what the undo stack answers others meanwhile, and
    // `on_abandoned` runs when the stack has ended the edit on its own and the sequence is as before.
    [[nodiscard]] auto begin(const std::shared_ptr<erhe::scene::Animation_sequence>& sequence, std::string reason, std::function<void()> on_abandoned) -> std::string;

    // The clips of get_before() lead the arrangement, in their order. Returns why the sequence refuses it, unchanged then.
    [[nodiscard]] auto step(erhe::scene::Animation_arrangement arrangement) -> std::string;

    // Records one entry, none when the sequence is as before.
    auto end(std::string_view label) -> Live_edit_end;

    // Gives the sequence back what it had and records nothing.
    void cancel();

    [[nodiscard]] auto is_open    () const -> bool;
    [[nodiscard]] auto get_before () const -> const erhe::scene::Animation_arrangement&; // while open

private:
    void restore();
    void close  ();

    App_context&                                     m_context;
    std::shared_ptr<erhe::scene::Animation_sequence> m_sequence; // while open
    Live_edit_token                                  m_token;
    erhe::scene::Animation_arrangement               m_before;
    std::function<void()>                            m_on_abandoned;
};

} // namespace editor
