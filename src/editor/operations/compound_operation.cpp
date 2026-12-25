#include "operations/compound_operation.hpp"

#include "editor_log.hpp"

#include <sstream>

namespace editor {

Compound_operation::Compound_operation(Parameters&& parameters)
    : m_parameters{std::move(parameters)}
{
    update_description();
}

void Compound_operation::update_description()
{
    if (!m_parameters.description.empty()) {
        set_description(std::string{m_parameters.description});
        return;
    }
    std::stringstream ss;
    ss << fmt::format("[{}] Compound ", get_serial());
    bool first = true;
    for (auto& operation : m_parameters.operations) {
        if (first) {
            first = false;
        } else {
            ss << ", ";
        }
        ss << operation->describe();
    }
    set_description(ss.str());
}

auto Compound_operation::get_undo_refusal(App_context& context) const -> std::string
{
    for (const std::shared_ptr<Operation>& operation : m_parameters.operations) {
        if (std::string refusal = operation->get_undo_refusal(context); !refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

auto Compound_operation::get_redo_refusal(App_context& context) const -> std::string
{
    for (const std::shared_ptr<Operation>& operation : m_parameters.operations) {
        if (std::string refusal = operation->get_redo_refusal(context); !refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

auto Compound_operation::drop_edits(const Edit_filter& filter) -> Dropped_edits
{
    bool              is_changed    = false;
    const std::size_t dropped_count = std::erase_if(
        m_parameters.operations,
        [&filter, &is_changed](const std::shared_ptr<Operation>& operation) {
            const Dropped_edits dropped = operation->drop_edits(filter);
            is_changed = is_changed || (dropped != Dropped_edits::none);
            return dropped == Dropped_edits::all;
        }
    );
    if (dropped_count > 0) {
        update_description();
    }
    return !is_changed ? Dropped_edits::none : m_parameters.operations.empty() ? Dropped_edits::all : Dropped_edits::some;
}

Compound_operation::~Compound_operation() noexcept
{
}

void Compound_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute Begin {}", describe());

    // A refused child undid itself and the earlier ones are undone, so the entry leaves nothing behind.
    std::optional<std::string> refusal = execute_unless_refused(context, m_parameters.operations);
    if (refusal.has_value()) {
        set_refused(std::move(refusal.value()));
        log_operations->info("Op Execute {} refused: {}", describe(), get_error());
        return;
    }

    log_operations->trace("Op Execute End {}", describe());
}

void Compound_operation::clear_refusal()
{
    Operation::clear_refusal();
    clear_refusals(m_parameters.operations);
}

void Compound_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo Begin {}", describe());

    for (auto i = rbegin(m_parameters.operations), end = rend(m_parameters.operations); i < end; ++i) {
        auto& operation = *i;
        operation->undo(context);
        if (operation->is_refused()) {
            // The ones undone before it are executed again, so the refused undo leaves the state as it found it.
            for (auto j = i.base(); j != m_parameters.operations.end(); ++j) {
                (*j)->execute(context);
            }
            set_refused(operation->get_error());
            log_operations->info("Op Undo {} refused: {}", describe(), get_error());
            return;
        }
    }

    log_operations->trace("Op Undo End {}", describe());
}

void Compound_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    for (const std::shared_ptr<Operation>& operation : m_parameters.operations) {
        operation->collect_item_references(out_items);
    }
}

}
