#include "about_dialog.hpp"
#include "shortcuts.hpp"

#include "erhe_bfxr/embedded_data.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_version/version.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>

namespace bfxr {

namespace {

constexpr const char* c_title = "About Bfxr##dialog";

class Shortcut
{
public:
    std::string_view keys;
    std::string_view text;
};

constexpr std::array<Shortcut, 10> c_shortcuts{
    Shortcut{"Space / Enter",      "Play currently selected sound"},
    Shortcut{ERHE_BFXR_CTRL "O",   "Open .bfxr/.bcol file from disk"},
    Shortcut{ERHE_BFXR_CTRL "S",   "Save current sound as .bfxr file"},
    Shortcut{ERHE_BFXR_CTRL "C",   "Copy current sound"},
    Shortcut{ERHE_BFXR_CTRL "V",   "Paste current sound"},
    Shortcut{"L",                  "Lock/unlock all parameters"},
    Shortcut{"R",                  "Randomize all parameters"},
    Shortcut{"M",                  "Mutate current sound"},
    Shortcut{"F1",                 "Show this window"},
    Shortcut{"Arrow keys",         "Go to a button or slider, which Space and Enter then press"}
};

// LICENSE, and LICENSE-Footsteppr when the library has it
[[nodiscard]] auto get_license() -> std::string
{
    std::string text;
    for (const erhe::bfxr::Embedded_file& file : erhe::bfxr::get_embedded_files()) {
        if (file.name.starts_with("../LICENSE")) {
            text += text.empty() ? "" : "\n";
            text += file.data;
        }
    }
    ERHE_VERIFY(!text.empty());
    return text;
}

void draw_paragraph(const std::string_view text)
{
    ImGui::PushTextWrapPos(0.0f);
    erhe::imgui::recorded_text(text);
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
}

void draw_link(const char* const label, const char* const url)
{
    ImGui::Bullet();
    ImGui::TextLinkOpenURL(label, url);
    ImGui::SetItemTooltip("%s", url);
}

void draw_about()
{
    static const std::string version_line = erhe::version::get_version_line("bfxr");
    draw_paragraph("Make sound effects for your games!");
    draw_paragraph(version_line);
    draw_paragraph("Bfxr is an open-source tool based on DrPetter's sfxr, written by your friendly neighbourhood increpare. This program is a port of bfxr2 to C++.");
#if defined(ERHE_BFXR_FOOTSTEPPR)
    draw_paragraph("Footsteppr is a port of obiwannabe's footstep generator, originally written in puredata.");
#endif
    draw_link("increpare",                     "https://increpare.com/");
    draw_link("bfxr2, the source of the port", "https://github.com/increpare/bfxr2");
    draw_link("Where bfxr came from",          "https://github.com/increpare/bfxr2?tab=readme-ov-file#archaeology");
    draw_link("sfxr",                          "https://www.drpetter.se/project_sfxr.html");
#if defined(ERHE_BFXR_FOOTSTEPPR)
    draw_link("obiwannabe",                    "https://obiwannabe.co.uk/");
#endif
}

void draw_shortcuts()
{
    if (!ImGui::BeginTable("shortcuts", 2)) {
        return;
    }
    ImGui::TableSetupColumn("keys", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("text", ImGuiTableColumnFlags_WidthStretch);
    for (const Shortcut& shortcut : c_shortcuts) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        erhe::imgui::recorded_text(shortcut.keys);
        ImGui::TableNextColumn();
        draw_paragraph(shortcut.text);
    }
    ImGui::EndTable();
}

void draw_credits()
{
    draw_paragraph("Bfxr2, its synths, presets and texts: Stephen Lavelle (increpare). MIT, see Licence.");
    draw_paragraph("sfxr, on which Bfxr is based: DrPetter.");
    draw_paragraph("as3sfxr, the port of sfxr from which Bfxr was made: Tom Vian. The synth Bfxr has modified code of its SfxrSynth, Copyright 2010 Thomas Vian, Apache License 2.0.");
    draw_paragraph("Pink noise: bfxr2 names http://www.firstpr.com.au/dsp/pink-noise/#Filtering as a source. Its synths make no pink noise now.");
#if defined(ERHE_BFXR_FOOTSTEPPR)
    draw_paragraph("The footstep patches of Footsteppr: Andy Farnell (obiwannabe). Bfxr2 gives no licence for them besides its own.");
    draw_paragraph("Parts of the PureData objects of Footsteppr: Pure Data by Miller Puckette and others. Standard Improved BSD License (BSD 3-clause), see Licence.");
#endif
    draw_paragraph("The waveforms of the AKWF collection: Adventure Kid, converted by Brad Roy. CC0 1.0.");
}

} // anonymous namespace

void About_dialog::open()
{
    m_is_open_wanted = true;
}

void About_dialog::draw()
{
    if (m_is_open_wanted) {
        ImGui::OpenPopup(c_title);
        m_is_open_wanted = false;
    }
    const ImGuiViewport& viewport = *ImGui::GetMainViewport();
    const float          em       = ImGui::GetFontSize();
    const ImVec2         size     {std::min(36.0f * em, viewport.WorkSize.x - em), std::min(26.0f * em, viewport.WorkSize.y - em)};
    ImGui::SetNextWindowPos (viewport.GetCenter(), ImGuiCond_Always, ImVec2{0.5f, 0.5f});
    ImGui::SetNextWindowSize(size);
    const float padding = std::round(0.6f * em);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{padding, padding});
    const bool is_open = ImGui::BeginPopupModal(c_title, nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar();
    if (!is_open) {
        return;
    }
    const float content_height = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing();
    if (ImGui::BeginChild("##content", ImVec2{0.0f, content_height})) {
        if (ImGui::BeginTabBar("##pages")) {
            const auto draw_page = [](const char* const label, void (*draw_content)()) -> void {
                const bool is_shown = ImGui::BeginTabItem(label);
                erhe::imgui::set_item_debug_label(label); // ImGui reports a tab without its label
                if (is_shown) {
                    if (ImGui::BeginChild("##page")) { // the tabs stay when it scrolls
                        ImGui::Spacing();
                        draw_content();
                    }
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }
            };
            draw_page("About",     draw_about);
            draw_page("Shortcuts", draw_shortcuts);
            draw_page("Credits",   draw_credits);
            draw_page("Licence",   []() -> void {
                static const std::string license = get_license();
                draw_paragraph(license);
            });
            ImGui::EndTabBar();
        }
    }
    ImGui::EndChild();
    // Without the keyboard cursor, which a mouse click hides, ImGui gives Space and Enter to no item
    const bool is_confirmed = !ImGui::GetIO().NavVisible && (
        ImGui::IsKeyPressed(ImGuiKey_Space,       false) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter,       false) ||
        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)
    );
    if (ImGui::Button("Close") || is_confirmed || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    ImGui::EndPopup();
}

} // namespace bfxr
