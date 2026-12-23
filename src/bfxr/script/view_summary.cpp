#include "script/view_summary.hpp"

#include "audio_output.hpp"
#include "collection.hpp"
#include "file_commands.hpp"
#include "file_dialog.hpp"

#include "erhe_bfxr/decoder.hpp"
#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/scoped_imgui_context.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace bfxr {

namespace {

using Json = nlohmann::ordered_json;

[[nodiscard]] auto c_str(const Device_state state) -> const char*
{
    switch (state) {
        case Device_state::closed: return "closed";
        case Device_state::open:   return "open";
        case Device_state::failed: return "failed";
        default:                   return "?";
    }
}

[[nodiscard]] auto get_shown_text(const std::string_view label) -> std::string_view
{
    return label.substr(0, label.find("##"));
}

// As in a .bfxr file
[[nodiscard]] auto make_params_summary(const erhe::bfxr::Synth& synth) -> Json
{
    const std::string text = erhe::bfxr::serialize_sound(
        erhe::bfxr::Sound{
            .synth_type = synth.get_name(),
            .name       = {},
            .params     = synth.get_params()
        }
    );
    return Json::parse(text).at("params");
}

[[nodiscard]] auto make_tab_summary(const Sound_tab& tab) -> Json
{
    const erhe::bfxr::Synth& synth = tab.get_synth();
    Json sounds = Json::array();
    for (const Sound_entry& sound : tab.get_sounds()) {
        sounds.push_back(Json{{"name", sound.file.name}, {"is_modified", sound.is_modified}});
    }
    Json locked   = Json::array();
    Json disabled = Json::array();
    Json hidden   = Json::array();
    for (const erhe::bfxr::Parameter_definition& parameter : synth.get_definition().parameters) {
        if (synth.locked_param(parameter.name)) {
            locked.push_back(parameter.name);
        }
        if (synth.param_is_disabled(parameter.name)) {
            disabled.push_back(parameter.name);
        }
        if (synth.param_is_hidden(parameter.name)) {
            hidden.push_back(parameter.name);
        }
    }
    return Json{
        {"name",             synth.get_name()},
        {"display_name",     synth.get_definition().display_name},
        {"sounds",           std::move(sounds)},
        {"selected_index",   tab.get_selected_index()},
        {"create_new_sound", tab.is_create_new_sound()},
        {"play_on_change",   tab.is_play_on_change()},
        {"is_rendering",     tab.is_rendering()},
        {"is_sound_current", tab.is_sound_current()},
        {"sample_count",     (tab.get_samples() != nullptr) ? tab.get_samples()->size() : 0},
        {"silhouette_size",  tab.get_silhouette().size()},
        {"params",           make_params_summary(synth)},
        {"locked",           std::move(locked)},
        {"disabled",         std::move(disabled)},
        {"hidden",           std::move(hidden)}
    };
}

[[nodiscard]] auto make_items_summary(erhe::imgui::Imgui_host& imgui_host) -> Json
{
    const erhe::imgui::Scoped_imgui_context imgui_context{imgui_host};
    const erhe::imgui::Imgui_item_recorder& recorder = imgui_host.get_item_recorder();
    Json items = Json::array();
    for (const erhe::imgui::Item_record& record : recorder.get_records()) {
        const ImGuiWindow* const window = ImGui::FindWindowByID(record.window_id);
        const std::string_view   label  = get_shown_text(recorder.get_label(record));
        const std::string_view   panel  = (window != nullptr) ? get_shown_text(window->Name) : std::string_view{};
        if ((window == nullptr) || label.empty() || (label == panel)) { // ImGui records a window as an item of itself
            continue;
        }
        Json item{
            {"window",      panel},
            {"label",       label},
            {"is_visible",  (record.status_flags & ImGuiItemStatusFlags_Visible) != 0},
            {"is_disabled", (record.item_flags & ImGuiItemFlags_Disabled) != 0},
            {"rect",        {record.x0, record.y0, record.x1, record.y1}}
        };
        if ((record.status_flags & ImGuiItemStatusFlags_Checkable) != 0) {
            item["is_checked"] = (record.status_flags & ImGuiItemStatusFlags_Checked) != 0;
        }
        items.push_back(std::move(item));
    }
    return items;
}

// The child windows of the main window that the last frame has drawn; theirs are not panels
[[nodiscard]] auto make_panels_summary(const ImGuiContext& context) -> Json
{
    Json panels = Json::array();
    for (const ImGuiWindow* const window : context.Windows) {
        const std::string_view name = get_shown_text(window->Name);
        const bool             is_panel = (window->ParentWindow != nullptr) && (std::string_view{window->ParentWindow->Name} == "Bfxr");
        if (is_panel && window->Active && !window->Hidden && (name.size() < std::string_view{window->Name}.size()) && name.starts_with("Bfxr/")) {
            panels.push_back(Json{{"name", name}, {"rect", {window->Pos.x, window->Pos.y, window->Pos.x + window->Size.x, window->Pos.y + window->Size.y}}});
        }
    }
    return panels;
}

[[nodiscard]] auto make_dialog_summary(const File_dialog& file_dialog) -> Json
{
    const std::optional<File_dialog_request>& request = file_dialog.get_request();
    return request.has_value() ? Json{{"type", c_str(request->type)}, {"file_name", request->file_name}} : Json{};
}

// The item that Space and Enter press
[[nodiscard]] auto make_focused_item_summary(erhe::imgui::Imgui_host& imgui_host) -> Json
{
    const ImGuiContext& context = *imgui_host.get_imgui_context();
    if (!context.IO.NavVisible) {
        return Json{};
    }
    const erhe::imgui::Imgui_item_recorder& recorder = imgui_host.get_item_recorder();
    for (const erhe::imgui::Item_record& record : recorder.get_records()) {
        if (record.id == context.NavId) {
            return Json(get_shown_text(recorder.get_label(record)));
        }
    }
    return Json("");
}

}

auto find_item_record(erhe::imgui::Imgui_host& imgui_host, const std::string_view label, const std::string_view panel) -> const erhe::imgui::Item_record*
{
    const erhe::imgui::Scoped_imgui_context imgui_context{imgui_host};
    const erhe::imgui::Imgui_item_recorder& recorder = imgui_host.get_item_recorder();
    for (const erhe::imgui::Item_record& record : recorder.get_records()) {
        const ImGuiWindow* const window = ImGui::FindWindowByID(record.window_id);
        if ((window != nullptr) && (get_shown_text(window->Name) == panel) && (get_shown_text(recorder.get_label(record)) == label)) {
            return &record;
        }
    }
    return nullptr;
}

auto make_view_summary(
    const Collection_model&  model,
    const File_commands&     file_commands,
    const File_dialog&       file_dialog,
    const Audio_output&      audio_output,
    erhe::imgui::Imgui_host& imgui_host
) -> nlohmann::ordered_json
{
    Json tabs = Json::array();
    for (const std::unique_ptr<Sound_tab>& tab : model.get_tabs()) {
        tabs.push_back(make_tab_summary(*tab));
    }
    const ImGuiContext& imgui_context = *imgui_host.get_imgui_context();
    const ImGuiIO&      io            = imgui_context.IO;
    return Json{
        {"window_size",  {io.DisplaySize.x, io.DisplaySize.y}},
        {"status",       file_commands.get_status()},
        {"dialog",       make_dialog_summary(file_dialog)},
        {"focused_item", make_focused_item_summary(imgui_host)},
        {"device",       c_str(audio_output.get_device_state())},
        {"is_playing",   audio_output.get_playback_state().is_playing},
        {"play_count",   audio_output.get_play_count()},
        {"is_rendering", model.is_rendering()},
        {"active_tab",   model.get_active_tab().get_synth().get_name()},
        {"tabs",         std::move(tabs)},
        {"silhouette",   model.get_active_tab().get_silhouette()},
        {"panels",       make_panels_summary(imgui_context)},
        {"items",        make_items_summary(imgui_host)}
    };
}

} // namespace bfxr
