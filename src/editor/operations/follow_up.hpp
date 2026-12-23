#pragma once

namespace editor {

// Where Operation_stack puts what the follow-up hook makes for an entry (doc/editor/operations.md "Follow-up of an entry").
enum class Follow_up : unsigned int {
    none = 0,
    joins_last, // the newest entry, group member or live edit part; two entries that wait are one (Operation_record)
    is_entry    // what caused it is recorded elsewhere
};

// One follow-up for two entries, which a second one before the first one's follow-up ran leaves. The hook makes what both
// caused, so it joins the newest entry the stack has; an entry of its own only when neither is on the stack.
[[nodiscard]] constexpr auto merge_follow_ups(const Follow_up pending, const Follow_up next) -> Follow_up
{
    return ((pending == Follow_up::joins_last) || (next == Follow_up::joins_last)) ? Follow_up::joins_last
        : ((pending == Follow_up::is_entry) || (next == Follow_up::is_entry))      ? Follow_up::is_entry
        :                                                                            Follow_up::none;
}

} // namespace editor
