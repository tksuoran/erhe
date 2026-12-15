#include "animation/key_mark_cache.hpp"

#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_edit.hpp"

#include <algorithm>
#include <functional>

namespace editor {

void Key_mark_cache::on_channels_changed()
{
    m_stale = true;
}

void Key_mark_cache::on_playhead_moved()
{
    ++m_serial;
}

void Key_mark_cache::rebuild(const erhe::scene::Animation* const animation)
{
    m_stale = false;
    m_entries.clear();
    if (animation == nullptr) {
        return;
    }
    for (std::size_t channel_index = 0, end = animation->channels.size(); channel_index < end; ++channel_index) {
        const erhe::scene::Animation_channel& channel = animation->channels[channel_index];
        if (channel.target && (channel.property != nullptr)) {
            m_entries.push_back(Entry{.item = channel.target.get(), .property = channel.property, .channel_index = channel_index});
        }
    }
    // The first channel of a property comes first, as find_channel() has it.
    std::sort(
        m_entries.begin(), m_entries.end(),
        [](const Entry& lhs, const Entry& rhs) -> bool {
            if (lhs.item != rhs.item) {
                return std::less<>{}(lhs.item, rhs.item);
            }
            if (lhs.property != rhs.property) {
                return std::less<>{}(lhs.property, rhs.property);
            }
            return lhs.channel_index < rhs.channel_index;
        }
    );
}

auto Key_mark_cache::get(
    const erhe::scene::Animation* const        animation,
    const std::optional<float>                 time,
    const erhe::Item_base&                     item,
    const erhe::property::Dependency_property& property
) -> Key_mark
{
    if (m_stale) {
        rebuild(animation);
    }
    const std::vector<Entry>::iterator i = std::lower_bound(
        m_entries.begin(), m_entries.end(), Entry{.item = &item, .property = &property},
        [](const Entry& lhs, const Entry& rhs) -> bool {
            return (lhs.item != rhs.item) ? std::less<>{}(lhs.item, rhs.item) : std::less<>{}(lhs.property, rhs.property);
        }
    );
    if ((i == m_entries.end()) || (i->item != &item) || (i->property != &property)) {
        return Key_mark::none;
    }
    if (i->serial != m_serial) {
        i->serial = m_serial;
        i->mark   = (time.has_value() && erhe::scene::find_key_at_time(*animation, i->channel_index, time.value()).has_value()) ? Key_mark::key : Key_mark::channel;
    }
    return i->mark;
}

} // namespace editor
