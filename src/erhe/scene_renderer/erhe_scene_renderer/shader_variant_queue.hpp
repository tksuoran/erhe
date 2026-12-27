#pragma once

// The pending builds of the specialized shader variants and their order
// (doc/erhe/shader_variants.md "Build queue").

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace erhe::scene_renderer {

// In rank order: a lower value builds first.
enum class Shader_variant_need : uint8_t {
    visible = 0,
    scene   = 1,
    library = 2,
    none    = 3
};

[[nodiscard]] auto c_str(Shader_variant_need need) -> const char*;

// Need data of one cache entry. The address must stay stable while a queue holds it.
class Shader_variant_queue_entry
{
public:
    Shader_variant_queue_entry() = default;
    Shader_variant_queue_entry(const Shader_variant_queue_entry&)            = delete;
    Shader_variant_queue_entry(Shader_variant_queue_entry&&)                 = delete;
    Shader_variant_queue_entry& operator=(const Shader_variant_queue_entry&) = delete;
    Shader_variant_queue_entry& operator=(Shader_variant_queue_entry&&)      = delete;

    // No lock: written by the one render thread in the render phase, read at the frame boundary after the join.
    void stamp_drawn   (const uint64_t frame_index) { m_drawn_frame = frame_index; }
    // Under the cache mutex: a resolution by a per-frame caller, from any thread.
    void stamp_resolved(const uint64_t frame_index) { m_resolved_frame = frame_index; }

    // Under the cache mutex.
    void add_holder    () { ++m_holder_count; }
    void release_holder();

    [[nodiscard]] auto get_holder_count() const -> uint32_t { return m_holder_count; }
    [[nodiscard]] auto is_queued       () const -> bool     { return m_queued; }
    [[nodiscard]] auto get_queue_order () const -> uint64_t { return m_queue_order; } // of the latest push()
    // Under the cache mutex, at the frame boundary or with the render phase joined: the latest draw or resolution stamp.
    [[nodiscard]] auto get_used_frame() const -> std::optional<uint64_t>;

private:
    friend class Shader_variant_queue;

    static constexpr uint64_t never_drawn = std::numeric_limits<uint64_t>::max();

    uint64_t            m_drawn_frame    {never_drawn}; // stamp_drawn() alone
    uint64_t            m_resolved_frame {never_drawn}; // stamp_resolved() alone
    uint64_t            m_queue_order    {0};
    uint64_t            m_walk_generation{0};
    uint32_t            m_holder_count   {0};
    Shader_variant_need m_walk_need      {Shader_variant_need::none};
    Shader_variant_need m_need           {Shader_variant_need::none}; // as of the latest choose_start_list()
    bool                m_queued         {false};
};

// No lock of its own: every member function is called under the owner's mutex.
class Shader_variant_queue
{
public:
    static constexpr uint64_t visible_frame_count = 8;

    // Appends the entry; does nothing when it is already queued.
    void push(Shader_variant_queue_entry& entry);

    // The need walk's tag; scene wins over library within one walk.
    void tag_walk_need(Shader_variant_queue_entry& entry, Shader_variant_need need);
    // Ends the currency of every walk tag.
    void reset_walk_needs();

    [[nodiscard]] auto evaluate_need(const Shader_variant_queue_entry& entry, uint64_t frame_index) const -> Shader_variant_need;

    // Frame boundary: drops the entries of need none and chooses the start list anew.
    void choose_start_list(uint64_t frame_index, std::size_t concurrency, std::size_t building_count);

    // Removes and returns the head of the start list; nullptr when the start list is empty.
    [[nodiscard]] auto take() -> Shader_variant_queue_entry*;

    // Empties the queue and the start list.
    void clear();

    // The spans are valid until the next non-const call.
    [[nodiscard]] auto get_queued    () const -> std::span<Shader_variant_queue_entry* const>; // unordered past the start list
    [[nodiscard]] auto get_start_list() const -> std::span<Shader_variant_queue_entry* const>;
    [[nodiscard]] auto get_dropped   () const -> std::span<Shader_variant_queue_entry* const>; // by the latest choose_start_list()

private:
    std::vector<Shader_variant_queue_entry*> m_entries; // [0, m_head) is taken, [m_head, m_start_end) is the start list
    std::vector<Shader_variant_queue_entry*> m_dropped;
    std::size_t                              m_head           {0};
    std::size_t                              m_start_end      {0};
    uint64_t                                 m_next_order     {0};
    uint64_t                                 m_walk_generation{1};
};

} // namespace erhe::scene_renderer
