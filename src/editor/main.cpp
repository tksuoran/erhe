#include "ai_driver.hpp"
#include "crash_handler.hpp"
#include "editor.hpp"

#include "erhe_codegen/config_persistence.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_log/log.hpp"
#include "erhe_version/version.hpp"
#include "erhe_window/start_failure.hpp"

#include <cxxopts.hpp>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <string_view>

#if defined(ERHE_WINDOW_LIBRARY_SDL)
#   include <SDL3/SDL_main.h>
#endif

#if defined(ERHE_OS_ANDROID)
#   include <SDL3/SDL_system.h>
#   include <unistd.h>
#endif

auto main(int argc, char** argv) -> int
{
    // Install before anything else so a fatal abort() (e.g. OpenNL's nl_assert
    // during a Geogram remesh) writes a minidump and exits instead of hanging on
    // a modal Abort / Retry / Ignore dialog.
    editor::install_crash_handler();

    // An AI-driven run writes no configuration file (doc/agents/editor_runs.md):
    // config files are read as usual but never written, so an agent run leaves
    // the tracked config/ tree and the user's own settings untouched.
    if (editor::is_ai_driver()) {
        erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_only);
    }

    // Command-line options.
    //   --commands overrides the startup script that sets up the scene (e.g.
    //     --commands config/editor/commands_cuboctahedron.json loads a single-mesh
    //     debug scene, and config/editor/commands_default_scene.json the default scene
    //     with its lights, floor and solids). Without it the scene has
    //     a camera and one white directional light.
    //   --scene loads a saved scene file (.glb / .gltf) on startup instead of
    //     building a scene procedurally, e.g.
    //     --scene "res/editor/scenes/Default Scene.glb".
    //   --no-scene starts with an empty scene (a default camera and its viewport,
    //     nothing else): no procedural default scene and no scene load (takes
    //     precedence over --scene).
    //   --fix-spot-lights fixes up spot lights of every loaded glTF asset (broken
    //     exporter workaround): full color value, intensity 1000, and
    //     an inner cone half as wide as the outer one. Source files are not modified.
    //   --benchmark runs a benchmark file (e.g. config/editor/benchmark_orbit.json):
    //     a timedemo run that logs "Benchmark result <name>: ...", writes
    //     logs/benchmark_<name>.json and exits
    //     (doc/plans/quest_performance.md "Benchmark mode").
    //   --no-headset-culling draws the headset's color passes unculled for the
    //     session (an A/B against the culled draws; doc/plans/culling.md
    //     "Headset passes").
    //   --headless runs without a window and without a display, rendering to an
    //     emulated swapchain (doc/agents/editor_runs.md "Headless runs").
    //   --mcp starts the MCP server of a packaged editor, which has none without
    //     it; an editor of a clone always has one (doc/agents/editor_runs.md).
    // Unknown options are ignored (the OS / launcher may append its own), and any
    // parse error falls back to the defaults rather than failing to start.
    std::string startup_commands_path{};
    std::string startup_scene_path{};
    bool        no_startup_scene{false};
    bool        no_post_processing{false};
    bool        fix_spot_lights{false};
    bool        is_mcp_requested{false};
    std::string benchmark_path{};
    std::string shader_variant_browser_directory{};
    std::string shader_analytics_directory{};
#if defined(ERHE_OS_ANDROID)
    editor::Shader_analytics_default shader_analytics_default{editor::Shader_analytics_default::none};
#else
    editor::Shader_analytics_default shader_analytics_default{editor::Shader_analytics_default::offline_compilers};
#endif
    editor::Headset_culling headset_culling{editor::Headset_culling::enabled};
    erhe::window::Window_mode window_mode{erhe::window::Window_mode::windowed};
    try {
        cxxopts::Options options{"editor", "erhe editor"};
        options.add_options()
            ("commands", "Startup commands script (scene setup) JSON path; the default one makes a scene with one light and nothing else, config/editor/commands_default_scene.json one with lights, a floor and solids", cxxopts::value<std::string>()->default_value("config/editor/commands.json"))
            ("scene",    "Scene file (.glb / .gltf / .erhe_prepared) to load on startup instead of building the default scene", cxxopts::value<std::string>()->default_value(""))
            ("headless", "Run without a window and without a display (Vulkan and Metal); no configuration file is written")
            ("mcp", "Start the MCP server, through which programs of this computer drive the editor (an editor started from a clone of the repository always does)")
            ("no-scene", "Start with an empty scene (default camera only): no procedural default scene and no scene load (overrides --scene)")
            ("no-post-processing", "Force viewport post processing off for this session, overriding editor_settings.json (the stored setting is not modified)")
            ("benchmark", "Benchmark file (JSON): run it, log the result, write logs/benchmark_<name>.json and exit", cxxopts::value<std::string>()->default_value(""))
            ("shader-variant-browser", "Record every shader program compiled in this session into an HTML shader variant browser in this directory (index.html; SPIR-V before and after optimization). Every program the session uses is recorded, cached programs from their spirv_cache/ records; earlier results in the directory are removed", cxxopts::value<std::string>()->default_value(""))
            ("shader-analytics", "Load the shader analytics of this shader variant browser directory (variants/manifest.json and analytics.js of scripts/shader_analytics.py) for the shader cost overdraw mode, in addition to the background analysis", cxxopts::value<std::string>()->default_value(""))
            ("no-shader-analytics", "Do not analyze the programs the editor builds with the Mali / PowerVR offline compilers in background tasks (the Android behavior); --shader-analytics still loads")
            ("no-headset-culling", "Draw the headset's color passes unculled for this session (A/B against the culled draws)")
            ("fix-spot-lights", "Fix up spot lights when loading glTF assets: full color value, intensity 1000, doubled outer cone angle, inner cone angle taken from the original outer cone angle")
            ("version",  "Print the version")
            ("h,help",   "Print usage");
        options.allow_unrecognised_options();
        const cxxopts::ParseResult result = options.parse(argc, argv);
        if (result.count("help") != 0) {
            std::printf("%s\n", options.help().c_str());
            return 0;
        }
        if (result.count("version") != 0) {
            std::printf("%s\n", erhe::version::get_version_line("editor").c_str());
            return 0;
        }
        if (result.count("commands") != 0) {
            startup_commands_path = result["commands"].as<std::string>();
        }
        startup_scene_path    = result["scene"].as<std::string>();
        no_startup_scene      = (result.count("no-scene") != 0);
        no_post_processing    = (result.count("no-post-processing") != 0);
        fix_spot_lights       = (result.count("fix-spot-lights") != 0);
        is_mcp_requested      = (result.count("mcp") != 0);
        benchmark_path                   = result["benchmark"].as<std::string>();
        shader_variant_browser_directory = result["shader-variant-browser"].as<std::string>();
        shader_analytics_directory       = result["shader-analytics"].as<std::string>();
        if (result.count("no-shader-analytics") != 0) {
            shader_analytics_default = editor::Shader_analytics_default::none;
        }
        headset_culling       = (result.count("no-headset-culling") != 0)
            ? editor::Headset_culling::disabled_for_session
            : editor::Headset_culling::enabled;
        if (result.count("headless") != 0) {
            window_mode = erhe::window::Window_mode::headless;
            erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_only);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "The command line is not read further: %s\n", e.what()); // the log is not open yet
    }

#if defined(ERHE_OS_ANDROID)
    // Android starts the process at cwd "/", which is read-only and outside
    // the app sandbox. Move to internal storage so relative writes
    // (spirv_cache/, generated configs) land under /data/data/<pkg>/files/.
    if (const char* base = SDL_GetAndroidInternalStoragePath()) {
        ::chdir(base);
    }

    // The app's external files directory (/sdcard/Android/data/<pkg>/files,
    // where scene files and benchmark files are pushed with adb): Android
    // creates it, owned by the app, the first time the app asks for it. Ask
    // at startup, so after a clean install it exists before anything is
    // pushed - a directory adb creates first belongs to the shell user and
    // the editor cannot read the files in it.
    static_cast<void>(SDL_GetAndroidExternalStoragePath());

    // First-launch migration: copy every file listed in the bundled manifest
    // (config/* and res/editor/assets/*) from the APK to the writable cwd,
    // unless the destination already exists. config must be writable so
    // save_config writes from the Settings window round-trip correctly;
    // assets must be writable because this is an editor -- assets are
    // read/write and the asset browser enumerates them with std::filesystem,
    // which only sees the migrated real files (not APK assets). After this,
    // erhe::file::read tries the writable copy first (then falls back to APK
    // assets). The manifest is generated by stageErheAssets in
    // android-project/app/build.gradle.
    static constexpr std::string_view migrated_directories[] = {"config/", "res/editor/assets/"};
    static_cast<void>(erhe::file::migrate_android_assets_to_writable("erhe_migrate_manifest.txt", migrated_directories));
#endif
    if (erhe::file::enter_program_directories("editor") != erhe::file::Enter_result::entered) {
        if ((window_mode != erhe::window::Window_mode::headless) && !editor::is_automated_test_run()) {
            erhe::window::show_start_failure("erhe editor", erhe::file::get_enter_failure());
        }
        return EXIT_FAILURE;
    }
    if (window_mode != erhe::window::Window_mode::headless) {
        erhe::log::release_own_console();
    }
    const bool is_package = (erhe::file::get_resource_root_kind() == erhe::file::Resource_root_kind::package);
    const editor::Mcp_server_start mcp_server_start = (is_package && !is_mcp_requested)
        ? editor::Mcp_server_start::disabled
        : editor::Mcp_server_start::enabled;
    using erhe::file::Command_line_path_use;
    for (std::string* const path : {&startup_commands_path, &startup_scene_path, &benchmark_path, &shader_analytics_directory}) {
        *path = erhe::file::to_string(erhe::file::get_command_line_path(*path, Command_line_path_use::input));
    }
    shader_variant_browser_directory = erhe::file::to_string(erhe::file::get_command_line_path(shader_variant_browser_directory, Command_line_path_use::output));
    if (startup_commands_path.empty()) {
        startup_commands_path = "config/editor/commands.json";
    }
    editor::run_editor(
        startup_commands_path, startup_scene_path, no_startup_scene, no_post_processing, fix_spot_lights, benchmark_path, headset_culling,
        shader_variant_browser_directory, shader_analytics_directory, shader_analytics_default, window_mode, mcp_server_start
    );
    return 0;
}
