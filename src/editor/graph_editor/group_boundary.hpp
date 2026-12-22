#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// What Group Selected makes of a selection, as plain data (doc/editor/geometry_nodes.md "Group Selected and Ungroup").

// Whether two pins of one side of a group are the same: the names as identifiers, which is how USD writes them.
[[nodiscard]] auto is_same_group_pin_name(std::string_view lhs, std::string_view rhs) -> bool;

class Group_boundary_pin
{
public:
    std::string name;
    std::size_t key{0};
};

enum class Group_boundary_node_kind : unsigned int
{
    ordinary = 0,
    interface_node // a pin of the group the graph is in: it stays where it is
};

enum class Group_boundary_selection : unsigned int
{
    outside = 0,
    selected
};

class Group_boundary_node
{
public:
    std::size_t                     id{0};
    std::string                     name;
    float                           x{0.0f};
    float                           y{0.0f};
    std::vector<Group_boundary_pin> inputs;
    std::vector<Group_boundary_pin> outputs;
    std::string                     refusal; // why no group may hold the node; empty: one may
    Group_boundary_node_kind        kind     {Group_boundary_node_kind::ordinary};
    Group_boundary_selection        selection{Group_boundary_selection::outside};
};

class Group_boundary_link
{
public:
    std::size_t source_node{0}; // index of the node
    std::size_t source_slot{0};
    std::size_t sink_node  {0};
    std::size_t sink_slot  {0};
};

// One pin of the new group.
class Group_interface_pin
{
public:
    std::string              name;
    std::size_t              key {0};
    std::size_t              node{0}; // the source: an outer node for an input, an inner one for an output
    std::size_t              slot{0};
    std::vector<std::size_t> links;   // the given links the pin takes the place of
};

class Group_link_end
{
public:
    std::optional<std::size_t> node; // unset: slot is a pin of the new group
    std::size_t                slot{0};

    [[nodiscard]] auto operator==(const Group_link_end& other) const -> bool = default;
};

class Group_link
{
public:
    Group_link_end source;
    Group_link_end sink;
    std::size_t    link{0}; // the given link it comes from; for an input the first of those that share it
};

class Group_boundary
{
public:
    std::vector<std::size_t>         members;
    std::vector<std::size_t>         left_out;    // selected interface nodes
    std::vector<Group_interface_pin> inputs;
    std::vector<Group_interface_pin> outputs;
    std::vector<Group_link>          inner_links; // the links of one sink pin are in the given order
    std::vector<Group_link>          outer_links; // every link of each sink pin the group touches, in the given order
};

// The links of one sink pin are given in the order the pin has them. Returns the refusal, else empty.
[[nodiscard]] auto find_group_boundary(
    const std::vector<Group_boundary_node>& nodes,
    const std::vector<Group_boundary_link>& links,
    std::size_t                             max_pin_count,
    Group_boundary&                         out_boundary
) -> std::string;

} // namespace editor
