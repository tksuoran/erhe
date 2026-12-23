#pragma once

#include <nlohmann/json_fwd.hpp>

#include <string_view>

namespace erhe::imgui {
    class Imgui_host;
    class Item_record;
}

namespace bfxr {

class Audio_output;
class Collection_model;
class File_commands;
class File_dialog;

// What the step "view" writes (doc/bfxr.md "Script"). The items are those of the last recorded frame.
[[nodiscard]] auto make_view_summary(
    const Collection_model&  model,
    const File_commands&     file_commands,
    const File_dialog&       file_dialog,
    const Audio_output&      audio_output,
    erhe::imgui::Imgui_host& imgui_host
) -> nlohmann::ordered_json;

// An item of the last recorded frame by the names of the view; nullptr when there is none
[[nodiscard]] auto find_item_record(erhe::imgui::Imgui_host& imgui_host, std::string_view label, std::string_view panel) -> const erhe::imgui::Item_record*;

} // namespace bfxr
