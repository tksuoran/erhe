#include "level/kit_lattice.hpp"

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

void add_hex_points(const float radius, const float spacing, std::vector<glm::vec2>& out_points)
{
    out_points.clear();
    const float row   = spacing * (std::sqrt(3.0f) / 2.0f);
    const float limit = std::max(0.0f, radius - (0.5f * spacing));
    const int   reach = static_cast<int>(std::ceil(radius / row)) + 1;
    for (int r = -reach; r <= reach; ++r) {
        for (int q = -2 * reach; q <= 2 * reach; ++q) {
            const glm::vec2 center{spacing * (static_cast<float>(q) + (0.5f * static_cast<float>(r))), row * static_cast<float>(r)};
            if ((glm::length(center) <= limit) || ((q == 0) && (r == 0))) {
                out_points.push_back(center);
            }
        }
    }
}

} // anonymous namespace

auto make_kit_hex_lattice(const float radius, const float spacing, const std::size_t most, std::vector<glm::vec2>& out_points) -> float
{
    float wide = spacing;
    add_hex_points(radius, wide, out_points);
    while (out_points.size() > std::max(most, std::size_t{1})) {
        wide *= 1.05f;
        add_hex_points(radius, wide, out_points);
    }
    return wide;
}

void limit_kit_rise(const std::span<glm::vec3> points, const float reach, const float rise)
{
    bool is_changed = true;
    while (is_changed) {
        is_changed = false;
        for (glm::vec3& point : points) {
            for (const glm::vec3& other : points) {
                const float dx    = other.x - point.x;
                const float dz    = other.z - point.z;
                const float limit = other.y + rise;
                if ((point.y > limit) && (((dx * dx) + (dz * dz)) <= (reach * reach))) {
                    point.y    = limit;
                    is_changed = true;
                }
            }
        }
    }
}

} // namespace editor
