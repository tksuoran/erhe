#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <vector>

// A binary tree of boxes over items (doc/erhe/geometry.md "Mesh clearance").

namespace erhe::geometry {

inline constexpr uint32_t c_box_tree_leaf_size = 4;

// Appends the nodes of the items [first, first + count), reorders these items and returns the index of their root. An
// item has its box `min`, `max` and an `index` that orders equal centres. A leaf node holds `count` items from `first`;
// an inner node has count 0 and the children `left` and `right`. include(node, item) adds what a node bounds besides.
template <typename Item, typename Node, typename Include>
auto build_box_tree(std::vector<Item>& items, std::vector<Node>& nodes, const uint32_t first, const uint32_t count, const Include& include) -> uint32_t
{
    Node node{};
    node.min   = items[first].min;
    node.max   = items[first].max;
    node.first = first;
    node.count = count;
    node.left  = 0;
    node.right = 0;
    glm::dvec3 centre_min = items[first].min + items[first].max; // twice the centres
    glm::dvec3 centre_max = centre_min;
    for (uint32_t i = first; i < (first + count); ++i) {
        node.min   = glm::min(node.min, items[i].min);
        node.max   = glm::max(node.max, items[i].max);
        centre_min = glm::min(centre_min, items[i].min + items[i].max);
        centre_max = glm::max(centre_max, items[i].min + items[i].max);
        include(node, items[i]);
    }
    const uint32_t index = static_cast<uint32_t>(nodes.size());
    nodes.push_back(node);
    if (count <= c_box_tree_leaf_size) {
        return index;
    }
    // Along the axis that the centres are spread most: long items side by side are parted across their length.
    const glm::dvec3 size = centre_max - centre_min;
    const int        axis = (size.x >= size.y) ? ((size.x >= size.z) ? 0 : 2) : ((size.y >= size.z) ? 1 : 2);
    const uint32_t   half = count / 2;
    std::nth_element(
        items.begin() + first,
        items.begin() + first + half,
        items.begin() + first + count,
        [axis](const Item& a, const Item& b) -> bool {
            const double center_a = a.min[axis] + a.max[axis];
            const double center_b = b.min[axis] + b.max[axis];
            return (center_a != center_b) ? (center_a < center_b) : (a.index < b.index);
        }
    );
    const uint32_t left  = build_box_tree(items, nodes, first, half, include);
    const uint32_t right = build_box_tree(items, nodes, first + half, count - half, include);
    nodes[index].count = 0;
    nodes[index].left  = left;
    nodes[index].right = right;
    return index;
}

} // namespace erhe::geometry
