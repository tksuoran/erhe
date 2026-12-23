#include "sound_tab.hpp"
#include "sound_preview.hpp"

#include "erhe_bfxr/synth_registry.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <utility>

namespace bfxr {

using erhe::bfxr::Locked_params;
using erhe::bfxr::Locks;
using erhe::bfxr::Parameter_definition;
using erhe::bfxr::Parameter_value;
using erhe::bfxr::Params;
using erhe::bfxr::Random;
using erhe::bfxr::Sound_file;
using erhe::bfxr::Synth;
using erhe::bfxr::Synth_collection;
using erhe::bfxr::Synth_definition;
using erhe::bfxr::Template_definition;

namespace {

constexpr std::string_view c_default_name = "Sfx";

[[nodiscard]] auto is_digit(const char c) -> bool
{
    return (c >= '0') && (c <= '9');
}

[[nodiscard]] auto is_name_character(const char c) -> bool
{
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || is_digit(c) || (c == '_') || (c == '-');
}

[[nodiscard]] auto to_lower(const char c) -> char
{
    return ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
}

} // anonymous namespace

Sound_tab::Sound_tab(const std::string_view synth_name, Random& math_random, Sound_renderer& renderer, Sound_preview& preview)
    : m_math_random{math_random}
    , m_renderer   {renderer}
    , m_preview    {preview}
    , m_synth      {erhe::bfxr::make_synth(synth_name)}
{
    ERHE_VERIFY(m_synth);
    const std::string template_name = m_synth->create_random_template(m_math_random);
    const Params      params        = m_synth->get_params();
    insert_sound(template_name, params);
}

auto Sound_tab::get_synth() const -> const Synth&
{
    return *m_synth;
}

auto Sound_tab::get_sounds() const -> const std::vector<Sound_entry>&
{
    return m_sounds;
}

auto Sound_tab::get_selected_index() const -> int
{
    return m_selected_index;
}

auto Sound_tab::get_selected_sound() const -> const Sound_entry*
{
    return (m_selected_index >= 0) ? &m_sounds[static_cast<std::size_t>(m_selected_index)] : nullptr;
}

auto Sound_tab::is_create_new_sound() const -> bool
{
    return m_create_new_sound;
}

auto Sound_tab::is_play_on_change() const -> bool
{
    return m_play_on_change;
}

auto Sound_tab::get_silhouette() const -> const std::vector<double>&
{
    return m_silhouette;
}

auto Sound_tab::get_samples() const -> const std::shared_ptr<const std::vector<float>>&
{
    return m_samples;
}

auto Sound_tab::is_rendering() const -> bool
{
    return m_is_rendering;
}

auto Sound_tab::is_sound_current() const -> bool
{
    return m_is_sound_current;
}

auto Sound_tab::get_mix_sources() const -> const std::vector<std::optional<erhe::bfxr::Mix_source>>&
{
    return m_mix_sources;
}

auto Sound_tab::get_mix_synth() const -> const erhe::bfxr::IMix_synth*
{
    return m_synth->get_mix_synth();
}

auto Sound_tab::take_scroll_to_selected() -> bool
{
    return std::exchange(m_scroll_to_selected, false);
}

void Sound_tab::change_param(const std::string_view name, const Parameter_value& value)
{
    preview_param(name, value);
    commit_params();
}

void Sound_tab::preview_param(const std::string_view name, const Parameter_value& value)
{
    m_synth->set_param(name, value, Locks::ignore);
    m_is_sound_current = false;
    if (name == "sources") {
        read_mix_sources();
    }
}

// parameter_changed()
void Sound_tab::commit_params()
{
    if (m_selected_index < 0) {
        const Params params = m_synth->get_params();
        add_sound(c_default_name, params);
        return;
    }
    store_params();
    finish_change();
}

// PhraseEditor.edit(): an explicit edit passes the locks, which are for generation
void Sound_tab::edit_synth(const std::initializer_list<std::string_view> unlocked, const std::function<void(Synth&, Random&)>& edit)
{
    const Locked_params locks = m_synth->get_locked_params();
    for (const std::string_view name : unlocked) {
        m_synth->set_locked_param(name, false);
    }
    edit(*m_synth, m_math_random);
    m_synth->set_locked_params(locks);
    m_is_sound_current = false;
    read_mix_sources();
    commit_params();
}

auto Sound_tab::click_template(const std::string_view generator) -> bool
{
    const std::vector<Template_definition>& templates = m_synth->get_definition().templates;
    const auto i = std::ranges::find(templates, generator, &Template_definition::generator);
    if ((i == templates.end()) || !m_synth->call_generator(generator, m_math_random)) {
        return false;
    }
    // A mutated sound is named after the one it comes from
    const Sound_entry* const selected = get_selected_sound();
    const std::string        name     = ((generator == "mutate_params") && (selected != nullptr)) ? selected->file.name : i->file_name;
    const Params             params   = m_synth->get_params();
    if (m_create_new_sound || (m_selected_index < 0)) {
        add_sound(name, params);
    } else {
        apply_params(params);
        store_params();
        m_scroll_to_selected = true;
        finish_change();
    }
    return true;
}

void Sound_tab::toggle_lock(const std::string_view name)
{
    const bool* const locked = m_synth->get_locked_params().find(name);
    m_synth->set_locked_param(name, (locked == nullptr) || !*locked);
}

// The first lock that has a button decides for all
void Sound_tab::toggle_all_locks()
{
    const Synth_definition& definition = m_synth->get_definition();
    const auto first = std::ranges::find_if(
        definition.parameters,
        [&definition](const Parameter_definition& info) {
            return std::ranges::find(definition.hide_params, info.name) == definition.hide_params.end();
        }
    );
    ERHE_VERIFY(first != definition.parameters.end());
    const bool          is_locked = !m_synth->locked_param(first->name);
    const Locked_params locks     = m_synth->get_locked_params();
    for (const Locked_params::Entry& entry : locks) {
        m_synth->set_locked_param(entry.name, is_locked);
    }
}

void Sound_tab::toggle_create_new_sound()
{
    m_create_new_sound = !m_create_new_sound;
}

void Sound_tab::toggle_play_on_change()
{
    m_play_on_change = !m_play_on_change;
}

void Sound_tab::select(const int index)
{
    const Sound_entry& entry = get_entry(index);
    if (index == m_selected_index) {
        return;
    }
    m_selected_index = index;
    apply_params(entry.file.current);
    finish_change();
}

auto Sound_tab::rename(const int index, const std::string_view desired_name) -> const std::string&
{
    std::string& name = get_entry(index).file.name;
    // Names from a file can hold characters that a new name cannot
    if (name != desired_name) {
        name = find_unique_name(desired_name, index);
    }
    return name;
}

void Sound_tab::remove(const int index)
{
    static_cast<void>(get_entry(index));
    m_sounds.erase(m_sounds.begin() + index);
    m_scroll_to_selected = true;
    if (index < m_selected_index) {
        --m_selected_index; // the same sound, one place up
        return;
    }
    if (index > m_selected_index) {
        return;
    }
    m_selected_index = m_sounds.empty() ? -1 : std::max(index - 1, 0);
    if (m_selected_index >= 0) {
        apply_params(get_entry(m_selected_index).file.current);
        finish_change();
    } else {
        m_is_play_wanted = false;
    }
}

void Sound_tab::clear()
{
    m_sounds.clear();
    m_selected_index = -1;
    m_is_play_wanted = false;
}

void Sound_tab::duplicate()
{
    const Sound_entry* const selected = get_selected_sound();
    const Params             params   = (selected != nullptr) ? selected->file.current : m_synth->get_params();
    const std::string        name     = find_unique_name((selected != nullptr) ? std::string_view{selected->file.name} : c_default_name, -1);
    ++m_selected_index;
    m_sounds.insert(
        m_sounds.begin() + m_selected_index,
        Sound_entry{.file = Sound_file{.name = name, .current = params, .saved = params}}
    );
    m_scroll_to_selected = true;
}

void Sound_tab::apply()
{
    if (m_selected_index < 0) {
        return;
    }
    Sound_entry& entry = get_entry(m_selected_index);
    entry.file.saved  = entry.file.current;
    entry.is_modified = false;
}

void Sound_tab::revert()
{
    if ((m_selected_index < 0) || !get_entry(m_selected_index).is_modified) {
        return;
    }
    Sound_entry& entry = get_entry(m_selected_index);
    apply_params(entry.file.saved);
    entry.file.current = entry.file.saved;
    entry.is_modified  = false;
    // The page renders nothing here with "Play on change" off
    if (m_play_on_change) {
        play();
    }
}

void Sound_tab::play()
{
    render();
    play_rendered();
}

void Sound_tab::stop()
{
    m_is_play_wanted = false;
    m_preview.stop(*m_synth);
}

void Sound_tab::insert_sound(const std::string_view desired_name, const Params& params)
{
    apply_params(params);
    const Params& applied = m_synth->get_params();
    m_sounds.push_back(
        Sound_entry{.file = Sound_file{.name = find_unique_name(desired_name, -1), .current = applied, .saved = applied}}
    );
    m_selected_index     = static_cast<int>(m_sounds.size()) - 1;
    m_scroll_to_selected = true;
}

void Sound_tab::add_sound(const std::string_view desired_name, const Params& params)
{
    insert_sound(desired_name, params);
    finish_change();
}

// load_serialized_collection() for one tab
void Sound_tab::replace(const Synth_collection& record)
{
    m_is_play_wanted = false;
    m_sounds.clear();
    m_sounds.reserve(record.files.size());
    for (const Sound_file& file : record.files) {
        m_sounds.push_back(Sound_entry{.file = file, .is_modified = !(file.current == file.saved)});
    }
    m_selected_index     = record.selected_file_index;
    m_create_new_sound   = record.create_new_sound;
    m_play_on_change     = record.play_on_change;
    m_scroll_to_selected = true;

    // An older file has no locks for newer parameters; those keep the lock they have
    Locked_params locks = m_synth->get_locked_params();
    for (const Locked_params::Entry& entry : record.locked_params) {
        locks.set(entry.name, entry.value);
    }
    m_synth->set_locked_params(std::move(locks));

    if (m_selected_index >= 0) {
        stop();
        apply_params(get_entry(m_selected_index).file.current);
    }
}

void Sound_tab::show()
{
    m_scroll_to_selected = true;
    if (m_selected_index < 0) {
        return;
    }
    if (!m_is_sound_current) {
        render();
    } else if (m_is_rendering) {
        m_renderer.move_to_front(m_synth->get_name());
    }
}

void Sound_tab::leave()
{
    m_is_play_wanted = false;
    if (m_synth->get_definition().loop_preview) {
        stop();
    }
}

void Sound_tab::play_rendered()
{
    if (m_is_rendering) {
        m_is_play_wanted = true;
    } else {
        m_preview.play(*m_synth, m_samples);
    }
}

void Sound_tab::finish_render(Render_result&& result)
{
    m_samples      = std::move(result.samples);
    m_silhouette   = std::move(result.silhouette);
    m_is_rendering = false;
    if (std::exchange(m_is_play_wanted, false)) {
        m_preview.play(*m_synth, m_samples);
    }
}

auto Sound_tab::to_record() const -> Synth_collection
{
    Synth_collection record;
    record.synth_type = m_synth->get_name();
    record.files.reserve(m_sounds.size());
    for (const Sound_entry& entry : m_sounds) {
        record.files.push_back(entry.file);
    }
    record.selected_file_index = m_selected_index;
    record.create_new_sound    = m_create_new_sound;
    record.play_on_change      = m_play_on_change;
    record.locked_params       = m_synth->get_locked_params();
    return record;
}

// find_unique_filename()
auto Sound_tab::find_unique_name(const std::string_view desired_name, const int ignore_index) const -> std::string
{
    std::string name;
    std::ranges::copy_if(desired_name, std::back_inserter(name), is_name_character);
    if (name.empty()) {
        name = c_default_name;
    }

    const auto is_used = [this, ignore_index](const auto& is_same) -> bool {
        for (std::size_t i = 0; i < m_sounds.size(); ++i) {
            if ((static_cast<int>(i) != ignore_index) && is_same(m_sounds[i].file.name)) {
                return true;
            }
        }
        return false;
    };
    if (!is_used([&name](const std::string& other) { return other == name; })) {
        return name;
    }

    // Another number at the end; here upper and lower case are the same
    while (!name.empty() && is_digit(name.back())) {
        name.pop_back();
    }
    if (name.empty()) {
        name = c_default_name;
    }
    std::string numbered = name;
    const auto is_numbered = [&numbered](const std::string& other) -> bool {
        return std::ranges::equal(other, numbered, {}, to_lower, to_lower);
    };
    for (int suffix = 1; is_used(is_numbered); ++suffix) {
        numbered = fmt::format("{}{}", name, suffix);
    }
    return numbered;
}

auto Sound_tab::get_entry(const int index) -> Sound_entry&
{
    ERHE_VERIFY((index >= 0) && (static_cast<std::size_t>(index) < m_sounds.size()));
    return m_sounds[static_cast<std::size_t>(index)];
}

void Sound_tab::apply_params(const Params& params)
{
    m_synth->apply_params(params, Locks::ignore);
    m_is_sound_current = false;
    read_mix_sources();
}

// Parses text, so it is done where the sources can have changed, and not by the drawing or by a drag of a slider
void Sound_tab::read_mix_sources()
{
    erhe::bfxr::IMix_synth* const mix_synth = m_synth->get_mix_synth();
    if (mix_synth != nullptr) {
        m_mix_sources = mix_synth->get_sources();
    }
}

void Sound_tab::store_params()
{
    Sound_entry& entry = get_entry(m_selected_index);
    entry.file.current = m_synth->get_params();
    entry.is_modified  = !(entry.file.current == entry.file.saved);
}

// generate_sound() stops the sound that it replaces
void Sound_tab::render()
{
    stop();
    m_renderer.submit(
        Render_request{
            .synth_name  = m_synth->get_name(),
            .params      = m_synth->get_params(),
            .random_seed = static_cast<std::uint32_t>(m_math_random() * 4294967296.0)
        }
    );
    m_is_rendering     = true;
    m_is_sound_current = true;
}

void Sound_tab::finish_change()
{
    render();
    if (m_play_on_change) {
        play_rendered();
    }
}

} // namespace bfxr
