#pragma once

#include <string>

namespace erhe::window { class Context_window; }

namespace editor {

// AI-driven editor runs (see doc/agents/editor_runs.md): when an AI coding agent launches the
// editor it sets ERHE_AI_DRIVER=1. The run then behaves as an unattended
// diagnostic session rather than a user session:
//
// - error artifacts (device / validation errors, shader compile errors) go to
//   files under logs/ that the agent can read, instead of the clipboard (which
//   assumed a human pastes the prepared message into an AI chat)
// - the user state file (inventory / hotbar slots, per scene view selections)
//   is neither read nor written, so an agent run starts from the defaults and
//   leaves the user's own state untouched (Editor_settings_store)
// - no configuration file is written at all: main() sets
//   erhe::codegen::Config_persistence::read_only, which save_config() and the
//   ImGui layout .ini files honor, so an agent run leaves config/ untouched
[[nodiscard]] auto is_ai_driver() -> bool;

// ERHE_DETERMINISTIC_CLOCK=1: the editor clock advances a fixed step per frame
// instead of following the wall clock (doc/editor/editor.md "Clock"), so a
// driven run times ImGui, animation and simulation the same on every machine.
[[nodiscard]] auto is_deterministic_clock() -> bool;

// ERHE_DEFAULT_LAYOUT=1: no layout .ini and no window open state of the user is read
// or written; both are the committed defaults (doc/agents/editor_runs.md).
[[nodiscard]] auto is_default_layout() -> bool;

// ERHE_AUTOMATED_TEST=1: the run starts in automated test mode (doc/agents/editor_runs.md "Automated test mode").
[[nodiscard]] auto is_automated_test_run() -> bool;

enum class Automated_test_mode : unsigned int {
    off = 0,
    on
};

// Main thread. On: the window ignores the user's input and its title says so.
void set_automated_test_mode(erhe::window::Context_window& context_window, Automated_test_mode mode);

[[nodiscard]] auto get_automated_test_mode(const erhe::window::Context_window& context_window) -> Automated_test_mode;

// Sets the window title, marked while the mode is on.
void set_editor_window_title(erhe::window::Context_window& context_window, const std::string& title);

}
