#pragma once

#include "erhe_window/window_configuration.hpp"

#include <string>

namespace editor {

// startup_commands_path selects the JSON startup script run after init (the
// scene-setup commands). Overridable from the command line (--commands); defaults
// to the standard config/editor/commands.json.
//
// It makes a scene with a camera and one white directional light; c_default_scene_commands_path builds the default
// scene with its lights, floor and solids (Operations window "Add Default Scene", --commands).
inline constexpr const char* c_default_scene_commands_path = "config/editor/commands_default_scene.json";

// startup_scene_path, when non-empty, loads a saved scene file (.glb / .gltf)
// on startup instead of running the procedural startup script.
// Overridable from the command line (--scene).
//
// no_startup_scene, when true, starts with an empty scene (a default camera and
// its viewport, nothing else): neither the procedural default scene nor any
// scene is loaded. Overridable from the command line
// (--no-scene) and takes precedence over startup_scene_path.
//
// force_post_processing_off, when true, disables viewport post processing for
// the whole session regardless of editor_settings.json (--no-post-processing).
// The stored setting is NOT modified - remove the flag to get it back.
//
// fix_gltf_spot_lights, when true, fixes up spot lights of every glTF asset
// loaded in this session (--fix-spot-lights): full color value,
// intensity 1000, and an inner cone half as wide as the outer one. Source files are not modified.
//
// benchmark_path, when non-empty, runs the benchmark file (--benchmark): a
// timedemo run that logs its result, writes logs/benchmark_<name>.json and
// exits (doc/plans/quest_performance.md "Benchmark mode").
//
// headset_culling, disabled_for_session draws the headset's color passes
// unculled for the session (--no-headset-culling; App_settings::
// headset_culling_session), so a benchmark run can compare against the
// culled draws without a rebuild.
enum class Headset_culling : unsigned int {
    enabled = 0,
    disabled_for_session
};

// shader_analytics_default, offline_compilers: every program the editor
// builds is analyzed in the background (desktop default,
// doc/editor/shader_analytics.md); none: analytics only from
// --shader-analytics (Android default, --no-shader-analytics).
enum class Shader_analytics_default : unsigned int {
    offline_compilers = 0,
    none
};

// mcp_server_start, disabled: no MCP server and no open port, as for a packaged editor without --mcp.
enum class Mcp_server_start : unsigned int {
    enabled = 0,
    disabled
};

// window_mode, headless: no window and no display (--headless).
void run_editor(
    const std::string& startup_commands_path     = "config/editor/commands.json",
    const std::string& startup_scene_path        = "",
    bool               no_startup_scene          = false,
    bool               force_post_processing_off = false,
    bool               fix_gltf_spot_lights      = false,
    const std::string& benchmark_path            = "",
    Headset_culling    headset_culling           = Headset_culling::enabled,
    const std::string& shader_variant_browser_directory = "",
    const std::string& shader_analytics_directory       = "",
    Shader_analytics_default shader_analytics_default   = Shader_analytics_default::none,
    erhe::window::Window_mode window_mode                = erhe::window::Window_mode::windowed,
    Mcp_server_start   mcp_server_start          = Mcp_server_start::enabled
);

}
