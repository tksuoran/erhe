#include "commands.hpp"
#include "audio_output.hpp"
#include "bfxr_log.hpp"
#include "collection.hpp"
#include "file_commands.hpp"

#include "erhe_window/window.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace bfxr {

namespace {

constexpr std::string_view c_randomize = "randomize_params";
constexpr std::string_view c_mutate    = "mutate_params";

}

Commands::Commands(Collection_model& model, Audio_output& audio_output, File_commands& file_commands, erhe::window::Context_window& context_window)
    : m_model         {model}
    , m_audio_output  {audio_output}
    , m_file_commands {file_commands}
    , m_context_window{context_window}
    , m_file_dialog   {context_window}
{
}

void Commands::play()
{
    m_model.get_active_tab().play();
}

void Commands::stop()
{
    m_model.get_active_tab().stop();
    m_audio_output.stop(); // the sound of a tab that was left
}

void Commands::mix_sound()
{
    m_model.mix_sound();
}

void Commands::copy()
{
    const std::optional<std::string> text = m_model.save_sound();
    if (!text.has_value()) {
        return;
    }
    ImGui::SetClipboardText(text->c_str());
    m_file_commands.set_status(fmt::format("Copied {}", m_model.get_active_tab().get_selected_sound()->file.name));
}

void Commands::paste()
{
    const char* const      clipboard = ImGui::GetClipboardText();
    const std::string_view text      = (clipboard != nullptr) ? std::string_view{clipboard} : std::string_view{};
    if (text.empty()) {
        m_file_commands.set_status("The clipboard has no text to paste");
        return;
    }
    std::string error;
    if (!m_model.open_sound(text, error)) {
        m_file_commands.set_status(fmt::format("The clipboard does not hold a sound ({})", error));
        return;
    }
    m_file_commands.set_status(fmt::format("Pasted {}", m_model.get_active_tab().get_selected_sound()->file.name));
}

void Commands::save_sound()
{
    std::optional<std::string> text = m_model.save_sound();
    if (!text.has_value() || !is_dialog_free()) {
        return;
    }
    m_text_to_save = std::move(text.value());
    m_file_dialog.show(File_dialog_type::save_sound, m_model.get_active_tab().get_selected_sound()->file.name);
}

void Commands::save_collection()
{
    if (!is_dialog_free()) {
        return;
    }
    m_text_to_save = m_model.save_collection();
    m_file_dialog.show(File_dialog_type::save_collection, "collection");
}

void Commands::open_data()
{
    if (is_dialog_free()) {
        m_file_dialog.show(File_dialog_type::open, {});
    }
}

void Commands::duplicate()
{
    m_model.get_active_tab().duplicate();
}

void Commands::revert()
{
    m_model.get_active_tab().revert();
}

void Commands::randomize()
{
    m_model.get_active_tab().click_template(c_randomize);
}

void Commands::mutate()
{
    if (can_mutate()) {
        m_model.get_active_tab().click_template(c_mutate);
    }
}

void Commands::toggle_all_locks()
{
    m_model.get_active_tab().toggle_all_locks();
}

// As the close button of the window
void Commands::exit()
{
    log_files->info("Exit");
    m_context_window.inject_input_event(
        erhe::window::Input_event{
            .type         = erhe::window::Input_event_type::window_close_event,
            .timestamp_ns = 0,
            .u            = {.dummy = false}
        }
    );
}

auto Commands::has_selected_sound() const -> bool
{
    return m_model.get_active_tab().get_selected_sound() != nullptr;
}

auto Commands::is_loop() const -> bool
{
    return m_model.get_active_tab().get_synth().get_definition().loop_preview;
}

// Asked each frame: the thread of the sound device ends a sound, and there is no notification of it
auto Commands::can_stop() const -> bool
{
    return m_model.get_active_tab().is_rendering() || m_audio_output.get_playback_state().is_playing;
}

auto Commands::can_mix_sound() const -> bool
{
    return m_model.get_active_tab().get_synth().get_name() != "Mixr";
}

auto Commands::can_revert() const -> bool
{
    const Sound_entry* const selected = m_model.get_active_tab().get_selected_sound();
    return (selected != nullptr) && selected->is_modified;
}

auto Commands::can_randomize() const -> bool
{
    return has_template(c_randomize);
}

auto Commands::can_mutate() const -> bool
{
    return has_selected_sound() && has_template(c_mutate);
}

void Commands::take_dialog_answer()
{
    const std::optional<File_dialog_answer> answer = m_file_dialog.take_answer();
    if (!answer.has_value()) {
        return;
    }
    const std::string text = std::exchange(m_text_to_save, {});
    if (!answer->error.empty()) {
        log_files->error("No file dialog: {}", answer->error);
        m_file_commands.set_status(fmt::format("The system could not show a file dialog ({})", answer->error));
    } else if (answer->path.empty()) {
        log_files->info("The file dialog was cancelled");
    } else if (answer->type == File_dialog_type::open) {
        m_file_commands.open_path(answer->path);
    } else {
        m_file_commands.save_chosen_path(answer->path, get_extension(answer->type), text);
    }
}

auto Commands::get_file_dialog() -> File_dialog&
{
    return m_file_dialog;
}

auto Commands::has_template(const std::string_view generator) const -> bool
{
    const std::vector<erhe::bfxr::Template_definition>& templates = m_model.get_active_tab().get_synth().get_definition().templates;
    return std::ranges::find(templates, generator, &erhe::bfxr::Template_definition::generator) != templates.end();
}

auto Commands::is_dialog_free() -> bool
{
    if (!m_file_dialog.get_request().has_value()) {
        return true;
    }
    m_file_commands.set_status("A file dialog is open already");
    return false;
}

} // namespace bfxr
