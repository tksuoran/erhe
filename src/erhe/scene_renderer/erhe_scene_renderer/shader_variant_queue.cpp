#include "erhe_scene_renderer/shader_variant_queue.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>

namespace erhe::scene_renderer {

auto c_str(const Shader_variant_need need) -> const char*
{
    switch (need) {
        case Shader_variant_need::visible: return "visible";
        case Shader_variant_need::scene:   return "scene";
        case Shader_variant_need::library: return "library";
        case Shader_variant_need::none:    return "none";
        default:                           return "?";
    }
}

void Shader_variant_queue_entry::release_holder()
{
    ERHE_VERIFY(m_holder_count > 0);
    --m_holder_count;
}

void Shader_variant_queue::push(Shader_variant_queue_entry& entry)
{
    if (entry.m_queued) {
        return;
    }
    entry.m_queued      = true;
    entry.m_queue_order = m_next_order++;
    m_entries.push_back(&entry);
    m_dropped.reserve(m_entries.capacity()); // choose_start_list() never allocates
}

auto Shader_variant_queue_entry::get_used_frame() const -> std::optional<uint64_t>
{
    if ((m_drawn_frame == never_drawn) && (m_resolved_frame == never_drawn)) {
        return std::nullopt;
    }
    if (m_drawn_frame == never_drawn) {
        return m_resolved_frame;
    }
    if (m_resolved_frame == never_drawn) {
        return m_drawn_frame;
    }
    return std::max(m_drawn_frame, m_resolved_frame);
}

void Shader_variant_queue::tag_walk_need(Shader_variant_queue_entry& entry, const Shader_variant_need need)
{
    ERHE_VERIFY((need == Shader_variant_need::scene) || (need == Shader_variant_need::library));
    if ((entry.m_walk_generation != m_walk_generation) || (need < entry.m_walk_need)) {
        entry.m_walk_generation = m_walk_generation;
        entry.m_walk_need       = need;
    }
}

void Shader_variant_queue::reset_walk_needs()
{
    ++m_walk_generation;
}

auto Shader_variant_queue::evaluate_need(const Shader_variant_queue_entry& entry, const uint64_t frame_index) const -> Shader_variant_need
{
    const uint64_t never_drawn = Shader_variant_queue_entry::never_drawn;
    const uint64_t drawn_frame =
        (entry.m_drawn_frame    == never_drawn) ? entry.m_resolved_frame :
        (entry.m_resolved_frame == never_drawn) ? entry.m_drawn_frame    :
        std::max(entry.m_drawn_frame, entry.m_resolved_frame);
    if (
        (drawn_frame != never_drawn) &&
        ((drawn_frame + visible_frame_count) > frame_index)
    ) {
        return Shader_variant_need::visible;
    }
    if (entry.m_holder_count > 0) {
        return Shader_variant_need::scene;
    }
    return (entry.m_walk_generation == m_walk_generation) ? entry.m_walk_need : Shader_variant_need::none;
}

void Shader_variant_queue::choose_start_list(
    const uint64_t    frame_index,
    const std::size_t concurrency,
    const std::size_t building_count
)
{
    m_entries.erase(m_entries.begin(), m_entries.begin() + static_cast<std::ptrdiff_t>(m_head));
    m_head = 0;
    m_dropped.clear();

    std::size_t kept_count = 0;
    for (Shader_variant_queue_entry* const entry : m_entries) {
        entry->m_need = evaluate_need(*entry, frame_index);
        if (entry->m_need == Shader_variant_need::none) {
            entry->m_queued = false;
            m_dropped.push_back(entry);
        } else {
            m_entries[kept_count++] = entry;
        }
    }
    m_entries.resize(kept_count);

    const std::size_t wanted = 2 * concurrency;
    m_start_end = std::min((wanted > building_count) ? (wanted - building_count) : std::size_t{0}, kept_count);
    std::partial_sort(
        m_entries.begin(),
        m_entries.begin() + static_cast<std::ptrdiff_t>(m_start_end),
        m_entries.end(),
        [](const Shader_variant_queue_entry* const lhs, const Shader_variant_queue_entry* const rhs) -> bool {
            return (lhs->m_need != rhs->m_need) ? (lhs->m_need < rhs->m_need) : (lhs->m_queue_order < rhs->m_queue_order);
        }
    );
}

auto Shader_variant_queue::take() -> Shader_variant_queue_entry*
{
    if (m_head >= m_start_end) {
        return nullptr;
    }
    Shader_variant_queue_entry* const entry = m_entries[m_head++];
    entry->m_queued = false;
    return entry;
}

void Shader_variant_queue::clear()
{
    for (std::size_t i = m_head, end = m_entries.size(); i < end; ++i) {
        m_entries[i]->m_queued = false;
    }
    m_entries.clear();
    m_dropped.clear();
    m_head      = 0;
    m_start_end = 0;
}

auto Shader_variant_queue::get_queued() const -> std::span<Shader_variant_queue_entry* const>
{
    return std::span<Shader_variant_queue_entry* const>{m_entries}.subspan(m_head);
}

auto Shader_variant_queue::get_start_list() const -> std::span<Shader_variant_queue_entry* const>
{
    return std::span<Shader_variant_queue_entry* const>{m_entries}.subspan(m_head, (m_start_end > m_head) ? (m_start_end - m_head) : 0);
}

auto Shader_variant_queue::get_dropped() const -> std::span<Shader_variant_queue_entry* const>
{
    return std::span<Shader_variant_queue_entry* const>{m_dropped};
}

} // namespace erhe::scene_renderer
