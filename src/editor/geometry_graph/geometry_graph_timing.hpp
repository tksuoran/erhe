#pragma once

#include "erhe_geometry/operation/operation_timing.hpp"

#include <chrono>
#include <cstddef>
#include <string>

namespace editor {

enum class Phase_collection : unsigned int { off = 0, on };

// Installs a phase collector on this thread for its lifetime, unless one is installed already (an enclosing run).
class Run_phase_collector
{
public:
    explicit Run_phase_collector(Phase_collection collection);
    ~Run_phase_collector();
    Run_phase_collector(const Run_phase_collector&)            = delete;
    Run_phase_collector& operator=(const Run_phase_collector&) = delete;

    // The collector this object installed drops the phases it recorded; one that is not its own keeps them.
    void end_node();

private:
    erhe::geometry::operation::Operation_timing  m_collector;
    erhe::geometry::operation::Operation_timing* m_previous{nullptr};
    bool                                         m_owns    {false};
};

// Wall time since construction (doc/editor/geometry_nodes.md "Profile"), and the phases recorded since.
class Node_timer
{
public:
    Node_timer();

    [[nodiscard]] auto get_milliseconds() const -> double;
    // The time summed per phase name, in order of first appearance, as " name=ms name=ms".
    [[nodiscard]] auto format_phases() const -> std::string;

    [[nodiscard]] static auto milliseconds_since(std::chrono::steady_clock::time_point begin) -> double;

private:
    erhe::geometry::operation::Operation_timing* m_collector;
    std::size_t                                  m_first_entry;
    std::chrono::steady_clock::time_point        m_start;
};

}
