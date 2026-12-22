#include "geometry_graph/geometry_graph_timing.hpp"

#include <fmt/format.h>

#include <string_view>
#include <utility>
#include <vector>

namespace editor {

using erhe::geometry::operation::Operation_timing;

Run_phase_collector::Run_phase_collector(const Phase_collection collection)
{
    if ((collection == Phase_collection::on) && (Operation_timing::active() == nullptr)) {
        m_previous = Operation_timing::install(&m_collector);
        m_owns     = true;
    }
}

Run_phase_collector::~Run_phase_collector()
{
    if (m_owns) {
        Operation_timing::install(m_previous);
    }
}

void Run_phase_collector::end_node()
{
    if (m_owns) {
        m_collector.clear();
    }
}

Node_timer::Node_timer()
    : m_collector  {Operation_timing::active()}
    , m_first_entry{(m_collector != nullptr) ? m_collector->entries().size() : 0}
    , m_start      {std::chrono::steady_clock::now()}
{
}

auto Node_timer::get_milliseconds() const -> double
{
    return milliseconds_since(m_start);
}

auto Node_timer::milliseconds_since(const std::chrono::steady_clock::time_point begin) -> double
{
    return std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - begin}.count();
}

auto Node_timer::format_phases() const -> std::string
{
    std::vector<std::pair<std::string_view, std::chrono::steady_clock::duration>> sums;
    if (m_collector != nullptr) {
        const std::vector<std::pair<const char*, std::chrono::steady_clock::duration>>& entries = m_collector->entries();
        for (std::size_t i = m_first_entry, end = entries.size(); i < end; ++i) {
            bool found = false;
            for (std::pair<std::string_view, std::chrono::steady_clock::duration>& sum : sums) {
                if (sum.first == entries[i].first) {
                    sum.second += entries[i].second;
                    found = true;
                    break;
                }
            }
            if (!found) {
                sums.emplace_back(entries[i].first, entries[i].second);
            }
        }
    }
    std::string text;
    for (const std::pair<std::string_view, std::chrono::steady_clock::duration>& sum : sums) {
        text += fmt::format(" {}={:.3f}", sum.first, std::chrono::duration<double, std::milli>{sum.second}.count());
    }
    return text;
}

}
