#pragma once

#include "texture_graph/texture_renderer.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace editor {

// The render targets of the bake in progress (doc/editor/graph_texture.md "Bake schedule"): a target its last reader is
// done with is lent again for the next pass of the same shape. Main thread.
class Texture_target_pool
{
public:
    // A free target of the shape, or null: the caller makes one and reports it with note_lent().
    [[nodiscard]] auto take(const Texture_target_shape& shape) -> std::shared_ptr<erhe::graphics::Texture>;
    void note_lent(const erhe::graphics::Texture& texture, const Texture_target_shape& shape);

    // Takes a target back; one the pool did not lend, or that is held elsewhere too, is only let go.
    void recycle(std::shared_ptr<erhe::graphics::Texture>&& texture);

    // The bytes the shapes need beyond the free targets.
    [[nodiscard]] auto get_missing_byte_count(std::span<const Texture_target_shape> shapes) const -> std::size_t;

    // Drops the free target next_use() puts last, sparing those shapes takes; false when there is none.
    template <typename Next_use>
    [[nodiscard]] auto evict(const std::span<const Texture_target_shape> shapes, Next_use&& next_use) -> bool
    {
        std::vector<Texture_target_shape> spared{shapes.begin(), shapes.end()};
        std::size_t victim = m_free.size();
        std::size_t latest = 0;
        for (std::size_t i = 0; i < m_free.size(); ++i) {
            const std::vector<Texture_target_shape>::iterator match = std::find(spared.begin(), spared.end(), m_free[i].shape);
            if (match != spared.end()) {
                spared.erase(match);
                continue;
            }
            const std::size_t use = next_use(m_free[i].shape);
            if ((victim == m_free.size()) || (use > latest)) {
                victim = i;
                latest = use;
            }
        }
        if (victim == m_free.size()) {
            return false;
        }
        retire(m_free[victim].shape.get_byte_count());
        m_free.erase(m_free.begin() + static_cast<std::ptrdiff_t>(victim));
        return true;
    }

    // No bake runs: drops the free targets, and forgets the lent ones, whose holders let them go.
    void clear();

    // Bytes that left a holder whose frames may still be in flight.
    void retire(std::size_t byte_count);
    void end_frame();

    [[nodiscard]] auto get_retired_byte_count() const -> std::size_t;
    [[nodiscard]] auto get_byte_count        () const -> std::size_t; // lent, free and retired

private:
    class Lent
    {
    public:
        const erhe::graphics::Texture* texture{nullptr};
        Texture_target_shape           shape;
    };
    class Free
    {
    public:
        std::shared_ptr<erhe::graphics::Texture> texture;
        Texture_target_shape                     shape;
    };
    class Retired
    {
    public:
        std::size_t byte_count{0};
        int         age       {0}; // frames since the release
    };

    std::vector<Lent>    m_lent;
    std::vector<Free>    m_free;
    std::vector<Retired> m_retired;
};

} // namespace editor
