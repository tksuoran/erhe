#include "texture_graph/nodes/texture_target_size.hpp"
#include "texture_graph/nodes/texture_target_tables.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace editor {

using namespace texture_target_tables;

namespace {

// Appends the first targets downstream of start.
void collect_targets(const std::vector<Target_size_vertex>& vertices, const std::size_t start, std::vector<std::size_t>& out)
{
    std::vector<bool>        visited(vertices.size(), false);
    std::vector<std::size_t> pending{start};
    while (!pending.empty()) {
        const std::size_t index = pending.back();
        pending.pop_back();
        for (const std::size_t consumer : vertices[index].consumers) {
            if (visited[consumer]) {
                continue;
            }
            visited[consumer] = true;
            if (vertices[consumer].role == Target_size_role::inlined) {
                pending.push_back(consumer);
            } else {
                out.push_back(consumer);
            }
        }
    }
}

// Whether goal is downstream of start.
[[nodiscard]] auto is_downstream(const std::vector<Target_size_vertex>& vertices, const std::size_t start, const std::size_t goal) -> bool
{
    std::vector<bool>        visited(vertices.size(), false);
    std::vector<std::size_t> pending{start};
    while (!pending.empty()) {
        const std::size_t index = pending.back();
        pending.pop_back();
        if (index == goal) {
            return true;
        }
        if (!visited[index]) {
            visited[index] = true;
            pending.insert(pending.end(), vertices[index].consumers.begin(), vertices[index].consumers.end());
        }
    }
    return false;
}

// A relative target and the targets it takes its size from.
class Relative_target
{
public:
    std::size_t              index{0};
    std::vector<std::size_t> consumers;
};

} // anonymous namespace

auto scale_target_size(const int consumer_size, const float scale) -> int
{
    const int size = static_cast<int>(static_cast<float>(consumer_size) * scale);
    return std::clamp(size, c_size_values[0], c_size_values[c_size_count - 1]);
}

Target_size::Target_size(const Target_size_mode mode)
    : m_mode{mode}
{
}

auto Target_size::get_size() const -> int
{
    return (m_mode == Target_size_mode::absolute) ? c_size_values[m_size_index] : m_resolved_size;
}

auto Target_size::get_mode() const -> Target_size_mode
{
    return m_mode;
}

auto Target_size::get_scale() const -> float
{
    return c_target_scale_values[m_scale_index];
}

auto Target_size::get_size_index() const -> int
{
    return m_size_index;
}

auto Target_size::get_scale_index() const -> int
{
    return m_scale_index;
}

void Target_size::set_mode(const Target_size_mode mode)
{
    m_mode = mode;
}

void Target_size::set_size_index(const int index)
{
    m_size_index = std::clamp(index, 0, c_size_count - 1);
}

void Target_size::set_scale_index(const int index)
{
    m_scale_index = std::clamp(index, 0, c_target_scale_count - 1);
}

void Target_size::set_resolved_size(const int size)
{
    m_resolved_size = size;
}

void Target_size::write(nlohmann::json& out) const
{
    out["size"]       = c_size_values[m_size_index];
    out["size_mode"]  = c_target_size_mode_keys[static_cast<int>(m_mode)];
    out["size_scale"] = get_scale();
}

auto Target_size::read(const nlohmann::json& in) -> bool
{
    const Target_size_mode former_mode        = m_mode;
    const int              former_size_index  = m_size_index;
    const int              former_scale_index = m_scale_index;

    // An unknown value keeps the current one, as the other target options do.
    const nlohmann::json::const_iterator size = in.find("size");
    if ((size != in.end()) && size->is_number()) {
        for (int i = 0; i < c_size_count; ++i) {
            if (size->get<double>() == static_cast<double>(c_size_values[i])) {
                m_size_index = i;
                if (!in.contains("size_mode")) {
                    m_mode = Target_size_mode::absolute;
                }
            }
        }
    }
    const nlohmann::json::const_iterator mode = in.find("size_mode");
    if ((mode != in.end()) && mode->is_string()) {
        const int index = find_key(mode->get<std::string>(), c_target_size_mode_keys, c_target_size_mode_count);
        if (index >= 0) {
            m_mode = static_cast<Target_size_mode>(index);
        }
    }
    const nlohmann::json::const_iterator scale = in.find("size_scale");
    if ((scale != in.end()) && scale->is_number()) {
        for (int i = 0; i < c_target_scale_count; ++i) {
            if (scale->get<float>() == c_target_scale_values[i]) {
                m_scale_index = i;
            }
        }
    }
    return (m_mode != former_mode) || (m_size_index != former_size_index) || (m_scale_index != former_scale_index);
}

void resolve_relative_sizes(std::vector<Target_size_vertex>& vertices)
{
    std::vector<Relative_target> targets;
    for (std::size_t i = 0, end = vertices.size(); i < end; ++i) {
        Target_size_vertex& vertex = vertices[i];
        if (vertex.role != Target_size_role::relative) {
            continue;
        }
        vertex.size = c_unconsumed_target_size;
        Relative_target target{.index = i};
        collect_targets(vertices, i, target.consumers);
        if (vertex.loop_begin.has_value()) {
            // A target inside the loop takes its size from the zone; one outside reads the begin's image, so it counts.
            std::vector<std::size_t> readers;
            collect_targets(vertices, vertex.loop_begin.value(), readers);
            std::copy_if(
                readers.begin(), readers.end(), std::back_inserter(target.consumers),
                [&vertices, i](const std::size_t reader) -> bool { return !is_downstream(vertices, reader, i); }
            );
        }
        if (!target.consumers.empty()) {
            targets.push_back(std::move(target));
        }
    }
    // Every size starts at the smallest one and only grows, up to the largest one, so this ends even where
    // two zones read each other's begin. The result does not depend on the order of the vertices.
    bool changed = true;
    while (changed) {
        changed = false;
        for (const Relative_target& target : targets) {
            int largest = 0;
            for (const std::size_t consumer : target.consumers) {
                largest = std::max(largest, vertices[consumer].size);
            }
            Target_size_vertex& vertex = vertices[target.index];
            const int           size   = scale_target_size(largest, vertex.scale);
            if (size != vertex.size) {
                vertex.size = size;
                changed     = true;
            }
        }
    }
}

} // namespace editor
