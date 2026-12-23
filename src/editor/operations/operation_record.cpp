#include "operations/operation_record.hpp"

#include "operations/compound_operation.hpp"
#include "operations/operation.hpp"

#include "erhe_verify/verify.hpp"

#include <utility>

namespace editor {

void Operation_record::join(std::shared_ptr<Operation> operation)
{
    ERHE_VERIFY(!m_entries.empty());
    std::shared_ptr<Operation>& entry = m_entries.back();
    entry = std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = {entry, std::move(operation)}});
}

void Operation_record::add(std::shared_ptr<Operation> entry)
{
    if (m_is_waiting) {
        join(std::move(entry));
    } else {
        m_entries.push_back(std::move(entry));
    }
}

void Operation_record::add_follow_up(std::shared_ptr<Operation> operation)
{
    join(std::move(operation));
    m_is_waiting = false;
}

void Operation_record::await_follow_up()
{
    ERHE_VERIFY(!m_entries.empty());
    m_is_waiting = true;
}

void Operation_record::end_wait()
{
    m_is_waiting = false;
}

auto Operation_record::is_waiting() const -> bool
{
    return m_is_waiting;
}

auto Operation_record::is_empty() const -> bool
{
    return m_entries.empty();
}

auto Operation_record::get_newest() const -> const std::shared_ptr<Operation>&
{
    ERHE_VERIFY(!m_entries.empty());
    return m_entries.back();
}

auto Operation_record::take_newest() -> std::shared_ptr<Operation>
{
    ERHE_VERIFY(!m_entries.empty());
    std::shared_ptr<Operation> entry = std::move(m_entries.back());
    m_entries.pop_back();
    m_is_waiting = false;
    return entry;
}

void Operation_record::clear()
{
    m_entries.clear();
    m_is_waiting = false;
}

auto Operation_record::get_entries() const -> const std::vector<std::shared_ptr<Operation>>&
{
    return m_entries;
}

} // namespace editor
