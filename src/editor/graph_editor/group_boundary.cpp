#include "graph_editor/group_boundary.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <set>
#include <tuple>
#include <utility>

namespace editor {

namespace {

enum class Direction : unsigned int
{
    downstream = 0,
    upstream
};

// The nodes a walk from the members reaches; it does not start again at a member.
[[nodiscard]] auto find_reached_nodes(
    const std::vector<bool>&                is_member,
    const std::vector<Group_boundary_link>& links,
    const Direction                         direction
) -> std::vector<bool>
{
    std::vector<std::vector<std::size_t>> next(is_member.size());
    for (const Group_boundary_link& link : links) {
        if (direction == Direction::downstream) {
            next[link.source_node].push_back(link.sink_node);
        } else {
            next[link.sink_node].push_back(link.source_node);
        }
    }
    std::vector<bool>        is_reached(is_member.size(), false);
    std::vector<std::size_t> stack;
    for (std::size_t i = 0, end = is_member.size(); i < end; ++i) {
        if (is_member[i]) {
            stack.push_back(i);
        }
    }
    while (!stack.empty()) {
        const std::size_t node = stack.back();
        stack.pop_back();
        for (const std::size_t reached : next[node]) {
            if (!is_member[reached] && !is_reached[reached]) {
                is_reached[reached] = true;
                stack.push_back(reached);
            }
        }
    }
    return is_reached;
}

[[nodiscard]] auto make_pin_name(const std::string& pin_name, const std::string_view fallback, const std::vector<Group_interface_pin>& pins) -> std::string
{
    const std::string base    = pin_name.empty() ? std::string{fallback} : pin_name;
    const auto        is_free = [&pins](const std::string& name) {
        return std::ranges::none_of(pins, [&name](const Group_interface_pin& pin) { return is_same_group_pin_name(pin.name, name); });
    };
    std::string name = base;
    for (std::size_t number = 2; !is_free(name); ++number) {
        name = fmt::format("{} {}", base, number);
    }
    return name;
}

[[nodiscard]] auto find_pin(const std::vector<Group_interface_pin>& pins, const std::size_t node, const std::size_t slot) -> std::optional<std::size_t>
{
    for (std::size_t i = 0, end = pins.size(); i < end; ++i) {
        if ((pins[i].node == node) && (pins[i].slot == slot)) {
            return i;
        }
    }
    return {};
}

} // anonymous namespace

auto is_same_group_pin_name(const std::string_view lhs, const std::string_view rhs) -> bool
{
    const auto to_identifier = [](const char c) -> char {
        const bool keep = ((c >= '0') && (c <= '9')) || ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z'));
        return keep ? c : '_';
    };
    return std::equal(
        lhs.begin(), lhs.end(), rhs.begin(), rhs.end(),
        [&to_identifier](const char a, const char b) { return to_identifier(a) == to_identifier(b); }
    );
}

auto find_group_boundary(
    const std::vector<Group_boundary_node>& nodes,
    const std::vector<Group_boundary_link>& links,
    const std::size_t                       max_pin_count,
    Group_boundary&                         out_boundary
) -> std::string
{
    out_boundary = Group_boundary{};
    std::vector<bool> is_member(nodes.size(), false);
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        const Group_boundary_node& node = nodes[i];
        if (node.selection != Group_boundary_selection::selected) {
            continue;
        }
        if (node.kind == Group_boundary_node_kind::interface_node) {
            out_boundary.left_out.push_back(i);
            continue;
        }
        if (!node.refusal.empty()) {
            return fmt::format("'{}' (id {}): {}", node.name, node.id, node.refusal);
        }
        is_member[i] = true;
        out_boundary.members.push_back(i);
    }
    if (out_boundary.members.empty()) {
        return out_boundary.left_out.empty() ? "no node is selected" : "only nodes that are pins of the entered group are selected, and they stay in it";
    }

    const std::vector<bool> is_downstream = find_reached_nodes(is_member, links, Direction::downstream);
    const std::vector<bool> is_upstream   = find_reached_nodes(is_member, links, Direction::upstream);
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        if (is_downstream[i] && is_upstream[i]) {
            return fmt::format("'{}' (id {}) is between two of the selected nodes, so the group would feed itself; select it too", nodes[i].name, nodes[i].id);
        }
    }

    // The links that cross the boundary, by the canvas position of their inner end.
    std::vector<std::size_t> into;
    std::vector<std::size_t> out_of;
    for (std::size_t i = 0, end = links.size(); i < end; ++i) {
        const bool from_member = is_member[links[i].source_node];
        const bool to_member   = is_member[links[i].sink_node];
        if (from_member != to_member) {
            (to_member ? into : out_of).push_back(i);
        }
    }
    const auto place_of = [&nodes](const std::size_t node, const std::size_t slot) {
        return std::tuple<float, float, std::size_t, std::size_t>{nodes[node].y, nodes[node].x, node, slot};
    };
    std::ranges::stable_sort(into,   {}, [&links, &place_of](const std::size_t i) { return place_of(links[i].sink_node,   links[i].sink_slot  ); });
    std::ranges::stable_sort(out_of, {}, [&links, &place_of](const std::size_t i) { return place_of(links[i].source_node, links[i].source_slot); });
    for (const std::size_t i : into) {
        const Group_boundary_link& link = links[i];
        std::optional<std::size_t> pin  = find_pin(out_boundary.inputs, link.source_node, link.source_slot);
        if (!pin.has_value()) {
            pin = out_boundary.inputs.size();
            const Group_boundary_pin& inner_pin = nodes[link.sink_node].inputs.at(link.sink_slot);
            const Group_boundary_pin& outer_pin = nodes[link.source_node].outputs.at(link.source_slot);
            // The source's type: it feeds every pin that shares the input, whatever each converts it to.
            out_boundary.inputs.push_back(Group_interface_pin{
                .name = make_pin_name(inner_pin.name, "in", out_boundary.inputs), .key = outer_pin.key, .node = link.source_node, .slot = link.source_slot, .links = {}
            });
        }
        out_boundary.inputs[pin.value()].links.push_back(i);
    }
    for (const std::size_t i : out_of) {
        const Group_boundary_link& link = links[i];
        std::optional<std::size_t> pin  = find_pin(out_boundary.outputs, link.source_node, link.source_slot);
        if (!pin.has_value()) {
            pin = out_boundary.outputs.size();
            const Group_boundary_pin& inner_pin = nodes[link.source_node].outputs.at(link.source_slot);
            out_boundary.outputs.push_back(Group_interface_pin{
                .name = make_pin_name(inner_pin.name, "out", out_boundary.outputs), .key = inner_pin.key, .node = link.source_node, .slot = link.source_slot, .links = {}
            });
        }
        out_boundary.outputs[pin.value()].links.push_back(i);
    }
    if ((out_boundary.inputs.size() > max_pin_count) || (out_boundary.outputs.size() > max_pin_count)) {
        return fmt::format("the group would have {} inputs and {} outputs; the limit of each is {}", out_boundary.inputs.size(), out_boundary.outputs.size(), max_pin_count);
    }

    std::set<std::pair<std::size_t, std::size_t>> touched_sinks; // outer
    for (const std::size_t i : out_of) {
        touched_sinks.emplace(links[i].sink_node, links[i].sink_slot);
    }
    for (std::size_t i = 0, end = out_boundary.inputs.size(); i < end; ++i) {
        const Group_interface_pin& input = out_boundary.inputs[i];
        out_boundary.outer_links.push_back(Group_link{.source = {.node = input.node, .slot = input.slot}, .sink = {.node = {}, .slot = i}, .link = input.links.front()});
    }
    for (std::size_t i = 0, end = links.size(); i < end; ++i) {
        const Group_boundary_link& link      = links[i];
        const Group_link_end       node_source{.node = link.source_node, .slot = link.source_slot};
        const Group_link_end       node_sink  {.node = link.sink_node,   .slot = link.sink_slot};
        if (is_member[link.sink_node]) {
            const Group_link_end source = is_member[link.source_node]
                ? node_source
                : Group_link_end{.node = {}, .slot = find_pin(out_boundary.inputs, link.source_node, link.source_slot).value()};
            out_boundary.inner_links.push_back(Group_link{.source = source, .sink = node_sink, .link = i});
        } else if (touched_sinks.contains({link.sink_node, link.sink_slot})) {
            const Group_link_end source = is_member[link.source_node]
                ? Group_link_end{.node = {}, .slot = find_pin(out_boundary.outputs, link.source_node, link.source_slot).value()}
                : node_source;
            out_boundary.outer_links.push_back(Group_link{.source = source, .sink = node_sink, .link = i});
        }
    }
    for (std::size_t i = 0, end = out_boundary.outputs.size(); i < end; ++i) {
        const Group_interface_pin& output = out_boundary.outputs[i];
        out_boundary.inner_links.push_back(Group_link{.source = {.node = output.node, .slot = output.slot}, .sink = {.node = {}, .slot = i}, .link = output.links.front()});
    }
    return {};
}

} // namespace editor
