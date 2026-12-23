#pragma once

#include <memory>
#include <vector>

namespace editor {

class Operation;

// The entries Operation_stack can undo, the newest last (doc/editor/operations.md "Follow-up of an entry").
class Operation_record
{
public:
    // While the newest entry waits for its follow-up the entry joins it: one undo takes both back.
    void add(std::shared_ptr<Operation> entry);
    // The last part of the newest entry, whose wait ends.
    void add_follow_up(std::shared_ptr<Operation> operation);
    void await_follow_up(); // the newest entry
    void end_wait       ();
    [[nodiscard]] auto is_waiting() const -> bool;

    [[nodiscard]] auto is_empty   () const -> bool;
    [[nodiscard]] auto get_newest () const -> const std::shared_ptr<Operation>&;
    [[nodiscard]] auto take_newest() -> std::shared_ptr<Operation>;
    void clear();
    [[nodiscard]] auto get_entries() const -> const std::vector<std::shared_ptr<Operation>>&;

private:
    void join(std::shared_ptr<Operation> operation);

    std::vector<std::shared_ptr<Operation>> m_entries;
    bool                                    m_is_waiting{false};
};

} // namespace editor
