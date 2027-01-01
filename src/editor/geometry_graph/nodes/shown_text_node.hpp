#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace editor {

// A node whose rows show text made of its fields, links or values: the text is held until the node, one linked to it or the
// graph changes, so that a frame makes none.
class Shown_text_node : public Geometry_graph_node
{
public:
    using Geometry_graph_node::Geometry_graph_node;

    class Shown
    {
    public:
        std::string              title;
        std::vector<std::string> inputs;   // by slot, where a row shows a text for its input
        std::vector<std::string> warnings;
    };
    [[nodiscard]] auto get_shown   () -> const Shown&;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;

protected:
    // out is empty.
    virtual void make_shown(Shown& out) const = 0;
    [[nodiscard]] auto tells_use_problem() -> bool override;
    // The row of an input that shows its text.
    void show_input_text(std::size_t slot);

private:
    class Shown_state
    {
    public:
        [[nodiscard]] auto operator==(const Shown_state&) const -> bool = default;

        std::uint64_t graph_change_count{0};
        std::uint64_t dirty_mark_count  {0}; // of the node and those linked to its inputs, which the graph's count tells
        std::uint64_t output_revision   {0};
        bool          is_released       {false}; // a payload is missing until a run restores it, which is no new revision
    };
    Shown                      m_shown;
    std::optional<Shown_state> m_shown_state; // that m_shown is of
};

}
