#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace erhe {
    class Item_base;
}
namespace erhe::property {
    class Dependency_property;
}
namespace erhe::scene {
    class Animation;
}

namespace editor {

// What an animation holds of one property of one item at the playhead.
enum class Key_mark : unsigned int {
    none = 0,
    channel, // a channel with no key at the playhead
    key
};

// The key marks of one animation (doc/editor/editor.md "Keyframing"). The owner reports each change; a steady frame only reads.
class Key_mark_cache
{
public:
    void on_channels_changed(); // another animation, or its channels or keys
    void on_playhead_moved  ();

    [[nodiscard]] auto get(
        const erhe::scene::Animation*              animation,
        std::optional<float>                       time, // empty: no key is at the playhead
        const erhe::Item_base&                     item,
        const erhe::property::Dependency_property& property
    ) -> Key_mark;

private:
    class Entry
    {
    public:
        const erhe::Item_base*                     item         {nullptr}; // compared, never followed
        const erhe::property::Dependency_property* property     {nullptr};
        std::size_t                                channel_index{0};
        uint64_t                                   serial       {0};       // m_serial `mark` was read at
        Key_mark                                   mark         {Key_mark::none};
    };

    void rebuild(const erhe::scene::Animation* animation);

    std::vector<Entry> m_entries; // sorted; capacity kept
    uint64_t           m_serial{1};
    bool               m_stale {true};
};

} // namespace editor
