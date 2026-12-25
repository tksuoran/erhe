#include "operations/operation.hpp"

#include "editor_log.hpp"

namespace editor {

Operation::~Operation() noexcept
{
}

auto Operation::get_undo_refusal(App_context&) const -> std::string
{
    return {};
}

auto Operation::get_redo_refusal(App_context&) const -> std::string
{
    return {};
}

auto Operation::drop_edits(const Edit_filter&) -> Dropped_edits
{
    return Dropped_edits::none;
}

void Operation::on_lossless_undo(App_context&)
{
    // Default: an operation that cannot rebuild itself keeps what it holds.
}

auto Operation::has_droppable_payload() const -> bool
{
    return false;
}

void Operation::drop_payload()
{
}

void Operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    static_cast<void>(out_items);
}

void Operation::set_description(std::string&& description)
{
    m_description = std::move(description);
}

auto Operation::describe() const -> const std::string&
{
    return m_description;
}

void Operation::set_error(std::string error)
{
    m_error = std::move(error);
}

auto Operation::get_error() const -> const std::string&
{
    return m_error;
}

auto Operation::has_error() const -> bool
{
    return !m_error.empty();
}

auto Operation::is_refused() const -> bool
{
    return m_refused;
}

void Operation::set_refused(std::string reason)
{
    m_error   = std::move(reason);
    m_refused = true;
}

void Operation::clear_refusal()
{
    m_error.clear();
    m_refused = false;
}

void clear_refusals(const std::span<const std::shared_ptr<Operation>> operations)
{
    for (const std::shared_ptr<Operation>& operation : operations) {
        operation->clear_refusal();
    }
}

void undo_operation(App_context& context, Operation& operation)
{
    if (operation.has_error()) {
        log_operations->warn("Op Undo {} skipped: its execute failed: {}", operation.describe(), operation.get_error());
        return;
    }
    operation.undo(context);
}

void undo_in_reverse(App_context& context, const std::span<const std::shared_ptr<Operation>> operations)
{
    for (std::size_t i = operations.size(); i > 0; --i) {
        undo_operation(context, *operations[i - 1]);
    }
}

auto execute_unless_refused(App_context& context, const std::span<const std::shared_ptr<Operation>> operations) -> std::optional<std::string>
{
    for (std::size_t i = 0, end = operations.size(); i < end; ++i) {
        operations[i]->execute(context);
        if (operations[i]->is_refused()) {
            undo_in_reverse(context, operations.first(i));
            return operations[i]->get_error();
        }
    }
    return std::nullopt;
}

}
