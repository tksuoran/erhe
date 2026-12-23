#pragma once

#include <nlohmann/json_fwd.hpp>

namespace erhe::imgui { class Imgui_host; }

namespace bfxr {

class Audio_output;
class Collection_model;
class File_commands;

// What the step "view" writes (doc/bfxr.md "Script"). The items are those of the last recorded frame.
[[nodiscard]] auto make_view_summary(
    const Collection_model&  model,
    const File_commands&     file_commands,
    const Audio_output&      audio_output,
    erhe::imgui::Imgui_host& imgui_host
) -> nlohmann::ordered_json;

} // namespace bfxr
