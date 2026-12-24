#include "collection.hpp"

#include "erhe_bfxr/decoder.hpp"
#include "erhe_bfxr/synth_registry.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <utility>

namespace bfxr {

using erhe::bfxr::Collection;
using erhe::bfxr::Mix_source;
using erhe::bfxr::Params;
using erhe::bfxr::Random;
using erhe::bfxr::Retired_record;
using erhe::bfxr::Sound;
using erhe::bfxr::Synth;
using erhe::bfxr::Synth_collection;

namespace {

// ASCII, in any locale
[[nodiscard]] auto to_lower(const char c) -> char
{
    return ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
}

}

auto has_extension(const std::string_view path, const std::string_view extension) -> bool
{
    return (path.size() >= extension.size()) && std::ranges::equal(path.substr(path.size() - extension.size()), extension, {}, to_lower, to_lower);
}

Collection_model::Collection_model(const std::uint32_t random_seed, ISound_output& output, Render_function render_function)
    : m_math_random{random_seed}
    , m_preview    {output}
    , m_renderer   {std::move(render_function)}
{
    for (const std::string_view name : erhe::bfxr::get_synth_names()) {
        m_tabs.push_back(std::make_unique<Sound_tab>(name, m_math_random, m_renderer, m_preview));
    }
    m_active_tab = m_tabs.front().get();
    m_active_tab->show();
}

void Collection_model::take_finished_renders()
{
    m_renderer.take_finished(m_finished_renders);
    for (Render_result& result : m_finished_renders) {
        Sound_tab* const tab = find_tab(result.synth_name);
        ERHE_VERIFY(tab != nullptr);
        tab->finish_render(std::move(result));
    }
    m_finished_renders.clear();
}

auto Collection_model::finish_renders(const std::chrono::milliseconds timeout) -> bool
{
    const bool is_idle = m_renderer.wait_until_idle(timeout);
    take_finished_renders();
    return is_idle;
}

auto Collection_model::is_rendering() const -> bool
{
    return std::ranges::any_of(m_tabs, [](const std::unique_ptr<Sound_tab>& tab) { return tab->is_rendering(); });
}

auto Collection_model::get_tabs() const -> const std::vector<std::unique_ptr<Sound_tab>>&
{
    return m_tabs;
}

auto Collection_model::get_active_tab() const -> Sound_tab&
{
    return *m_active_tab;
}

auto Collection_model::find_tab(const std::string_view synth_name) const -> Sound_tab*
{
    for (const std::unique_ptr<Sound_tab>& tab : m_tabs) {
        if (tab->get_synth().get_name() == synth_name) {
            return tab.get();
        }
    }
    return nullptr;
}

void Collection_model::click_tab(Sound_tab& tab)
{
    const bool is_preview = (&tab != m_active_tab) && (tab.get_selected_index() >= 0);
    if (is_preview) {
        m_active_tab->stop();
    }
    activate(tab);
    tab.show();
    if (is_preview) {
        tab.play_rendered();
    }
}

void Collection_model::mix_sound()
{
    Sound_tab& source = *m_active_tab;
    Sound_tab* mix    = find_tab("Mixr");
    ERHE_VERIFY(mix != nullptr);
    if (&source == mix) {
        return;
    }

    const std::vector<std::optional<Mix_source>>& sources = mix->get_mix_sources();
    const auto is_free = [&sources](const std::size_t slot) -> bool {
        return (slot >= sources.size()) || !sources[slot].has_value();
    };
    int slot = is_free(0) ? 0 : (is_free(1) ? 1 : -1);
    activate(*mix);
    if (slot < 0) {
        // Both are taken: a new mix, at the volume of the present one
        Params params = mix->get_synth().default_params();
        params.set("masterVolume", mix->get_synth().get_number("masterVolume"));
        mix->insert_sound("Mix", params);
        slot = 0;
    }
    const Synth&             synth    = source.get_synth();
    const Sound_entry* const selected = source.get_selected_sound();
    const std::string&       name     = (selected != nullptr) ? selected->file.name : synth.get_name();
    mix->edit_synth(
        {},
        [slot, &synth, &name](Synth& mix_synth, Random&) {
            mix_synth.get_mix_synth()->set_source(slot, &synth, name);
        }
    );
}

auto Collection_model::save_sound() const -> std::optional<std::string>
{
    const Sound_entry* const selected = m_active_tab->get_selected_sound();
    if (selected == nullptr) {
        return {};
    }
    return erhe::bfxr::serialize_sound(
        Sound{
            .synth_type = m_active_tab->get_synth().get_name(),
            .name       = selected->file.name,
            .params     = selected->file.current
        }
    );
}

auto Collection_model::save_collection() const -> std::string
{
    Collection collection = m_loaded;
    for (const std::unique_ptr<Sound_tab>& tab : m_tabs) {
        collection.synths.push_back(tab->to_record());
    }
    collection.active_tab = m_active_tab->get_synth().get_name();
    return erhe::bfxr::serialize_collection_file(collection);
}

auto Collection_model::open_sound(const std::string_view text, std::string& out_error) -> bool
{
    const std::optional<Sound> sound = erhe::bfxr::parse_sound(text, out_error);
    if (!sound.has_value()) {
        return false;
    }
    Sound_tab* const tab = find_tab(sound->synth_type);
    ERHE_VERIFY(tab != nullptr);
    activate(*tab);
    tab->add_sound(sound->name, sound->params);
    return true;
}

auto Collection_model::open_collection(const std::string_view text, std::string& out_error) -> bool
{
    std::optional<Collection> collection = erhe::bfxr::parse_collection_file(text, out_error);
    if (!collection.has_value()) {
        return false;
    }

    // Later files add to what the next save writes back
    for (std::string& key : collection->key_order) {
        if (std::ranges::find(m_loaded.key_order, key) == m_loaded.key_order.end()) {
            m_loaded.key_order.push_back(std::move(key));
        }
    }
    for (Retired_record& record : collection->retired) {
        const auto i = std::ranges::find(m_loaded.retired, record.name, &Retired_record::name);
        if (i != m_loaded.retired.end()) {
            i->json = std::move(record.json);
        } else {
            m_loaded.retired.push_back(std::move(record));
        }
    }

    for (const Synth_collection& record : collection->synths) {
        Sound_tab* const tab = find_tab(record.synth_type);
        ERHE_VERIFY(tab != nullptr);
        tab->replace(record);
    }
    // The other tabs render when they are shown
    Sound_tab* const active_tab = find_tab(collection->active_tab);
    if (active_tab != nullptr) {
        activate(*active_tab);
    }
    if ((active_tab != nullptr) || (collection->find_synth(m_active_tab->get_synth().get_name()) != nullptr)) {
        m_active_tab->show();
    }
    return true;
}

auto Collection_model::get_left_out_synth() const -> std::string
{
    const std::vector<Retired_record>::const_iterator i = std::ranges::find_if(m_loaded.retired, [](const Retired_record& record) { return erhe::bfxr::is_left_out(record.name); });
    return (i != m_loaded.retired.end()) ? i->name : std::string{};
}

auto Collection_model::open_data(const std::string_view file_name, const std::string_view text, std::string& out_error) -> bool
{
    if (has_extension(file_name, ".bfxr")) {
        return open_sound(text, out_error);
    }
    if (has_extension(file_name, ".bcol")) {
        return open_collection(text, out_error);
    }
    out_error = "Only .bfxr and .bcol files are supported";
    return false;
}

// set_active_tab() without the preview: a sound that plays goes on unless it is a loop
void Collection_model::activate(Sound_tab& tab)
{
    if (&tab != m_active_tab) {
        m_active_tab->leave();
    }
    m_active_tab = &tab;
}

} // namespace bfxr
