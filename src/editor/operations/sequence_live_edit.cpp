#include "operations/sequence_live_edit.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "operations/operation_stack.hpp"
#include "operations/sequence_edit_operation.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <numeric>
#include <utility>
#include <vector>

namespace editor {

using erhe::scene::Animation_arrangement;
using erhe::scene::Animation_clip;
using erhe::scene::Animation_track;

namespace {

[[nodiscard]] auto is_same(const Animation_arrangement& lhs, const Animation_arrangement& rhs) -> bool
{
    return
        std::equal(
            lhs.tracks.begin(), lhs.tracks.end(), rhs.tracks.begin(), rhs.tracks.end(),
            [](const Animation_track& a, const Animation_track& b) -> bool { return (a.name == b.name) && (a.muted == b.muted); }
        ) &&
        std::equal(lhs.clips.begin(), lhs.clips.end(), rhs.clips.begin(), rhs.clips.end(), erhe::scene::have_same_values);
}

} // anonymous namespace

Sequence_live_edit::Sequence_live_edit(App_context& context)
    : m_context{context}
{
}

Sequence_live_edit::~Sequence_live_edit() noexcept
{
    if (is_open()) {
        log_operations->warn("Sequence live edit left open at its end: cancelled");
        cancel();
    }
}

auto Sequence_live_edit::begin(
    const std::shared_ptr<erhe::scene::Animation_sequence>& sequence,
    std::string                                             reason,
    std::function<void()>                                   on_abandoned
) -> std::string
{
    ERHE_VERIFY(!is_open() && sequence);
    std::string refusal;
    m_token = m_context.operation_stack->begin_live_edit(
        std::move(reason),
        [this]() {
            restore();
            const std::function<void()> callback = std::move(m_on_abandoned);
            close();
            callback();
        },
        refusal
    );
    if (!refusal.empty()) {
        return refusal;
    }
    m_sequence     = sequence;
    m_before       = sequence->get_arrangement();
    m_on_abandoned = std::move(on_abandoned);
    return {};
}

auto Sequence_live_edit::step(Animation_arrangement arrangement) -> std::string
{
    ERHE_VERIFY(is_open() && (arrangement.clips.size() >= m_before.clips.size()));
    const Animation_arrangement& present = m_sequence->get_arrangement();
    if (is_same(arrangement, present)) {
        return {};
    }
    const std::size_t old_count = present.clips.size();
    const std::size_t new_count = arrangement.clips.size();
    std::vector<std::size_t> changed(std::max(old_count, new_count) - std::min(old_count, new_count));
    std::iota(changed.begin(), changed.end(), std::min(old_count, new_count));
    const std::vector<std::size_t> none;
    return replace_arrangement(m_context, *m_sequence, std::move(arrangement), (new_count < old_count) ? changed : none, (new_count > old_count) ? changed : none);
}

auto Sequence_live_edit::end(const std::string_view label) -> Live_edit_end
{
    ERHE_VERIFY(is_open());
    if (!is_same(m_before, m_sequence->get_arrangement())) {
        const bool is_executed = m_context.operation_stack->execute_in_live_edit(
            m_token, std::make_shared<Sequence_edit_operation>(label, m_sequence, std::move(m_before))
        );
        ERHE_VERIFY(is_executed);
    }
    const Live_edit_end result = m_context.operation_stack->end_live_edit(m_token);
    close();
    return result;
}

void Sequence_live_edit::cancel()
{
    ERHE_VERIFY(is_open());
    restore();
    const bool is_cancelled = m_context.operation_stack->cancel_live_edit(m_token);
    ERHE_VERIFY(is_cancelled);
    close();
}

void Sequence_live_edit::restore()
{
    const std::string refusal = step(m_before);
    if (!refusal.empty()) { // an arrangement the sequence had
        log_operations->error("Sequence '{}' was not restored: {}", m_sequence->get_name(), refusal);
    }
}

void Sequence_live_edit::close()
{
    m_sequence.reset();
    m_before = {};
    m_on_abandoned = {};
}

auto Sequence_live_edit::is_open() const -> bool
{
    return static_cast<bool>(m_sequence);
}

auto Sequence_live_edit::get_before() const -> const Animation_arrangement&
{
    return m_before;
}

} // namespace editor
