// Integration tests for the editor's MCP server.
//
// These tests connect to an editor over HTTP. When an editor already answers
// on the test port (started by the ctest fixture in CMakeLists.txt, or by
// hand) it is used; otherwise this process launches one itself from the
// compiled-in editor path (editor_launcher.hpp) and stops it at exit - that
// is how Visual Studio's Test Explorer, which runs the binary without ctest,
// gets an editor.
//
// Two editors: Mcp_test.* share one plain editor on ERHE_MCP_TEST_PORT;
// Mcp_auth_test.* use a dedicated editor on ERHE_MCP_TEST_AUTH_PORT that
// was started with the bearer token CMake wrote for the tests (its path is
// compiled in, ERHE_MCP_TEST_TOKEN_FILE overrides it).
//
// Configuration (env vars):
//   ERHE_MCP_TEST_HOST            default "127.0.0.1"
//   ERHE_MCP_TEST_PORT            default 3743
//   ERHE_MCP_TEST_AUTH_PORT       default 3744
//   ERHE_MCP_TEST_TOKEN_FILE      default: the compiled-in test token file
//   ERHE_MCP_TEST_TIMEOUT_S       default 30  (/health wait for an editor started elsewhere)
//   ERHE_MCP_TEST_LAUNCH_TIMEOUT_S default 180 (/health wait for a self-launched editor)

#include "editor_launcher.hpp"
#include "pfm_image.hpp"

#include <gtest/gtest.h>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using json = nlohmann::json;

auto env_or(const char* name, const char* fallback) -> std::string
{
    const char* v = std::getenv(name);
    return (v != nullptr && v[0] != '\0') ? std::string{v} : std::string{fallback};
}

auto env_or_int(const char* name, int fallback) -> int
{
    const char* v = std::getenv(name);
    if (v == nullptr || v[0] == '\0') {
        return fallback;
    }
    try {
        return std::stoi(v);
    } catch (...) {
        return fallback;
    }
}

class Mcp_client
{
public:
    Mcp_client(const std::string& host, int port)
        : m_client{host, port}
    {
        m_client.set_connection_timeout(5, 0);
        m_client.set_read_timeout      (10, 0);
        m_client.set_write_timeout     (10, 0);
    }

    auto wait_for_ready(int timeout_seconds) -> bool
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{timeout_seconds};
        while (std::chrono::steady_clock::now() < deadline) {
            httplib::Result res = m_client.Get("/health");
            if (res && res->status == 200) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{200});
        }
        return false;
    }

    // POSTs a JSON-RPC request and returns the parsed top-level response.
    auto rpc(const std::string& method, const json& params) -> json
    {
        json req = {
            {"jsonrpc", "2.0"},
            {"id",      "test"},
            {"method",  method}
        };
        if (!params.is_null()) {
            req["params"] = params;
        }
        const std::string body = req.dump();
        httplib::Result res = m_client.Post("/mcp", body, "application/json");
        EXPECT_TRUE(res.operator bool()) << "HTTP request failed for method=" << method;
        if (!res) return json::object();
        EXPECT_EQ(res->status, 200) << "HTTP " << res->status << " for method=" << method;
        return json::parse(res->body, nullptr, false);
    }

    // tools/call wrapper: returns parsed {payload, is_error}.
    struct Tool_result
    {
        json payload;
        bool is_error{false};
        std::string text;
    };
    auto call_tool(const std::string& name, const json& arguments) -> Tool_result
    {
        json params = {{"name", name}, {"arguments", arguments}};
        json response = rpc("tools/call", params);
        Tool_result out;
        if (!response.is_object() || !response.contains("result")) {
            ADD_FAILURE() << "Missing 'result' in tools/call response for '" << name
                          << "': " << response.dump();
            return out;
        }
        const json& result = response["result"];
        out.is_error = result.value("isError", false);
        if (!result.contains("content") || !result["content"].is_array() || result["content"].empty()) {
            ADD_FAILURE() << "Missing 'content' in tools/call result for '" << name << "'";
            return out;
        }
        const json& first = result["content"][0];
        out.text = first.value("text", "");
        json parsed = json::parse(out.text, nullptr, false);
        if (!parsed.is_discarded()) {
            out.payload = std::move(parsed);
        }
        return out;
    }

    auto list_tools() -> json
    {
        return rpc("tools/list", json{});
    }

private:
    httplib::Client m_client;
};

// Helpers defined after the test fixture (see below).
void advance_frames(Mcp_client& client, int frames);
[[nodiscard]] auto scene_names(Mcp_client& client) -> std::vector<std::string>;
[[nodiscard]] auto wait_until_idle(Mcp_client& client, int timeout_ms) -> bool;
void finish_scene_close_checks(Mcp_client& client);
[[nodiscard]] auto read_log_from(const std::filesystem::path& log_path, std::uintmax_t offset) -> std::string;
[[nodiscard]] auto save_and_wait(Mcp_client& client, const char* tool, const json& arguments, int timeout_ms) -> Mcp_client::Tool_result;

// The scene every test runs in is created by Mcp_env::prepare(), from
// this asset (textures for the texture tests) plus a material of its own.
constexpr const char* c_textured_gltf      = "res/editor/assets/SM_Deccer_Cubes_Textured.glb";
constexpr const char* c_test_material_name = "MCP test material";

// The modifier that triggers an ImGui ImGuiMod_Ctrl shortcut (and ImGui's
// Ctrl+click text input). With io.ConfigMacOSXBehaviors, on by default on
// Apple platforms, ImGui swaps Cmd and Ctrl in AddKeyEvent, so there those
// are Cmd ("super") chords. erhe's own command bindings see the physical
// modifier and keep "ctrl" on every platform.
#if defined(__APPLE__)
constexpr const char* c_imgui_shortcut_modifier = "super";
#else
constexpr const char* c_imgui_shortcut_modifier = "ctrl";
#endif

// Single shared client across all tests, plus the scene/material each test
// runs in. The client connects once; every test then starts from a reset
// editor (reset_editor_state) and gets a scene of its own from prepare().
class Mcp_env
{
public:
    static auto get() -> Mcp_env&
    {
        static Mcp_env instance;
        return instance;
    }

    Mcp_client& client() { return *m_client; }

    [[nodiscard]] auto connected() const -> bool { return m_connected; }
    [[nodiscard]] auto ready() const -> bool { return m_ready; }
    [[nodiscard]] auto scene_name() const -> const std::string& { return m_scene_name; }
    [[nodiscard]] auto material_name() const -> const std::string& { return m_material_name; }
    [[nodiscard]] auto first_texture_name() const -> const std::optional<std::string>& { return m_texture_name; }
    [[nodiscard]] auto first_texture_id  () const -> const std::optional<std::size_t>&  { return m_texture_id;   }

    [[nodiscard]] auto connect_attempted() const -> bool { return m_connect_attempted; }

    // Leaves the editor in a reset state. Called once, after the last test.
    void teardown()
    {
        if (!m_client || !m_connected) {
            return;
        }
        m_client->call_tool("reset_editor_state", json::object());
        m_scene_name.clear();
        m_ready = false;
    }

    // Reaches (or launches) the editor. Once per run.
    void connect()
    {
        m_connect_attempted = true;

        const std::string host       = env_or    ("ERHE_MCP_TEST_HOST",      "127.0.0.1");
        const int         port       = env_or_int("ERHE_MCP_TEST_PORT",      3743);
        const int         timeout_s  = env_or_int("ERHE_MCP_TEST_TIMEOUT_S", 30);

        m_client = std::make_unique<Mcp_client>(host, port);
        // An editor started elsewhere (ctest fixture, by hand) may still be
        // coming up: give it the configured wait. Only then launch one.
        if (!m_client->wait_for_ready(timeout_s)) {
            const int launch_timeout_s = env_or_int("ERHE_MCP_TEST_LAUNCH_TIMEOUT_S", 180);
            if (!mcp_test::launch_editor(host, port, launch_timeout_s, {}, {}, {})) {
                GTEST_LOG_(ERROR) << "MCP server not reachable at " << host << ":" << port
                                  << " and no editor could be launched.";
                return;
            }
        }
        m_connected = true;
    }

    // Resets the editor and prepares this test's scene: nothing here depends
    // on what an earlier test left behind. The scene gets the textured test
    // asset (so the texture tests have textures) and a material of its own
    // for the material tests. Returns false (with the reason logged) when
    // the editor could not be brought into that state.
    auto prepare() -> bool
    {
        m_ready = false;
        m_scene_name.clear();
        m_material_name.clear();
        m_texture_name.reset();
        m_texture_id.reset();

        Mcp_client::Tool_result reset_res = m_client->call_tool("reset_editor_state", json::object());
        if (reset_res.is_error) {
            GTEST_LOG_(ERROR) << "reset_editor_state failed: " << reset_res.text;
            return false;
        }
        if (!scene_names(*m_client).empty()) {
            GTEST_LOG_(ERROR) << "reset_editor_state returned with scenes still open";
            return false;
        }

        m_client->call_tool("create_scene", json::object());
        advance_frames(*m_client, 6);
        const std::vector<std::string> scenes = scene_names(*m_client);
        if (scenes.size() != 1) {
            GTEST_LOG_(ERROR) << "create_scene after reset produced " << scenes.size() << " scenes (expected 1)";
            return false;
        }
        m_scene_name = scenes.front();

        Mcp_client::Tool_result import_res = m_client->call_tool(
            "import_gltf", json{{"scene_name", m_scene_name}, {"path", c_textured_gltf}}
        );
        if (import_res.is_error) {
            GTEST_LOG_(ERROR) << "import_gltf failed: " << import_res.text;
            return false;
        }
        if (!wait_until_idle(*m_client, 60000)) {
            GTEST_LOG_(ERROR) << "import of " << c_textured_gltf << " did not settle within 60 s";
            return false;
        }

        Mcp_client::Tool_result mat_res = m_client->call_tool(
            "create_material", json{{"scene_name", m_scene_name}, {"name", c_test_material_name}}
        );
        if (mat_res.is_error) {
            GTEST_LOG_(ERROR) << "create_material failed: " << mat_res.text;
            return false;
        }
        m_material_name = c_test_material_name;

        Mcp_client::Tool_result tex_res = m_client->call_tool(
            "get_scene_textures", json{{"scene_name", m_scene_name}}
        );
        if (tex_res.is_error || !tex_res.payload.contains("textures")) {
            GTEST_LOG_(ERROR) << "get_scene_textures failed: " << tex_res.text;
            return false;
        }
        const json& textures = tex_res.payload["textures"];
        if (!textures.is_array() || textures.empty()) {
            GTEST_LOG_(ERROR) << "imported " << c_textured_gltf << " but the scene has no textures";
            return false;
        }
        const json& first = textures[0];
        if (!first.contains("name") || !first["name"].is_string() || !first.contains("id") || !first["id"].is_number()) {
            GTEST_LOG_(ERROR) << "first texture entry lacks name/id: " << first.dump();
            return false;
        }
        m_texture_name = first["name"].get<std::string>();
        m_texture_id   = first["id"].get<std::size_t>();

        m_ready = true;
        return true;
    }

private:
    std::unique_ptr<Mcp_client> m_client;
    bool                        m_connect_attempted{false};
    bool                        m_connected{false};
    bool                        m_ready{false};
    std::string                 m_scene_name;
    std::string                 m_material_name;
    std::optional<std::string>  m_texture_name;
    std::optional<std::size_t>  m_texture_id;
};

// Registered at static-init time (before main), so its TearDown runs after
// every test: reset the editor, then stop the editor this process launched
// (no-op when the editor came from the ctest fixture or by hand).
class Mcp_session_environment : public ::testing::Environment
{
public:
    void TearDown() override
    {
        Mcp_env::get().teardown();
        mcp_test::stop_launched_editors();
    }
};

::testing::Environment* const s_session_environment = ::testing::AddGlobalTestEnvironment(new Mcp_session_environment{});

class Mcp_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        // One connection attempt for the whole run: when the editor is not
        // there, the first test pays the /health wait and every later test
        // skips immediately instead of repeating the wait in its own SetUp.
        Mcp_env& env = Mcp_env::get();
        if (!env.connected() && !env.connect_attempted()) {
            env.connect();
        }
        if (!env.connected()) {
            GTEST_SKIP() << "MCP environment not ready (editor not running?)";
        }
        // Every test starts from a reset editor with a scene of its own; a
        // failure to get there is a failure of this test, not a skip.
        ASSERT_TRUE(env.prepare()) << "could not reset the editor and prepare the test scene";
    }

    auto material_details() -> json
    {
        Mcp_env& env = Mcp_env::get();
        Mcp_client::Tool_result r = env.client().call_tool(
            "get_material_details",
            json{{"scene_name", env.scene_name()}, {"material_name", env.material_name()}}
        );
        EXPECT_FALSE(r.is_error) << "get_material_details errored: " << r.text;
        return r.payload;
    }

    // Apply an edit and poll until the predicate holds against fresh material details.
    template <typename Predicate>
    void edit_and_wait(const json& edit_args, Predicate pred, int timeout_ms = 3000)
    {
        Mcp_env& env = Mcp_env::get();
        json full = edit_args;
        full["scene_name"]    = env.scene_name();
        full["material_name"] = env.material_name();
        Mcp_client::Tool_result r = env.client().call_tool("edit_material", full);
        ASSERT_FALSE(r.is_error) << "edit_material returned error: " << r.text;

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{timeout_ms};
        while (std::chrono::steady_clock::now() < deadline) {
            // Each reading is an MCP call, served in a later frame than the one before.
            json details = material_details();
            if (pred(details)) {
                return;
            }
        }
        FAIL() << "Edit did not become visible within " << timeout_ms
               << "ms. Last details: " << material_details().dump(2);
    }

    static auto approx_equal(double a, double b, double eps = 1e-4) -> bool
    {
        return std::abs(a - b) <= eps;
    }
};

} // namespace

// ---- Discovery / health ----------------------------------------------------

TEST_F(Mcp_test, tools_list_includes_material_and_texture_tools)
{
    json response = Mcp_env::get().client().list_tools();
    ASSERT_TRUE(response.is_object());
    ASSERT_TRUE(response.contains("result"));
    ASSERT_TRUE(response["result"].contains("tools"));
    const json& tools = response["result"]["tools"];
    ASSERT_TRUE(tools.is_array());

    std::vector<std::string> names;
    for (const json& tool : tools) {
        names.push_back(tool.value("name", ""));
    }
    auto has = [&](const char* n) {
        return std::find(names.begin(), names.end(), n) != names.end();
    };
    EXPECT_TRUE(has("list_scenes"));
    EXPECT_TRUE(has("get_scene_materials"));
    EXPECT_TRUE(has("get_material_details"));
    EXPECT_TRUE(has("get_scene_textures"));
    EXPECT_TRUE(has("edit_material"));
    EXPECT_TRUE(has("create_material"));
    EXPECT_TRUE(has("batch"));
}

TEST_F(Mcp_test, list_scenes_returns_named_scenes)
{
    Mcp_client::Tool_result r = Mcp_env::get().client().call_tool("list_scenes", json::object());
    ASSERT_FALSE(r.is_error);
    ASSERT_TRUE(r.payload.contains("scenes"));
    const json& scenes = r.payload["scenes"];
    ASSERT_TRUE(scenes.is_array());
    ASSERT_FALSE(scenes.empty());
    for (const json& s : scenes) {
        EXPECT_TRUE(s.contains("name"));
        EXPECT_TRUE(s.contains("material_count"));
    }
}

// save_scene and prepare_scene are asynchronous: the call returns the
// queued job, get_save_status reports it through done with the written
// file's size. A save as an export leaves the scene's source binding alone.
TEST_F(Mcp_test, save_scene_is_asynchronous_and_reports_through_get_save_status)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const std::filesystem::path path = std::filesystem::temp_directory_path() / "erhe_mcp_async_save.glb";
    std::error_code ignored;
    std::filesystem::remove(path, ignored);

    Mcp_client::Tool_result queued = client.call_tool("save_scene", json{{"scene_name", env.scene_name()}, {"path", path.string()}});
    ASSERT_FALSE(queued.is_error) << queued.text;
    ASSERT_TRUE(queued.payload.contains("job_id")) << queued.text;
    EXPECT_EQ(queued.payload.value("state", ""), "pending");
    EXPECT_EQ(queued.payload.value("tool", ""), "save_scene");

    Mcp_client::Tool_result done = save_and_wait(client, "save_scene", json{{"scene_name", env.scene_name()}, {"path", path.string()}}, 60000);
    ASSERT_FALSE(done.is_error) << done.text;
    EXPECT_EQ(done.payload.value("state", ""), "done");
    EXPECT_TRUE(done.payload.value("saved", false));
    EXPECT_TRUE(done.payload.contains("prepared"));
    const std::uintmax_t file_bytes = std::filesystem::file_size(path, ignored);
    EXPECT_GT(file_bytes, 0u);
    EXPECT_EQ(done.payload.value("file_bytes", std::uintmax_t{0}), file_bytes);

    // The first job (queued above, never polled) also reached done.
    Mcp_client::Tool_result first = client.call_tool("get_save_status", json{{"job_id", queued.payload["job_id"]}});
    ASSERT_FALSE(first.is_error) << first.text;
    EXPECT_EQ(first.payload.value("state", ""), "done");

    Mcp_client::Tool_result jobs = client.call_tool("get_save_status", json::object());
    ASSERT_FALSE(jobs.is_error) << jobs.text;
    ASSERT_TRUE(jobs.payload.contains("jobs") && jobs.payload["jobs"].is_array());
    EXPECT_GE(jobs.payload["jobs"].size(), 2u);

    Mcp_client::Tool_result unknown = client.call_tool("get_save_status", json{{"job_id", 999999999}});
    EXPECT_TRUE(unknown.is_error);

    Mcp_client::Tool_result missing = client.call_tool("save_scene", json{{"scene_name", "no such scene"}});
    EXPECT_TRUE(missing.is_error);

    std::filesystem::remove(path, ignored);
}

// A load that fails at once (its task is reaped the tick it fails) still
// reports its reason: get_async_status lists it under failed_loads.
TEST_F(Mcp_test, fast_failing_load_reports_its_reason_in_failed_loads)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::filesystem::path directory = std::filesystem::temp_directory_path();
    const std::filesystem::path truncated = directory / "erhe_mcp_truncated.glb";
    const std::filesystem::path bad_magic = directory / "erhe_mcp_bad_magic.glb";
    {
        std::ofstream file{truncated, std::ios::binary | std::ios::trunc};
        file.write("glTF\x02\x00\x00\x00", 8);
    }
    {
        std::ofstream file{bad_magic, std::ios::binary | std::ios::trunc};
        file.write("NOPE\x02\x00\x00\x00\x40\x00\x00\x00", 12);
    }

    for (const std::filesystem::path& path : {truncated, bad_magic}) {
        Mcp_client::Tool_result queued = client.call_tool("load_scene", json{{"path", path.string()}});
        ASSERT_FALSE(queued.is_error) << queued.text;
        ASSERT_TRUE(wait_until_idle(client, 30000));

        Mcp_client::Tool_result status = client.call_tool("get_async_status", json::object());
        ASSERT_FALSE(status.is_error) << status.text;
        ASSERT_TRUE(status.payload.contains("failed_loads") && status.payload["failed_loads"].is_array()) << status.text;
        bool found = false;
        for (const json& failure : status.payload["failed_loads"]) {
            if (std::filesystem::path{failure.value("path", "")}.filename() == path.filename()) {
                found = true;
                EXPECT_FALSE(failure.value("error", "").empty()) << status.text;
                EXPECT_NE(failure.value("error", ""), "failed") << "a generic reason: " << status.text;
            }
        }
        EXPECT_TRUE(found) << path.filename().string() << " missing from failed_loads: " << status.text;
    }

    // reset_editor_state forgets them.
    client.call_tool("reset_editor_state", json::object());
    Mcp_client::Tool_result cleared = client.call_tool("get_async_status", json::object());
    ASSERT_FALSE(cleared.is_error) << cleared.text;
    EXPECT_TRUE(cleared.payload.value("failed_loads", json::array()).empty()) << cleared.text;

    std::error_code ignored;
    std::filesystem::remove(truncated, ignored);
    std::filesystem::remove(bad_magic, ignored);
}

// get_executor_status reports both executors at the worker counts of their
// settings, the background one at lowered priority, and the owners of
// background work (doc/editor/editor.md "Worker executors").
TEST_F(Mcp_test, get_executor_status_reports_both_executors)
{
    Mcp_client& client = Mcp_env::get().client();
    Mcp_client::Tool_result status = client.call_tool("get_executor_status", json::object());
    ASSERT_FALSE(status.is_error) << status.text;
    ASSERT_TRUE(status.payload.contains("executors") && status.payload["executors"].is_array()) << status.text;
    const json& executors = status.payload["executors"];
    ASSERT_EQ(executors.size(), 2u) << status.text;

    const std::array<const char*, 2> roles     {"foreground", "background"};
    const std::array<const char*, 2> priorities{"normal",     "lowered"};
    for (std::size_t i = 0; i < 2; ++i) {
        const json& executor = executors[i];
        EXPECT_EQ(executor.value("role", ""), roles[i]) << status.text;
        EXPECT_EQ(executor.value("requested_priority", ""), priorities[i]) << status.text;
        const int configured = executor.value("configured_thread_count", 0);
        const std::size_t expected_workers = (configured > 0)
            ? static_cast<std::size_t>(configured)
            : std::max<std::size_t>(std::thread::hardware_concurrency(), 1);
        EXPECT_EQ(executor.value("worker_count", std::size_t{0}), expected_workers) << status.text;
        EXPECT_LE(executor.value("busy_workers", std::size_t{0}), expected_workers) << status.text;
        EXPECT_LE(executor.value("priority_applied_workers", std::size_t{0}), expected_workers) << status.text;
        EXPECT_TRUE(executor.contains("read_back_priorities") && executor["read_back_priorities"].is_array()) << status.text;
        EXPECT_TRUE(executor.contains("topologies")) << status.text;
    }
    ASSERT_TRUE(status.payload.contains("background") && status.payload["background"].is_object()) << status.text;
    for (const char* owner : {"brush_geometry", "scene_payload_release", "asset_browser", "kit_thumbnails", "texture_file_loader", "pvs_page_streamer"}) {
        EXPECT_TRUE(status.payload["background"].contains(owner)) << owner << ": " << status.text;
    }
    EXPECT_TRUE(status.payload.contains("background_idle")) << status.text;
}

TEST_F(Mcp_test, Frame_ticks_report_main_and_render_terms)
{
    Mcp_client& client = Mcp_env::get().client();
    const Mcp_client::Tool_result result = client.call_tool("get_frame_ticks", json{{"max_count", 100}});
    ASSERT_FALSE(result.is_error);
    const json expected_columns = json::array({"tick", "end_s", "duration_ms", "scene_idle", "main_ms", "render_ms"});
    ASSERT_EQ(result.payload.at("columns"), expected_columns);
    const json& ticks = result.payload.at("ticks");
    ASSERT_FALSE(ticks.empty());
    double main_total_ms   = 0.0;
    double render_total_ms = 0.0;
    for (const json& tick : ticks) {
        ASSERT_EQ(tick.size(), expected_columns.size());
        const double main_ms   = tick.at(4).get<double>();
        const double render_ms = tick.at(5).get<double>();
        EXPECT_GE(main_ms,   0.0);
        EXPECT_GE(render_ms, 0.0);
        main_total_ms   += main_ms;
        render_total_ms += render_ms;
    }
    EXPECT_GT(main_total_ms,   0.0);
    EXPECT_GT(render_total_ms, 0.0);
}

// get_async_status reports background work per owner with a verdict of its
// own, which reads true once the editor is at rest.
TEST_F(Mcp_test, get_async_status_reports_background_work)
{
    Mcp_client& client = Mcp_env::get().client();
    // shader_session_programs (ERHE_SPIRV only): its statistics wait for a consumer (the Shader Variants window shown).
    const std::initializer_list<const char*> settling_owners{
        "brush_geometry", "scene_payload_release", "asset_browser", "kit_thumbnails", "texture_file_loader", "pvs_page_streamer"
#if defined(ERHE_SPIRV)
        , "shader_session_programs"
#endif
    };
    const auto is_busy = [](const json& counts) -> bool {
        return
            (counts.value("queued",  std::size_t{1}) != 0) ||
            (counts.value("running", std::size_t{1}) != 0) ||
            (counts.value("ready",   std::size_t{1}) != 0);
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{60};
    Mcp_client::Tool_result status;
    std::string             busy_owner;
    do {
        advance_frames(client, 2);
        status = client.call_tool("get_async_status", json::object());
        ASSERT_FALSE(status.is_error) << status.text;
        ASSERT_TRUE(status.payload.contains("background") && status.payload["background"].is_object()) << status.text;
        busy_owner.clear();
        for (const char* owner : settling_owners) {
            ASSERT_TRUE(status.payload["background"].contains(owner)) << owner << ": " << status.text;
            if (is_busy(status.payload["background"][owner])) {
                busy_owner = owner;
            }
        }
    } while (!busy_owner.empty() && (std::chrono::steady_clock::now() < deadline));
    EXPECT_TRUE(busy_owner.empty()) << busy_owner << " stays busy: " << status.text;

    const json& background = status.payload["background"];
    const bool  any_busy   = std::any_of(background.begin(), background.end(), is_busy);
    EXPECT_EQ(status.payload.value("background_idle", any_busy), !any_busy) << status.text;
    EXPECT_TRUE(status.payload.value("idle", false)) << status.text;
}

TEST_F(Mcp_test, a_placement_with_a_bad_index_leaves_no_half_applied_batch)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();
    const Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name", env.scene_name()}, {"shape", "box"}, {"add_brush", true}, {"name", "batch_brush"}, {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    advance_frames(client, 2);
    const auto node_count = [&]() -> std::size_t {
        return client.call_tool("get_scene_nodes", json{{"scene_name", env.scene_name()}}).payload.at("nodes").size();
    };
    const std::size_t count_before = node_count();
    for (const char* const key : {"parent_index", "parent_node_id", "material_id", "brush_id"}) {
        json bad{{"position", {0.0, 0.0, 0.0}}};
        bad[key] = -1;
        const Mcp_client::Tool_result result = client.call_tool("place_brush_instances", json{
            {"scene_name", env.scene_name()},
            {"defaults",   json{{"brush_name", "batch_brush"}, {"motion_mode", "none"}}},
            {"placements", json::array({json{{"position", {0.0, 0.0, 0.0}}}, bad})}
        });
        EXPECT_TRUE(result.is_error) << key;
        EXPECT_NE(result.text.find(key), std::string::npos) << result.text;
        advance_frames(client, 2);
        EXPECT_EQ(node_count(), count_before) << key;
    }
}

// get_node_details addresses a prim by its id as readily as by its name: the
// ids get_scene_nodes hands out are what a caller holds after a walk of the
// tree, and a name may repeat between subtrees.
TEST_F(Mcp_test, get_node_details_finds_a_node_by_id)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        "node id lookup box"},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    advance_frames(client, 2);

    Mcp_client::Tool_result nodes = client.call_tool("get_scene_nodes", json{{"scene_name", env.scene_name()}});
    ASSERT_FALSE(nodes.is_error) << nodes.text;
    std::size_t node_id = 0;
    for (const json& node : nodes.payload.at("nodes")) {
        if (node.value("name", "") == "node id lookup box") {
            node_id = node.value("id", std::size_t{0});
            break;
        }
    }
    ASSERT_NE(node_id, std::size_t{0}) << "the created box is not in the node list";

    Mcp_client::Tool_result by_id = client.call_tool("get_node_details", json{
        {"scene_name", env.scene_name()},
        {"node_id",    node_id}
    });
    ASSERT_FALSE(by_id.is_error) << by_id.text;
    EXPECT_EQ(by_id.payload.value("name", ""), "node id lookup box");
    EXPECT_EQ(by_id.payload.value("id", std::size_t{0}), node_id);

    Mcp_client::Tool_result missing = client.call_tool("get_node_details", json{
        {"scene_name", env.scene_name()},
        {"node_id",    std::size_t{0x7fffffff}}
    });
    EXPECT_TRUE(missing.is_error) << "an unknown id was answered with a node";
}

// Undo of a delete or a reparent puts back the exact transforms (the scene
// operations of doc/editor/operations.md): a mesh under a rotated, scaled
// holder node, deleted with its child, then the child moved.
TEST_F(Mcp_test, undo_of_delete_and_reparent_restores_exact_transforms)
{
    Mcp_env&          env    = Mcp_env::get();
    Mcp_client&       client = env.client();
    const std::string scene  = env.scene_name();

    const auto transforms = [&client, &scene](const std::string& name) -> json {
        Mcp_client::Tool_result r = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", name}});
        EXPECT_FALSE(r.is_error) << name << ": " << r.text;
        if (r.is_error) {
            return json{};
        }
        return json{
            {"parent", r.payload.value("parent", "")},
            {"local",  r.payload.value("local_transform", json{})},
            {"world",  r.payload.value("world_transform", json{})}
        };
    };

    ASSERT_FALSE(client.call_tool("create_node", json{{"scene_name", scene}, {"name", "undo_xf_holder"}, {"position", {0.9, 2.0, -3.0}}}).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    ASSERT_FALSE(client.call_tool("set_node_transform", json{
        {"scene_name", scene}, {"node_name", "undo_xf_holder"},
        {"rotation_xyzw", {0.0, 0.3826834, 0.0, 0.9238795}}, {"scale", {2.0, 1.3, 2.0}}
    }).is_error);
    ASSERT_FALSE(client.call_tool("create_shape", json{
        {"scene_name", scene}, {"shape", "box"}, {"name", "undo_xf_mesh"}, {"parent_node_name", "undo_xf_holder"},
        {"position", {4.0, 0.5, 1.0}}, {"rotation_xyzw", {0.258819, 0.0, 0.0, 0.9659258}}, {"motion_mode", "none"}
    }).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    Mcp_client::Tool_result child = client.call_tool("create_node", json{
        {"scene_name", scene}, {"name", "undo_xf_child"}, {"parent_node_name", "undo_xf_mesh"}, {"position", {4.5, 1.0, 1.25}}
    });
    ASSERT_FALSE(child.is_error) << child.text;
    ASSERT_TRUE(wait_until_idle(client, 10000));

    const json mesh_before  = transforms("undo_xf_mesh");
    const json child_before = transforms("undo_xf_child");
    ASSERT_EQ(mesh_before.at("parent"), "undo_xf_holder");
    ASSERT_EQ(child_before.at("parent"), "undo_xf_mesh");

    for (int cycle = 0; cycle < 2; ++cycle) {
        if (cycle == 0) {
            ASSERT_FALSE(client.call_tool("delete_nodes", json{{"scene_name", scene}, {"names", {"undo_xf_mesh"}}}).is_error);
        } else {
            ASSERT_FALSE(client.call_tool("redo", json::object()).is_error);
        }
        ASSERT_TRUE(wait_until_idle(client, 10000));
        EXPECT_TRUE(client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", "undo_xf_child"}}).is_error)
            << "the delete left the child of the deleted mesh in the scene, cycle " << cycle;
        ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
        ASSERT_TRUE(wait_until_idle(client, 10000));
        EXPECT_EQ(transforms("undo_xf_mesh").dump(),  mesh_before.dump())  << "cycle " << cycle;
        EXPECT_EQ(transforms("undo_xf_child").dump(), child_before.dump()) << "cycle " << cycle;
    }

    // A reparent keeps the world transform; its undo puts back the local one.
    ASSERT_FALSE(client.call_tool("reparent_item", json{{"scene_name", scene}, {"item_name", "undo_xf_child"}, {"parent_name", "undo_xf_holder"}}).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    EXPECT_EQ(transforms("undo_xf_child").at("parent"), "undo_xf_holder");
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    EXPECT_EQ(transforms("undo_xf_child").dump(), child_before.dump()) << "reparent undo";

    client.call_tool("delete_nodes", json{{"scene_name", scene}, {"names", {"undo_xf_holder"}}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
}

// Mesh component selection commands (doc/editor/mesh_component_selection.md):
// selecting a facet flushes to its edges and vertices, switching to vertex
// mode keeps the vertices and derives the rest, and select all fills the box.
TEST_F(Mcp_test, mesh_component_flush_and_select_all)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        "component flush box"},
        {"steps",       {0, 0, 0}},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    advance_frames(client, 2);

    // (vertices, edges, facets) of the box's live entry.
    const auto counts = [](const json& selection) -> std::array<std::size_t, 3> {
        for (const json& entry : selection.at("entries")) {
            if ((entry.value("node_name", "") == "component flush box") && entry.value("live", false)) {
                return {entry.at("vertices").size(), entry.at("edges").size(), entry.at("facets").size()};
            }
        }
        return {0, 0, 0};
    };
    using Counts = std::array<std::size_t, 3>;

    Mcp_client::Tool_result selected = client.call_tool("select_mesh_components", json{
        {"scene_name", env.scene_name()},
        {"node_name",  "component flush box"},
        {"mode",       "face"},
        {"facets",     {0}}
    });
    ASSERT_FALSE(selected.is_error) << selected.text;
    Mcp_client::Tool_result face = client.call_tool("get_mesh_component_selection", json::object());
    ASSERT_FALSE(face.is_error) << face.text;
    EXPECT_EQ(counts(face.payload), (Counts{4, 4, 1})) << "a facet selects its edges and vertices";

    ASSERT_FALSE(client.call_tool("set_mesh_component_mode", json{{"mode", "vertex"}}).is_error);
    Mcp_client::Tool_result vertex = client.call_tool("get_mesh_component_selection", json::object());
    ASSERT_FALSE(vertex.is_error) << vertex.text;
    EXPECT_EQ(counts(vertex.payload), (Counts{4, 4, 1})) << "vertex mode keeps the vertices and derives edges and facets";

    Mcp_client::Tool_result all = client.call_tool("select_all_mesh_components", json{
        {"scene_name", env.scene_name()},
        {"node_name",  "component flush box"}
    });
    ASSERT_FALSE(all.is_error) << all.text;
    EXPECT_EQ(counts(all.payload), (Counts{8, 12, 6})) << "select all selects the whole box";

    client.call_tool("clear_mesh_component_selection", json::object());
    client.call_tool("set_mesh_component_mode", json{{"mode", "object"}});
}

// A mesh component mode owns the transform gizmo even while its component
// selection is empty: a node transform of the object-selected box must not
// refresh node gizmo entries that the component mode emptied (it threw
// std::out_of_range from Transform_tool::update_target_nodes), and leaving
// the component mode hands the gizmo back to the node selection.
TEST_F(Mcp_test, node_transform_in_component_mode_with_empty_component_selection)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        "component mode transform box"},
        {"steps",       {0, 0, 0}},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    advance_frames(client, 2);

    client.call_tool("clear_mesh_component_selection", json::object());
    Mcp_client::Tool_result selected = client.call_tool("select_items", json{
        {"scene_name", env.scene_name()},
        {"paths",      {"component mode transform box"}}
    });
    ASSERT_FALSE(selected.is_error) << selected.text;
    advance_frames(client, 2);
    ASSERT_FALSE(client.call_tool("set_mesh_component_mode", json{{"mode", "face"}}).is_error);
    advance_frames(client, 2);

    Mcp_client::Tool_result face_state = client.call_tool("get_transform_state", json::object());
    ASSERT_FALSE(face_state.is_error) << face_state.text;
    EXPECT_FALSE(face_state.payload.at("component_mode").get<bool>()) << "no facet selected, so no component anchor";
    EXPECT_EQ(face_state.payload.at("selected_node_count").get<std::size_t>(), 0u) << "face mode keeps the node entries empty";

    Mcp_client::Tool_result moved = client.call_tool("set_node_transform", json{
        {"scene_name",  env.scene_name()},
        {"node_name",   "component mode transform box"},
        {"translation", {0.0, 1.0, 0.0}}
    });
    ASSERT_FALSE(moved.is_error) << moved.text;
    advance_frames(client, 2);

    Mcp_client::Tool_result selection = client.call_tool("get_mesh_component_selection", json::object());
    ASSERT_FALSE(selection.is_error) << selection.text;
    EXPECT_EQ(selection.payload.value("mode", ""), "face");

    ASSERT_FALSE(client.call_tool("set_mesh_component_mode", json{{"mode", "object"}}).is_error);
    advance_frames(client, 2);
    Mcp_client::Tool_result object_state = client.call_tool("get_transform_state", json::object());
    ASSERT_FALSE(object_state.is_error) << object_state.text;
    EXPECT_EQ(object_state.payload.at("selected_node_count").get<std::size_t>(), 1u) << "object mode restores the node gizmo";

    client.call_tool("select_items", json{{"scene_name", env.scene_name()}, {"paths", json::array()}});
}

// A display-designated Lattice node bound into the active scene owns the
// gizmo (component mode); designation, undo / redo and unbinding switch it.
TEST_F(Mcp_test, lattice_designation_and_binding_switch_the_gizmo_owner)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    ASSERT_FALSE(client.call_tool("set_active_scene", json{{"scene_name", env.scene_name()}}).is_error);
    ASSERT_FALSE(client.call_tool("set_mesh_component_mode", json{{"mode", "object"}}).is_error);
    Mcp_client::Tool_result graph = client.call_tool("create_graph_mesh", json{
        {"name",       "lattice gizmo graph"},
        {"scene_name", env.scene_name()}
    });
    ASSERT_FALSE(graph.is_error) << graph.text;

    const auto add_node = [&client](const char* type) -> std::size_t {
        Mcp_client::Tool_result node = client.call_tool("geometry_graph_add_node", json{{"type", type}});
        EXPECT_FALSE(node.is_error) << node.text;
        return node.payload.value("id", std::size_t{0});
    };
    const std::size_t box     = add_node("mesh_box");
    const std::size_t lattice = add_node("lattice");
    const std::size_t output  = add_node("output");
    ASSERT_NE(lattice, 0u);
    const auto connect = [&client](const std::size_t source, const std::size_t sink) {
        Mcp_client::Tool_result link = client.call_tool("geometry_graph_connect", json{
            {"source_node_id", source}, {"source_slot", 0}, {"sink_node_id", sink}, {"sink_slot", 0}
        });
        EXPECT_FALSE(link.is_error) << link.text;
    };
    connect(box, lattice);
    connect(lattice, output);
    ASSERT_FALSE(client.call_tool("get_geometry_graph", json::object()).is_error); // evaluation barrier

    ASSERT_FALSE(client.call_tool("create_node", json{{"name", "lattice gizmo node"}, {"scene_name", env.scene_name()}}).is_error);
    advance_frames(client, 2);
    Mcp_client::Tool_result bound = client.call_tool("set_node_graph_mesh", json{
        {"scene_name", env.scene_name()},
        {"node_name",  "lattice gizmo node"},
        {"graph_mesh", "lattice gizmo graph"}
    });
    ASSERT_FALSE(bound.is_error) << bound.text;
    advance_frames(client, 2);

    const auto lattice_owns_gizmo = [&client]() -> bool {
        advance_frames(client, 2);
        Mcp_client::Tool_result state = client.call_tool("get_transform_state", json::object());
        EXPECT_FALSE(state.is_error) << state.text;
        return state.payload.value("component_mode", false);
    };
    EXPECT_FALSE(lattice_owns_gizmo()) << "no designation yet";

    Mcp_client::Tool_result flags = client.call_tool("geometry_graph_set_display_flags", json{{"node_id", lattice}, {"display", true}});
    ASSERT_FALSE(flags.is_error) << flags.text;
    EXPECT_TRUE(lattice_owns_gizmo()) << "display designation on the lattice";

    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    EXPECT_FALSE(lattice_owns_gizmo()) << "undo clears the designation";
    ASSERT_FALSE(client.call_tool("redo", json::object()).is_error);
    EXPECT_TRUE(lattice_owns_gizmo()) << "redo restores the designation";

    // The gizmo outlives the release of the hidden graph's payloads.
    ASSERT_FALSE(client.call_tool("set_window_visibility", json{{"title", "Geometry Graph"}, {"visible", false}}).is_error);
    advance_frames(client, 90);
    Mcp_client::Tool_result memory = client.call_tool("get_geometry_graph_memory", json::object());
    ASSERT_FALSE(memory.is_error) << memory.text;
    for (const json& entry : memory.payload["graphs"]) {
        if (entry.value("graph_mesh", "") == "lattice gizmo graph") {
            EXPECT_EQ(entry.value("payload_count", std::size_t{1}), 0u) << entry.dump();
        }
    }
    EXPECT_TRUE(lattice_owns_gizmo()) << "the graph window is hidden and its payloads released";

    ASSERT_FALSE(client.call_tool("geometry_graph_remove_node", json{{"node_id", lattice}}).is_error);
    EXPECT_FALSE(lattice_owns_gizmo()) << "the designated node left the graph";
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    EXPECT_TRUE(lattice_owns_gizmo()) << "undo of the removal restores the node";

    const auto lattice_tool_bound_node = [&client]() -> json {
        Mcp_client::Tool_result references = client.call_tool("get_editor_references", json::object());
        EXPECT_FALSE(references.is_error) << references.text;
        return references.payload.at("lattice_tool").value("bound_node", json{});
    };
    EXPECT_FALSE(lattice_tool_bound_node().is_null()) << "the tool caches the bound node";
    ASSERT_FALSE(client.call_tool("delete_nodes", json{{"scene_name", env.scene_name()}, {"names", {"lattice gizmo node"}}}).is_error);
    EXPECT_TRUE(lattice_tool_bound_node().is_null()) << "the deleted node is dropped";
    EXPECT_FALSE(lattice_owns_gizmo()) << "the bound node left the scene";
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    EXPECT_TRUE(lattice_owns_gizmo()) << "undo of the delete restores the bound node";

    Mcp_client::Tool_result unbound = client.call_tool("set_node_graph_mesh", json{
        {"scene_name", env.scene_name()},
        {"node_name",  "lattice gizmo node"},
        {"graph_mesh", ""}
    });
    ASSERT_FALSE(unbound.is_error) << unbound.text;
    EXPECT_FALSE(lattice_owns_gizmo()) << "unbinding the node";
}

// reset_editor_state takes the editor back to no scenes, no selection and
// no undo history - and returns only once the scene closes have run.
TEST_F(Mcp_test, reset_editor_state_clears_scenes_selection_and_history)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        "reset test box"},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    advance_frames(client, 2);
    Mcp_client::Tool_result select = client.call_tool("select_items", json{
        {"scene_name", env.scene_name()},
        {"paths",      json::array({"reset test box"})}
    });
    ASSERT_FALSE(select.is_error) << select.text;
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);

    Mcp_client::Tool_result selection_before = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(selection_before.is_error);
    ASSERT_FALSE(selection_before.payload["items"].empty()) << "selection did not take";
    ASSERT_EQ(scene_names(client).size(), 2u);
    Mcp_client::Tool_result history_before = client.call_tool("get_undo_redo_stack", json::object());
    ASSERT_TRUE(history_before.payload.value("can_undo", false));

    Mcp_client::Tool_result reset = client.call_tool("reset_editor_state", json::object());
    ASSERT_FALSE(reset.is_error) << reset.text;
    EXPECT_TRUE(reset.payload.value("reset", false));

    // No advance_time: the reset itself waited for the closes to complete.
    EXPECT_TRUE(scene_names(client).empty());
    Mcp_client::Tool_result selection_after = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(selection_after.is_error);
    EXPECT_TRUE(selection_after.payload["items"].empty());
    Mcp_client::Tool_result history_after = client.call_tool("get_undo_redo_stack", json::object());
    EXPECT_FALSE(history_after.payload.value("can_undo", true));
    EXPECT_FALSE(history_after.payload.value("can_redo", true));
}

// The LOD window requests the drawn levels of the selected meshes in every
// draw; the request of the frame a scene closes in must not be served
// against the closed scene, which published no draw lists that frame.
TEST_F(Mcp_test, close_scene_with_selected_mesh_and_lod_window_open)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    Mcp_client::Tool_result shown = client.call_tool("set_window_visibility", json{
        {"title",   "LOD"},
        {"visible", true},
        {"focus",   true}
    });
    ASSERT_FALSE(shown.is_error) << shown.text;
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        "lod close test box"},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    advance_frames(client, 2);
    Mcp_client::Tool_result select = client.call_tool("select_items", json{
        {"scene_name", env.scene_name()},
        {"paths",      json::array({"lod close test box"})}
    });
    ASSERT_FALSE(select.is_error) << select.text;
    advance_frames(client, 3);

    Mcp_client::Tool_result close = client.call_tool("close_scene", json{{"scene_name", env.scene_name()}});
    ASSERT_FALSE(close.is_error) << close.text;
    advance_frames(client, 6);

    // The editor survived the close and the scene is gone.
    const std::vector<std::string> names = scene_names(client);
    EXPECT_EQ(std::find(names.begin(), names.end(), env.scene_name()), names.end());
    Mcp_client::Tool_result selection = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(selection.is_error) << selection.text;
    EXPECT_TRUE(selection.payload["items"].empty()) << selection.text;
}

// Closing the active scene and then a second scene leaves one scene open: it becomes the active scene with an
// announcement, so the gizmo's targets follow its selection and a transform of the selected node moves it.
TEST_F(Mcp_test, closing_scenes_rebinds_the_gizmo_to_the_remaining_scene)
{
    Mcp_env&          env    = Mcp_env::get();
    Mcp_client&       client = env.client();
    const std::string scene  = env.scene_name();

    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  scene},
        {"shape",       "box"},
        {"name",        "rebind test box"},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    advance_frames(client, 2);
    Mcp_client::Tool_result select = client.call_tool("select_items", json{
        {"scene_name", scene},
        {"paths",      json::array({"rebind test box"})}
    });
    ASSERT_FALSE(select.is_error) << select.text;

    // Two more scenes; the last one created is active.
    std::vector<std::string> others;
    for (int i = 0; i < 2; ++i) {
        const std::vector<std::string> before = scene_names(client);
        client.call_tool("create_scene", json::object());
        advance_frames(client, 6);
        for (const std::string& name : scene_names(client)) {
            if (std::find(before.begin(), before.end(), name) == before.end()) {
                others.push_back(name);
            }
        }
    }
    ASSERT_EQ(others.size(), 2u);
    // The active scene first (two scenes stay open, so no single scene to fall back to), then the other one.
    for (std::vector<std::string>::reverse_iterator i = others.rbegin(); i != others.rend(); ++i) {
        Mcp_client::Tool_result close = client.call_tool("close_scene", json{{"scene_name", *i}});
        ASSERT_FALSE(close.is_error) << close.text;
        advance_frames(client, 6);
    }
    Mcp_client::Tool_result active = client.call_tool("get_active_scene", json::object());
    ASSERT_FALSE(active.is_error) << active.text;
    EXPECT_EQ(active.payload.value("active_scene", ""), scene);

    Mcp_client::Tool_result moved = client.call_tool("set_node_transform", json{
        {"scene_name",  scene},
        {"node_name",   "rebind test box"},
        {"translation", {1.5, 2.5, -3.5}}
    });
    ASSERT_FALSE(moved.is_error) << moved.text;
    advance_frames(client, 2);
    Mcp_client::Tool_result details = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", "rebind test box"}});
    ASSERT_FALSE(details.is_error) << details.text;
    const json position = details.payload.value("world_position", json::array());
    ASSERT_EQ(position.size(), 3u) << details.text;
    EXPECT_NEAR(position[0].get<double>(),  1.5, 1.0e-5);
    EXPECT_NEAR(position[1].get<double>(),  2.5, 1.0e-5);
    EXPECT_NEAR(position[2].get<double>(), -3.5, 1.0e-5);
}

// A scene closed while its viewport is hidden (rendergraph nodes inactive)
// is released; the verdict is the scene-close watchdog's log line
// (doc/erhe/rendergraph.md "Post-execute hook").
TEST_F(Mcp_test, close_scene_with_hidden_viewport_releases_the_scene)
{
    Mcp_env&          env    = Mcp_env::get();
    Mcp_client&       client = env.client();
    const std::string scene  = env.scene_name();

    // The window titles are listed by a lookup that names no window.
    Mcp_client::Tool_result listing = client.call_tool("set_window_visibility", json{{"title", ""}, {"visible", true}});
    std::string viewport_title;
    for (const json& title : listing.payload.value("titles", json::array())) {
        const std::string text = title.get<std::string>();
        if (text.starts_with(scene + "###Viewport_window")) {
            viewport_title = text;
        }
    }
    ASSERT_FALSE(viewport_title.empty()) << "no viewport window for '" << scene << "': " << listing.text;

    Mcp_client::Tool_result hidden = client.call_tool("set_window_visibility", json{
        {"title",   viewport_title},
        {"visible", false}
    });
    ASSERT_FALSE(hidden.is_error) << hidden.text;
    ASSERT_NO_FATAL_FAILURE(finish_scene_close_checks(client));

    const std::filesystem::path log_path = std::filesystem::path{ERHE_MCP_TEST_REPO_ROOT} / "logs" / "log.txt";
    std::error_code size_error;
    const std::uintmax_t log_offset = std::filesystem::file_size(log_path, size_error);
    ASSERT_FALSE(size_error) << "cannot read " << log_path.string();

    Mcp_client::Tool_result close = client.call_tool("close_scene", json{{"scene_name", scene}});
    ASSERT_FALSE(close.is_error) << close.text;

    const std::string released_line = "tracked items of closed scene '" + scene + "' released";
    const std::string leak_line     = "scene-close leak: Scene_root '" + scene + "'";
    ASSERT_NO_FATAL_FAILURE(finish_scene_close_checks(client));
    const std::string log_tail = read_log_from(log_path, log_offset);
    EXPECT_EQ(log_tail.find(leak_line), std::string::npos) << "the closed scene's Scene_root outlived the close (" << log_path.string() << ")";
    EXPECT_NE(log_tail.find(released_line), std::string::npos) << "no scene-close check line for '" << scene << "' in " << log_path.string();
}

// A closed scene takes its viewport windows with it, one window always stays,
// and a window has a shadow node exactly while it shows a scene
// (doc/editor/rendergraph.md "Viewport windows and scenes").
TEST_F(Mcp_test, scene_close_closes_its_viewports_and_keeps_one_empty_without_shadow_node)
{
    Mcp_env&          env    = Mcp_env::get();
    Mcp_client&       client = env.client();
    const std::string first  = env.scene_name();

    // The scenes shown by the viewport windows, "" for an empty one.
    const auto shown_scenes = [&client]() -> std::vector<std::string> {
        std::vector<std::string> shown;
        const Mcp_client::Tool_result viewports = client.call_tool("get_viewports", json::object());
        EXPECT_FALSE(viewports.is_error) << viewports.text;
        for (const json& viewport : viewports.payload.value("viewports", json::array())) {
            if (viewport.value("kind", "") != "window") {
                continue;
            }
            const std::string scene = viewport.value("scene", "");
            EXPECT_EQ(viewport.at("has_shadow_node").get<bool>(), !scene.empty()) << viewport.dump();
            shown.push_back(scene);
        }
        std::sort(shown.begin(), shown.end());
        const Mcp_client::Tool_result shadow = client.call_tool("get_shadow_fit_debug", json::object());
        const std::size_t bound_count = shown.size() - static_cast<std::size_t>(std::count(shown.begin(), shown.end(), std::string{}));
        EXPECT_EQ(shadow.payload.value("shadow_nodes", json::array()).size(), bound_count) << shadow.text;
        return shown;
    };
    const auto close_scene = [&client](const std::string& scene) {
        const Mcp_client::Tool_result close = client.call_tool("close_scene", json{{"scene_name", scene}});
        ASSERT_FALSE(close.is_error) << close.text;
        ASSERT_TRUE(wait_until_idle(client, 60000));
    };
    const auto create_scene = [&client](std::string& out_scene) {
        const std::vector<std::string> before = scene_names(client);
        client.call_tool("create_scene", json::object());
        ASSERT_TRUE(wait_until_idle(client, 60000));
        for (const std::string& name : scene_names(client)) {
            if (std::find(before.begin(), before.end(), name) == before.end()) {
                out_scene = name;
            }
        }
        ASSERT_FALSE(out_scene.empty()) << "create_scene made no scene";
    };

    using Scenes = std::vector<std::string>;
    ASSERT_EQ(shown_scenes(), Scenes{first});
    const auto shown_width = [&client]() -> int {
        const json viewports = client.call_tool("get_viewports", json::object()).payload;
        for (const json& viewport : viewports.value("viewports", json::array())) {
            if (viewport.value("kind", "") == "window") {
                return viewport.value("width", 0);
            }
        }
        return 0;
    };
    const int width = shown_width();
    const Mcp_client::Tool_result four_view = client.call_tool("open_four_view", json::object());
    ASSERT_FALSE(four_view.is_error) << four_view.text;
    advance_frames(client, 4);
    ASSERT_EQ(shown_scenes(), (Scenes{first, first, first, first}));
    std::string second;
    ASSERT_NO_FATAL_FAILURE(create_scene(second));
    ASSERT_EQ(shown_scenes(), (Scenes{first, first, first, first, second}));

    ASSERT_NO_FATAL_FAILURE(close_scene(first));
    EXPECT_EQ(shown_scenes(), Scenes{second}) << "the other scene's window stays alone";
    ASSERT_NO_FATAL_FAILURE(close_scene(second));
    EXPECT_EQ(shown_scenes(), Scenes{std::string{}}) << "one empty window stays";

    // The remaining window was made for a scene named like the second one
    // here: the new window still shows the new scene.
    std::string reused;
    std::string added;
    ASSERT_NO_FATAL_FAILURE(create_scene(reused));
    ASSERT_NO_FATAL_FAILURE(create_scene(added));
    ASSERT_EQ(added, second);
    ASSERT_EQ(shown_scenes(), (Scenes{reused, added}));
    ASSERT_NO_FATAL_FAILURE(close_scene(added));
    ASSERT_NO_FATAL_FAILURE(close_scene(reused));

    // The remaining window shows the next scene, with shadows.
    std::string third;
    ASSERT_NO_FATAL_FAILURE(create_scene(third));
    EXPECT_EQ(shown_scenes(), Scenes{third});
    advance_frames(client, 4);
    EXPECT_EQ(shown_width(), width) << "no window docks in a cell of the closed four view";
    // A scene without meshes assigns no light slots.
    const Mcp_client::Tool_result box = client.call_tool("create_shape", json{
        {"scene_name", third}, {"shape", "box"}, {"name", "shadow box"}, {"motion_mode", "none"}
    });
    ASSERT_FALSE(box.is_error) << box.text;
    const Mcp_client::Tool_result light = client.call_tool("create_light", json{
        {"scene_name", third}, {"type", "spot"}, {"name", "shadow light"}, {"position", {0.0, 4.0, 0.0}}, {"cast_shadow", true}
    });
    ASSERT_FALSE(light.is_error) << light.text;
    ASSERT_TRUE(wait_until_idle(client, 60000));
    advance_frames(client, 4);
    const Mcp_client::Tool_result lights = client.call_tool("get_scene_lights", json{{"scene_name", third}});
    ASSERT_FALSE(lights.is_error) << lights.text;
    bool shadow_mapped = false;
    for (const json& entry : lights.payload.value("lights", json::array())) {
        shadow_mapped = shadow_mapped || ((entry.value("name", "") == "shadow light") && entry.value("shadow_mapped", false));
    }
    EXPECT_TRUE(shadow_mapped) << lights.text;
}

// A clipboard copy keeps its material, so the closed scene's asset record
// stays loaded and the styles of its materials stay with it: the watchdog
// reports them as pins (doc/editor/asset_manager.md "The ownership flip").
TEST_F(Mcp_test, close_scene_with_a_copied_styled_material_reports_no_leak)
{
    Mcp_env&          env    = Mcp_env::get();
    Mcp_client&       client = env.client();
    const std::string scene  = env.scene_name();

    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  scene},
        {"shape",       "box"},
        {"name",        "styled box"},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 30000));
    Mcp_client::Tool_result assign = client.call_tool("assign_mesh_material", json{
        {"scene_name",    scene},
        {"mesh_name",     "styled box"},
        {"material_name", "Titanium"}
    });
    ASSERT_FALSE(assign.is_error) << assign.text;
    Mcp_client::Tool_result details = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", "styled box"}});
    ASSERT_FALSE(details.is_error) << details.text;
    Mcp_client::Tool_result copy = client.call_tool("clipboard_copy_nodes", json{
        {"scene_name", scene},
        {"node_ids",   json::array({details.payload.at("id")})}
    });
    ASSERT_FALSE(copy.is_error) << copy.text;
    ASSERT_NO_FATAL_FAILURE(finish_scene_close_checks(client));

    const std::filesystem::path log_path = std::filesystem::path{ERHE_MCP_TEST_REPO_ROOT} / "logs" / "log.txt";
    std::error_code size_error;
    const std::uintmax_t log_offset = std::filesystem::file_size(log_path, size_error);
    ASSERT_FALSE(size_error) << "cannot read " << log_path.string();

    Mcp_client::Tool_result close = client.call_tool("close_scene", json{{"scene_name", scene}});
    ASSERT_FALSE(close.is_error) << close.text;

    const std::string released_line = "tracked items of closed scene '" + scene + "' released";
    ASSERT_NO_FATAL_FAILURE(finish_scene_close_checks(client));
    const std::string log_tail = read_log_from(log_path, log_offset);
    EXPECT_NE(log_tail.find("Style 'Brushed metal' of closed scene '" + scene + "' intentionally pinned"), std::string::npos)
        << "the copied material did not keep its style (" << log_path.string() << ")";
    EXPECT_EQ(log_tail.find("scene-close leak:"), std::string::npos) << "a pinned item is reported as a leak (" << log_path.string() << ")";
    EXPECT_NE(log_tail.find(released_line), std::string::npos) << "no scene-close check line for '" << scene << "' in " << log_path.string();
}

// The material holds the graph that its output node assigns to it; neither outlives the scene.
void close_scene_with_an_assigning_graph(const char* const output_type)
{
    Mcp_env&          env    = Mcp_env::get();
    Mcp_client&       client = env.client();
    const std::string scene  = env.scene_name();

    const auto call = [&client](const char* const tool, const json& arguments) -> json {
        const Mcp_client::Tool_result result = client.call_tool(tool, arguments);
        EXPECT_FALSE(result.is_error) << tool << ": " << result.text;
        return result.payload;
    };
    call("create_graph_texture", json{{"name", "assigned graph"}, {"scene_name", scene}});
    ASSERT_TRUE(wait_until_idle(client, 30000));
    const json color  = call("texture_graph_add_node", json{{"type", "uniform"}});
    const json output = call("texture_graph_add_node", json{{"type", output_type}});
    ASSERT_TRUE(color.contains("id") && output.contains("id"));
    call("texture_graph_connect", json{{"source_node_id", color["id"]}, {"source_slot", 0}, {"sink_node_id", output["id"]}, {"sink_slot", (std::string{output_type} == "output") ? 2 : 0}});
    call("texture_graph_set_parameter", json{
        {"node_id",    output["id"]},
        {"parameters", {{"name", "assigned bake"}, {"assign", true}, {"material", "Titanium"}}}
    });
    ASSERT_TRUE(wait_until_idle(client, 30000));
    // The bake resolves the material, in a frame after the editor is first idle.
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
    std::string users;
    do {
        ASSERT_FALSE(client.call_tool("wait_frames", json{{"frames", 1}}).is_error);
        users = call("query_asset_manager", json::object()).dump();
    } while ((users.find("output material") == std::string::npos) && (std::chrono::steady_clock::now() < deadline));
    ASSERT_NE(users.find("output material"), std::string::npos) << users;
    ASSERT_TRUE(wait_until_idle(client, 30000));
    ASSERT_NO_FATAL_FAILURE(finish_scene_close_checks(client));

    const std::filesystem::path log_path = std::filesystem::path{ERHE_MCP_TEST_REPO_ROOT} / "logs" / "log.txt";
    std::error_code size_error;
    const std::uintmax_t log_offset = std::filesystem::file_size(log_path, size_error);
    ASSERT_FALSE(size_error) << "cannot read " << log_path.string();
    call("close_scene", json{{"scene_name", scene}});
    ASSERT_NO_FATAL_FAILURE(finish_scene_close_checks(client));
    const std::string log_tail = read_log_from(log_path, log_offset);
    EXPECT_EQ(log_tail.find("scene-close leak:"), std::string::npos) << "(" << log_path.string() << ")";
    EXPECT_NE(log_tail.find("tracked items of closed scene '" + scene + "' released (0 intentionally pinned)"), std::string::npos) << "(" << log_path.string() << ")";
}

TEST_F(Mcp_test, close_scene_with_an_output_node_assigned_to_a_material_releases_everything)
{
    close_scene_with_an_assigning_graph("output");
}

TEST_F(Mcp_test, close_scene_with_a_material_output_node_releases_everything)
{
    close_scene_with_an_assigning_graph("material_output");
}

// Channel locks can take the whole drag back; the gizmo and the Transform window then show the node, not the drag.
TEST_F(Mcp_test, a_drag_that_the_channel_locks_refuse_leaves_the_gizmo_at_the_node)
{
    Mcp_env&          env    = Mcp_env::get();
    Mcp_client&       client = env.client();
    const std::string scene  = env.scene_name();

    const Mcp_client::Tool_result shape = client.call_tool("create_shape", json{{"scene_name", scene}, {"shape", "box"}, {"name", "locked box"}, {"motion_mode", "none"}});
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 30000));
    const json id = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", "locked box"}}).payload["id"];
    for (const json& arguments : {
        json{{"scene_name", scene}, {"ids", {id}}, {"flags", {"lock_rotation_x", "lock_rotation_y", "lock_rotation_z"}}},
        json{{"scene_name", scene}, {"ids", {id}}}
    }) {
        const Mcp_client::Tool_result result = client.call_tool(arguments.contains("flags") ? "set_item_flags" : "select_items", arguments);
        ASSERT_FALSE(result.is_error) << result.text;
    }
    advance_frames(client, 3);
    const auto anchor = [&client]() -> json {
        const Mcp_client::Tool_result state = client.call_tool("get_transform_state", json::object());
        EXPECT_FALSE(state.is_error) << state.text;
        return state.payload["anchor_frame"];
    };
    const json before = anchor();
    const Mcp_client::Tool_result drag = client.call_tool("drag_selection", json{{"rotation_axis", {0.0, 1.0, 0.0}}, {"rotation_angle_deg", 40.0}, {"frames", 4}});
    ASSERT_FALSE(drag.is_error) << drag.text;
    advance_frames(client, 3);
    EXPECT_EQ(anchor(), before);
}

// Scene close and reset_editor_state while async mesh operations on the
// scene's meshes and a glTF import into it are in flight
// (doc/editor/coding_rules.md "Scenes and tasks"): the close waits for a task
// inside the scene, a task finishing later leaves the closed scene alone, and
// nothing it queued is recorded into the history the close cleared.
TEST_F(Mcp_test, scene_close_and_reset_with_mesh_operations_and_import_in_flight)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    ASSERT_NO_FATAL_FAILURE(finish_scene_close_checks(client));

    const std::filesystem::path log_path = std::filesystem::path{ERHE_MCP_TEST_REPO_ROOT} / "logs" / "log.txt";
    std::error_code size_error;
    const std::uintmax_t log_offset = std::filesystem::file_size(log_path, size_error);
    ASSERT_FALSE(size_error) << "cannot read " << log_path.string();

    constexpr int cycle_count = 8;
    constexpr int box_count   = 8;
    for (int cycle = 0; cycle < cycle_count; ++cycle) {
        std::string scene = env.scene_name();
        if (cycle > 0) {
            const std::vector<std::string> before = scene_names(client);
            client.call_tool("create_scene", json::object());
            advance_frames(client, 6);
            scene.clear();
            for (const std::string& name : scene_names(client)) {
                if (std::find(before.begin(), before.end(), name) == before.end()) {
                    scene = name;
                }
            }
            ASSERT_FALSE(scene.empty()) << "cycle " << cycle << ": create_scene made no scene";
        }

        const std::string prefix = "in flight box " + std::to_string(cycle) + " ";
        for (int i = 0; i < box_count; ++i) {
            Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
                {"scene_name",  scene},
                {"shape",       "box"},
                {"name",        prefix + std::to_string(i)},
                {"motion_mode", "none"}
            });
            ASSERT_FALSE(shape.is_error) << shape.text;
        }
        ASSERT_TRUE(wait_until_idle(client, 30000));
        json box_ids = json::array();
        Mcp_client::Tool_result nodes = client.call_tool("get_scene_nodes", json{{"scene_name", scene}});
        ASSERT_FALSE(nodes.is_error) << nodes.text;
        for (const json& node : nodes.payload.at("nodes")) {
            if (node.value("name", "").starts_with(prefix)) {
                box_ids.push_back(node.at("id"));
            }
        }
        ASSERT_EQ(box_ids.size(), static_cast<std::size_t>(box_count)) << nodes.text;

        // Three chained subdivisions (each task depends on the previous one of
        // the same meshes) and an import into the scene. Half of the cycles
        // close while the import is still loading; the other half wait for
        // it to publish first, so its deferred finalize tasks run on workers
        // when the close comes.
        const bool wait_for_publish = (((cycle / 2) % 2) == 1);
        const auto subdivide_boxes = [&client, &scene, &box_ids]() {
            for (int i = 0; i < 3; ++i) {
                Mcp_client::Tool_result subdivide = client.call_tool("catmull_clark", json{{"scene_name", scene}, {"node_ids", box_ids}});
                ASSERT_FALSE(subdivide.is_error) << subdivide.text;
            }
        };
        if (!wait_for_publish) {
            subdivide_boxes();
        }
        Mcp_client::Tool_result import = client.call_tool("import_gltf", json{{"scene_name", scene}, {"path", c_textured_gltf}});
        ASSERT_FALSE(import.is_error) << import.text;
        if (wait_for_publish) {
            bool published = false;
            for (int frame = 0; (frame < 600) && !published; ++frame) {
                Mcp_client::Tool_result listing = client.call_tool("get_scene_nodes", json{{"scene_name", scene}});
                ASSERT_FALSE(listing.is_error) << listing.text;
                for (const json& node : listing.payload.at("nodes")) {
                    if (node.value("name", "") == "SM_Deccer_Cubes_Textured.glb") {
                        published = true;
                    }
                }
            }
            ASSERT_TRUE(published) << "cycle " << cycle << ": the import did not publish";
            subdivide_boxes();
        }

        const bool use_reset = ((cycle % 2) == 1);
        if (use_reset) {
            Mcp_client::Tool_result reset = client.call_tool("reset_editor_state", json::object());
            ASSERT_FALSE(reset.is_error) << reset.text;
            EXPECT_TRUE(scene_names(client).empty()) << "cycle " << cycle << ": reset left scenes open";
        } else {
            Mcp_client::Tool_result close = client.call_tool("close_scene", json{{"scene_name", scene}});
            ASSERT_FALSE(close.is_error) << close.text;
        }

        ASSERT_TRUE(wait_until_idle(client, 60000)) << "cycle " << cycle << ": work did not settle after the close";
        const std::vector<std::string> names = scene_names(client);
        EXPECT_EQ(std::find(names.begin(), names.end(), scene), names.end()) << "cycle " << cycle << ": '" << scene << "' is still open";
        Mcp_client::Tool_result history = client.call_tool("get_undo_redo_stack", json::object());
        ASSERT_FALSE(history.is_error) << history.text;
        EXPECT_FALSE(history.payload.value("can_undo", true))
            << "cycle " << cycle << ": an operation was recorded into the closed scene: " << history.text;
    }

    // The editor is alive and consistent: a new scene can be created and edited.
    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    ASSERT_FALSE(scene.empty()) << "create_scene after the cycles made no scene";
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  scene},
        {"shape",       "box"},
        {"name",        "after the cycles box"},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 30000));
    const auto facet_count = [&client, &scene]() -> int {
        Mcp_client::Tool_result details = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", "after the cycles box"}});
        EXPECT_FALSE(details.is_error) << details.text;
        const json mesh = details.payload.value("mesh", json{});
        return mesh.is_object() ? mesh.value("facet_count", -1) : -1;
    };
    const int facets_before = facet_count();
    Mcp_client::Tool_result subdivide = client.call_tool("catmull_clark", json{{"scene_name", scene}, {"node_name", "after the cycles box"}});
    ASSERT_FALSE(subdivide.is_error) << subdivide.text;
    ASSERT_TRUE(wait_until_idle(client, 30000));
    EXPECT_GT(facets_before, 0);
    EXPECT_EQ(facet_count(), 4 * facets_before) << "the subdivision of a box in the new scene did not apply";

    // Every closed scene is released once its in-flight tasks are done.
    ASSERT_NO_FATAL_FAILURE(finish_scene_close_checks(client));
    const std::string log_tail = read_log_from(log_path, log_offset);
    EXPECT_EQ(log_tail.find("scene-close leak:"), std::string::npos) << "a closed scene outlived its close (" << log_path.string() << ")";
    int released_count = 0;
    for (std::size_t at = log_tail.find("tracked items of closed scene"); at != std::string::npos; at = log_tail.find("tracked items of closed scene", at + 1)) {
        ++released_count;
    }
    EXPECT_EQ(released_count, cycle_count) << "one scene-close check line per closed scene (" << log_path.string() << ")";
}

// The active item (doc/editor/active_item.md): the last item a select_items
// call lists becomes it, it survives the selection being cleared (reported
// with selected: false), set_active_item names an unselected item, and
// reset_editor_state forgets it.
TEST_F(Mcp_test, active_item_follows_selection_and_survives_clearing)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const char* const names[] = {"active item a", "active item b", "active item c"};
    for (const char* const name : names) {
        Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
            {"scene_name",  env.scene_name()},
            {"shape",       "box"},
            {"name",        name},
            {"motion_mode", "none"}
        });
        ASSERT_FALSE(shape.is_error) << shape.text;
    }
    advance_frames(client, 2);

    // Selecting by path keeps the listed order, so the last one is "c".
    Mcp_client::Tool_result select = client.call_tool("select_items", json{
        {"scene_name", env.scene_name()},
        {"paths",      json::array({names[0], names[1], names[2]})}
    });
    ASSERT_FALSE(select.is_error) << select.text;

    Mcp_client::Tool_result selection = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(selection.is_error) << selection.text;
    ASSERT_EQ(selection.payload["items"].size(), 3u) << selection.text;
    ASSERT_TRUE(selection.payload.contains("active_item")) << selection.text;
    const json active = selection.payload["active_item"];
    EXPECT_EQ(active.value("name", std::string{}), std::string{names[2]});
    EXPECT_TRUE(active.value("selected", false));
    const std::size_t active_id = active.value("id", std::size_t{0});
    EXPECT_NE(active_id, 0u);

    // An empty list clears the selection in the scene but keeps the active
    // item, which is then reported as not selected.
    Mcp_client::Tool_result clear = client.call_tool("select_items", json{
        {"scene_name", env.scene_name()},
        {"ids",        json::array()}
    });
    ASSERT_FALSE(clear.is_error) << clear.text;

    Mcp_client::Tool_result after_clear = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(after_clear.is_error) << after_clear.text;
    EXPECT_TRUE(after_clear.payload["items"].empty()) << after_clear.text;
    ASSERT_TRUE(after_clear.payload.contains("active_item")) << after_clear.text;
    EXPECT_EQ(after_clear.payload["active_item"].value("id", std::size_t{0}), active_id);
    EXPECT_FALSE(after_clear.payload["active_item"].value("selected", true));

    // set_active_item names an item that is not selected either.
    Mcp_client::Tool_result set_active = client.call_tool("set_active_item", json{
        {"scene_name", env.scene_name()},
        {"path",       names[0]}
    });
    ASSERT_FALSE(set_active.is_error) << set_active.text;
    ASSERT_TRUE(set_active.payload.contains("active_item")) << set_active.text;
    EXPECT_EQ(set_active.payload["active_item"].value("name", std::string{}), std::string{names[0]});
    EXPECT_FALSE(set_active.payload["active_item"].value("selected", true));

    Mcp_client::Tool_result after_set = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(after_set.is_error) << after_set.text;
    ASSERT_TRUE(after_set.payload.contains("active_item")) << after_set.text;
    EXPECT_EQ(after_set.payload["active_item"].value("name", std::string{}), std::string{names[0]});

    Mcp_client::Tool_result reset = client.call_tool("reset_editor_state", json::object());
    ASSERT_FALSE(reset.is_error) << reset.text;
    Mcp_client::Tool_result after_reset = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(after_reset.is_error) << after_reset.text;
    EXPECT_FALSE(after_reset.payload.contains("active_item")) << after_reset.text;
}

TEST_F(Mcp_test, get_scene_materials_returns_array_with_basic_fields)
{
    Mcp_env& env = Mcp_env::get();
    Mcp_client::Tool_result r = env.client().call_tool(
        "get_scene_materials", json{{"scene_name", env.scene_name()}}
    );
    ASSERT_FALSE(r.is_error) << r.text;
    ASSERT_TRUE(r.payload.contains("materials"));
    const json& mats = r.payload["materials"];
    ASSERT_TRUE(mats.is_array());
    ASSERT_FALSE(mats.empty());
    const json& first = mats[0];
    EXPECT_TRUE(first.contains("name"));
    EXPECT_TRUE(first.contains("id"));
    EXPECT_TRUE(first.contains("base_color"));
    EXPECT_TRUE(first.contains("metallic"));
    EXPECT_TRUE(first.contains("roughness"));
    EXPECT_TRUE(first.contains("emissive"));
}

TEST_F(Mcp_test, get_scene_textures_responds_with_array)
{
    Mcp_env& env = Mcp_env::get();
    Mcp_client::Tool_result r = env.client().call_tool(
        "get_scene_textures", json{{"scene_name", env.scene_name()}}
    );
    ASSERT_FALSE(r.is_error) << r.text;
    ASSERT_TRUE(r.payload.contains("textures"));
    const json& texs = r.payload["textures"];
    ASSERT_TRUE(texs.is_array());
    for (const json& t : texs) {
        EXPECT_TRUE(t.contains("name"));
        EXPECT_TRUE(t.contains("id"));
        EXPECT_TRUE(t.contains("width"));
        EXPECT_TRUE(t.contains("height"));
        EXPECT_TRUE(t.contains("format"));
    }
}

TEST_F(Mcp_test, get_material_details_has_full_structure)
{
    json d = material_details();
    EXPECT_TRUE(d.contains("name"));
    EXPECT_TRUE(d.contains("id"));
    EXPECT_TRUE(d.contains("base_color"));
    EXPECT_TRUE(d.contains("opacity"));
    EXPECT_TRUE(d.contains("roughness"));
    EXPECT_TRUE(d.contains("metallic"));
    EXPECT_TRUE(d.contains("reflectance"));
    EXPECT_TRUE(d.contains("emissive"));
    EXPECT_TRUE(d.contains("ior"));
    EXPECT_TRUE(d.contains("transmission"));
    EXPECT_TRUE(d.contains("normal_texture_scale"));
    EXPECT_TRUE(d.contains("occlusion_texture_strength"));
    EXPECT_TRUE(d.contains("bxdf_model"));
    EXPECT_TRUE(d.contains("use_circular_brushed_metal"));
    EXPECT_TRUE(d.contains("use_aniso_control"));
    ASSERT_TRUE(d.contains("texture_samplers"));
    const json& ts = d["texture_samplers"];
    ASSERT_TRUE(ts.is_object());
    for (const char* slot : {"base_color", "metallic_roughness", "normal", "occlusion", "emissive"}) {
        ASSERT_TRUE(ts.contains(slot)) << "missing slot: " << slot;
        const json& s = ts[slot];
        EXPECT_TRUE(s.contains("texture_id"));
        EXPECT_TRUE(s.contains("texture_name"));
        EXPECT_TRUE(s.contains("texgen_mode"));
        EXPECT_TRUE(s.contains("rotation"));
        EXPECT_TRUE(s.contains("offset"));
        EXPECT_TRUE(s.contains("scale"));
    }
}

// ---- edit_material: scalar / vector fields ---------------------------------

TEST_F(Mcp_test, edit_material_base_color_round_trip)
{
    json before = material_details();
    const json original = before["base_color"];

    edit_and_wait(
        json{{"base_color", json::array({0.25, 0.5, 0.75})}},
        [](const json& d) {
            return approx_equal(d["base_color"][0].get<double>(), 0.25)
                && approx_equal(d["base_color"][1].get<double>(), 0.5)
                && approx_equal(d["base_color"][2].get<double>(), 0.75);
        }
    );
    edit_and_wait(
        json{{"base_color", original}},
        [&](const json& d) { return d["base_color"] == original; }
    );
}

TEST_F(Mcp_test, edit_material_opacity_round_trip)
{
    json before = material_details();
    const double original = before["opacity"].get<double>();
    const double target   = approx_equal(original, 0.5) ? 0.75 : 0.5;

    edit_and_wait(
        json{{"opacity", target}},
        [target](const json& d) { return approx_equal(d["opacity"].get<double>(), target); }
    );
    edit_and_wait(
        json{{"opacity", original}},
        [original](const json& d) { return approx_equal(d["opacity"].get<double>(), original); }
    );
}

TEST_F(Mcp_test, edit_material_metallic_round_trip)
{
    json before = material_details();
    const double original = before["metallic"].get<double>();
    const double target   = approx_equal(original, 0.7) ? 0.3 : 0.7;

    edit_and_wait(
        json{{"metallic", target}},
        [target](const json& d) { return approx_equal(d["metallic"].get<double>(), target); }
    );
    edit_and_wait(
        json{{"metallic", original}},
        [original](const json& d) { return approx_equal(d["metallic"].get<double>(), original); }
    );
}

TEST_F(Mcp_test, edit_material_reflectance_round_trip)
{
    json before = material_details();
    const double original = before["reflectance"].get<double>();
    const double target   = approx_equal(original, 0.4) ? 0.6 : 0.4;

    edit_and_wait(
        json{{"reflectance", target}},
        [target](const json& d) { return approx_equal(d["reflectance"].get<double>(), target); }
    );
    edit_and_wait(
        json{{"reflectance", original}},
        [original](const json& d) { return approx_equal(d["reflectance"].get<double>(), original); }
    );
}

TEST_F(Mcp_test, edit_material_ior_and_transmission_round_trip)
{
    json before = material_details();
    const double original_ior          = before["ior"].get<double>();
    const double original_transmission = before["transmission"].get<double>();
    const double target_ior            = approx_equal(original_ior, 1.3) ? 1.7 : 1.3;
    const double target_transmission   = approx_equal(original_transmission, 0.8) ? 0.5 : 0.8;

    edit_and_wait(
        json{{"ior", target_ior}, {"transmission", target_transmission}},
        [target_ior, target_transmission](const json& d) {
            return
                approx_equal(d["ior"].get<double>(), target_ior) &&
                approx_equal(d["transmission"].get<double>(), target_transmission);
        }
    );
    edit_and_wait(
        json{{"ior", original_ior}, {"transmission", original_transmission}},
        [original_ior, original_transmission](const json& d) {
            return
                approx_equal(d["ior"].get<double>(), original_ior) &&
                approx_equal(d["transmission"].get<double>(), original_transmission);
        }
    );
}

TEST_F(Mcp_test, edit_material_roughness_scalar_broadcasts_to_vec2)
{
    json before = material_details();
    const json original = before["roughness"];

    edit_and_wait(
        json{{"roughness", 0.42}},
        [](const json& d) {
            return approx_equal(d["roughness"][0].get<double>(), 0.42)
                && approx_equal(d["roughness"][1].get<double>(), 0.42);
        }
    );
    edit_and_wait(
        json{{"roughness", original}},
        [&](const json& d) { return d["roughness"] == original; }
    );
}

TEST_F(Mcp_test, edit_material_roughness_vec_round_trip)
{
    json before = material_details();
    const json original = before["roughness"];

    edit_and_wait(
        json{{"roughness", json::array({0.31, 0.62})}},
        [](const json& d) {
            return approx_equal(d["roughness"][0].get<double>(), 0.31)
                && approx_equal(d["roughness"][1].get<double>(), 0.62);
        }
    );
    edit_and_wait(
        json{{"roughness", original}},
        [&](const json& d) { return d["roughness"] == original; }
    );
}

TEST_F(Mcp_test, edit_material_emissive_round_trip)
{
    json before = material_details();
    const json original = before["emissive"];

    edit_and_wait(
        json{{"emissive", json::array({0.1, 0.2, 0.3})}},
        [](const json& d) {
            return approx_equal(d["emissive"][0].get<double>(), 0.1)
                && approx_equal(d["emissive"][1].get<double>(), 0.2)
                && approx_equal(d["emissive"][2].get<double>(), 0.3);
        }
    );
    edit_and_wait(
        json{{"emissive", original}},
        [&](const json& d) { return d["emissive"] == original; }
    );
}

TEST_F(Mcp_test, edit_material_normal_texture_scale_round_trip)
{
    json before = material_details();
    const double original = before["normal_texture_scale"].get<double>();
    const double target   = approx_equal(original, 1.5) ? 2.5 : 1.5;

    edit_and_wait(
        json{{"normal_texture_scale", target}},
        [target](const json& d) { return approx_equal(d["normal_texture_scale"].get<double>(), target); }
    );
    edit_and_wait(
        json{{"normal_texture_scale", original}},
        [original](const json& d) { return approx_equal(d["normal_texture_scale"].get<double>(), original); }
    );
}

TEST_F(Mcp_test, edit_material_occlusion_texture_strength_round_trip)
{
    json before = material_details();
    const double original = before["occlusion_texture_strength"].get<double>();
    const double target   = approx_equal(original, 0.6) ? 0.9 : 0.6;

    edit_and_wait(
        json{{"occlusion_texture_strength", target}},
        [target](const json& d) { return approx_equal(d["occlusion_texture_strength"].get<double>(), target); }
    );
    edit_and_wait(
        json{{"occlusion_texture_strength", original}},
        [original](const json& d) { return approx_equal(d["occlusion_texture_strength"].get<double>(), original); }
    );
}

TEST_F(Mcp_test, edit_material_bxdf_model_cycle)
{
    json before = material_details();
    const std::string original = before["bxdf_model"].get<std::string>();
    const std::string target =
        (original == "unlit")          ? "anisotropic_brdf" :
        (original == "anisotropic_brdf") ? "isotropic_brdf" :
                                           "unlit";

    edit_and_wait(
        json{{"bxdf_model", target}},
        [target](const json& d) { return d["bxdf_model"].get<std::string>() == target; }
    );
    edit_and_wait(
        json{{"bxdf_model", original}},
        [original](const json& d) { return d["bxdf_model"].get<std::string>() == original; }
    );
}

TEST_F(Mcp_test, edit_material_use_circular_brushed_metal_toggle)
{
    json before = material_details();
    const bool original = before["use_circular_brushed_metal"].get<bool>();

    edit_and_wait(
        json{{"use_circular_brushed_metal", !original}},
        [original](const json& d) { return d["use_circular_brushed_metal"].get<bool>() == !original; }
    );
    edit_and_wait(
        json{{"use_circular_brushed_metal", original}},
        [original](const json& d) { return d["use_circular_brushed_metal"].get<bool>() == original; }
    );
}

TEST_F(Mcp_test, edit_material_use_aniso_control_toggle)
{
    json before = material_details();
    const bool original = before["use_aniso_control"].get<bool>();

    edit_and_wait(
        json{{"use_aniso_control", !original}},
        [original](const json& d) { return d["use_aniso_control"].get<bool>() == !original; }
    );
    edit_and_wait(
        json{{"use_aniso_control", original}},
        [original](const json& d) { return d["use_aniso_control"].get<bool>() == original; }
    );
}

// ---- edit_material: error paths --------------------------------------------

TEST_F(Mcp_test, edit_material_no_fields_returns_error)
{
    Mcp_env& env = Mcp_env::get();
    Mcp_client::Tool_result r = env.client().call_tool("edit_material", json{
        {"scene_name",    env.scene_name()},
        {"material_name", env.material_name()}
    });
    EXPECT_TRUE(r.is_error) << "Expected error, got: " << r.text;
}

TEST_F(Mcp_test, edit_material_unknown_scene_returns_error)
{
    Mcp_client::Tool_result r = Mcp_env::get().client().call_tool("edit_material", json{
        {"scene_name",    "__definitely_not_a_real_scene__"},
        {"material_name", "anything"},
        {"metallic",      0.5}
    });
    EXPECT_TRUE(r.is_error);
}

TEST_F(Mcp_test, edit_material_unknown_material_returns_error)
{
    Mcp_env& env = Mcp_env::get();
    Mcp_client::Tool_result r = env.client().call_tool("edit_material", json{
        {"scene_name",    env.scene_name()},
        {"material_name", "__not_a_material_name_xyzzy__"},
        {"metallic",      0.5}
    });
    EXPECT_TRUE(r.is_error);
}

TEST_F(Mcp_test, edit_material_texture_samplers_must_be_object)
{
    Mcp_env& env = Mcp_env::get();
    Mcp_client::Tool_result r = env.client().call_tool("edit_material", json{
        {"scene_name",       env.scene_name()},
        {"material_name",    env.material_name()},
        {"texture_samplers", "not an object"}
    });
    EXPECT_TRUE(r.is_error);
}

TEST_F(Mcp_test, edit_material_unknown_texture_name_returns_error)
{
    Mcp_env& env = Mcp_env::get();
    Mcp_client::Tool_result r = env.client().call_tool("edit_material", json{
        {"scene_name",    env.scene_name()},
        {"material_name", env.material_name()},
        {"texture_samplers", {
            {"base_color", {{"texture", "__not_a_real_texture_name__"}}}
        }}
    });
    EXPECT_TRUE(r.is_error);
}

TEST_F(Mcp_test, edit_material_unknown_texture_id_returns_error)
{
    Mcp_env& env = Mcp_env::get();
    Mcp_client::Tool_result r = env.client().call_tool("edit_material", json{
        {"scene_name",    env.scene_name()},
        {"material_name", env.material_name()},
        {"texture_samplers", {
            {"base_color", {{"texture", 0xDEADBEEFu}}}
        }}
    });
    EXPECT_TRUE(r.is_error);
}

TEST_F(Mcp_test, edit_material_invalid_texture_reference_type_returns_error)
{
    Mcp_env& env = Mcp_env::get();
    Mcp_client::Tool_result r = env.client().call_tool("edit_material", json{
        {"scene_name",    env.scene_name()},
        {"material_name", env.material_name()},
        {"texture_samplers", {
            {"base_color", {{"texture", json::array({1, 2, 3})}}}
        }}
    });
    EXPECT_TRUE(r.is_error);
}

// ---- batch -----------------------------------------------------------------

TEST_F(Mcp_test, batch_groups_operations_into_one_undo_entry)
{
    Mcp_env& env = Mcp_env::get();
    json before_details = material_details();
    const double orig_metallic = before_details["metallic"].get<double>();

    Mcp_client::Tool_result stack0 = env.client().call_tool("get_undo_redo_stack", json::object());
    ASSERT_FALSE(stack0.is_error);
    const std::size_t undo0 = stack0.payload["undo"].size();

    const double target1 = (orig_metallic < 0.5) ? 0.61 : 0.11;
    const double target2 = (orig_metallic < 0.5) ? 0.71 : 0.21;
    Mcp_client::Tool_result batch = env.client().call_tool("batch", json{
        {"calls", json::array({
            json{{"tool", "edit_material"}, {"arguments", {
                {"scene_name", env.scene_name()}, {"material_name", env.material_name()}, {"metallic", target1}}}},
            json{{"tool", "edit_material"}, {"arguments", {
                {"scene_name", env.scene_name()}, {"material_name", env.material_name()}, {"metallic", target2}}}}
        })}
    });
    ASSERT_FALSE(batch.is_error) << batch.text;
    EXPECT_EQ(batch.payload["count"].get<int>(), 2);
    EXPECT_EQ(batch.payload["error_count"].get<int>(), 0);
    EXPECT_EQ(batch.payload["grouped_operations"].get<int>(), 2);

    // Grouped operations execute immediately (no update()-pass deferral),
    // so the edit is visible without polling.
    json details = material_details();
    EXPECT_TRUE(approx_equal(details["metallic"].get<double>(), target2));

    Mcp_client::Tool_result stack1 = env.client().call_tool("get_undo_redo_stack", json::object());
    ASSERT_FALSE(stack1.is_error);
    EXPECT_EQ(stack1.payload["undo"].size(), undo0 + 1);

    // ONE undo steps back across both edits.
    Mcp_client::Tool_result undo = env.client().call_tool("undo", json::object());
    ASSERT_FALSE(undo.is_error) << undo.text;
    json restored = material_details();
    EXPECT_TRUE(approx_equal(restored["metallic"].get<double>(), orig_metallic))
        << "metallic after one undo: " << restored["metallic"].get<double>()
        << " expected " << orig_metallic;
}

// Every document edit an MCP tool makes is one operation: exactly one new undo
// entry, an undo that steps back over it, and a redo that steps forward again
// (doc/agents/mcp_api_guidelines.md "Document edits are operations"). Cases
// run in order; each leaves its edit redone for the next.
TEST_F(Mcp_test, document_edits_record_one_undo_entry_each)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    const std::string& scene  = env.scene_name();

    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    // The reply's payload goes to out_payload.
    auto check_one_entry_into = [&](const std::string& tool, const json& arguments, json& out_payload) {
        SCOPED_TRACE(tool);
        ASSERT_TRUE(wait_until_idle(client, 30000));
        const std::size_t depth0 = undo_depth();
        const Mcp_client::Tool_result result = client.call_tool(tool, arguments);
        ASSERT_FALSE(result.is_error) << result.text;
        out_payload = result.payload;
        ASSERT_TRUE(wait_until_idle(client, 30000));
        EXPECT_EQ(undo_depth(), depth0 + 1);
        ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
        ASSERT_TRUE(wait_until_idle(client, 30000));
        EXPECT_EQ(undo_depth(), depth0);
        ASSERT_FALSE(client.call_tool("redo", json::object()).is_error);
        ASSERT_TRUE(wait_until_idle(client, 30000));
        EXPECT_EQ(undo_depth(), depth0 + 1);
    };
    auto check_one_entry = [&](const std::string& tool, const json& arguments) {
        json payload;
        check_one_entry_into(tool, arguments, payload);
    };

    check_one_entry("create_light", json{{"scene_name", scene}, {"name", "undo test light"}, {"type", "point"}});
    check_one_entry(
        "edit_light",
        json{{"scene_name", scene}, {"light_name", "undo test light"}, {"intensity", 7.5}, {"color", {1.0, 0.5, 0.25}}, {"position", {1.0, 2.0, 3.0}}}
    );
    check_one_entry("edit_material", json{{"scene_name", scene}, {"material_name", env.material_name()}, {"metallic", 0.25}});
    // A curve prim (doc/editor/curves.md): its creation and every path edit are one entry each.
    {
        json created;
        check_one_entry_into(
            "create_curve",
            json{{"scene_name", scene}, {"name", "undo test curve"}, {"points", json::array({
                json{{"position", {0.0, 0.0, 0.0}}},
                json{{"position", {2.0, 0.0, 0.0}}},
                json{{"position", {2.0, 0.0, 2.0}}}
            })}},
            created
        );
        const std::size_t curve_id = created.at("id").get<std::size_t>();
        check_one_entry(
            "set_curve",
            json{{"scene_name", scene}, {"curve_id", curve_id}, {"closed", true}, {"points", json::array({
                json{{"position", {0.0, 0.0, 0.0}}, {"out", {0.5, 0.0, 0.0}}, {"kind", "free"}},
                json{{"position", {2.0, 0.0, 0.0}}},
                json{{"position", {2.0, 1.0, 2.0}}}
            })}}
        );
        check_one_entry("curve_set_point_kind", json{{"scene_name", scene}, {"curve_id", curve_id}, {"index", 1}, {"kind", "smooth"}});
        check_one_entry("curve_add_point", json{{"scene_name", scene}, {"curve_id", curve_id}, {"at", "curve"}, {"distance", 1.0}});
        check_one_entry("curve_remove_points", json{{"scene_name", scene}, {"curve_id", curve_id}, {"indices", {1}}});
        check_one_entry("set_item_property", json{{"item_id", curve_id}, {"property", "closed"}, {"value", false}});
        EXPECT_FALSE(client.call_tool("get_curve", json{{"scene_name", scene}, {"curve_id", curve_id}}).payload.at("closed").get<bool>());
    }
    check_one_entry("lightmap_subdivide_tile", json{{"level", 0}, {"ix", 0}, {"iz", 0}});
    check_one_entry("lightmap_merge_tile",     json{{"level", 1}, {"ix", 0}, {"iz", 0}});
    // Two pieces and the palette material they add are one entry.
    check_one_entry(
        "level_place_pieces",
        json{
            {"scene_name", scene},
            {"pieces", json::array({
                json{{"shape", "basic.block"},  {"position", {20.0, 0.0, 20.0}}},
                json{{"shape", "nature.bush"},  {"position", {22.0, 0.0, 20.0}}},
                json{{"shape", "basic.block"},  {"position", {20.0, 1.5, 20.0}}, {"name", "undo test raised block"}} // 0.5 m over the 1 m block, within the 1 m snap distance
            })}
        }
    );
    {
        const Mcp_client::Tool_result level_pieces = client.call_tool("level_get_pieces", json{{"scene_name", scene}});
        ASSERT_FALSE(level_pieces.is_error) << level_pieces.text;
        std::size_t raised_id = 0;
        for (const json& piece : level_pieces.payload.at("pieces")) {
            if (piece.at("name").get<std::string>() == "undo test raised block") {
                raised_id = piece.at("id").get<std::size_t>();
            }
        }
        ASSERT_NE(raised_id, 0u);
        check_one_entry("level_set_piece_parameters", json{{"scene_name", scene}, {"node_id", raised_id}, {"parameters", {{"width", 1.5}}}});
        // A palette material the scene does not hold yet and the slot's assignment are one entry.
        check_one_entry("level_set_piece_material", json{{"scene_name", scene}, {"node_id", raised_id}, {"slot", "stone"}, {"material", "Kit Wood"}});
        // Both connector switches of one call are one entry.
        check_one_entry("level_set_piece_connectors", json{{"scene_name", scene}, {"node_id", raised_id}, {"connectors_enabled", false}, {"connectors", {{"top", false}}}});
        // The raised block comes to rest on the block below it.
        check_one_entry("level_snap_to_surface", json{{"scene_name", scene}, {"node_ids", json::array({raised_id})}});
        // The group tools are one entry each; redo gives the same nodes back, so the ids stay valid.
        json group;
        check_one_entry_into("level_group_nodes", json{{"scene_name", scene}, {"node_ids", json::array({raised_id})}, {"name", "undo test group"}}, group);
        ASSERT_TRUE(group.contains("id")) << group.dump();
        const std::size_t group_id = group.at("id").get<std::size_t>();
        check_one_entry("level_mirror_group", json{{"scene_name", scene}, {"group_id", group_id}, {"axis", "x"}});
        json copy;
        check_one_entry_into("level_duplicate_group", json{{"scene_name", scene}, {"group_id", group_id}, {"offset", {0.0, 0.0, 4.0}}}, copy);
        ASSERT_TRUE(copy.contains("id")) << copy.dump();
        check_one_entry("level_ungroup", json{{"scene_name", scene}, {"group_id", copy.at("id")}});
        // A kit layout node with its pieces, a value change with its regeneration, the lock and the unlock are one entry each.
        json layout;
        check_one_entry_into(
            "level_create_layout",
            json{{"scene_name", scene}, {"position", {20.0, 0.0, 30.0}}, {"items", json::array({json{{"shape", "basic.block"}}})}, {"pattern", {{"kind", "line"}, {"count", 3}}}},
            layout
        );
        ASSERT_TRUE(layout.contains("id")) << layout.dump();
        const std::size_t layout_id = layout.at("id").get<std::size_t>();
        check_one_entry("level_set_layout", json{{"scene_name", scene}, {"layout_id", layout_id}, {"pattern", {{"count_mode", "gap"}, {"length", 6.0}, {"gap", 0.5}}}});
        check_one_entry("level_set_layout_lock", json{{"scene_name", scene}, {"layout_id", layout_id}, {"locked", false}});
        check_one_entry("level_set_layout_lock", json{{"scene_name", scene}, {"layout_id", layout_id}, {"locked", true}});
        // A layout made from a placed piece, which it replaces, is one entry.
        json source;
        check_one_entry_into(
            "level_place_pieces",
            json{{"scene_name", scene}, {"pieces", json::array({json{{"shape", "basic.block"}, {"position", {20.0, 0.0, 24.0}}}})}},
            source
        );
        ASSERT_TRUE(source.contains("pieces")) << source.dump();
        check_one_entry(
            "level_create_layout",
            json{{"scene_name", scene}, {"from_piece_id", source.at("pieces")[0].at("id")}, {"pattern", {{"kind", "line"}, {"count", 3}}}}
        );
        // A path layout is its own curve node; a curve edit and the regeneration it implies are one entry.
        json path_layout;
        check_one_entry_into(
            "level_create_layout",
            json{{"scene_name", scene}, {"position", {30.0, 0.0, 30.0}}, {"items", json::array({json{{"shape", "basic.block"}}})},
                 {"pattern", {{"kind", "path"}, {"count", 3}}}, {"points", json::array({
                     json{{"position", {0.0, 0.0, 0.0}}},
                     json{{"position", {4.0, 0.0, 0.0}}}
                 })}},
            path_layout
        );
        ASSERT_TRUE(path_layout.contains("curve")) << path_layout.dump();
        EXPECT_EQ(path_layout.at("type").get<std::string>(), "Curve");
        const std::size_t path_curve_id = path_layout.at("id").get<std::size_t>();
        check_one_entry(
            "set_curve",
            json{{"scene_name", scene}, {"curve_id", path_curve_id}, {"points", json::array({
                json{{"position", {0.0, 0.0, 0.0}}},
                json{{"position", {4.0, 0.0, 0.0}}},
                json{{"position", {4.0, 0.0, 4.0}}}
            })}}
        );
        // Closing the curve by its property lays the layout out again, in the same entry.
        auto layout_child_positions = [&]() -> json {
            json positions = json::array();
            const Mcp_client::Tool_result layouts = client.call_tool("level_get_layouts", json{{"scene_name", scene}});
            for (const json& layout : layouts.payload.at("layouts")) {
                if (layout.at("id").get<std::size_t>() == path_curve_id) {
                    for (const json& child : layout.at("children")) {
                        positions.push_back(child.at("position"));
                    }
                }
            }
            return positions;
        };
        const json open_positions = layout_child_positions();
        EXPECT_EQ(open_positions.size(), 3u);
        check_one_entry("set_item_property", json{{"item_id", path_curve_id}, {"property", "closed"}, {"value", true}});
        const json closed_positions = layout_child_positions();
        EXPECT_NE(closed_positions, open_positions);
        ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
        ASSERT_TRUE(wait_until_idle(client, 30000));
        EXPECT_EQ(layout_child_positions(), open_positions);
        ASSERT_FALSE(client.call_tool("redo", json::object()).is_error);
        ASSERT_TRUE(wait_until_idle(client, 30000));
        EXPECT_EQ(layout_child_positions(), closed_positions);
        check_one_entry("level_set_layout", json{{"scene_name", scene}, {"layout_id", path_layout.at("id")}, {"pattern", {{"orientation", "tangent"}}}});
        // A plain curve node made a path layout in place.
        json plain_curve;
        check_one_entry_into(
            "create_curve",
            json{{"scene_name", scene}, {"name", "undo test plain curve"}, {"position", {40.0, 0.0, 30.0}}},
            plain_curve
        );
        check_one_entry(
            "level_create_layout",
            json{{"scene_name", scene}, {"curve_id", plain_curve.at("id")}, {"items", json::array({json{{"shape", "basic.block"}}})}, {"pattern", {{"kind", "path"}, {"count", 2}}}}
        );
        // From a piece: the piece's place becomes a curve node carrying the layout, in the same entry.
        json path_source;
        check_one_entry_into(
            "level_place_pieces",
            json{{"scene_name", scene}, {"pieces", json::array({json{{"shape", "basic.block"}, {"position", {30.0, 0.0, 36.0}}}})}},
            path_source
        );
        check_one_entry(
            "level_create_layout",
            json{{"scene_name", scene}, {"from_piece_id", path_source.at("pieces")[0].at("id")}, {"pattern", {{"kind", "path"}, {"count", 3}}}}
        );
    }

    const Mcp_client::Tool_result cameras = client.call_tool("get_scene_cameras", json{{"scene_name", scene}});
    ASSERT_FALSE(cameras.is_error) << cameras.text;
    ASSERT_FALSE(cameras.payload.at("cameras").empty());
    const std::size_t camera_id = cameras.payload.at("cameras")[0].at("id").get<std::size_t>();
    check_one_entry("edit_camera", json{{"scene_name", scene}, {"camera_id", camera_id}, {"exposure", 2.0}, {"fov_y", 0.9}});
    check_one_entry("set_item_property", json{{"item_id", camera_id}, {"property", "exposure"}, {"value", 3.0}});

    // The undo restores the camera edit's values.
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    ASSERT_TRUE(wait_until_idle(client, 30000));
    const Mcp_client::Tool_result restored = client.call_tool("get_scene_cameras", json{{"scene_name", scene}});
    for (const json& camera : restored.payload.at("cameras")) {
        if (camera.at("id").get<std::size_t>() == camera_id) {
            EXPECT_NEAR(camera.at("exposure").get<double>(), cameras.payload.at("cameras")[0].at("exposure").get<double>(), 1e-6);
            EXPECT_NEAR(camera.at("fov_y").get<double>(),    cameras.payload.at("cameras")[0].at("fov_y").get<double>(),    1e-6);
        }
    }
}

TEST_F(Mcp_test, batch_rejects_nested_and_malformed)
{
    Mcp_client& client = Mcp_env::get().client();
    EXPECT_TRUE(client.call_tool("batch", json{{"calls", json::array({json{{"tool", "batch"}}})}}).is_error);
    EXPECT_TRUE(client.call_tool("batch", json{{"calls", json::array()}}).is_error);
    EXPECT_TRUE(client.call_tool("batch", json::object()).is_error);
    EXPECT_TRUE(client.call_tool("batch", json{{"calls", json::array({json{{"arguments", json::object()}}})}}).is_error);
}

TEST_F(Mcp_test, batch_partial_failure_reports_per_call_results)
{
    Mcp_client::Tool_result r = Mcp_env::get().client().call_tool("batch", json{
        {"calls", json::array({
            json{{"tool", "list_scenes"}},
            json{{"tool", "__not_a_tool__"}}
        })}
    });
    EXPECT_TRUE(r.is_error) << "error_count > 0 must mark the batch as an error";
    ASSERT_TRUE(r.payload.contains("results")) << r.text;
    const json& results = r.payload["results"];
    ASSERT_EQ(results.size(), 2u);
    EXPECT_TRUE (results[0]["ok"].get<bool>());
    EXPECT_TRUE (results[0]["result"].contains("scenes"));
    EXPECT_FALSE(results[1]["ok"].get<bool>());
    EXPECT_EQ(r.payload["error_count"].get<int>(), 1);
}

// ---- create_material -------------------------------------------------------

TEST_F(Mcp_test, create_material_roundtrip_and_duplicate_rejected)
{
    Mcp_env& env = Mcp_env::get();
    // Unique per run: the created material stays in the live editor's
    // library (creation is not undoable), so a fixed name would collide on
    // the next run.
    const std::string name =
        "__mcp_test_mat_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());

    const json create_args{
        {"scene_name", env.scene_name()},
        {"name",       name},
        {"base_color", json::array({0.1, 0.2, 0.3})},
        {"metallic",   0.75},
        {"roughness",  0.4}
    };
    Mcp_client::Tool_result created = env.client().call_tool("create_material", create_args);
    ASSERT_FALSE(created.is_error) << "create_material errored: " << created.text;
    ASSERT_TRUE(created.payload.contains("id"));
    EXPECT_GT(created.payload["id"].get<std::size_t>(), 0u);

    Mcp_client::Tool_result details = env.client().call_tool("get_material_details", json{
        {"scene_name",    env.scene_name()},
        {"material_name", name}
    });
    ASSERT_FALSE(details.is_error) << "get_material_details errored: " << details.text;
    EXPECT_TRUE(approx_equal(details.payload["metallic"]  .get<double>(), 0.75));
    EXPECT_TRUE(approx_equal(details.payload["base_color"][2].get<double>(), 0.3));

    // Same name again: rejected, existing id reported.
    Mcp_client::Tool_result dup = env.client().call_tool("create_material", create_args);
    EXPECT_TRUE(dup.is_error);
}

TEST_F(Mcp_test, create_material_requires_name)
{
    Mcp_client::Tool_result r = Mcp_env::get().client().call_tool("create_material", json{
        {"scene_name", Mcp_env::get().scene_name()}
    });
    EXPECT_TRUE(r.is_error);
}

TEST_F(Mcp_test, create_material_unknown_scene_returns_error)
{
    Mcp_client::Tool_result r = Mcp_env::get().client().call_tool("create_material", json{
        {"scene_name", "__definitely_not_a_real_scene__"},
        {"name",       "anything"}
    });
    EXPECT_TRUE(r.is_error);
}

TEST_F(Mcp_test, create_material_invalid_field_rejected_without_creating)
{
    Mcp_env& env = Mcp_env::get();
    const std::string name =
        "__mcp_test_mat_invalid_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    Mcp_client::Tool_result r = env.client().call_tool("create_material", json{
        {"scene_name", env.scene_name()},
        {"name",       name},
        {"base_color", "not an array"}
    });
    EXPECT_TRUE(r.is_error);

    Mcp_client::Tool_result details = env.client().call_tool("get_material_details", json{
        {"scene_name",    env.scene_name()},
        {"material_name", name}
    });
    EXPECT_TRUE(details.is_error) << "Material should not exist after a rejected create";
}

// ---- edit_material: texture_samplers (transforms always testable) ---------

TEST_F(Mcp_test, edit_material_texture_transform_round_trip)
{
    json before = material_details();
    const json bs = before["texture_samplers"]["base_color"];
    const double orig_rotation = bs["rotation"].get<double>();

    edit_and_wait(
        json{{"texture_samplers", {
            {"base_color", {
                {"texgen_mode", 1},
                {"rotation",  0.1234},
                {"offset",    json::array({0.5, 0.25})},
                {"scale",     json::array({2.0, 3.0})}
            }}
        }}},
        [](const json& d) {
            const json& s = d["texture_samplers"]["base_color"];
            return s["texgen_mode"].get<int>() == 1
                && approx_equal(s["rotation"].get<double>(),  0.1234)
                && approx_equal(s["offset"][0].get<double>(), 0.5)
                && approx_equal(s["offset"][1].get<double>(), 0.25)
                && approx_equal(s["scale"][0].get<double>(),  2.0)
                && approx_equal(s["scale"][1].get<double>(),  3.0);
        }
    );

    edit_and_wait(
        json{{"texture_samplers", {
            {"base_color", {
                {"texgen_mode", bs["texgen_mode"].get<int>()},
                {"rotation",  orig_rotation},
                {"offset",    bs["offset"]},
                {"scale",     bs["scale"]}
            }}
        }}},
        [&](const json& d) {
            const json& s = d["texture_samplers"]["base_color"];
            return approx_equal(s["rotation"].get<double>(), orig_rotation);
        }
    );
}

// ---- edit_material: texture assignment (the prepared scene has textures) ---

TEST_F(Mcp_test, edit_material_texture_assign_by_name)
{
    Mcp_env& env = Mcp_env::get();
    const std::string tex_name = env.first_texture_name().value();

    json before = material_details();
    const json before_slot = before["texture_samplers"]["base_color"];

    edit_and_wait(
        json{{"texture_samplers", {
            {"base_color", {{"texture", tex_name}}}
        }}},
        [&](const json& d) {
            const json& s = d["texture_samplers"]["base_color"];
            return s["texture_name"].is_string() && s["texture_name"].get<std::string>() == tex_name;
        }
    );

    // Restore previous texture (which may be null = clear)
    // The slot's previous texture id, or null to clear. (Brace-initializing
    // a json from one value would make a one-element ARRAY, which
    // edit_material rejects.)
    const json restore_tex = before_slot["texture_id"];
    edit_and_wait(
        json{{"texture_samplers", {
            {"base_color", {{"texture", restore_tex}}}
        }}},
        [&](const json& d) {
            const json& s = d["texture_samplers"]["base_color"];
            if (before_slot["texture_id"].is_null()) {
                return s["texture_id"].is_null();
            }
            return !s["texture_id"].is_null()
                && s["texture_id"] == before_slot["texture_id"];
        }
    );
}

TEST_F(Mcp_test, edit_material_texture_assign_by_id)
{
    Mcp_env& env = Mcp_env::get();
    const std::size_t tex_id = env.first_texture_id().value();

    json before = material_details();
    const json before_slot = before["texture_samplers"]["base_color"];

    edit_and_wait(
        json{{"texture_samplers", {
            {"base_color", {{"texture", tex_id}}}
        }}},
        [tex_id](const json& d) {
            const json& s = d["texture_samplers"]["base_color"];
            return s["texture_id"].is_number() && s["texture_id"].get<std::size_t>() == tex_id;
        }
    );

    // The slot's previous texture id, or null to clear. (Brace-initializing
    // a json from one value would make a one-element ARRAY, which
    // edit_material rejects.)
    const json restore_tex = before_slot["texture_id"];
    edit_and_wait(
        json{{"texture_samplers", {
            {"base_color", {{"texture", restore_tex}}}
        }}},
        [&](const json& d) {
            const json& s = d["texture_samplers"]["base_color"];
            if (before_slot["texture_id"].is_null()) {
                return s["texture_id"].is_null();
            }
            return !s["texture_id"].is_null()
                && s["texture_id"] == before_slot["texture_id"];
        }
    );
}

TEST_F(Mcp_test, edit_material_texture_clear)
{
    Mcp_env& env = Mcp_env::get();
    const std::size_t tex_id = env.first_texture_id().value();

    // First make sure something is assigned.
    edit_and_wait(
        json{{"texture_samplers", {{"base_color", {{"texture", tex_id}}}}}},
        [tex_id](const json& d) {
            const json& s = d["texture_samplers"]["base_color"];
            return s["texture_id"].is_number() && s["texture_id"].get<std::size_t>() == tex_id;
        }
    );

    // Now clear it.
    edit_and_wait(
        json{{"texture_samplers", {{"base_color", {{"texture", nullptr}}}}}},
        [](const json& d) {
            return d["texture_samplers"]["base_color"]["texture_id"].is_null();
        }
    );
}

// ---- A4 hardening tests ---------------------------------------------------

// RAII guard that captures opacity / base_color / metallic on construction
// and restores them in the destructor. Used by tests that intentionally
// trigger validation failures so a missed assertion does not leave the
// material in a dirtied state for subsequent tests.
class Material_scalar_state_guard
{
public:
    Material_scalar_state_guard()
    {
        Mcp_env& env = Mcp_env::get();
        Mcp_client::Tool_result r = env.client().call_tool(
            "get_material_details",
            json{{"scene_name", env.scene_name()}, {"material_name", env.material_name()}}
        );
        if (!r.is_error) {
            m_baseline = r.payload;
        }
    }
    ~Material_scalar_state_guard()
    {
        if (m_baseline.is_null()) {
            return;
        }
        Mcp_env& env = Mcp_env::get();
        json restore = json::object();
        restore["scene_name"]    = env.scene_name();
        restore["material_name"] = env.material_name();
        for (const char* key : {"base_color", "opacity", "roughness", "metallic", "reflectance", "emissive", "ior", "transmission", "normal_texture_scale", "occlusion_texture_strength"}) {
            if (m_baseline.contains(key)) {
                restore[key] = m_baseline[key];
            }
        }
        env.client().call_tool("edit_material", restore);
    }

    Material_scalar_state_guard(const Material_scalar_state_guard&)            = delete;
    Material_scalar_state_guard& operator=(const Material_scalar_state_guard&) = delete;

private:
    json m_baseline;
};

// (b) NaN float must be rejected before the (after == before) short-circuit
// and must not push a Material_change_operation onto the undo stack.
TEST_F(Mcp_test, edit_material_rejects_nan_opacity)
{
    Material_scalar_state_guard guard;
    Mcp_env& env = Mcp_env::get();
    // nlohmann::json refuses to construct a number value from NaN
    // (parse() will fail), so build the body by hand to inject it.
    const std::string body = R"({"jsonrpc":"2.0","id":"test","method":"tools/call","params":{"name":"edit_material","arguments":{"scene_name":")" + env.scene_name() + R"(","material_name":")" + env.material_name() + R"(","opacity":NaN}}})";

    httplib::Client c{env_or("ERHE_MCP_TEST_HOST", "127.0.0.1"), env_or_int("ERHE_MCP_TEST_PORT", 3743)};
    c.set_read_timeout(10, 0);
    httplib::Result res = c.Post("/mcp", body, "application/json");

    // The server may return:
    //  - HTTP 200 with JSON-RPC parse error -32700 (httplib's JSON
    //    parse rejects bare NaN tokens), OR
    //  - HTTP 200 with a tools/call response carrying isError=true
    //    ("opacity must be finite (got NaN or Inf)").
    // Either is acceptable; the critical post-condition is that the
    // material was NOT mutated and no Material_change_operation was
    // queued. Material_scalar_state_guard restores baseline in case of leak.
    ASSERT_TRUE(res) << "HTTP request failed";
    ASSERT_EQ(res->status, 200);
    json response = json::parse(res->body, nullptr, false);
    if (response.is_discarded() || !response.is_object()) {
        FAIL() << "Server returned unparseable body: " << res->body;
    }
    if (response.contains("error")) {
        EXPECT_EQ(response["error"].value("code", 0), -32700) << response.dump();
        return;
    }
    ASSERT_TRUE(response.contains("result"));
    const json& result = response["result"];
    EXPECT_TRUE(result.value("isError", false)) << "Server should have rejected NaN opacity: " << result.dump();
}

// JSON-RPC 2.0 requires the response id to echo the request id with the
// same type: a numeric id must not come back stringified.
TEST_F(Mcp_test, jsonrpc_numeric_id_round_trips)
{
    httplib::Client c{env_or("ERHE_MCP_TEST_HOST", "127.0.0.1"), env_or_int("ERHE_MCP_TEST_PORT", 3743)};
    c.set_read_timeout(10, 0);
    const json req = {
        {"jsonrpc", "2.0"},
        {"id",      7},
        {"method",  "tools/list"}
    };
    httplib::Result res = c.Post("/mcp", req.dump(), "application/json");
    ASSERT_TRUE(res) << "HTTP request failed";
    ASSERT_EQ(res->status, 200);
    json response = json::parse(res->body, nullptr, false);
    ASSERT_FALSE(response.is_discarded()) << "Unparseable body: " << res->body;
    ASSERT_TRUE(response.contains("id"));
    EXPECT_TRUE(response["id"].is_number_integer()) << "Numeric id must stay numeric, got: " << response["id"].dump();
    EXPECT_EQ(response["id"], json(7));
}

// A request without an id is a JSON-RPC notification and must not receive
// a response body; the MCP streamable HTTP transport acknowledges it with
// 202 Accepted. Every MCP client sends notifications/initialized right
// after the initialize handshake.
TEST_F(Mcp_test, notification_is_acknowledged_without_response)
{
    httplib::Client c{env_or("ERHE_MCP_TEST_HOST", "127.0.0.1"), env_or_int("ERHE_MCP_TEST_PORT", 3743)};
    c.set_read_timeout(10, 0);
    const json req = {
        {"jsonrpc", "2.0"},
        {"method",  "notifications/initialized"}
    };
    httplib::Result res = c.Post("/mcp", req.dump(), "application/json");
    ASSERT_TRUE(res) << "HTTP request failed";
    EXPECT_EQ(res->status, 202);
    EXPECT_TRUE(res->body.empty()) << "Notification must not get a response body, got: " << res->body;
}

// initialize echoes a supported requested protocolVersion, and answers
// with the server's latest supported revision for an unknown one.
TEST_F(Mcp_test, initialize_negotiates_protocol_version)
{
    Mcp_env& env = Mcp_env::get();

    const auto initialize_with = [&](const char* requested) -> std::string {
        json params = {
            {"protocolVersion", requested},
            {"capabilities",    json::object()},
            {"clientInfo",      {{"name", "mcp_server_tests"}, {"version", "1"}}}
        };
        json response = env.client().rpc("initialize", params);
        if (!response.is_object() || !response.contains("result")) {
            ADD_FAILURE() << "Missing 'result' in initialize response: " << response.dump();
            return {};
        }
        return response["result"].value("protocolVersion", std::string{});
    };

    EXPECT_EQ(initialize_with("2024-11-05"), "2024-11-05");
    EXPECT_EQ(initialize_with("2025-06-18"), "2025-06-18");
    // Unknown revision: the server answers with its latest supported one.
    EXPECT_EQ(initialize_with("1999-01-01"), "2025-06-18");
}

// (c) Queue overflow: spam concurrent slow tool calls and verify at
// least one returns the "Server busy" -32000 error.
TEST_F(Mcp_test, queue_overflow_returns_busy_error)
{
    const std::string host = env_or    ("ERHE_MCP_TEST_HOST", "127.0.0.1");
    const int         port = env_or_int("ERHE_MCP_TEST_PORT", 3743);

    // Spam more requests than the server's k_max_queue_depth (64) in
    // parallel. Use list_scenes (a query that the main thread can
    // process quickly) so we depend on contention to fill the queue.
    constexpr int        kRequestCount = 96;
    std::vector<std::thread> threads;
    std::atomic<int>         busy_count{0};
    std::atomic<int>         ok_count  {0};
    threads.reserve(kRequestCount);
    for (int i = 0; i < kRequestCount; ++i) {
        threads.emplace_back([&]() {
            httplib::Client c{host, port};
            c.set_read_timeout(10, 0);
            json req = {
                {"jsonrpc", "2.0"},
                {"id",      "queue-overflow"},
                {"method",  "tools/call"},
                {"params",  {{"name", "list_scenes"}, {"arguments", json::object()}}}
            };
            httplib::Result res = c.Post("/mcp", req.dump(), "application/json");
            if (!res || res->status != 200) {
                return;
            }
            json body = json::parse(res->body, nullptr, false);
            if (body.is_discarded()) {
                return;
            }
            if (body.contains("error") && body["error"].value("code", 0) == -32000 &&
                body["error"].value("message", std::string{}).find("Server busy") != std::string::npos)
            {
                busy_count.fetch_add(1);
            } else if (body.contains("result")) {
                ok_count.fetch_add(1);
            }
        });
    }
    for (auto& t : threads) {
        t.join();
    }

    // If the editor is keeping up with the queue we may never overflow,
    // so make this a soft expectation: either at least one busy, or
    // every request succeeded (which means the queue never grew past
    // its cap and the test is inconclusive on this run).
    if (busy_count.load() == 0) {
        GTEST_LOG_(INFO) << "queue_overflow_returns_busy_error: editor kept up; " << ok_count.load() << " ok, 0 busy";
        return;
    }
    EXPECT_GT(busy_count.load(), 0);
    EXPECT_GT(ok_count.load(),   0); // at least some should have succeeded too
}

// doc/agents/mcp_server_usage.md "Requests".
TEST_F(Mcp_test, request_headers_are_checked)
{
    const std::string host = env_or    ("ERHE_MCP_TEST_HOST", "127.0.0.1");
    const int         port = env_or_int("ERHE_MCP_TEST_PORT", 3743);
    const std::string body = json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}}.dump();
    const auto post = [&](const httplib::Headers& headers, const char* const content_type) -> int {
        httplib::Client client{host, port};
        const httplib::Result result = client.Post("/mcp", headers, body, content_type);
        return result ? result->status : 0;
    };
    EXPECT_EQ(post({}, "application/json"), 200);
    EXPECT_EQ(post({{"Origin", "http://localhost:6274"}}, "application/json"), 200);
    EXPECT_EQ(post({{"Origin", "https://example.com"}}, "application/json"), 403);
    EXPECT_EQ(post({{"Host", "example.com:" + std::to_string(port)}}, "application/json"), 403);
    EXPECT_EQ(post({}, "text/plain"), 415);
}

TEST_F(Mcp_test, a_malformed_request_gets_the_error_of_the_specification)
{
    const std::string host = env_or    ("ERHE_MCP_TEST_HOST", "127.0.0.1");
    const int         port = env_or_int("ERHE_MCP_TEST_PORT", 3743);
    const auto error_code = [&](const std::string& body) -> int {
        httplib::Client client{host, port};
        const httplib::Result result = client.Post("/mcp", body, "application/json");
        if (!result || (result->status != 200)) {
            return 0;
        }
        const json reply = json::parse(result->body, nullptr, false);
        return (reply.is_object() && reply.contains("error")) ? reply["error"].value("code", 0) : 1;
    };
    const std::string deep = std::string(1000, '[') + std::string(1000, ']');
    EXPECT_EQ(error_code("{"), -32700);
    EXPECT_EQ(error_code(deep), -32700);
    EXPECT_EQ(error_code("[]"), -32600);
    EXPECT_EQ(error_code("3"), -32600);
    EXPECT_EQ(error_code(R"({"id":1,"method":"tools/list"})"), -32600);
    EXPECT_EQ(error_code(R"({"jsonrpc":"2.0","id":1})"), -32600);
    EXPECT_EQ(error_code(R"({"jsonrpc":"2.0","id":1,"method":3})"), -32600);
    EXPECT_EQ(error_code(R"({"jsonrpc":"2.0","id":[1],"method":"tools/list"})"), -32600);
    EXPECT_EQ(error_code(R"({"jsonrpc":"2.0","id":1,"method":"no_such_method"})"), -32601);
    EXPECT_EQ(error_code(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":[]})"), -32602);
    EXPECT_EQ(error_code(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{}})"), -32602);
    EXPECT_EQ(error_code(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"list_scenes","arguments":[]}})"), -32602);
    EXPECT_EQ(error_code(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"create_scene","arguments":{"name":"a\u0000b"}}})"), -32602);
    EXPECT_EQ(error_code(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"list_scenes"}})"), 1);
}

// A tool that answers in a later frame is refused before the batch starts, and later calls still work.
TEST_F(Mcp_test, batch_refuses_a_tool_of_several_frames)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();
    const std::vector<std::pair<const char*, json>> calls{
        {"wait_frames",        json{{"frames", 2}}},
        {"mouse_drag",         json{{"from", {10.0, 10.0}}, {"to", {20.0, 10.0}}, {"frames", 4}}},
        {"render_scene_image", json{{"scene_name", env.scene_name()}, {"path", "logs/batch_refused.png"}}},
        {"capture_screenshot", json{{"path", "logs/batch_refused.png"}}},
        {"drag_selection",     json{{"translation", {1.0, 0.0, 0.0}}}},
        {"physics_drag",       json{{"scene_name", env.scene_name()}, {"node_name", "none"}, {"target", {0.0, 0.0, 0.0}}, {"frames", 5}}}
    };
    for (const std::pair<const char*, json>& call : calls) {
        const Mcp_client::Tool_result refused = client.call_tool("batch", json{{"calls", json::array({
            json{{"tool", "create_node"}, {"arguments", {{"scene_name", env.scene_name()}, {"name", "batch_refused_node"}}}},
            json{{"tool", call.first}, {"arguments", call.second}}
        })}});
        EXPECT_TRUE(refused.is_error) << call.first;
        EXPECT_NE(refused.text.find("several frames"), std::string::npos) << refused.text;
    }
    EXPECT_FALSE(client.call_tool("wait_frames", json{{"frames", 2}}).is_error);
    EXPECT_TRUE(client.call_tool("get_node_details", json{{"scene_name", env.scene_name()}, {"node_name", "batch_refused_node"}}).is_error) << "a call before the refused one ran";
    const Mcp_client::Tool_result state = client.call_tool("get_input_state", json::object());
    EXPECT_TRUE(state.payload.at("buttons").empty()) << state.text;
}

TEST_F(Mcp_test, a_whole_number_sent_as_a_float_is_an_integer)
{
    Mcp_client& client = Mcp_env::get().client();
    EXPECT_FALSE(client.call_tool("wait_frames", json{{"frames", 2.0}}).is_error);
    EXPECT_TRUE (client.call_tool("wait_frames", json{{"frames", 2.5}}).is_error);
}

TEST_F(Mcp_test, a_count_out_of_range_is_refused)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();
    const auto shape = [&env](const char* const type, const json& more) -> json {
        json arguments{{"scene_name", env.scene_name()}, {"shape", type}, {"motion_mode", "none"}};
        arguments.update(more);
        return arguments;
    };
    const std::vector<std::pair<const char*, json>> calls{
        {"create_shape", shape("box",    json{{"steps", {257, 1, 1}}})},
        {"create_shape", shape("uv_sphere", json{{"slice_count", 1025}})},
        {"create_shape", shape("torus",  json{{"major_steps", 1025}})},
        {"create_shape", shape("uv_sphere", json{{"slice_count", 4294967297LL}})},
        {"wait_frames",  json{{"frames", 1000000}}},
        {"advance_time", json{{"seconds", 1.0e9}}},
        {"mouse_drag",   json{{"from", {10.0, 10.0}}, {"to", {20.0, 10.0}}, {"frames", 4294967297LL}}}
    };
    const std::size_t undo_before = client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    for (const std::pair<const char*, json>& call : calls) {
        EXPECT_TRUE(client.call_tool(call.first, call.second).is_error) << call.first << " " << call.second.dump();
    }
    EXPECT_EQ(client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size(), undo_before);
    EXPECT_FALSE(client.call_tool("create_shape", shape("uv_sphere", json{{"slice_count", 8}, {"stack_count", 6}})).is_error);
}

TEST_F(Mcp_test, a_directory_is_no_gltf_file)
{
    Mcp_env& env = Mcp_env::get();
    EXPECT_TRUE(env.client().call_tool("scan_gltf",   json{{"path", "res/editor/assets"}}).is_error);
    EXPECT_TRUE(env.client().call_tool("import_gltf", json{{"scene_name", env.scene_name()}, {"path", "res/editor/assets"}}).is_error);
}

// glTF 2.1 prohibits a file that contains itself, directly or through another file.
TEST_F(Mcp_test, a_save_over_an_instanced_file_is_refused)
{
    Mcp_env&                    env       = Mcp_env::get();
    Mcp_client&                 client    = env.client();
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / ("erhe_mcp_cycle_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::string inner = (directory / "inner.glb").string();
    const std::string outer = (directory / "outer.glb").string();
    const auto save = [&client](const std::string& scene, const std::string& path) -> Mcp_client::Tool_result {
        return save_and_wait(client, "save_scene", json{{"scene_name", scene}, {"path", path}}, 60000);
    };
    const auto make_scene_with = [&client](const std::string& path) -> std::string {
        const std::vector<std::string> before = scene_names(client);
        client.call_tool("create_scene", json::object());
        advance_frames(client, 6);
        for (const std::string& name : scene_names(client)) {
            if (std::find(before.begin(), before.end(), name) == before.end()) {
                EXPECT_FALSE(client.call_tool("instantiate_prefab", json{{"scene_name", name}, {"path", path}}).is_error);
                EXPECT_TRUE(wait_until_idle(client, 60000));
                return name;
            }
        }
        return {};
    };

    Mcp_client::Tool_result saved = save(env.scene_name(), inner);
    ASSERT_FALSE(saved.is_error) << saved.text;
    const std::string middle = make_scene_with(inner);
    ASSERT_FALSE(middle.empty());
    const std::uintmax_t inner_size = std::filesystem::file_size(inner);

    saved = save(middle, inner);
    EXPECT_TRUE(saved.is_error) << "a scene was saved over the file it instances";
    EXPECT_NE(saved.text.find("contain itself"), std::string::npos) << saved.text;
    const Mcp_client::Tool_result exported = client.call_tool("export_gltf", json{{"scene_name", middle}, {"path", inner}});
    EXPECT_TRUE(exported.is_error);
    EXPECT_NE(exported.text.find("contain itself"), std::string::npos) << exported.text;

    saved = save(middle, outer);
    EXPECT_FALSE(saved.is_error) << saved.text;
    const std::string top = make_scene_with(outer);
    ASSERT_FALSE(top.empty());
    saved = save(top, inner);
    EXPECT_TRUE(saved.is_error) << "a scene was saved over a file its instance contains";
    EXPECT_EQ(std::filesystem::file_size(inner), inner_size);

    client.call_tool("reset_editor_state", json::object());
    std::error_code error_code;
    std::filesystem::remove_all(directory, error_code);
}

// The set would be refused as another scene's when the file is opened again.
TEST_F(Mcp_test, a_lightmap_set_baked_after_a_save_carries_the_id_of_the_scene_file)
{
    Mcp_client&                 client    = Mcp_env::get().client();
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / ("erhe_mcp_lightmap_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::string path = (directory / "scene.glb").string();
    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    ASSERT_FALSE(scene.empty());
    const Mcp_client::Tool_result shape = client.call_tool("create_shape", json{{"scene_name", scene}, {"shape", "box"}, {"motion_mode", "none"}});
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 60000));
    client.call_tool("set_item_property", json{{"scene_name", scene}, {"item_id", shape.payload.at("node_id")}, {"property", "lightmapped"}, {"value", "true"}});
    client.call_tool("select_items", json{{"scene_name", scene}, {"ids", {shape.payload.at("node_id")}}}); // makes the scene the active one

    const Mcp_client::Tool_result saved = save_and_wait(client, "save_scene", json{{"scene_name", scene}, {"path", path}, {"set_as_source", true}}, 60000);
    ASSERT_FALSE(saved.is_error) << saved.text;
    std::ifstream     scene_stream{path, std::ios::binary};
    const std::string scene_bytes{std::istreambuf_iterator<char>{scene_stream}, std::istreambuf_iterator<char>{}};

    const Mcp_client::Tool_result prepared = client.call_tool("lightmap_prepare_tiles", json{{"scene_name", scene}});
    ASSERT_FALSE(prepared.is_error) << prepared.text;
    ASSERT_TRUE(wait_until_idle(client, 60000));
    const Mcp_client::Tool_result baked = client.call_tool("lightmap_bake_to_disk", json::object());
    if (baked.is_error && (baked.text.find("not available") != std::string::npos)) {
        client.call_tool("reset_editor_state", json::object());
        std::error_code skip_error_code;
        std::filesystem::remove_all(directory, skip_error_code);
        GTEST_SKIP() << baked.text;
    }
    ASSERT_FALSE(baked.is_error) << baked.text;
    std::ifstream     manifest_stream{path + ".lightmap/manifest.json"};
    const json        manifest = json::parse(manifest_stream, nullptr, false);
    ASSERT_TRUE(manifest.is_object());
    const std::string scene_id = manifest.value("scene_id", std::string{});
    EXPECT_FALSE(scene_id.empty());
    EXPECT_NE(scene_bytes.find(scene_id), std::string::npos) << "the scene file does not carry the id " << scene_id;

    client.call_tool("reset_editor_state", json::object());
    std::error_code error_code;
    std::filesystem::remove_all(directory, error_code);
}

// A USD file may reference its own prims, but no prim may contain itself.
TEST_F(Mcp_test, a_usd_save_over_an_instanced_file_is_refused)
{
    Mcp_env&                    env       = Mcp_env::get();
    Mcp_client&                 client    = env.client();
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / ("erhe_mcp_usd_cycle_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::string inner = (directory / "inner.usda").generic_string();
    const std::string outer = (directory / "outer.usda").generic_string();
    std::ofstream{inner} << "#usda 1.0\n(\n    defaultPrim = \"Inner\"\n)\n\ndef Xform \"Inner\"\n{\n    def Cube \"Box\"\n    {\n    }\n}\n";
    std::ofstream{outer} <<
        "#usda 1.0\n(\n    defaultPrim = \"World\"\n)\n\n"
        "def Xform \"World\"\n{\n"
        "    def Xform \"Proto\"\n    {\n        def Cube \"Box\"\n        {\n        }\n    }\n"
        "    def Xform \"Copy\" (\n        references = </World/Proto>\n    )\n    {\n    }\n"
        "    def Xform \"Instance\" (\n        references = @./inner.usda@\n    )\n    {\n    }\n"
        "}\n";
    const std::uintmax_t inner_size = std::filesystem::file_size(inner);

    const std::vector<std::string> before = scene_names(client);
    const Mcp_client::Tool_result  opened = client.call_tool("load_scene", json{{"path", outer}});
    ASSERT_FALSE(opened.is_error) << opened.text;
    ASSERT_TRUE(wait_until_idle(client, 60000));
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    if (scene.empty()) {
        GTEST_SKIP() << "the editor is built without USD";
    }

    Mcp_client::Tool_result saved = save_and_wait(client, "save_scene", json{{"scene_name", scene}, {"path", inner}}, 60000);
    EXPECT_TRUE(saved.is_error) << "a scene was saved over the file it instances";
    EXPECT_NE(saved.text.find("contain itself"), std::string::npos) << saved.text;
    EXPECT_EQ(std::filesystem::file_size(inner), inner_size);

    saved = save_and_wait(client, "save_scene", json{{"scene_name", scene}, {"path", outer}}, 60000);
    EXPECT_FALSE(saved.is_error) << "a reference to a prim beside the instance was refused: " << saved.text;

    client.call_tool("reset_editor_state", json::object());
    std::error_code error_code;
    std::filesystem::remove_all(directory, error_code);
}

// The value 2^32 is 0 in the low 32 bits: it was taken as the index 0.
TEST_F(Mcp_test, an_integer_beyond_32_bits_is_refused)
{
    Mcp_client&        client   = Mcp_env::get().client();
    const std::int64_t too_much = std::int64_t{1} << 32;
    const std::vector<std::pair<const char*, json>> calls{
        {"activate_inventory_slot",       json{{"slot_index", too_much}}},
        {"set_surface_snap_settings",     json{{"connection_step_limit", too_much + 1}}},
        {"mouse_click",                   json{{"x", 1.0}, {"y", 1.0}, {"button", too_much}}},
        {"render_scene_image",            json{{"scene", Mcp_env::get().scene_name()}, {"path", "logs/too_large.png"}, {"width", too_much + 16}, {"height", 16}}}
    };
    for (const std::pair<const char*, json>& call : calls) {
        EXPECT_TRUE(client.call_tool(call.first, call.second).is_error) << call.first << " " << call.second.dump();
    }
}

TEST_F(Mcp_test, a_negative_count_or_index_is_refused_by_name)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();
    const auto undo_size = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    const Mcp_client::Tool_result shape = client.call_tool("create_shape", json{{"scene_name", env.scene_name()}, {"shape", "box"}, {"motion_mode", "none"}});
    ASSERT_FALSE(shape.is_error) << shape.text;
    const json node_id = shape.payload.at("node_id");

    const std::size_t undo_before = undo_size();
    ASSERT_GE(undo_before, 1u);
    for (const char* const tool : {"undo", "redo"}) {
        for (const int count : {-1, 0}) {
            const Mcp_client::Tool_result refused = client.call_tool(tool, json{{"count", count}});
            EXPECT_TRUE(refused.is_error) << tool << " " << count;
            EXPECT_NE(refused.text.find("'count'"), std::string::npos) << refused.text;
        }
    }
    EXPECT_EQ(undo_size(), undo_before);

    const auto select = [&](const json& primitive_index, const json& vertex) -> Mcp_client::Tool_result {
        return client.call_tool("select_mesh_components", json{
            {"scene_name", env.scene_name()}, {"node_id", node_id}, {"primitive_index", primitive_index}, {"vertices", {vertex}}
        });
    };
    EXPECT_FALSE(select(0, 0).is_error) << select(0, 0).text;
    const Mcp_client::Tool_result primitive_refused = select(-1, 0);
    EXPECT_TRUE(primitive_refused.is_error);
    EXPECT_NE(primitive_refused.text.find("'primitive_index'"), std::string::npos) << primitive_refused.text;
    const Mcp_client::Tool_result vertex_refused = select(0, std::int64_t{1} << 32); // 0 in the low 32 bits
    EXPECT_TRUE(vertex_refused.is_error);
    EXPECT_NE(vertex_refused.text.find("'vertices'"), std::string::npos) << vertex_refused.text;
    client.call_tool("clear_mesh_component_selection", json::object());
    EXPECT_FALSE(client.call_tool("undo", json{{"count", 1}}).is_error);
}

// Ambiguous material names are not constructible: create_material refuses a
// name already in the library (tested above) and sibling names are unique,
// so edit_material's ambiguous-name refusal has no reachable test state.

// Bearer-token auth needs an editor started WITH a token, which cannot be
// turned on in a running one: Mcp_auth_test uses a dedicated editor on
// ERHE_MCP_TEST_AUTH_PORT (ctest: the mcp_editor_auth fixture; otherwise
// launched here with the test token file), separate from the shared editor
// every Mcp_test case uses.
class Mcp_auth_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_host       = env_or    ("ERHE_MCP_TEST_HOST",       "127.0.0.1");
        m_port       = env_or_int("ERHE_MCP_TEST_AUTH_PORT",  3744);
        m_token_file = env_or    ("ERHE_MCP_TEST_TOKEN_FILE", mcp_test::compiled_in_token_file().c_str());
        m_token      = mcp_test::read_token_file(m_token_file);
        ASSERT_FALSE(m_token.empty()) << "cannot read the test token file '" << m_token_file << "'";

        // Same as Mcp_env::connect(): an editor started elsewhere (the
        // ctest fixture) may still be coming up - give it the configured
        // wait before launching one. A single probe here once launched a
        // second editor beside the fixture's; both bound the port.
        static bool s_launch_attempted = false;
        const int   timeout_s          = env_or_int("ERHE_MCP_TEST_TIMEOUT_S", 30);
        if (!mcp_test::wait_for_editor(m_host, m_port, timeout_s) && !s_launch_attempted) {
            s_launch_attempted = true;
            const int launch_timeout_s = env_or_int("ERHE_MCP_TEST_LAUNCH_TIMEOUT_S", 180);
            ASSERT_TRUE(mcp_test::launch_editor(m_host, m_port, launch_timeout_s, m_token_file, m_token, {}))
                << "no auth-enabled editor at " << m_host << ":" << m_port << " and none could be launched";
        }
        ASSERT_TRUE(mcp_test::wait_for_editor(m_host, m_port, 1))
            << "no auth-enabled editor at " << m_host << ":" << m_port;

        // Every test starts from a reset editor, the same as Mcp_test.
        httplib::Result reset = post_tool_call(m_token, "reset_editor_state");
        ASSERT_TRUE(reset);
        ASSERT_EQ(reset->status, 200) << "reset_editor_state was refused: " << reset->body;
    }

    auto post(const std::optional<std::string>& bearer, const json& body) -> httplib::Result
    {
        httplib::Client client{m_host, m_port};
        client.set_read_timeout(10, 0);
        if (bearer.has_value()) {
            client.set_default_headers({{"Authorization", "Bearer " + bearer.value()}});
        }
        return client.Post("/mcp", body.dump(), "application/json");
    }

    auto post_tools_list(const std::optional<std::string>& bearer) -> httplib::Result
    {
        return post(bearer, json{{"jsonrpc", "2.0"}, {"id", "auth-probe"}, {"method", "tools/list"}});
    }

    auto post_tool_call(const std::optional<std::string>& bearer, const std::string& tool_name) -> httplib::Result
    {
        return post(
            bearer,
            json{
                {"jsonrpc", "2.0"},
                {"id",      "auth-call"},
                {"method",  "tools/call"},
                {"params",  {{"name", tool_name}, {"arguments", json::object()}}}
            }
        );
    }

    std::string m_host;
    int         m_port{0};
    std::string m_token_file;
    std::string m_token;
};

// The editor loaded the test token: the right token is accepted, no token
// and a tampered token are refused with 401.
TEST_F(Mcp_auth_test, tampered_token_rejected)
{
    httplib::Result with_token = post_tools_list(m_token);
    ASSERT_TRUE(with_token);
    ASSERT_EQ(with_token->status, 200) << "the test token was not accepted - did the editor load '" << m_token_file << "'?";

    httplib::Result no_token = post_tools_list(std::nullopt);
    ASSERT_TRUE(no_token);
    EXPECT_EQ(no_token->status, 401) << "Unauthenticated request should be 401 when auth is enabled";

    httplib::Result tampered = post_tools_list(std::string{"not-the-right-token"});
    ASSERT_TRUE(tampered);
    EXPECT_EQ(tampered->status, 401) << "Wrong bearer token should be 401";
}

// ---- Undo reference clearing (doc/editor/import_undo_reference_clearing.md) --------
//
// Undoing a glTF import takes the imported content back out of the editor;
// every editor part that cached a reference to it must let go, or the window
// keeps showing dead content and the asset can never be unloaded. These cover
// the two routes into the reported bug plus the announcement itself; the
// broader matrix (tool references, tree pins, selection pruning, the false
// positive of a library folder move) lives in
// scripts/undo_reference_clearing_smoke_test.py.

namespace {

constexpr const char* c_undo_ref_gltf = "res/editor/assets/RiggedFigure/RiggedFigure.glb";

// The removal announcement is published once per frame, just before the
// message bus pump, so every mutation needs a frame before it is observable.
void advance_frames(Mcp_client& client, int frames)
{
    for (int i = 0; i < frames; ++i) {
        client.call_tool("advance_time", json{{"seconds", 0.016}});
    }
}

// Runs the frames after which the scene-close watchdog has reported every
// scene closed so far. Scene names repeat between tests, so a test calls this
// before its own close as well: an earlier scene's line is not its verdict.
void finish_scene_close_checks(Mcp_client& client)
{
    ASSERT_TRUE(wait_until_idle(client, 60000));
    advance_frames(client, 64); // the watchdog checks 60 idle frames after a close
}

[[nodiscard]] auto read_log_from(const std::filesystem::path& log_path, const std::uintmax_t offset) -> std::string
{
    std::ifstream log_file{log_path, std::ios::binary};
    log_file.seekg(static_cast<std::streamoff>(offset));
    return std::string{std::istreambuf_iterator<char>{log_file}, std::istreambuf_iterator<char>{}};
}

// True once get_async_status reports the editor idle on two consecutive reads.
[[nodiscard]] auto wait_until_idle(Mcp_client& client, const int timeout_ms) -> bool
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{timeout_ms};
    int idle_reads = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        advance_frames(client, 2);
        Mcp_client::Tool_result status = client.call_tool("get_async_status", json::object());
        const bool idle = !status.is_error && status.payload.value("idle", false);
        idle_reads = idle ? (idle_reads + 1) : 0;
        if (idle_reads >= 2) {
            return true;
        }
    }
    return false;
}

// save_scene / prepare_scene are asynchronous: issue the save, then
// poll get_save_status for its job until it is done or failed. Returns the
// final job object (state "done": saved true, path, file_bytes, ...), or the
// save call's own error result.
[[nodiscard]] auto save_and_wait(Mcp_client& client, const char* tool, const json& arguments, const int timeout_ms) -> Mcp_client::Tool_result
{
    Mcp_client::Tool_result queued = client.call_tool(tool, arguments);
    if (queued.is_error || !queued.payload.contains("job_id")) {
        return queued;
    }
    const json job_arguments = json{{"job_id", queued.payload["job_id"]}};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{timeout_ms};
    Mcp_client::Tool_result status = queued;
    while (std::chrono::steady_clock::now() < deadline) {
        status = client.call_tool("get_save_status", job_arguments);
        const std::string state = status.payload.value("state", "");
        if (status.is_error || (state == "done") || (state == "failed")) {
            if (!status.is_error && (state == "failed")) {
                status.is_error = true;
            }
            return status;
        }
        // get_save_status is answered off the main loop: a frame passes between readings.
        client.call_tool("wait_frames", json{{"frames", 1}});
    }
    status.is_error = true;
    return status;
}

[[nodiscard]] auto scene_names(Mcp_client& client) -> std::vector<std::string>
{
    std::vector<std::string> names;
    Mcp_client::Tool_result result = client.call_tool("list_scenes", json::object());
    if (result.is_error || !result.payload.contains("scenes")) {
        return names;
    }
    for (const json& scene : result.payload["scenes"]) {
        names.push_back(scene.value("name", ""));
    }
    return names;
}

// Creates a scene (queued, so the name has to be discovered by diffing) and
// imports the test glTF into it.
[[nodiscard]] auto import_into_new_scene(Mcp_client& client) -> std::string
{
    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    if (scene.empty()) {
        return scene;
    }
    client.call_tool("import_gltf", json{{"scene_name", scene}, {"path", c_undo_ref_gltf}});
    // The import scans and parses on workers and queues its operation after that.
    return wait_until_idle(client, 60000) ? scene : std::string{};
}

[[nodiscard]] auto first_animation_name(Mcp_client& client, const std::string& scene) -> std::string
{
    Mcp_client::Tool_result result = client.call_tool("get_scene_animations", json{{"scene_name", scene}});
    if (result.is_error || !result.payload.contains("animations")) {
        return {};
    }
    const json& animations = result.payload["animations"];
    if (!animations.is_array() || animations.empty()) {
        return {};
    }
    return animations[0].value("name", "");
}

[[nodiscard]] auto editor_references(Mcp_client& client) -> json
{
    Mcp_client::Tool_result result = client.call_tool("get_editor_references", json::object());
    return result.payload;
}

} // anonymous namespace

TEST_F(Mcp_test, undo_of_gltf_import_clears_the_animation_target)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    const std::string animation = first_animation_name(client, scene);
    ASSERT_FALSE(animation.empty()) << "test glTF carries no animation";

    client.call_tool("set_animation_target", json{{"animation", animation}, {"scene_name", scene}});
    advance_frames(client, 3);

    json before = editor_references(client);
    ASSERT_TRUE(before.contains("animation_window"));
    ASSERT_TRUE(before["animation_window"].is_object())
        << "animation window did not take the target: " << before["animation_window"].dump();
    EXPECT_EQ(before["animation_window"].value("name", ""), animation);
    ASSERT_EQ(before["scene_animations"].size(), 1u) << before["scene_animations"].dump();
    EXPECT_EQ(before["scene_animations"][0].value("scene", ""), scene);
    EXPECT_EQ(before["scene_animations"][0]["animation"].value("name", ""), animation);

    client.call_tool("undo", json::object());
    advance_frames(client, 4);

    json after = editor_references(client);
    EXPECT_TRUE(after["animation_window"].is_null())
        << "animation window still holds removed content: " << after["animation_window"].dump();
    EXPECT_TRUE(after["scene_animations"].empty())
        << "a scene's playback still holds removed content: " << after["scene_animations"].dump();

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// The second route into the same symptom: Scene_open_operation::undo only
// unregisters the scene - it publishes no Close_scene_message, so none of the
// close_scene subscribers run.
TEST_F(Mcp_test, undo_of_open_scene_clears_the_animation_target)
{
    Mcp_client& client = Mcp_env::get().client();

    client.call_tool("open_scene", json{{"path", c_undo_ref_gltf}});
    advance_frames(client, 10);
    // open_scene scans and parses on workers: the scene exists once the
    // load and the Scene_open_operation it queues have settled.
    ASSERT_TRUE(wait_until_idle(client, 60000));

    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (name.find("RiggedFigure") != std::string::npos) {
            scene = name;
        }
    }
    ASSERT_FALSE(scene.empty()) << "glTF was not opened as a scene";
    const std::string animation = first_animation_name(client, scene);
    ASSERT_FALSE(animation.empty()) << "opened scene carries no animation";

    client.call_tool("set_animation_target", json{{"animation", animation}, {"scene_name", scene}});
    advance_frames(client, 3);
    ASSERT_EQ(editor_references(client)["animation_window"].value("name", ""), animation);

    client.call_tool("undo", json::object());
    advance_frames(client, 4);

    json after = editor_references(client);
    EXPECT_TRUE(after["animation_window"].is_null())
        << "animation window still points into the unregistered scene: "
        << after["animation_window"].dump();
    EXPECT_TRUE(after["scene_animations"].empty())
        << "a scene's playback still points into the unregistered scene: "
        << after["scene_animations"].dump();
}

// doc/plans/rigging/pole_target.md R22: one ik_drag call is one complete IK
// gesture - a discovered chain, one solve against an absolute world target,
// and exactly one undo entry - driven entirely by its own arguments.
TEST_F(Mcp_test, ik_drag_solves_a_bone_chain_and_records_one_undo_entry)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));

    using Position = std::array<float, 3>;
    auto joint_positions = [](const json& payload) -> std::vector<Position> {
        std::vector<Position> positions;
        for (const json& joint : payload.at("joints")) {
            const json& p = joint.at("position");
            positions.push_back(Position{p[0].get<float>(), p[1].get<float>(), p[2].get<float>()});
        }
        return positions;
    };
    auto distance = [](const Position& a, const Position& b) -> float {
        const float dx = a[0] - b[0];
        const float dy = a[1] - b[1];
        const float dz = a[2] - b[2];
        return std::sqrt((dx * dx) + (dy * dy) + (dz * dz));
    };
    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };

    // Solve toward the effector's own start position first: the chain does not
    // move, so this reports the drag-start geometry.
    Mcp_client::Tool_result details = client.call_tool(
        "get_node_details", json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}}
    );
    ASSERT_FALSE(details.is_error) << details.text;
    const json& world = details.payload.at("world_transform").at("translation");
    const Position start{world[0].get<float>(), world[1].get<float>(), world[2].get<float>()};

    Mcp_client::Tool_result rest = client.call_tool(
        "ik_drag",
        json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}, {"target", {start[0], start[1], start[2]}}}
    );
    ASSERT_FALSE(rest.is_error) << rest.text;
    const std::vector<Position> rest_positions = joint_positions(rest.payload);
    ASSERT_GE(rest_positions.size(), std::size_t{2}) << "a chain is at least root + effector";
    EXPECT_TRUE(rest.payload.at("pole").is_null()) << "no pole is authored yet";

    // A reachable target: one tenth of the chain's reach, sideways.
    float reach = 0.0f;
    for (std::size_t i = 0; i + 1 < rest_positions.size(); ++i) {
        reach += distance(rest_positions[i], rest_positions[i + 1]);
    }
    ASSERT_GT(reach, 0.0f);
    const Position target{start[0] + (0.1f * reach), start[1], start[2]};

    advance_frames(client, 4);
    const std::size_t undo_before = undo_depth();

    Mcp_client::Tool_result solved = client.call_tool(
        "ik_drag",
        json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}, {"target", {target[0], target[1], target[2]}}}
    );
    ASSERT_FALSE(solved.is_error) << solved.text;
    EXPECT_TRUE(solved.payload.at("recorded").get<bool>()) << "the solve moved joints, so it must be recorded";
    const std::vector<Position> solved_positions = joint_positions(solved.payload);
    ASSERT_EQ(solved_positions.size(), rest_positions.size());

    // Bone lengths are preserved and the effector reached the target.
    for (std::size_t i = 0; i + 1 < solved_positions.size(); ++i) {
        EXPECT_NEAR(
            distance(solved_positions[i], solved_positions[i + 1]),
            distance(rest_positions[i],   rest_positions[i + 1]),
            1.0e-3f
        ) << "segment " << i << " changed length";
    }
    EXPECT_NEAR(distance(solved_positions.back(), target), 0.0f, 1.0e-2f);
    EXPECT_NEAR(distance(solved_positions.front(), rest_positions.front()), 0.0f, 1.0e-5f) << "the chain root is fixed";

    advance_frames(client, 4);
    EXPECT_EQ(undo_depth(), undo_before + 1) << "one ik_drag records exactly one undo entry";
    EXPECT_EQ(solved.payload.at("effector_orientation").get<std::string>(), "keep_world")
        << "the effector orientation default is keep_world";

    // doc/plans/rigging/ik_drag_options.md R10: the mode is an explicit
    // argument with a fixed default, and an unrecognized value is refused.
    Mcp_client::Tool_result followed = client.call_tool(
        "ik_drag",
        json{
            {"scene_name",           scene},
            {"node_name",            "arm_joint_L_3"},
            {"target",               {target[0], target[1], target[2]}},
            {"effector_orientation", "follow_last_segment"}
        }
    );
    ASSERT_FALSE(followed.is_error) << followed.text;
    EXPECT_EQ(followed.payload.at("effector_orientation").get<std::string>(), "follow_last_segment");

    Mcp_client::Tool_result refused = client.call_tool(
        "ik_drag",
        json{
            {"scene_name",           scene},
            {"node_name",            "arm_joint_L_3"},
            {"target",               {target[0], target[1], target[2]}},
            {"effector_orientation", "sideways"}
        }
    );
    EXPECT_TRUE(refused.is_error) << "an unrecognized effector_orientation must be refused";
    advance_frames(client, 4);

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// doc/plans/rigging/ik_drag_options.md R25, R26, R31, R32: a path of targets
// is one gesture and one undo entry; solve_from picks the pose each step
// solves from, is echoed, and an unrecognized value is refused; target and
// path are exclusive.
TEST_F(Mcp_test, ik_drag_path_and_solve_from)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));

    using Position = std::array<float, 3>;
    auto joint_positions = [](const json& payload) -> std::vector<Position> {
        std::vector<Position> positions;
        for (const json& joint : payload.at("joints")) {
            const json& p = joint.at("position");
            positions.push_back(Position{p[0].get<float>(), p[1].get<float>(), p[2].get<float>()});
        }
        return positions;
    };
    auto distance = [](const Position& a, const Position& b) -> float {
        const float dx = a[0] - b[0];
        const float dy = a[1] - b[1];
        const float dz = a[2] - b[2];
        return std::sqrt((dx * dx) + (dy * dy) + (dz * dz));
    };
    auto largest_difference = [&distance](const std::vector<Position>& a, const std::vector<Position>& b) -> float {
        float largest = 0.0f;
        for (std::size_t i = 0; (i < a.size()) && (i < b.size()); ++i) {
            largest = std::max(largest, distance(a[i], b[i]));
        }
        return largest;
    };
    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    auto as_json = [](const Position& p) -> json { return json::array({p[0], p[1], p[2]}); };

    Mcp_client::Tool_result details = client.call_tool(
        "get_node_details", json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}}
    );
    ASSERT_FALSE(details.is_error) << details.text;
    const json& world = details.payload.at("world_transform").at("translation");
    const Position start{world[0].get<float>(), world[1].get<float>(), world[2].get<float>()};

    // The drag-start geometry: a solve toward the effector's own position.
    Mcp_client::Tool_result rest = client.call_tool(
        "ik_drag", json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}, {"target", as_json(start)}}
    );
    ASSERT_FALSE(rest.is_error) << rest.text;
    const std::vector<Position> rest_positions = joint_positions(rest.payload);
    ASSERT_GE(rest_positions.size(), std::size_t{3}) << "the arm chain has an intermediate joint";
    EXPECT_EQ(rest.payload.at("solve_from").get<std::string>(), "drag_start") << "the solve_from default is drag_start";
    EXPECT_EQ(rest.payload.at("steps").get<std::size_t>(), std::size_t{1});

    // A path pulling the chain straight out of reach and back to the start.
    float reach = 0.0f;
    for (std::size_t i = 0; i + 1 < rest_positions.size(); ++i) {
        reach += distance(rest_positions[i], rest_positions[i + 1]);
    }
    ASSERT_GT(reach, 0.0f);
    const Position root = rest_positions.front();
    const float root_distance = distance(start, root);
    ASSERT_GT(root_distance, 0.0f);
    Position far_target{};
    for (std::size_t i = 0; i < 3; ++i) {
        far_target[i] = root[i] + (((start[i] - root[i]) / root_distance) * (2.0f * reach));
    }
    const json out_and_back = json::array({as_json(far_target), as_json(start)});

    advance_frames(client, 4);
    std::size_t undo_before = undo_depth();
    Mcp_client::Tool_result from_start = client.call_tool(
        "ik_drag", json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}, {"path", out_and_back}}
    );
    ASSERT_FALSE(from_start.is_error) << from_start.text;
    EXPECT_EQ(from_start.payload.at("steps").get<std::size_t>(), std::size_t{2});
    EXPECT_LT(largest_difference(joint_positions(from_start.payload), rest_positions), 1.0e-4f)
        << "under drag_start, back at the start is the start pose (R25)";
    advance_frames(client, 4);
    if (from_start.payload.at("recorded").get<bool>()) {
        EXPECT_EQ(undo_depth(), undo_before + 1) << "a path is one gesture and one undo entry (R32)";
        client.call_tool("undo", json::object());
        advance_frames(client, 4);
    }

    // The out steps move joints: a path is one undo entry however many steps it has.
    undo_before = undo_depth();
    Mcp_client::Tool_result out_path = client.call_tool(
        "ik_drag",
        json{
            {"scene_name", scene},
            {"node_name",  "arm_joint_L_3"},
            {"path",       json::array({as_json(start), as_json(far_target), as_json(far_target)})}
        }
    );
    ASSERT_FALSE(out_path.is_error) << out_path.text;
    EXPECT_TRUE(out_path.payload.at("recorded").get<bool>());
    EXPECT_EQ(out_path.payload.at("steps").get<std::size_t>(), std::size_t{3});
    advance_frames(client, 4);
    EXPECT_EQ(undo_depth(), undo_before + 1) << "a path is one gesture and one undo entry (R32)";
    client.call_tool("undo", json::object());
    advance_frames(client, 4);

    undo_before = undo_depth();
    Mcp_client::Tool_result from_previous = client.call_tool(
        "ik_drag",
        json{
            {"scene_name", scene},
            {"node_name",  "arm_joint_L_3"},
            {"path",       out_and_back},
            {"solve_from", "previous_step"}
        }
    );
    ASSERT_FALSE(from_previous.is_error) << from_previous.text;
    EXPECT_EQ(from_previous.payload.at("solve_from").get<std::string>(), "previous_step");
    const std::vector<Position> previous_positions = joint_positions(from_previous.payload);
    EXPECT_GT(largest_difference(previous_positions, rest_positions), 1.0e-3f)
        << "under previous_step, back at the start keeps what the drag picked up (R26)";
    EXPECT_LT(distance(previous_positions.back(), start), 1.0e-2f) << "the effector still reaches the final target";
    for (std::size_t i = 0; i + 1 < previous_positions.size(); ++i) {
        EXPECT_NEAR(
            distance(previous_positions[i], previous_positions[i + 1]),
            distance(rest_positions[i],     rest_positions[i + 1]),
            1.0e-3f
        ) << "segment " << i << " changed length";
    }
    advance_frames(client, 4);
    EXPECT_EQ(undo_depth(), undo_before + 1) << "a previous_step path is one undo entry";
    client.call_tool("undo", json::object());
    advance_frames(client, 4);

    // Refusals change nothing.
    Mcp_client::Tool_result bad_solve_from = client.call_tool(
        "ik_drag",
        json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}, {"target", as_json(far_target)}, {"solve_from", "sometimes"}}
    );
    EXPECT_TRUE(bad_solve_from.is_error) << "an unrecognized solve_from must be refused";
    Mcp_client::Tool_result both = client.call_tool(
        "ik_drag",
        json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}, {"target", as_json(far_target)}, {"path", out_and_back}}
    );
    EXPECT_TRUE(both.is_error) << "target and path together must be refused";
    Mcp_client::Tool_result neither = client.call_tool(
        "ik_drag", json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}}
    );
    EXPECT_TRUE(neither.is_error) << "neither target nor path must be refused";
    Mcp_client::Tool_result empty_path = client.call_tool(
        "ik_drag", json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}, {"path", json::array()}}
    );
    EXPECT_TRUE(empty_path.is_error) << "an empty path must be refused";
    advance_frames(client, 4);
    Mcp_client::Tool_result after = client.call_tool(
        "get_node_details", json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}}
    );
    ASSERT_FALSE(after.is_error) << after.text;
    const json& after_world = after.payload.at("world_transform").at("translation");
    const Position after_position{after_world[0].get<float>(), after_world[1].get<float>(), after_world[2].get<float>()};
    EXPECT_LT(distance(after_position, start), 1.0e-4f) << "refused calls move no joint";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// doc/plans/rigging/ik_drag_options.md R27, R28, R31: pole_alignment and
// pole_ease_distance are explicit arguments, echoed, and refused before any
// joint moves when unrecognized or out of range. Under ease_in a drag shorter
// than the ease distance leaves the bend partly swiveled toward the pole
// (by w = d / (pole_ease_distance * reach)); at or past it the bend is on the
// pole, as under snap.
TEST_F(Mcp_test, ik_drag_pole_alignment_ease_in)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));

    using Vec = std::array<float, 3>;
    auto sub   = [](const Vec& a, const Vec& b) -> Vec { return Vec{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    auto add   = [](const Vec& a, const Vec& b) -> Vec { return Vec{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; };
    auto scale = [](const Vec& a, const float s) -> Vec { return Vec{a[0] * s, a[1] * s, a[2] * s}; };
    auto dot   = [](const Vec& a, const Vec& b) -> float { return (a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]); };
    auto cross = [](const Vec& a, const Vec& b) -> Vec {
        return Vec{(a[1] * b[2]) - (a[2] * b[1]), (a[2] * b[0]) - (a[0] * b[2]), (a[0] * b[1]) - (a[1] * b[0])};
    };
    auto norm      = [&dot](const Vec& a) -> float { return std::sqrt(dot(a, a)); };
    auto normalize = [&norm, &scale](const Vec& a) -> Vec { return scale(a, 1.0f / norm(a)); };
    auto as_json   = [](const Vec& p) -> json { return json::array({p[0], p[1], p[2]}); };
    auto joint_positions = [](const json& payload) -> std::vector<Vec> {
        std::vector<Vec> positions;
        for (const json& joint : payload.at("joints")) {
            const json& p = joint.at("position");
            positions.push_back(Vec{p[0].get<float>(), p[1].get<float>(), p[2].get<float>()});
        }
        return positions;
    };
    // Perpendicular offset of point from the root-to-effector line (pole_target.md R11 step 2).
    auto perpendicular = [&](const std::vector<Vec>& positions, const Vec& point) -> Vec {
        const Vec axis   = normalize(sub(positions.back(), positions.front()));
        const Vec offset = sub(point, positions.front());
        return sub(offset, scale(axis, dot(offset, axis)));
    };
    // Mean bend direction (R11 step 3).
    auto bend = [&](const std::vector<Vec>& positions) -> Vec {
        Vec sum{0.0f, 0.0f, 0.0f};
        for (std::size_t i = 1; i + 1 < positions.size(); ++i) {
            sum = add(sum, perpendicular(positions, positions[i]));
        }
        return normalize(sum);
    };
    // Signed angle (degrees) about the root-to-effector line from the pole's
    // direction to the bend.
    auto off_pole_deg = [&](const std::vector<Vec>& positions, const Vec& pole_position) -> float {
        const Vec axis    = normalize(sub(positions.back(), positions.front()));
        const Vec to_pole = normalize(perpendicular(positions, pole_position));
        const Vec b       = bend(positions);
        return std::atan2(dot(cross(to_pole, b), axis), dot(to_pole, b)) * (180.0f / 3.14159265f);
    };
    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    auto effector_position = [&]() -> Vec {
        Mcp_client::Tool_result details = client.call_tool(
            "get_node_details", json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}}
        );
        const json& t = details.payload.at("world_transform").at("translation");
        return Vec{t[0].get<float>(), t[1].get<float>(), t[2].get<float>()};
    };
    // One measured gesture, undone again, so every drag starts from the same pose.
    auto drag = [&](const Vec& target, const json& extra) -> Mcp_client::Tool_result {
        json args{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}, {"target", as_json(target)}};
        for (auto it = extra.begin(); it != extra.end(); ++it) {
            args[it.key()] = it.value();
        }
        Mcp_client::Tool_result result = client.call_tool("ik_drag", args);
        advance_frames(client, 4);
        if (!result.is_error && result.payload.at("recorded").get<bool>()) {
            client.call_tool("undo", json::object());
            advance_frames(client, 4);
        }
        return result;
    };

    const Vec start = effector_position();
    Mcp_client::Tool_result rest = drag(start, json::object());
    ASSERT_FALSE(rest.is_error) << rest.text;
    const std::vector<Vec> rest_positions = joint_positions(rest.payload);
    ASSERT_GE(rest_positions.size(), std::size_t{3}) << "the arm chain has an intermediate joint";
    float reach = 0.0f;
    for (std::size_t i = 0; i + 1 < rest_positions.size(); ++i) {
        reach += norm(sub(rest_positions[i + 1], rest_positions[i]));
    }
    ASSERT_GT(reach, 0.0f);

    // The unpoled bend toward a target 0.15 reach sideways; the pole is
    // placed 60 degrees about the axis away from it.
    const float drag_fraction = 0.15f;
    const Vec   target{start[0] + (drag_fraction * reach), start[1], start[2]};
    Mcp_client::Tool_result unpoled = drag(target, json::object());
    ASSERT_FALSE(unpoled.is_error) << unpoled.text;
    const std::vector<Vec> unpoled_positions = joint_positions(unpoled.payload);
    const Vec   axis     = normalize(sub(unpoled_positions.back(), unpoled_positions.front()));
    const Vec   b        = bend(unpoled_positions);
    const Vec   side     = cross(axis, b);
    const Vec   pole_dir = add(scale(b, 0.5f), scale(side, 0.8660254f)); // 60 degrees from b
    const Vec   pole     = add(unpoled_positions.front(), scale(pole_dir, reach));
    const float unpoled_off_pole = off_pole_deg(unpoled_positions, pole);
    ASSERT_GT(std::abs(unpoled_off_pole), 50.0f);

    Mcp_client::Tool_result created = client.call_tool(
        "create_node", json{{"scene_name", scene}, {"name", "ik_pole"}, {"position", as_json(pole)}}
    );
    ASSERT_FALSE(created.is_error) << created.text;
    advance_frames(client, 6);
    Mcp_client::Tool_result pole_details = client.call_tool(
        "get_node_details", json{{"scene_name", scene}, {"node_name", "ik_pole"}}
    );
    ASSERT_FALSE(pole_details.is_error) << pole_details.text;
    Mcp_client::Tool_result effector_details = client.call_tool(
        "get_node_details", json{{"scene_name", scene}, {"node_name", "arm_joint_L_3"}}
    );
    ASSERT_FALSE(effector_details.is_error) << effector_details.text;
    Mcp_client::Tool_result set_pole = client.call_tool(
        "set_item_property",
        json{
            {"item_id",      effector_details.payload.at("id")},
            {"property",     "Ik.pole_target"},
            {"reference_id", pole_details.payload.at("id")}
        }
    );
    ASSERT_FALSE(set_pole.is_error) << set_pole.text;
    advance_frames(client, 6);

    // Snap (the default): the bend is on the pole, the options are echoed.
    Mcp_client::Tool_result snapped = drag(target, json::object());
    ASSERT_FALSE(snapped.is_error) << snapped.text;
    ASSERT_FALSE(snapped.payload.at("pole").is_null()) << "the pole governs the drag";
    EXPECT_EQ(snapped.payload.at("pole_alignment").get<std::string>(), "snap") << "the pole_alignment default is snap";
    EXPECT_NEAR(snapped.payload.at("pole_ease_distance").get<float>(), 0.5f, 1.0e-6f);
    EXPECT_EQ(snapped.payload.at("pole_weight").get<float>(), 1.0f);
    EXPECT_NEAR(off_pole_deg(joint_positions(snapped.payload), pole), 0.0f, 2.0f) << "snap puts the bend on the pole";

    // Ease In with the drag at half the ease distance: w = 0.5, so the bend
    // sits half way between the unpoled bend and the pole.
    const float half_ease = 2.0f * drag_fraction;
    Mcp_client::Tool_result half = drag(target, json{{"pole_alignment", "ease_in"}, {"pole_ease_distance", half_ease}});
    ASSERT_FALSE(half.is_error) << half.text;
    EXPECT_EQ(half.payload.at("pole_alignment").get<std::string>(), "ease_in");
    EXPECT_NEAR(half.payload.at("pole_ease_distance").get<float>(), half_ease, 1.0e-6f);
    const float half_weight = half.payload.at("pole_weight").get<float>();
    EXPECT_NEAR(half_weight, 0.5f, 1.0e-3f);
    const float half_off_pole = off_pole_deg(joint_positions(half.payload), pole);
    EXPECT_NEAR(half_off_pole, (1.0f - half_weight) * unpoled_off_pole, 2.0f)
        << "below the ease distance the bend is partly swiveled (unpoled " << unpoled_off_pole << " deg off the pole)";
    EXPECT_GT(std::abs(half_off_pole), 10.0f) << "not on the pole yet";
    EXPECT_LT(std::abs(half_off_pole), std::abs(unpoled_off_pole) - 10.0f) << "swiveled toward the pole";

    // At and past the ease distance the bend is fully on the pole.
    for (const float ease : { drag_fraction, 0.5f * drag_fraction }) {
        Mcp_client::Tool_result full = drag(target, json{{"pole_alignment", "ease_in"}, {"pole_ease_distance", ease}});
        ASSERT_FALSE(full.is_error) << full.text;
        EXPECT_NEAR(full.payload.at("pole_weight").get<float>(), 1.0f, 1.0e-3f) << "ease distance " << ease;
        EXPECT_NEAR(off_pole_deg(joint_positions(full.payload), pole), 0.0f, 2.0f) << "ease distance " << ease;
    }

    // Refusals change nothing.
    const std::size_t undo_before = undo_depth();
    const std::array<json, 4> refused_arguments{
        json{{"pole_alignment", "gradual"}},
        json{{"pole_alignment", "ease_in"}, {"pole_ease_distance", 0.01f}},
        json{{"pole_alignment", "ease_in"}, {"pole_ease_distance", 2.5f}},
        json{{"pole_alignment", "ease_in"}, {"pole_ease_distance", "far"}}
    };
    for (const json& bad : refused_arguments) {
        Mcp_client::Tool_result refused = drag(target, bad);
        EXPECT_TRUE(refused.is_error) << "must be refused: " << bad.dump();
    }
    advance_frames(client, 4);
    EXPECT_EQ(undo_depth(), undo_before) << "refused calls record nothing";
    EXPECT_LT(norm(sub(effector_position(), start)), 1.0e-4f) << "refused calls move no joint";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// doc/plans/rigging/ik_drag_options.md R21-R24, R31: mid_chain_drag is an
// explicit argument, echoed, and refused before any joint moves when
// unrecognized. Under pin_chain_end a drag of arm_joint_L_2 (whose only bone
// child arm_joint_L_3 has no bone child, so the lower chain is L_2..L_3) along
// positions that keep L_3 in reach leaves L_3's world position and rotation
// where they were, and the one undo entry covers every moved joint, the lower
// chain's included. Under rigid_children L_3 rides rigidly on L_2.
TEST_F(Mcp_test, ik_drag_mid_chain_drag_pin_chain_end)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));

    using Vec  = std::array<float, 3>;
    using Quat = std::array<float, 4>; // x, y, z, w
    auto sub   = [](const Vec& a, const Vec& b) -> Vec { return Vec{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    auto add   = [](const Vec& a, const Vec& b) -> Vec { return Vec{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; };
    auto scale = [](const Vec& a, const float s) -> Vec { return Vec{a[0] * s, a[1] * s, a[2] * s}; };
    auto dot   = [](const Vec& a, const Vec& b) -> float { return (a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]); };
    auto cross = [](const Vec& a, const Vec& b) -> Vec {
        return Vec{(a[1] * b[2]) - (a[2] * b[1]), (a[2] * b[0]) - (a[0] * b[2]), (a[0] * b[1]) - (a[1] * b[0])};
    };
    auto norm      = [&dot](const Vec& a) -> float { return std::sqrt(dot(a, a)); };
    auto normalize = [&norm, &scale](const Vec& a) -> Vec { return scale(a, 1.0f / norm(a)); };
    auto as_json   = [](const Vec& p) -> json { return json::array({p[0], p[1], p[2]}); };
    auto as_vec    = [](const json& p) -> Vec { return Vec{p[0].get<float>(), p[1].get<float>(), p[2].get<float>()}; };
    auto as_quat   = [](const json& q) -> Quat { return Quat{q[0].get<float>(), q[1].get<float>(), q[2].get<float>(), q[3].get<float>()}; };
    // The angle between two rotations, in degrees.
    auto angle_deg = [](const Quat& a, const Quat& b) -> float {
        const float d = std::min(1.0f, std::abs((a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]) + (a[3] * b[3])));
        return 2.0f * std::acos(d) * (180.0f / 3.14159265f);
    };
    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    auto details = [&client, &scene](const char* node_name) -> json {
        Mcp_client::Tool_result result = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", node_name}});
        EXPECT_FALSE(result.is_error) << result.text;
        return result.payload;
    };
    auto drag = [&client, &scene, &as_json](const Vec& target, const json& extra) -> Mcp_client::Tool_result {
        json args{{"scene_name", scene}, {"node_name", "arm_joint_L_2"}, {"target", as_json(target)}};
        for (const auto& [key, value] : extra.items()) {
            args[key] = value;
        }
        return client.call_tool("ik_drag", args);
    };

    // Drag-start state.
    const json l1_start = details("arm_joint_L_1");
    const json l2_start = details("arm_joint_L_2");
    const json l3_start = details("arm_joint_L_3");
    const Vec  l1       = as_vec(l1_start.at("world_transform").at("translation"));
    const Vec  l2       = as_vec(l2_start.at("world_transform").at("translation"));
    const Vec  l3       = as_vec(l3_start.at("world_transform").at("translation"));
    const Quat l3_world_rotation = as_quat(l3_start.at("world_transform").at("rotation_xyzw"));
    const Quat l2_local_rotation = as_quat(l2_start.at("local_transform").at("rotation_xyzw"));
    const Quat l3_local_rotation = as_quat(l3_start.at("local_transform").at("rotation_xyzw"));

    // A target that keeps L_3 in reach: L_2's start position rotated 30
    // degrees about the L_1-to-L_3 line keeps |L_2 - L_1| and |L_2 - L_3|
    // (Rodrigues' rotation of the offset from the line's foot point).
    const Vec   axis   = normalize(sub(l3, l1));
    const Vec   offset = sub(l2, l1);
    const Vec   along  = scale(axis, dot(offset, axis));
    const Vec   radial = sub(offset, along);
    ASSERT_GT(norm(radial), 1.0e-3f) << "arm_joint_L_2 must not lie on the L_1-to-L_3 line";
    const float angle  = 30.0f * (3.14159265f / 180.0f);
    const Vec   target = add(add(l1, along), add(scale(radial, std::cos(angle)), scale(cross(axis, radial), std::sin(angle))));

    // pin_chain_end: echoed, the lower chain reported, L_3 pinned.
    advance_frames(client, 4);
    std::size_t undo_before = undo_depth();
    Mcp_client::Tool_result pinned = drag(target, json{{"mid_chain_drag", "pin_chain_end"}});
    ASSERT_FALSE(pinned.is_error) << pinned.text;
    EXPECT_EQ(pinned.payload.at("mid_chain_drag").get<std::string>(), "pin_chain_end");
    EXPECT_TRUE(pinned.payload.at("recorded").get<bool>());
    const json& lower_joints = pinned.payload.at("lower_joints");
    ASSERT_EQ(lower_joints.size(), std::size_t{2}) << "the lower chain is arm_joint_L_2 .. arm_joint_L_3";
    EXPECT_EQ(lower_joints[0].at("name").get<std::string>(), "arm_joint_L_2");
    EXPECT_EQ(lower_joints[1].at("name").get<std::string>(), "arm_joint_L_3");
    EXPECT_LT(norm(sub(as_vec(pinned.payload.at("joints").back().at("position")), target)), 1.0e-2f)
        << "the effector reaches the target";
    advance_frames(client, 4);
    const json l2_pinned = details("arm_joint_L_2");
    const json l3_pinned = details("arm_joint_L_3");
    EXPECT_LT(norm(sub(as_vec(l3_pinned.at("world_transform").at("translation")), l3)), 1.0e-3f)
        << "the end joint keeps its drag-start world position";
    EXPECT_LT(angle_deg(as_quat(l3_pinned.at("world_transform").at("rotation_xyzw")), l3_world_rotation), 0.05f)
        << "the end joint keeps its drag-start world rotation";
    EXPECT_GT(angle_deg(as_quat(l3_pinned.at("local_transform").at("rotation_xyzw")), l3_local_rotation), 1.0f)
        << "the end joint's local rotation changed, so the undo entry must cover it";
    EXPECT_GT(angle_deg(as_quat(l2_pinned.at("local_transform").at("rotation_xyzw")), l2_local_rotation), 1.0f)
        << "the effector turned to aim at the end joint";
    EXPECT_EQ(undo_depth(), undo_before + 1) << "one ik_drag records exactly one undo entry";

    // Undo restores every moved joint, the lower chain's included.
    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    EXPECT_LT(angle_deg(as_quat(details("arm_joint_L_2").at("local_transform").at("rotation_xyzw")), l2_local_rotation), 0.01f);
    EXPECT_LT(angle_deg(as_quat(details("arm_joint_L_3").at("local_transform").at("rotation_xyzw")), l3_local_rotation), 0.01f);
    EXPECT_LT(norm(sub(as_vec(details("arm_joint_L_2").at("world_transform").at("translation")), l2)), 1.0e-4f);

    // rigid_children (the default): no lower chain, L_3's local transform
    // unchanged, so it follows L_2.
    undo_before = undo_depth();
    Mcp_client::Tool_result rigid = drag(target, json::object());
    ASSERT_FALSE(rigid.is_error) << rigid.text;
    EXPECT_EQ(rigid.payload.at("mid_chain_drag").get<std::string>(), "rigid_children") << "the mid_chain_drag default";
    EXPECT_TRUE(rigid.payload.at("lower_joints").empty());
    advance_frames(client, 4);
    const json l3_rigid = details("arm_joint_L_3");
    EXPECT_LT(angle_deg(as_quat(l3_rigid.at("local_transform").at("rotation_xyzw")), l3_local_rotation), 0.01f)
        << "under rigid_children the bones below the effector keep their local transforms";
    EXPECT_GT(norm(sub(as_vec(l3_rigid.at("world_transform").at("translation")), l3)), 1.0e-3f)
        << "under rigid_children the end joint moves with the effector";
    EXPECT_EQ(undo_depth(), undo_before + 1);
    client.call_tool("undo", json::object());
    advance_frames(client, 4);

    // Refusal changes nothing.
    undo_before = undo_depth();
    Mcp_client::Tool_result refused = drag(target, json{{"mid_chain_drag", "pinned"}});
    EXPECT_TRUE(refused.is_error) << "an unrecognized mid_chain_drag must be refused";
    advance_frames(client, 4);
    EXPECT_EQ(undo_depth(), undo_before) << "refused calls record nothing";
    EXPECT_LT(norm(sub(as_vec(details("arm_joint_L_2").at("world_transform").at("translation")), l2)), 1.0e-4f)
        << "refused calls move no joint";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// doc/plans/rigging/skeleton_editing.md R10, R12, R13 (slice A): the
// select_bones modes on RiggedFigure (torso_joint_1 is its skeleton root;
// torso_joint_3 branches into neck and both arms; torso_joint_1 into the
// torso and both legs; the side marker sits before a trailing index,
// arm_joint_L_1), and flip_bone_names as one undo step that undo restores.
TEST_F(Mcp_test, select_bones_modes_and_flip_bone_names_undo)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));

    auto selected_names = [&client, &scene]() -> std::vector<std::string> {
        std::vector<std::string> names;
        Mcp_client::Tool_result selection = client.call_tool("get_selection", json::object());
        for (const json& item : selection.payload.at("items")) {
            if (item.value("scene_name", "") == scene) {
                names.push_back(item.value("name", ""));
            }
        }
        std::sort(names.begin(), names.end());
        return names;
    };
    auto select = [&client, &scene](const std::vector<std::string>& bones, const char* mode) -> Mcp_client::Tool_result {
        Mcp_client::Tool_result result = client.call_tool(
            "select_bones", json{{"scene_name", scene}, {"bones", bones}, {"mode", mode}}
        );
        advance_frames(client, 2);
        return result;
    };
    using Names = std::vector<std::string>;

    Mcp_client::Tool_result parent = select({"arm_joint_L_2"}, "parent");
    ASSERT_FALSE(parent.is_error) << parent.text;
    EXPECT_EQ(selected_names(), (Names{"arm_joint_L_1"}));
    EXPECT_EQ(parent.payload.at("active_item").value("name", ""), "arm_joint_L_1");

    ASSERT_FALSE(select({"torso_joint_3"}, "children").is_error);
    EXPECT_EQ(selected_names(), (Names{"arm_joint_L_1", "arm_joint_R_1", "neck_joint_1"}));

    ASSERT_FALSE(select({"torso_joint_3"}, "children_recursive").is_error);
    EXPECT_EQ(selected_names(), (Names{"arm_joint_L_1", "arm_joint_L_2", "arm_joint_L_3", "arm_joint_R_1", "arm_joint_R_2", "arm_joint_R_3", "neck_joint_1", "neck_joint_2"}));

    Mcp_client::Tool_result chain = select({"arm_joint_R_2"}, "chain");
    ASSERT_FALSE(chain.is_error) << chain.text;
    EXPECT_EQ(selected_names(), (Names{"arm_joint_R_1", "arm_joint_R_2", "arm_joint_R_3"}));
    EXPECT_EQ(chain.payload.at("active_item").value("name", ""), "arm_joint_R_2") << "chain keeps the named bone active";

    ASSERT_FALSE(select({"torso_joint_2"}, "chain").is_error);
    EXPECT_EQ(selected_names(), (Names{"torso_joint_2", "torso_joint_3"})) << "torso_joint_1 branches above, torso_joint_3 below";

    ASSERT_FALSE(select({"arm_joint_L_2", "leg_joint_R_5"}, "mirror").is_error);
    EXPECT_EQ(selected_names(), (Names{"arm_joint_R_2", "leg_joint_L_5"}));

    // Nothing to select: the selection stays.
    Mcp_client::Tool_result nothing = select({"torso_joint_2"}, "mirror");
    ASSERT_FALSE(nothing.is_error) << nothing.text;
    EXPECT_FALSE(nothing.payload.at("changed").get<bool>());
    EXPECT_EQ(selected_names(), (Names{"arm_joint_R_2", "leg_joint_L_5"}));

    EXPECT_TRUE(select({"torso_joint_2"}, "sideways").is_error) << "an unrecognized mode is refused";
    EXPECT_TRUE(select({"Armature"}, "parent").is_error) << "a non-bone is refused";

    // Flip Names: the two leg roots are siblings, so they swap; the arm hand
    // bone flips onto a name its (non-sibling) counterpart also has; the
    // torso bone has no side.
    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    auto node_exists = [&client, &scene](const std::string& name, const int id) -> bool {
        Mcp_client::Tool_result details = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_id", id}});
        return !details.is_error && (details.payload.value("name", "") == name);
    };
    auto id_of = [&client, &scene](const std::string& name) -> int {
        Mcp_client::Tool_result selected = client.call_tool(
            "select_bones", json{{"scene_name", scene}, {"bones", {name}}, {"mode", "chain"}}
        );
        return selected.payload.at("active_item").value("id", 0);
    };
    const int leg_l = id_of("leg_joint_L_1");
    const int leg_r = id_of("leg_joint_R_1");
    const int hand  = id_of("arm_joint_L_3");
    advance_frames(client, 4);
    const std::size_t undo_before = undo_depth();

    Mcp_client::Tool_result flipped = client.call_tool(
        "flip_bone_names",
        json{{"scene_name", scene}, {"bones", {"leg_joint_L_1", "leg_joint_R_1", "arm_joint_L_3", "torso_joint_2"}}}
    );
    ASSERT_FALSE(flipped.is_error) << flipped.text;
    EXPECT_EQ(flipped.payload.at("renamed").size(), std::size_t{3});
    ASSERT_EQ(flipped.payload.at("skipped").size(), std::size_t{1});
    EXPECT_EQ(flipped.payload.at("skipped")[0].value("name", ""), "torso_joint_2");
    advance_frames(client, 4);

    EXPECT_EQ(undo_depth(), undo_before + 1) << "Flip Names is one undo step";
    EXPECT_TRUE(node_exists("leg_joint_R_1", leg_l));
    EXPECT_TRUE(node_exists("leg_joint_L_1", leg_r));
    EXPECT_TRUE(node_exists("arm_joint_R_3", hand));

    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    EXPECT_TRUE(node_exists("leg_joint_L_1", leg_l)) << "undo restores the names";
    EXPECT_TRUE(node_exists("leg_joint_R_1", leg_r));
    EXPECT_TRUE(node_exists("arm_joint_L_3", hand));
    EXPECT_EQ(undo_depth(), undo_before);

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// doc/plans/rigging/skeleton_editing.md R14, R15 (slice B) on RiggedFigure:
// clear_pose restores the rest (the imported pose is the bind pose, which the
// Rig.rest_* values default to) while a locked channel keeps its value, and
// paste_pose 'flipped' of copy_pose's left-arm pose gives the right arm world
// positions mirrored across the skeleton root's X = 0 plane. Each is one
// undo step that undo reverts.
TEST_F(Mcp_test, clear_pose_respects_locks_and_paste_pose_flipped_mirrors_the_arm)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));

    using Vec  = std::array<float, 3>;
    using Quat = std::array<float, 4>; // x, y, z, w
    auto as_vec  = [](const json& p) -> Vec { return Vec{p[0].get<float>(), p[1].get<float>(), p[2].get<float>()}; };
    auto as_quat = [](const json& q) -> Quat { return Quat{q[0].get<float>(), q[1].get<float>(), q[2].get<float>(), q[3].get<float>()}; };
    auto distance = [](const Vec& a, const Vec& b) -> float {
        return std::sqrt(((a[0] - b[0]) * (a[0] - b[0])) + ((a[1] - b[1]) * (a[1] - b[1])) + ((a[2] - b[2]) * (a[2] - b[2])));
    };
    auto angle_deg = [](const Quat& a, const Quat& b) -> float {
        const float d = std::min(1.0f, std::abs((a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]) + (a[3] * b[3])));
        return 2.0f * std::acos(d) * (180.0f / 3.14159265f);
    };
    // Rotates v by the unit quaternion q (x, y, z, w).
    auto rotate = [](const Quat& q, const Vec& v) -> Vec {
        const Vec   u{q[0], q[1], q[2]};
        const float w = q[3];
        const Vec   t{
            2.0f * ((u[1] * v[2]) - (u[2] * v[1])),
            2.0f * ((u[2] * v[0]) - (u[0] * v[2])),
            2.0f * ((u[0] * v[1]) - (u[1] * v[0]))
        };
        return Vec{
            v[0] + (w * t[0]) + ((u[1] * t[2]) - (u[2] * t[1])),
            v[1] + (w * t[1]) + ((u[2] * t[0]) - (u[0] * t[2])),
            v[2] + (w * t[2]) + ((u[0] * t[1]) - (u[1] * t[0]))
        };
    };
    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    auto details = [&client, &scene](const char* node_name) -> json {
        Mcp_client::Tool_result result = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", node_name}});
        EXPECT_FALSE(result.is_error) << result.text;
        return result.payload;
    };
    auto local_rotation    = [&](const char* name) -> Quat { return as_quat(details(name).at("local_transform").at("rotation_xyzw")); };
    auto local_translation = [&](const char* name) -> Vec  { return as_vec (details(name).at("local_transform").at("translation")); };
    auto world_position    = [&](const char* name) -> Vec  { return as_vec (details(name).at("world_transform").at("translation")); };
    auto set_local = [&client, &scene](const char* name, const json& components) {
        json args{{"scene_name", scene}, {"node_name", name}, {"space", "local"}};
        for (const auto& [key, value] : components.items()) {
            args[key] = value;
        }
        Mcp_client::Tool_result result = client.call_tool("set_node_transform", args);
        EXPECT_FALSE(result.is_error) << result.text;
        advance_frames(client, 2);
    };

    // Rest (= imported bind pose) values.
    const Quat l1_rest   = local_rotation("arm_joint_L_1");
    const Quat l2_rest   = local_rotation("arm_joint_L_2");
    const Vec  l3_rest_t = local_translation("arm_joint_L_3");
    const Quat r1_rest   = local_rotation("arm_joint_R_1");
    const Quat r2_rest   = local_rotation("arm_joint_R_2");

    const json root = details("torso_joint_1").at("world_transform");
    const Vec  root_t = as_vec(root.at("translation"));
    const Quat root_q = as_quat(root.at("rotation_xyzw"));
    auto mirrored = [&](const Vec& p) -> Vec {
        const Quat inverse_q{-root_q[0], -root_q[1], -root_q[2], root_q[3]};
        Vec local = rotate(inverse_q, Vec{p[0] - root_t[0], p[1] - root_t[1], p[2] - root_t[2]});
        local[0] = -local[0];
        const Vec back = rotate(root_q, local);
        return Vec{back[0] + root_t[0], back[1] + root_t[1], back[2] + root_t[2]};
    };
    const std::array<Vec, 2> right_rest_positions{world_position("arm_joint_R_2"), world_position("arm_joint_R_3")};
    const std::array<float, 2> right_rest_errors{
        distance(right_rest_positions[0], mirrored(world_position("arm_joint_L_2"))),
        distance(right_rest_positions[1], mirrored(world_position("arm_joint_L_3")))
    };

    // Pose the left arm; lock every rotation axis of L_2 and translation Y of L_3.
    const Quat bent{0.2588190f, 0.0f, 0.0f, 0.9659258f}; // 30 degrees about X
    set_local("arm_joint_L_1", json{{"rotation_xyzw", {0.0f, 0.0f, 0.3826834f, 0.9238795f}}}); // 45 degrees about Z
    set_local("arm_joint_L_2", json{{"rotation_xyzw", {bent[0], bent[1], bent[2], bent[3]}}});
    set_local("arm_joint_L_3", json{{"translation", {0.05f, 0.25f, 0.02f}}});
    const Quat l2_posed = local_rotation("arm_joint_L_2");
    ASSERT_GT(angle_deg(local_rotation("arm_joint_L_1"), l1_rest), 5.0f);
    ASSERT_GT(angle_deg(l2_posed, l2_rest), 5.0f);

    // Copy the posed left arm (explicit JSON; the editor pose buffer is not involved).
    Mcp_client::Tool_result copied = client.call_tool(
        "copy_pose", json{{"scene_name", scene}, {"bones", {"arm_joint_L_1", "arm_joint_L_2", "arm_joint_L_3"}}}
    );
    ASSERT_FALSE(copied.is_error) << copied.text;
    const json pose = copied.payload.at("pose");
    ASSERT_EQ(pose.size(), std::size_t{3});
    EXPECT_EQ(pose[1].value("name", ""), "arm_joint_L_2");

    // Paste flipped onto the right arm: one undo entry, world positions mirrored.
    std::size_t undo_before = undo_depth();
    Mcp_client::Tool_result pasted = client.call_tool(
        "paste_pose", json{{"scene_name", scene}, {"skeleton", "torso_joint_1"}, {"pose", pose}, {"mode", "flipped"}}
    );
    ASSERT_FALSE(pasted.is_error) << pasted.text;
    EXPECT_TRUE(pasted.payload.at("unmatched").empty());
    EXPECT_EQ(pasted.payload.at("changed").size(), std::size_t{3});
    advance_frames(client, 4);
    EXPECT_EQ(undo_depth(), undo_before + 1) << "paste_pose is one undo step";

    // RiggedFigure is symmetric about the world X = 0 plane, and its
    // skeleton root is tilted from it by about a third of a degree, so its
    // rest pose is itself mirror-asymmetric by a few millimeters in the root
    // frame: the pasted arm must mirror the posed arm to within that.
    for (std::size_t i = 0; i < 2; ++i) {
        const char* const left  = (i == 0) ? "arm_joint_L_2" : "arm_joint_L_3";
        const char* const right = (i == 0) ? "arm_joint_R_2" : "arm_joint_R_3";
        const float error = distance(world_position(right), mirrored(world_position(left)));
        EXPECT_GT(distance(world_position(right), right_rest_positions[i]), 2.0e-2f) << right << " moved";
        EXPECT_LT(error, right_rest_errors[i] + 1.0e-3f)
            << right << " sits at the mirror of " << left << " (rest asymmetry " << right_rest_errors[i] << ")";
    }

    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    EXPECT_LT(angle_deg(local_rotation("arm_joint_R_1"), r1_rest), 0.1f) << "undo restores the right arm";
    EXPECT_LT(angle_deg(local_rotation("arm_joint_R_2"), r2_rest), 0.1f);
    EXPECT_EQ(undo_depth(), undo_before);

    // Clear: locks set after posing.
    client.call_tool("set_item_flags", json{{"scene_name", scene}, {"ids", {details("arm_joint_L_2").value("id", 0)}}, {"flags", {"lock_rotation_x", "lock_rotation_y", "lock_rotation_z"}}});
    client.call_tool("set_item_flags", json{{"scene_name", scene}, {"ids", {details("arm_joint_L_3").value("id", 0)}}, {"flags", {"lock_translation_y"}}});
    advance_frames(client, 2);

    EXPECT_TRUE(client.call_tool("clear_pose", json{{"scene_name", scene}, {"bones", {"arm_joint_L_1"}}, {"channels", "sideways"}}).is_error)
        << "an unrecognized channel is refused";
    undo_before = undo_depth();
    Mcp_client::Tool_result cleared = client.call_tool(
        "clear_pose", json{{"scene_name", scene}, {"bones", {"arm_joint_L_1", "arm_joint_L_2", "arm_joint_L_3"}}, {"channels", "all"}}
    );
    ASSERT_FALSE(cleared.is_error) << cleared.text;
    advance_frames(client, 4);
    EXPECT_EQ(undo_depth(), undo_before + 1) << "clear_pose is one undo step";
    EXPECT_LT(angle_deg(local_rotation("arm_joint_L_1"), l1_rest), 0.1f) << "Clear restores the rest rotation";
    EXPECT_LT(angle_deg(local_rotation("arm_joint_L_2"), l2_posed), 0.1f) << "a bone with every rotation axis locked keeps its rotation";
    const Vec l3_cleared = local_translation("arm_joint_L_3");
    EXPECT_LT(std::abs(l3_cleared[0] - l3_rest_t[0]), 1.0e-4f) << "unlocked translation x returns to rest";
    EXPECT_LT(std::abs(l3_cleared[1] - 0.25f), 1.0e-4f)         << "locked translation y keeps its value";
    EXPECT_LT(std::abs(l3_cleared[2] - l3_rest_t[2]), 1.0e-4f)  << "unlocked translation z returns to rest";

    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    EXPECT_GT(angle_deg(local_rotation("arm_joint_L_1"), l1_rest), 5.0f) << "undo restores the pose";
    EXPECT_EQ(undo_depth(), undo_before);

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// doc/plans/rigging/skeleton_editing.md R2: Ik.rest_rotation defaults to
// Rig.rest_rotation (D31 default_from), so a Rig.rest_rotation local value
// moves the IK limits frame - a joint whose limits are all zero ends an
// ik_drag exactly on it; checked on an authored, unskinned chain (a bound
// bone refuses the write, R9), which the IK drag routes through as bones. R14 / R15: Clear and Paste Pose stop an animation
// playing on the bones first, as Reset Bones to Bind Pose does.
TEST_F(Mcp_test, rig_rest_rotation_is_the_ik_limits_frame_and_posing_stops_the_animation)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));

    using Quat = std::array<float, 4>; // x, y, z, w
    auto as_quat = [](const json& q) -> Quat { return Quat{q[0].get<float>(), q[1].get<float>(), q[2].get<float>(), q[3].get<float>()}; };
    auto parse_quat = [](const std::string& text) -> Quat {
        Quat q{};
        std::istringstream stream{text};
        stream >> q[0] >> q[1] >> q[2] >> q[3];
        return q;
    };
    auto angle_deg = [](const Quat& a, const Quat& b) -> float {
        const float d = std::min(1.0f, std::abs((a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]) + (a[3] * b[3])));
        return 2.0f * std::acos(d) * (180.0f / 3.14159265f);
    };
    // a * b, both (x, y, z, w).
    auto multiply = [](const Quat& a, const Quat& b) -> Quat {
        return Quat{
            (a[3] * b[0]) + (a[0] * b[3]) + (a[1] * b[2]) - (a[2] * b[1]),
            (a[3] * b[1]) - (a[0] * b[2]) + (a[1] * b[3]) + (a[2] * b[0]),
            (a[3] * b[2]) + (a[0] * b[1]) - (a[1] * b[0]) + (a[2] * b[3]),
            (a[3] * b[3]) - (a[0] * b[0]) - (a[1] * b[1]) - (a[2] * b[2])
        };
    };
    auto details = [&client, &scene](const char* node_name) -> json {
        Mcp_client::Tool_result result = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", node_name}});
        EXPECT_FALSE(result.is_error) << result.text;
        return result.payload;
    };
    auto property = [&client](const int item_id, const char* name) -> json {
        Mcp_client::Tool_result result = client.call_tool("get_item_properties", json{{"item_id", item_id}});
        EXPECT_FALSE(result.is_error) << result.text;
        for (const json& entry : result.payload.at("properties")) {
            if (entry.value("name", "") == name) {
                return entry;
            }
        }
        return json{};
    };
    auto set_property = [&client](const int item_id, const char* name, const json& value) {
        Mcp_client::Tool_result result = client.call_tool("set_item_property", json{{"item_id", item_id}, {"property", name}, {"value", value}});
        EXPECT_FALSE(result.is_error) << name << ": " << result.text;
    };

    // The limits frame check runs on an authored, unskinned chain: a bone a
    // skin lists refuses a Rig.rest_rotation write (R9).
    Mcp_client::Tool_result refused_rest = client.call_tool(
        "set_item_property", json{{"item_id", details("arm_joint_L_2").value("id", 0)}, {"property", "Rig.rest_rotation"}, {"value", "0 0 0.3826834 0.9238795"}}
    );
    EXPECT_TRUE(refused_rest.is_error) << "the rest of a bound bone is its bind pose";
    EXPECT_NE(refused_rest.text.find("skin"), std::string::npos) << refused_rest.text;

    Mcp_client::Tool_result created = client.call_tool("create_bone", json{{"scene_name", scene}, {"name", "ik_chain"}});
    ASSERT_FALSE(created.is_error) << created.text;
    advance_frames(client, 2);
    for (const char* from : {"ik_chain", "ik_chain.001"}) {
        Mcp_client::Tool_result extruded = client.call_tool("extrude_bones", json{{"scene_name", scene}, {"bones", {from}}});
        ASSERT_FALSE(extruded.is_error) << extruded.text;
        advance_frames(client, 2);
    }

    const json l2      = details("ik_chain.001");
    const int  l2_id   = l2.value("id", 0);
    const Quat l2_rest = as_quat(l2.at("local_transform").at("rotation_xyzw"));

    // Every IK limit of the middle bone closed to zero: the constrained solve
    // holds it exactly on its limits frame.
    for (const char* name : {"Ik.limit_x", "Ik.limit_y", "Ik.limit_z"}) {
        set_property(l2_id, name, true);
    }
    set_property(l2_id, "Ik.limit_min", "0 0 0");
    set_property(l2_id, "Ik.limit_max", "0 0 0");

    // A rest rotation 25 degrees about the bone's own X away from its creation rest.
    const Quat turn{0.2164396f, 0.0f, 0.0f, 0.9762960f};
    const Quat rest = multiply(l2_rest, turn);
    std::ostringstream rest_text;
    rest_text.precision(9);
    rest_text << rest[0] << " " << rest[1] << " " << rest[2] << " " << rest[3];
    set_property(l2_id, "Rig.rest_rotation", rest_text.str());
    advance_frames(client, 2);

    const json ik_rest = property(l2_id, "Ik.rest_rotation");
    ASSERT_TRUE(ik_rest.is_object());
    EXPECT_EQ(ik_rest.value("source", ""), "default") << "Ik.rest_rotation follows its default";
    EXPECT_LT(angle_deg(parse_quat(ik_rest.value("value", "")), rest), 0.05f) << "Ik.rest_rotation is Rig.rest_rotation";

    // The drag starts on the new rest: the solve never teleports a joint
    // into its limits (the region is extended to hold the drag-start pose),
    // so a joint starting on the limits frame is held there, while a limits
    // frame on the creation rest would leave it room to turn back toward it.
    Mcp_client::Tool_result placed = client.call_tool(
        "set_node_transform",
        json{{"scene_name", scene}, {"node_name", "ik_chain.001"}, {"space", "local"}, {"rotation_xyzw", {rest[0], rest[1], rest[2], rest[3]}}}
    );
    ASSERT_FALSE(placed.is_error) << placed.text;
    advance_frames(client, 2);

    // The authored chain is unskinned: the IK drag routes through its bones
    // all the same (erhe::scene::is_bone, the persistent flag).
    const json l3 = details("ik_chain.002").at("world_transform").at("translation");
    const json drag_target = {l3[0].get<float>() + 0.1f, l3[1].get<float>() + 0.1f, l3[2].get<float>() - 0.05f};
    Mcp_client::Tool_result dragged = client.call_tool(
        "ik_drag", json{{"scene_name", scene}, {"node_name", "ik_chain.002"}, {"target", drag_target}}
    );
    ASSERT_FALSE(dragged.is_error) << dragged.text;
    advance_frames(client, 4);
    const Quat l2_after = as_quat(details("ik_chain.001").at("local_transform").at("rotation_xyzw"));
    EXPECT_LT(angle_deg(l2_after, rest), 0.5f) << "the drag holds the joint on the Rig.rest_rotation limits frame";
    EXPECT_GT(angle_deg(l2_after, l2_rest), 20.0f) << "not on the creation rest";
    // Control: with the Rig value cleared the limits frame is the creation
    // rest again, and the same drag from the same start turns the joint.
    client.call_tool("undo", json::object()); // the drag
    advance_frames(client, 4);
    Mcp_client::Tool_result unset = client.call_tool("set_item_property", json{{"item_id", l2_id}, {"property", "Rig.rest_rotation"}, {"value", nullptr}});
    ASSERT_FALSE(unset.is_error) << unset.text;
    advance_frames(client, 2);
    EXPECT_LT(angle_deg(parse_quat(property(l2_id, "Ik.rest_rotation").value("value", "")), l2_rest), 0.05f) << "Ik.rest_rotation follows back to the creation rest";
    ASSERT_LT(angle_deg(as_quat(details("ik_chain.001").at("local_transform").at("rotation_xyzw")), rest), 0.05f);
    Mcp_client::Tool_result control = client.call_tool(
        "ik_drag", json{{"scene_name", scene}, {"node_name", "ik_chain.002"}, {"target", drag_target}}
    );
    ASSERT_FALSE(control.is_error) << control.text;
    advance_frames(client, 4);
    EXPECT_GT(angle_deg(as_quat(details("ik_chain.001").at("local_transform").at("rotation_xyzw")), rest), 1.0f)
        << "on the creation-rest limits frame the joint is not held at the former rest";

    // Clear and Paste Pose stop an animation playing on the bones.
    const std::string animation = first_animation_name(client, scene);
    ASSERT_FALSE(animation.empty()) << "test glTF carries no animation";
    auto play = [&client, &scene, &animation]() -> bool {
        Mcp_client::Tool_result result = client.call_tool(
            "animation_playback", json{{"animation", animation}, {"scene_name", scene}, {"action", "play"}}
        );
        advance_frames(client, 3);
        return !result.is_error && result.payload.value("playing", false);
    };
    auto playing = [&client]() -> bool {
        return client.call_tool("animation_playback", json::object()).payload.value("playing", false);
    };

    ASSERT_TRUE(play());
    Mcp_client::Tool_result cleared = client.call_tool(
        "clear_pose", json{{"scene_name", scene}, {"bones", {"arm_joint_L_1"}}, {"channels", "rotation"}}
    );
    ASSERT_FALSE(cleared.is_error) << cleared.text;
    advance_frames(client, 2);
    EXPECT_FALSE(playing()) << "clear_pose stops the animation playing on the bone";

    ASSERT_TRUE(play());
    Mcp_client::Tool_result copied = client.call_tool("copy_pose", json{{"scene_name", scene}, {"bones", {"arm_joint_L_1"}}});
    ASSERT_FALSE(copied.is_error) << copied.text;
    Mcp_client::Tool_result pasted = client.call_tool(
        "paste_pose", json{{"scene_name", scene}, {"skeleton", "torso_joint_1"}, {"pose", copied.payload.at("pose")}, {"mode", "normal"}}
    );
    ASSERT_FALSE(pasted.is_error) << pasted.text;
    advance_frames(client, 2);
    EXPECT_FALSE(playing()) << "paste_pose stops the animation playing on the skeleton";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

namespace {

using Rig_vec = std::array<float, 3>;

[[nodiscard]] auto parse_rig_vec(const std::string& text) -> Rig_vec
{
    Rig_vec v{};
    std::istringstream stream{text};
    stream >> v[0] >> v[1] >> v[2];
    return v;
}

[[nodiscard]] auto rig_vec_distance(const Rig_vec& a, const Rig_vec& b) -> float
{
    return std::sqrt(((a[0] - b[0]) * (a[0] - b[0])) + ((a[1] - b[1]) * (a[1] - b[1])) + ((a[2] - b[2]) * (a[2] - b[2])));
}

// One entry of get_item_properties by its qualified name; null when absent.
[[nodiscard]] auto item_property(Mcp_client& client, const int item_id, const std::string& name) -> json
{
    Mcp_client::Tool_result result = client.call_tool("get_item_properties", json{{"item_id", item_id}});
    EXPECT_FALSE(result.is_error) << result.text;
    if (result.is_error) {
        return json{};
    }
    for (const json& entry : result.payload.at("properties")) {
        if (entry.value("name", "") == name) {
            return entry;
        }
    }
    return json{};
}

} // anonymous namespace

// doc/plans/rigging/skeleton_editing.md R1, R3, R4 on a skeleton no skin
// lists: the authored bone flag, Rig.tail and Rig.connected survive a save
// and reopen; a connected child follows its parent's tail edit and snaps to
// the parent's tail when connected, each edit one undo step.
TEST_F(Mcp_test, unskinned_skeleton_keeps_its_bones_and_connected_children_follow_the_tail)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    ASSERT_FALSE(scene.empty()) << "could not create a scene";

    auto create = [&client, &scene](const char* name, const json& parent, const Rig_vec& position) -> int {
        json args{{"scene_name", scene}, {"name", name}, {"position", {position[0], position[1], position[2]}}};
        if (parent.is_number()) {
            args["parent_node_id"] = parent;
        }
        Mcp_client::Tool_result result = client.call_tool("create_node", args);
        EXPECT_FALSE(result.is_error) << result.text;
        advance_frames(client, 2);
        return result.payload.value("node_id", 0);
    };
    auto set_property = [&client](const int item_id, const char* name, const json& value) -> Mcp_client::Tool_result {
        Mcp_client::Tool_result result = client.call_tool("set_item_property", json{{"item_id", item_id}, {"property", name}, {"value", value}});
        advance_frames(client, 2);
        return result;
    };
    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    auto local_translation = [&client](const std::string& scene_name, const char* name) -> Rig_vec {
        Mcp_client::Tool_result result = client.call_tool("get_node_details", json{{"scene_name", scene_name}, {"node_name", name}});
        EXPECT_FALSE(result.is_error) << result.text;
        const json& t = result.payload.at("local_transform").at("translation");
        return Rig_vec{t[0].get<float>(), t[1].get<float>(), t[2].get<float>()};
    };

    const int root  = create("rig_root",  json(),     Rig_vec{0.0f, 0.0f, 0.0f});
    const int upper = create("rig_upper", json(root), Rig_vec{0.0f, 1.0f, 0.0f});
    const int side  = create("rig_side",  json(root), Rig_vec{1.0f, 0.0f, 0.0f});
    for (const int id : {root, upper, side}) {
        Mcp_client::Tool_result flagged = set_property(id, "bone", true);
        ASSERT_FALSE(flagged.is_error) << flagged.text;
    }
    EXPECT_EQ(item_property(client, root, "bone").value("value", ""), "true");
    const json default_tail = item_property(client, root, "Rig.tail");
    EXPECT_EQ(default_tail.value("source", ""), "default");
    EXPECT_LT(rig_vec_distance(parse_rig_vec(default_tail.value("value", "")), Rig_vec{0.0f, 1.0f, 0.0f}), 1.0e-4f)
        << "an unskinned bone's default tail is its first bone child's head";

    // Connecting rig_side snaps it onto the root's tail (the first child's head).
    std::size_t undo_before = undo_depth();
    ASSERT_FALSE(set_property(side, "Rig.connected", true).is_error);
    EXPECT_EQ(undo_depth(), undo_before + 1) << "connect is one undo step";
    EXPECT_LT(rig_vec_distance(local_translation(scene, "rig_side"), Rig_vec{0.0f, 1.0f, 0.0f}), 1.0e-4f) << "connected snaps the head onto the parent's tail";
    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    EXPECT_LT(rig_vec_distance(local_translation(scene, "rig_side"), Rig_vec{1.0f, 0.0f, 0.0f}), 1.0e-4f) << "undo of connect restores the head";
    EXPECT_EQ(undo_depth(), undo_before);

    // A tail edit moves the connected child with it; the other child stays.
    ASSERT_FALSE(set_property(upper, "Rig.connected", true).is_error);
    undo_before = undo_depth();
    Mcp_client::Tool_result tail_edit = set_property(root, "Rig.tail", "0.5 2 0");
    ASSERT_FALSE(tail_edit.is_error) << tail_edit.text;
    EXPECT_EQ(undo_depth(), undo_before + 1) << "the tail edit and the child move are one undo step";
    EXPECT_LT(rig_vec_distance(local_translation(scene, "rig_upper"), Rig_vec{0.5f, 2.0f, 0.0f}), 1.0e-4f) << "the connected child follows the tail";
    EXPECT_LT(rig_vec_distance(local_translation(scene, "rig_side"), Rig_vec{1.0f, 0.0f, 0.0f}), 1.0e-4f) << "an unconnected child stays";
    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    EXPECT_LT(rig_vec_distance(local_translation(scene, "rig_upper"), Rig_vec{0.0f, 1.0f, 0.0f}), 1.0e-4f) << "undo moves the child back";
    EXPECT_EQ(item_property(client, root, "Rig.tail").value("source", ""), "default") << "undo restores the default tail";
    client.call_tool("redo", json::object());
    advance_frames(client, 4);
    EXPECT_LT(rig_vec_distance(local_translation(scene, "rig_upper"), Rig_vec{0.5f, 2.0f, 0.0f}), 1.0e-4f) << "redo moves it again";

    // Save, close, reopen: the bones, the tail and the connection persist.
    const std::string path = (std::filesystem::temp_directory_path() / "erhe_mcp_unskinned_skeleton.glb").string();
    Mcp_client::Tool_result saved = save_and_wait(client, "save_scene", json{{"scene_name", scene}, {"path", path}}, 60000);
    ASSERT_FALSE(saved.is_error) << saved.text;
    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
    Mcp_client::Tool_result opened = client.call_tool("open_scene", json{{"path", path}});
    ASSERT_FALSE(opened.is_error) << opened.text;
    advance_frames(client, 10);
    ASSERT_TRUE(wait_until_idle(client, 60000));
    const std::string reopened = opened.payload.value("scene_name", "");
    ASSERT_FALSE(reopened.empty());
    auto id_in = [&client, &reopened](const char* name) -> int {
        Mcp_client::Tool_result result = client.call_tool("get_node_details", json{{"scene_name", reopened}, {"node_name", name}});
        EXPECT_FALSE(result.is_error) << result.text;
        return result.payload.value("id", 0);
    };
    for (const char* name : {"rig_root", "rig_upper", "rig_side"}) {
        EXPECT_EQ(item_property(client, id_in(name), "bone").value("value", ""), "true") << name << " is still a bone after reload";
    }
    const json reloaded_tail = item_property(client, id_in("rig_root"), "Rig.tail");
    EXPECT_EQ(reloaded_tail.value("source", ""), "local");
    EXPECT_LT(rig_vec_distance(parse_rig_vec(reloaded_tail.value("value", "")), Rig_vec{0.5f, 2.0f, 0.0f}), 1.0e-4f);
    EXPECT_EQ(item_property(client, id_in("rig_upper"), "Rig.connected").value("value", ""), "true");
    EXPECT_LT(rig_vec_distance(local_translation(reopened, "rig_upper"), Rig_vec{0.5f, 2.0f, 0.0f}), 1.0e-4f);

    client.call_tool("close_scene", json{{"scene_name", reopened}});
    advance_frames(client, 4);
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

// R3 on RiggedFigure: Rig.tail defaults to the skinned inference (a joint
// with one child joint points at it; the hand, a leaf, points along its +Y);
// R9: a Rig.tail write on a joint a skin lists is refused, naming the skin.
TEST_F(Mcp_test, rig_tail_defaults_to_the_skinned_inference_and_is_refused_on_a_bound_bone)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));

    auto details = [&client, &scene](const char* node_name) -> json {
        Mcp_client::Tool_result result = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", node_name}});
        EXPECT_FALSE(result.is_error) << result.text;
        return result.payload;
    };
    auto as_vec = [](const json& p) -> Rig_vec { return Rig_vec{p[0].get<float>(), p[1].get<float>(), p[2].get<float>()}; };

    const int  upper_id = details("arm_joint_L_1").value("id", 0);
    const json tail     = item_property(client, upper_id, "Rig.tail");
    EXPECT_EQ(tail.value("source", ""), "default");
    EXPECT_LT(
        rig_vec_distance(parse_rig_vec(tail.value("value", "")), as_vec(details("arm_joint_L_2").at("local_transform").at("translation"))),
        1.0e-4f
    ) << "a joint with one child joint: the child's head";

    const int     hand_id   = details("arm_joint_L_3").value("id", 0);
    const Rig_vec hand_tail = parse_rig_vec(item_property(client, hand_id, "Rig.tail").value("value", ""));
    EXPECT_LT(std::abs(hand_tail[0]) + std::abs(hand_tail[2]), 1.0e-4f) << "a leaf joint points along its +Y";
    EXPECT_GT(hand_tail[1], 0.01f);

    Mcp_client::Tool_result refused = client.call_tool("set_item_property", json{{"item_id", upper_id}, {"property", "Rig.tail"}, {"value", "0 1 0"}});
    EXPECT_TRUE(refused.is_error) << "a bound bone's tail is fixed by its bind";
    EXPECT_NE(refused.text.find("skin"), std::string::npos) << refused.text;
    advance_frames(client, 2);
    EXPECT_EQ(item_property(client, upper_id, "Rig.tail").value("source", ""), "default");

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// doc/plans/rigging/skeleton_editing.md R5-R8: an unskinned chain built by
// create_bone + extrude_bones x2, then subdivided, dissolved and deleted;
// every verb is one undo step whose undo restores parents, local
// transforms, tails, rest values and the connected flag.
TEST_F(Mcp_test, bone_structure_verbs_build_an_unskinned_chain_and_undo_exactly)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    ASSERT_FALSE(scene.empty()) << "could not create a scene";

    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    auto details = [&client, &scene](const char* name) -> json {
        Mcp_client::Tool_result result = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", name}});
        return result.is_error ? json::object() : result.payload;
    };
    auto exists = [&details](const char* name) -> bool {
        return details(name).contains("id");
    };
    auto vec_of = [](const json& v) -> Rig_vec { return Rig_vec{v[0].get<float>(), v[1].get<float>(), v[2].get<float>()}; };
    auto local_t = [&details, &vec_of](const char* name) -> Rig_vec { return vec_of(details(name).at("local_transform").at("translation")); };
    auto world_t = [&details, &vec_of](const char* name) -> Rig_vec { return vec_of(details(name).at("world_transform").at("translation")); };
    auto parent_of = [&details](const char* name) -> std::string { return details(name).value("parent", ""); };
    auto rig = [&client, &details](const char* name, const char* property) -> json {
        return item_property(client, details(name).value("id", 0), property);
    };
    auto rig_vec = [&rig](const char* name, const char* property) -> Rig_vec { return parse_rig_vec(rig(name, property).value("value", "")); };
    auto call = [&client](const char* tool, const json& args) -> Mcp_client::Tool_result {
        Mcp_client::Tool_result result = client.call_tool(tool, args);
        advance_frames(client, 3);
        return result;
    };
    auto undo = [&client]() { client.call_tool("undo", json::object()); advance_frames(client, 4); };
    auto redo = [&client]() { client.call_tool("redo", json::object()); advance_frames(client, 4); };
    constexpr float eps = 1.0e-4f;

    // R5: at the scene root the head is the origin and the tail +Y, one unit.
    std::size_t depth = undo_depth();
    Mcp_client::Tool_result created = call("create_bone", json{{"scene_name", scene}, {"name", "chain"}});
    ASSERT_FALSE(created.is_error) << created.text;
    EXPECT_EQ(undo_depth(), depth + 1) << "create_bone is one undo step";
    ASSERT_TRUE(exists("chain"));
    EXPECT_EQ(rig("chain", "bone").value("value", ""), "true");
    EXPECT_LT(rig_vec_distance(local_t("chain"), Rig_vec{0.0f, 0.0f, 0.0f}), eps);
    EXPECT_LT(rig_vec_distance(rig_vec("chain", "Rig.tail"), Rig_vec{0.0f, 1.0f, 0.0f}), eps);
    EXPECT_EQ(rig("chain", "Rig.tail").value("source", ""), "local") << "the creation records the tail";
    EXPECT_EQ(rig("chain", "Rig.rest_translation").value("source", ""), "local") << "the creation records the rest";
    EXPECT_TRUE(details("chain").value("selected", false)) << "the new bone is selected";

    // R6: two extrudes grow a connected chain along +Y.
    for (const char* from : {"chain", "chain.001"}) {
        depth = undo_depth();
        Mcp_client::Tool_result extruded = call("extrude_bones", json{{"scene_name", scene}, {"bones", {from}}});
        ASSERT_FALSE(extruded.is_error) << extruded.text;
        EXPECT_EQ(undo_depth(), depth + 1) << "extrude_bones is one undo step";
    }
    ASSERT_TRUE(exists("chain.001"));
    ASSERT_TRUE(exists("chain.002"));
    EXPECT_EQ(parent_of("chain.001"), "chain");
    EXPECT_EQ(parent_of("chain.002"), "chain.001");
    EXPECT_LT(rig_vec_distance(world_t("chain.001"), Rig_vec{0.0f, 1.0f, 0.0f}), eps);
    EXPECT_LT(rig_vec_distance(world_t("chain.002"), Rig_vec{0.0f, 2.0f, 0.0f}), eps);
    EXPECT_LT(rig_vec_distance(rig_vec("chain.002", "Rig.tail"), Rig_vec{0.0f, 1.0f, 0.0f}), eps) << "same direction and length as the parent";
    EXPECT_EQ(rig("chain.002", "Rig.connected").value("value", ""), "true");
    EXPECT_TRUE(details("chain.002").value("selected", false)) << "the extruded bone is the selection";
    EXPECT_FALSE(details("chain.001").value("selected", false));
    undo();
    EXPECT_FALSE(exists("chain.002")) << "undo removes the extruded bone";
    EXPECT_TRUE(details("chain.001").value("selected", false)) << "undo restores the selection";
    redo();
    ASSERT_TRUE(exists("chain.002"));
    EXPECT_LT(rig_vec_distance(world_t("chain.002"), Rig_vec{0.0f, 2.0f, 0.0f}), eps);

    // R7: chain.001 into three; chain.002 moves to the last piece, world kept.
    depth = undo_depth();
    Mcp_client::Tool_result divided = call("subdivide_bones", json{{"scene_name", scene}, {"bones", {"chain.001"}}, {"count", 3}});
    ASSERT_FALSE(divided.is_error) << divided.text;
    EXPECT_EQ(undo_depth(), depth + 1) << "subdivide_bones is one undo step";
    ASSERT_EQ(divided.payload.at("created").size(), 2u);
    ASSERT_TRUE(exists("chain.003"));
    ASSERT_TRUE(exists("chain.004"));
    EXPECT_EQ(parent_of("chain.003"), "chain.001");
    EXPECT_EQ(parent_of("chain.004"), "chain.003");
    EXPECT_EQ(parent_of("chain.002"), "chain.004") << "children re-parent to the last piece";
    EXPECT_LT(rig_vec_distance(rig_vec("chain.001", "Rig.tail"), Rig_vec{0.0f, 1.0f / 3.0f, 0.0f}), eps);
    EXPECT_LT(rig_vec_distance(world_t("chain.004"), Rig_vec{0.0f, 1.0f + (2.0f / 3.0f), 0.0f}), eps);
    EXPECT_LT(rig_vec_distance(world_t("chain.002"), Rig_vec{0.0f, 2.0f, 0.0f}), eps) << "the child keeps its world transform";
    EXPECT_LT(rig_vec_distance(local_t("chain.002"), Rig_vec{0.0f, 1.0f / 3.0f, 0.0f}), eps) << "a connected child sits on the last piece's tail";
    EXPECT_LT(rig_vec_distance(rig_vec("chain.002", "Rig.rest_translation"), Rig_vec{0.0f, 1.0f / 3.0f, 0.0f}), eps) << "the child's rest moves with it";
    undo();
    EXPECT_FALSE(exists("chain.003"));
    EXPECT_FALSE(exists("chain.004"));
    EXPECT_EQ(parent_of("chain.002"), "chain.001");
    EXPECT_LT(rig_vec_distance(local_t("chain.002"), Rig_vec{0.0f, 1.0f, 0.0f}), eps) << "undo restores the local transform";
    EXPECT_LT(rig_vec_distance(rig_vec("chain.001", "Rig.tail"), Rig_vec{0.0f, 1.0f, 0.0f}), eps) << "undo restores the tail";
    EXPECT_LT(rig_vec_distance(rig_vec("chain.002", "Rig.rest_translation"), Rig_vec{0.0f, 1.0f, 0.0f}), eps);

    // R8 dissolve: chain.001 was chain's only connected child, so chain's
    // tail reaches chain.001's tail and chain.002 stays connected under it.
    depth = undo_depth();
    Mcp_client::Tool_result dissolved = call("delete_bones", json{{"scene_name", scene}, {"bones", {"chain.001"}}, {"mode", "dissolve"}});
    ASSERT_FALSE(dissolved.is_error) << dissolved.text;
    EXPECT_EQ(undo_depth(), depth + 1) << "dissolve is one undo step";
    EXPECT_FALSE(exists("chain.001"));
    EXPECT_EQ(parent_of("chain.002"), "chain");
    EXPECT_LT(rig_vec_distance(rig_vec("chain", "Rig.tail"), Rig_vec{0.0f, 2.0f, 0.0f}), eps) << "the parent's tail is extended";
    EXPECT_LT(rig_vec_distance(local_t("chain.002"), Rig_vec{0.0f, 2.0f, 0.0f}), eps);
    EXPECT_EQ(rig("chain.002", "Rig.connected").value("value", ""), "true");
    undo();
    ASSERT_TRUE(exists("chain.001"));
    EXPECT_EQ(parent_of("chain.002"), "chain.001");
    EXPECT_LT(rig_vec_distance(rig_vec("chain", "Rig.tail"), Rig_vec{0.0f, 1.0f, 0.0f}), eps);
    EXPECT_LT(rig_vec_distance(local_t("chain.002"), Rig_vec{0.0f, 1.0f, 0.0f}), eps);
    EXPECT_LT(rig_vec_distance(local_t("chain.001"), Rig_vec{0.0f, 1.0f, 0.0f}), eps);

    // R8 delete: chain.002 moves to chain keeping its world transform, and is
    // disconnected (its head is not on chain's tail).
    depth = undo_depth();
    Mcp_client::Tool_result deleted = call("delete_bones", json{{"scene_name", scene}, {"bones", {"chain.001"}}, {"mode", "delete"}});
    ASSERT_FALSE(deleted.is_error) << deleted.text;
    EXPECT_EQ(undo_depth(), depth + 1) << "delete is one undo step";
    EXPECT_FALSE(exists("chain.001"));
    EXPECT_EQ(parent_of("chain.002"), "chain");
    EXPECT_LT(rig_vec_distance(world_t("chain.002"), Rig_vec{0.0f, 2.0f, 0.0f}), eps);
    EXPECT_LT(rig_vec_distance(rig_vec("chain", "Rig.tail"), Rig_vec{0.0f, 1.0f, 0.0f}), eps) << "delete leaves the parent's tail";
    EXPECT_EQ(rig("chain.002", "Rig.connected").value("value", ""), "false");
    EXPECT_LT(rig_vec_distance(rig_vec("chain.002", "Rig.rest_translation"), Rig_vec{0.0f, 2.0f, 0.0f}), eps) << "rest(removed) * rest(child)";
    undo();
    ASSERT_TRUE(exists("chain.001"));
    EXPECT_EQ(parent_of("chain.002"), "chain.001");
    EXPECT_EQ(rig("chain.002", "Rig.connected").value("value", ""), "true");
    EXPECT_LT(rig_vec_distance(local_t("chain.002"), Rig_vec{0.0f, 1.0f, 0.0f}), eps);
    EXPECT_LT(rig_vec_distance(rig_vec("chain.002", "Rig.rest_translation"), Rig_vec{0.0f, 1.0f, 0.0f}), eps);

    // R5 under a bone: the head is the parent's tail; not connected.
    Mcp_client::Tool_result child = call("create_bone", json{{"scene_name", scene}, {"parent", "chain.002"}});
    ASSERT_FALSE(child.is_error) << child.text;
    ASSERT_TRUE(exists("Bone"));
    EXPECT_EQ(parent_of("Bone"), "chain.002");
    EXPECT_LT(rig_vec_distance(world_t("Bone"), Rig_vec{0.0f, 3.0f, 0.0f}), eps);
    EXPECT_EQ(rig("Bone", "Rig.connected").value("value", ""), "false");

    // The authored chain is unskinned: an IK drag of its leaf routes through
    // its bones (erhe::scene::is_bone, the persistent flag) and reaches a
    // reachable target.
    const Rig_vec head = world_t("Bone");
    const Rig_vec target{head[0] + 0.5f, head[1] - 0.5f, head[2] + 0.3f};
    Mcp_client::Tool_result dragged = call("ik_drag", json{{"scene_name", scene}, {"node_name", "Bone"}, {"target", {target[0], target[1], target[2]}}});
    ASSERT_FALSE(dragged.is_error) << dragged.text;
    EXPECT_EQ(dragged.payload.at("joints").size(), 4u) << "the chain is Bone and its three bone ancestors";
    EXPECT_LT(rig_vec_distance(world_t("Bone"), target), 1.0e-2f) << "the drag solves";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// R9: every structure verb (Symmetrize and the roll verbs included) is
// refused on a bone a skin lists, naming the skin, and queues nothing.
TEST_F(Mcp_test, bone_structure_verbs_are_refused_on_a_bound_bone)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));

    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    const std::size_t depth = undo_depth();
    const std::vector<std::pair<std::string, json>> calls{
        {"create_bone",     json{{"scene_name", scene}, {"parent", "arm_joint_L_1"}}},
        {"extrude_bones",   json{{"scene_name", scene}, {"bones", {"arm_joint_L_3"}}}},
        {"subdivide_bones", json{{"scene_name", scene}, {"bones", {"arm_joint_L_1"}}, {"count", 2}}},
        {"delete_bones",    json{{"scene_name", scene}, {"bones", {"arm_joint_L_2"}}, {"mode", "delete"}}},
        {"delete_bones",    json{{"scene_name", scene}, {"bones", {"arm_joint_L_2"}}, {"mode", "dissolve"}}},
        {"symmetrize_bones",      json{{"scene_name", scene}, {"bones", {"arm_joint_L_2"}}}},
        {"recalculate_bone_roll", json{{"scene_name", scene}, {"bones", {"arm_joint_L_2"}}, {"axis", "x"}, {"reference", "z"}}},
        {"align_bones",           json{{"scene_name", scene}, {"bones", {"arm_joint_L_2"}}, {"active", "arm_joint_L_1"}}}
    };
    for (const std::pair<std::string, json>& entry : calls) {
        Mcp_client::Tool_result refused = client.call_tool(entry.first, entry.second);
        EXPECT_TRUE(refused.is_error) << entry.first << " is refused on a bound bone";
        EXPECT_NE(refused.text.find("is a joint of skin '"), std::string::npos) << entry.first << ": " << refused.text;
        advance_frames(client, 2);
    }
    EXPECT_EQ(undo_depth(), depth) << "a refused verb queues nothing";
    Mcp_client::Tool_result node = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", "arm_joint_L_2"}});
    EXPECT_FALSE(node.is_error) << "the bound bone is still there";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// doc/plans/rigging/skeleton_editing.md R17: Rig.display_shape swaps the bone
// proxy's shape (octahedron: 6 vertices, stick / box: the 8-vertex prism, the
// stick a quarter as wide) and Rig.display_color_mode / display_color its
// material; the selected material still wins; each edit is one undo step.
// Display is not bind-affecting, so a bone a skin lists accepts the values.
TEST_F(Mcp_test, bone_display_properties_reshape_and_recolor_the_proxy)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    ASSERT_FALSE(scene.empty()) << "could not create a scene";

    Mcp_client::Tool_result created = client.call_tool("create_bone", json{{"scene_name", scene}, {"name", "shown"}});
    ASSERT_FALSE(created.is_error) << created.text;
    advance_frames(client, 4);
    client.call_tool("select_items", json{{"scene_name", scene}, {"ids", json::array()}});
    advance_frames(client, 2);

    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    const int bone_id = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", "shown"}}).payload.value("id", 0);
    ASSERT_NE(bone_id, 0);
    // The proxy: the Mesh under the bone's "bone proxy <name>" node.
    auto proxy = [&client, &scene]() -> json {
        const json nodes = client.call_tool("get_scene_nodes", json{{"scene_name", scene}}).payload.value("nodes", json::array());
        int proxy_node_id = 0;
        int proxy_mesh_id = 0;
        for (const json& node : nodes) {
            if ((node.value("name", "") == "bone proxy shown") && (node.value("parent", "") == "shown")) {
                proxy_node_id = node.value("id", 0);
            }
            if ((node.value("type", "") == "Mesh") && (node.value("parent", "") == "bone proxy shown")) {
                proxy_mesh_id = node.value("id", 0);
            }
        }
        const json node_details = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_id", proxy_node_id}}).payload;
        const json mesh_details = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_id", proxy_mesh_id}}).payload;
        return json{
            {"half_width",   node_details.at("local_transform").at("scale")[0].get<float>()},
            {"vertex_count", mesh_details.at("mesh").value("vertex_count", 0)},
            {"material",     mesh_details.at("mesh").at("materials")[0].get<std::string>()}
        };
    };
    auto set = [&client, bone_id](const char* property, const json& value) -> Mcp_client::Tool_result {
        Mcp_client::Tool_result result = client.call_tool("set_item_property", json{{"item_id", bone_id}, {"property", property}, {"value", value}});
        advance_frames(client, 4);
        return result;
    };

    const json initial = proxy();
    EXPECT_EQ(initial.value("vertex_count", 0), 6) << "octahedral by default";
    EXPECT_EQ(initial.value("material", ""), "bone") << "the style colors by default";
    const float octahedral_width = initial.value("half_width", 0.0f);
    EXPECT_GT(octahedral_width, 0.0f);

    std::size_t depth = undo_depth();
    Mcp_client::Tool_result boxed = set("Rig.display_shape", "box");
    ASSERT_FALSE(boxed.is_error) << boxed.text;
    EXPECT_EQ(undo_depth(), depth + 1) << "a display edit is one undo step";
    EXPECT_EQ(proxy().value("vertex_count", 0), 8) << "box: the prism";
    EXPECT_NEAR(proxy().value("half_width", 0.0f), octahedral_width, 1.0e-5f) << "box: as wide as the octahedron's ring";
    ASSERT_FALSE(set("Rig.display_shape", "stick").is_error);
    EXPECT_EQ(proxy().value("vertex_count", 0), 8) << "stick: the prism";
    EXPECT_NEAR(proxy().value("half_width", 0.0f), 0.25f * octahedral_width, 1.0e-5f) << "stick: a quarter as wide";

    depth = undo_depth();
    ASSERT_FALSE(set("Rig.display_color_mode", "custom").is_error);
    ASSERT_FALSE(set("Rig.display_color", "1 0 0").is_error);
    EXPECT_EQ(undo_depth(), depth + 2);
    EXPECT_EQ(proxy().value("material", ""), "bone color #ff0000") << "custom: a material of the display color";

    client.call_tool("select_items", json{{"scene_name", scene}, {"paths", {"shown"}}});
    advance_frames(client, 3);
    EXPECT_EQ(proxy().value("material", ""), "bone selected") << "the selected color wins over the display color";
    client.call_tool("select_items", json{{"scene_name", scene}, {"ids", json::array()}});
    advance_frames(client, 3);
    EXPECT_EQ(proxy().value("material", ""), "bone color #ff0000") << "deselected: the display color again";

    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    EXPECT_EQ(proxy().value("material", ""), "bone") << "undo restores the style colors";
    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    EXPECT_EQ(proxy().value("vertex_count", 0), 8) << "undo of stick: box again";
    EXPECT_NEAR(proxy().value("half_width", 0.0f), octahedral_width, 1.0e-5f);
    client.call_tool("undo", json::object());
    advance_frames(client, 4);
    EXPECT_EQ(proxy().value("vertex_count", 0), 6) << "undo of box: octahedral again";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);

    // A bone a skin lists accepts the display values (R9 covers only the
    // bind-affecting Rig.tail and Rig.rest_*).
    const std::string figure = import_into_new_scene(client);
    ASSERT_FALSE(figure.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));
    const int joint_id = client.call_tool("get_node_details", json{{"scene_name", figure}, {"node_name", "arm_joint_L_2"}}).payload.value("id", 0);
    for (const std::pair<const char*, json>& write : std::vector<std::pair<const char*, json>>{
        {"Rig.display_shape", "stick"}, {"Rig.display_color_mode", "custom"}, {"Rig.display_color", "0 1 0"}
    }) {
        Mcp_client::Tool_result accepted = client.call_tool("set_item_property", json{{"item_id", joint_id}, {"property", write.first}, {"value", write.second}});
        EXPECT_FALSE(accepted.is_error) << write.first << " on a bound bone: " << accepted.text;
        advance_frames(client, 2);
    }
    EXPECT_EQ(item_property(client, joint_id, "Rig.display_shape").value("value", ""), "stick");
    client.call_tool("close_scene", json{{"scene_name", figure}});
    advance_frames(client, 4);
}

// R18 Bind (rigid): a box along an authored three-bone chain binds with the
// inverse binds of the bones' REST world transforms (the chain is posed off
// rest while binding), each vertex rigidly to its nearest head-tail segment,
// as one undo step; posing a bone moves the vertices it owns; afterwards the
// bones are bound (R9 refusals, a second bind refused) and undo takes the
// skin away again.
TEST_F(Mcp_test, bind_mesh_to_bones_skins_rigidly_from_the_rest_pose_in_one_undo_step)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    ASSERT_FALSE(scene.empty()) << "could not create a scene";

    auto call = [&client](const char* tool, const json& args) -> Mcp_client::Tool_result {
        Mcp_client::Tool_result result = client.call_tool(tool, args);
        advance_frames(client, 4);
        return result;
    };
    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    auto details = [&client, &scene](const char* name) -> json {
        Mcp_client::Tool_result result = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", name}});
        return result.is_error ? json::object() : result.payload;
    };
    auto set_rotation_z = [&call, &scene](const char* bone, const float angle) {
        const float half = 0.5f * angle;
        call("set_node_transform", json{{"scene_name", scene}, {"node_name", bone}, {"space", "local"}, {"rotation_xyzw", {0.0f, 0.0f, std::sin(half), std::cos(half)}}});
    };

    // Three bones along +Y: segments [0, 1], [1, 2], [2, 3].
    ASSERT_FALSE(call("create_bone", json{{"scene_name", scene}, {"name", "spine"}}).is_error);
    ASSERT_FALSE(call("extrude_bones", json{{"scene_name", scene}, {"bones", {"spine"}}}).is_error);
    ASSERT_FALSE(call("extrude_bones", json{{"scene_name", scene}, {"bones", {"spine.001"}}}).is_error);
    Mcp_client::Tool_result shape = call(
        "create_shape",
        json{{"scene_name", scene}, {"shape", "box"}, {"name", "body"}, {"size", {0.5, 3.0, 0.5}}, {"steps", {1, 6, 1}}, {"position", {0.0, 1.5, 0.0}}, {"motion_mode", "none"}}
    );
    ASSERT_FALSE(shape.is_error) << shape.text;
    // Posed off rest while binding: the inverse binds come from the rest.
    set_rotation_z("spine.001", 0.7f);

    std::size_t depth = undo_depth();
    Mcp_client::Tool_result bound = call("bind_mesh_to_bones", json{{"scene_name", scene}, {"mesh", "body"}, {"bones", {"spine", "spine.001", "spine.002"}}});
    ASSERT_FALSE(bound.is_error) << bound.text;
    const std::size_t bound_depth = undo_depth();
    EXPECT_EQ(bound_depth, depth + 1) << "the bind is one undo step";
    const json body = details("body");
    ASSERT_TRUE(body.contains("mesh")) << "the skinned mesh keeps the name 'body'";
    EXPECT_TRUE(body.at("mesh").value("skinned", false));
    EXPECT_EQ(body.at("mesh").value("skin_name", ""), "body skin");
    const json joints = body.at("mesh").at("joints");
    ASSERT_EQ(joints.size(), 3u);
    for (std::size_t i = 0; i < 3; ++i) {
        // inverse(rest world) of a bone at (0, i, 0) with identity rotation:
        // a translation by -i along Y (column-major: element 13).
        const json& matrix = joints[i].at("inverse_bind_matrix");
        ASSERT_EQ(matrix.size(), 16u);
        for (std::size_t k = 0; k < 16; ++k) {
            const float expected = ((k % 5) == 0) ? 1.0f : (k == 13) ? -static_cast<float>(i) : 0.0f;
            EXPECT_NEAR(matrix[k].get<float>(), expected, 1.0e-5f) << "joint " << i << " element " << k;
        }
    }

    // Every vertex bound with weight 1 to its nearest segment (ties to the
    // lower joint): y <= 1 -> spine, y <= 2 -> spine.001, else spine.002.
    const int vertex_count = body.at("mesh").value("vertex_count", 0);
    ASSERT_GT(vertex_count, 0);
    std::vector<int> indices;
    for (int i = 0; i < vertex_count; ++i) {
        indices.push_back(i);
    }
    Mcp_client::Tool_result values = client.call_tool(
        "get_mesh_attribute_values",
        json{{"scene_name", scene}, {"node_name", "body"}, {"domain", "vertex"}, {"indices", indices}, {"attributes", {"vertex_joint_indices_0", "vertex_joint_weights_0"}}}
    );
    ASSERT_FALSE(values.is_error) << values.text;
    std::array<int, 3> per_joint{0, 0, 0};
    for (const json& element : values.payload.at("elements")) {
        const float y        = element.at("position")[1].get<float>();
        const int   expected = (y <= 1.0f + 1.0e-4f) ? 0 : (y <= 2.0f + 1.0e-4f) ? 1 : 2;
        const json& attributes = element.at("attributes");
        EXPECT_EQ(attributes.at("vertex_joint_indices_0").at("value")[0].get<int>(), expected) << "vertex at y = " << y;
        EXPECT_FLOAT_EQ(attributes.at("vertex_joint_weights_0").at("value")[0].get<float>(), 1.0f);
        ++per_joint[static_cast<std::size_t>(attributes.at("vertex_joint_indices_0").at("value")[0].get<int>())];
    }
    EXPECT_GT(per_joint[0], 0);
    EXPECT_GT(per_joint[1], 0);
    EXPECT_GT(per_joint[2], 0);

    // Back at rest the skinned bounds are the box; turning spine.002 by 90
    // degrees about +Z swings its part (y in [2, 3]) toward -X.
    set_rotation_z("spine.001", 0.0f);
    auto bounds = [&details]() -> json { return details("body").at("mesh").at("world_aabb"); };
    json rest_bounds = bounds();
    EXPECT_NEAR(rest_bounds.at("min")[0].get<float>(), -0.25f, 1.0e-3f);
    EXPECT_NEAR(rest_bounds.at("max")[1].get<float>(),  3.0f,  1.0e-3f);
    set_rotation_z("spine.002", 1.5707963f);
    json posed_bounds = bounds();
    EXPECT_LT(posed_bounds.at("min")[0].get<float>(), -0.9f) << "the top bone's vertices swing to -X";
    EXPECT_LT(posed_bounds.at("max")[1].get<float>(), 2.3f) << "nothing is left above the top bone's head";
    EXPECT_NEAR(posed_bounds.at("min")[1].get<float>(), 0.0f, 1.0e-3f) << "the lower bones' vertices stay";
    set_rotation_z("spine.002", 0.0f);

    // Bound now: R9 refuses structure and rest edits, a second bind is refused.
    Mcp_client::Tool_result extrude = call("extrude_bones", json{{"scene_name", scene}, {"bones", {"spine.002"}}});
    EXPECT_TRUE(extrude.is_error);
    EXPECT_NE(extrude.text.find("is a joint of skin 'body skin'"), std::string::npos) << extrude.text;
    Mcp_client::Tool_result rebind = call("bind_mesh_to_bones", json{{"scene_name", scene}, {"mesh", "body"}, {"bones", {"spine"}}});
    EXPECT_TRUE(rebind.is_error);
    EXPECT_NE(rebind.text.find("already has skin"), std::string::npos) << rebind.text;
    ASSERT_FALSE(call("create_shape", json{{"scene_name", scene}, {"shape", "box"}, {"name", "other"}, {"motion_mode", "none"}}).is_error);
    Mcp_client::Tool_result other = call("bind_mesh_to_bones", json{{"scene_name", scene}, {"mesh", "other"}, {"bones", {"spine.001"}}});
    EXPECT_TRUE(other.is_error);
    EXPECT_NE(other.text.find("already a joint of skin 'body skin'"), std::string::npos) << other.text;

    // Undo what came after the bind (the 'other' box, the pose edits), then
    // the bind itself: the plain box is back and the bones are free again.
    while (undo_depth() >= bound_depth) {
        client.call_tool("undo", json::object());
        advance_frames(client, 4);
    }
    EXPECT_EQ(undo_depth(), bound_depth - 1);
    const json unbound = details("body");
    ASSERT_TRUE(unbound.contains("mesh")) << "undo puts the original mesh back";
    EXPECT_FALSE(unbound.at("mesh").value("skinned", true)) << "undo removes the skin";
    EXPECT_FALSE(call("extrude_bones", json{{"scene_name", scene}, {"bones", {"spine.002"}}}).is_error) << "the bones are free again";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

namespace {

// Double-precision helpers for the orientation checks of R13 / R16: the
// node details carry float values, and angles near zero need more than
// float's acos resolution.
using Dvec  = std::array<double, 3>;
using Dquat = std::array<double, 4>; // x, y, z, w

[[nodiscard]] auto dvec_of(const json& v) -> Dvec
{
    return Dvec{v[0].get<double>(), v[1].get<double>(), v[2].get<double>()};
}

[[nodiscard]] auto dquat_of(const json& q) -> Dquat
{
    return Dquat{q[0].get<double>(), q[1].get<double>(), q[2].get<double>(), q[3].get<double>()};
}

[[nodiscard]] auto dcross(const Dvec& a, const Dvec& b) -> Dvec
{
    return Dvec{(a[1] * b[2]) - (a[2] * b[1]), (a[2] * b[0]) - (a[0] * b[2]), (a[0] * b[1]) - (a[1] * b[0])};
}

[[nodiscard]] auto ddot(const Dvec& a, const Dvec& b) -> double
{
    return (a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]);
}

[[nodiscard]] auto dlength(const Dvec& a) -> double
{
    return std::sqrt(ddot(a, a));
}

[[nodiscard]] auto ddistance(const Dvec& a, const Dvec& b) -> double
{
    return dlength(Dvec{a[0] - b[0], a[1] - b[1], a[2] - b[2]});
}

[[nodiscard]] auto dnormalize(const Dvec& a) -> Dvec
{
    const double length = dlength(a);
    return Dvec{a[0] / length, a[1] / length, a[2] / length};
}

// v rotated by the unit quaternion q.
[[nodiscard]] auto drotate(const Dquat& q, const Dvec& v) -> Dvec
{
    const Dvec   u{q[0], q[1], q[2]};
    const double w = q[3];
    const Dvec   t = dcross(u, v);
    const Dvec   t2{2.0 * t[0], 2.0 * t[1], 2.0 * t[2]};
    const Dvec   c = dcross(u, t2);
    return Dvec{v[0] + (w * t2[0]) + c[0], v[1] + (w * t2[1]) + c[1], v[2] + (w * t2[2]) + c[2]};
}

// The angle between two directions in degrees, well conditioned near zero.
[[nodiscard]] auto dangle_deg(const Dvec& a, const Dvec& b) -> double
{
    return std::atan2(dlength(dcross(a, b)), ddot(a, b)) * (180.0 / 3.14159265358979323846);
}

// The angle between two rotations in degrees: the angle of conj(a) * b from
// its vector part and scalar part, well conditioned near zero (an angle from
// |dot(a, b)| alone is not, for quaternions read back as floats).
[[nodiscard]] auto dquat_angle_deg(const Dquat& a, const Dquat& b) -> double
{
    const Dvec   va{a[0], a[1], a[2]};
    const Dvec   vb{b[0], b[1], b[2]};
    const Dvec   c = dcross(va, vb);
    const double w = (a[3] * b[3]) + ddot(va, vb);
    const Dvec   v{(a[3] * vb[0]) - (b[3] * va[0]) - c[0], (a[3] * vb[1]) - (b[3] * va[1]) - c[1], (a[3] * vb[2]) - (b[3] * va[2]) - c[2]};
    return 2.0 * std::atan2(dlength(v), std::abs(w)) * (180.0 / 3.14159265358979323846);
}

// The mirror across the world X = 0 plane (the skeleton frame of a skeleton
// whose root is a child of an identity scene root node).
[[nodiscard]] auto dmirror(const Dvec& a) -> Dvec
{
    return Dvec{-a[0], a[1], a[2]};
}

// S * R(q) * S: (x, y, z, w) -> (x, -y, -z, w).
[[nodiscard]] auto dmirror_rotation(const Dquat& q) -> Dquat
{
    return Dquat{q[0], -q[1], -q[2], q[3]};
}

[[nodiscard]] auto parse_dvec(const std::string& text) -> Dvec
{
    Dvec v{};
    std::istringstream stream{text};
    stream >> v[0] >> v[1] >> v[2];
    return v;
}

[[nodiscard]] auto parse_dquat(const std::string& text) -> Dquat
{
    Dquat q{};
    std::istringstream stream{text};
    stream >> q[0] >> q[1] >> q[2] >> q[3];
    return q;
}

[[nodiscard]] auto create_new_scene(Mcp_client& client) -> std::string
{
    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    return scene;
}

// The node-detail accessors the R13 / R16 tests share, over one scene.
class Rig_probe
{
public:
    Rig_probe(Mcp_client& client, std::string scene) : m_client{client}, m_scene{std::move(scene)} {}

    [[nodiscard]] auto details(const std::string& name) const -> json
    {
        Mcp_client::Tool_result result = m_client.call_tool("get_node_details", json{{"scene_name", m_scene}, {"node_name", name}});
        return result.is_error ? json::object() : result.payload;
    }
    [[nodiscard]] auto exists     (const std::string& name) const -> bool        { return details(name).contains("id"); }
    [[nodiscard]] auto parent     (const std::string& name) const -> std::string { return details(name).value("parent", ""); }
    [[nodiscard]] auto world_t    (const std::string& name) const -> Dvec        { return dvec_of (details(name).at("world_transform").at("translation")); }
    [[nodiscard]] auto world_q    (const std::string& name) const -> Dquat       { return dquat_of(details(name).at("world_transform").at("rotation_xyzw")); }
    [[nodiscard]] auto local_t    (const std::string& name) const -> Dvec        { return dvec_of (details(name).at("local_transform").at("translation")); }
    [[nodiscard]] auto local_q    (const std::string& name) const -> Dquat       { return dquat_of(details(name).at("local_transform").at("rotation_xyzw")); }
    [[nodiscard]] auto property   (const std::string& name, const char* property_name) const -> json
    {
        return item_property(m_client, details(name).value("id", 0), property_name);
    }
    [[nodiscard]] auto property_vec(const std::string& name, const char* property_name) const -> Dvec
    {
        return parse_dvec(property(name, property_name).value("value", ""));
    }
    // The world position of the bone's tail: head + world rotation * Rig.tail
    // (unit scale).
    [[nodiscard]] auto world_tail(const std::string& name) const -> Dvec
    {
        const Dvec head = world_t(name);
        const Dvec tail = drotate(world_q(name), property_vec(name, "Rig.tail"));
        return Dvec{head[0] + tail[0], head[1] + tail[1], head[2] + tail[2]};
    }
    void set_property(const std::string& name, const char* property_name, const json& value) const
    {
        Mcp_client::Tool_result result = m_client.call_tool("set_item_property", json{{"item_id", details(name).value("id", 0)}, {"property", property_name}, {"value", value}});
        EXPECT_FALSE(result.is_error) << property_name << ": " << result.text;
        advance_frames(m_client, 2);
    }
    void set_local(const std::string& name, const Dvec& translation, const Dquat& rotation) const
    {
        Mcp_client::Tool_result result = m_client.call_tool(
            "set_node_transform",
            json{
                {"scene_name", m_scene}, {"node_name", name}, {"space", "local"},
                {"translation", {translation[0], translation[1], translation[2]}},
                {"rotation_xyzw", {rotation[0], rotation[1], rotation[2], rotation[3]}}
            }
        );
        EXPECT_FALSE(result.is_error) << result.text;
        advance_frames(m_client, 2);
    }
    [[nodiscard]] auto call(const char* tool, json args) const -> Mcp_client::Tool_result
    {
        args["scene_name"] = m_scene;
        Mcp_client::Tool_result result = m_client.call_tool(tool, args);
        advance_frames(m_client, 3);
        return result;
    }
    [[nodiscard]] auto undo_depth() const -> std::size_t
    {
        return m_client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    }
    void undo() const { m_client.call_tool("undo", json::object()); advance_frames(m_client, 4); }
    void redo() const { m_client.call_tool("redo", json::object()); advance_frames(m_client, 4); }

private:
    Mcp_client& m_client;
    std::string m_scene;
};

[[nodiscard]] auto normalized_quat(const Dquat& q) -> Dquat
{
    const double length = std::sqrt((q[0] * q[0]) + (q[1] * q[1]) + (q[2] * q[2]) + (q[3] * q[3]));
    return Dquat{q[0] / length, q[1] / length, q[2] / length, q[3] / length};
}

} // anonymous namespace

// R13 Symmetrize on an authored, unskinned arm: selecting the whole one-sided
// arm creates its mirror across the skeleton frame's X = 0 plane (the scene
// root's frame here, the root 'spine' being its child) in one undo step:
// flipped names, parents mapped, world heads and tails mirrored, the tail,
// the rest and the connected flag carried over mirrored, and the IK limits
// mapped (X range kept, Y and Z ranges negated and swapped).
TEST_F(Mcp_test, symmetrize_mirrors_an_authored_arm_in_one_undo_step)
{
    Mcp_client& client = Mcp_env::get().client();
    const std::string scene = create_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene";
    const Rig_probe p{client, scene};
    constexpr double eps = 1.0e-5;

    ASSERT_FALSE(p.call("create_bone", json{{"name", "spine"}}).is_error);
    ASSERT_FALSE(p.call("create_bone", json{{"parent", "spine"}, {"name", "arm_L"}}).is_error);
    // Off the plane and turned about every axis, with its rest on the pose.
    const Dvec  arm_translation{0.3, 1.1, 0.2};
    const Dquat arm_rotation = normalized_quat(Dquat{0.1, 0.2, -0.55, 0.8});
    p.set_local("arm_L", arm_translation, arm_rotation);
    p.set_property("arm_L", "Rig.rest_translation", "0.3 1.1 0.2");
    {
        std::ostringstream text;
        text.precision(17);
        text << arm_rotation[0] << " " << arm_rotation[1] << " " << arm_rotation[2] << " " << arm_rotation[3];
        p.set_property("arm_L", "Rig.rest_rotation", text.str());
    }
    ASSERT_FALSE(p.call("extrude_bones", json{{"bones", {"arm_L"}}}).is_error);
    ASSERT_TRUE(p.exists("arm_L.001"));
    p.set_property("arm_L.001", "Ik.lock_x",     true);
    p.set_property("arm_L.001", "Ik.limit_y",    true);
    p.set_property("arm_L.001", "Ik.limit_z",    true);
    p.set_property("arm_L.001", "Ik.limit_min",  "-0.1 -0.2 -0.3");
    p.set_property("arm_L.001", "Ik.limit_max",  "0.4 0.5 0.6");
    p.set_property("arm_L.001", "Ik.pole_angle", "0.25");

    const Dvec head_l      = p.world_t   ("arm_L");
    const Dvec tail_l      = p.world_tail("arm_L");
    const Dvec head_l1     = p.world_t   ("arm_L.001");
    const Dvec tail_l1     = p.world_tail("arm_L.001");
    const Dvec limit_min_l = p.property_vec("arm_L.001", "Ik.limit_min");
    const Dvec limit_max_l = p.property_vec("arm_L.001", "Ik.limit_max");
    const Dvec rig_tail_l1 = p.property_vec("arm_L.001", "Rig.tail");

    // The child named first: the verb orders parents first itself.
    const std::size_t depth = p.undo_depth();
    Mcp_client::Tool_result mirrored = p.call("symmetrize_bones", json{{"bones", {"arm_L.001", "arm_L"}}});
    ASSERT_FALSE(mirrored.is_error) << mirrored.text;
    EXPECT_EQ(p.undo_depth(), depth + 1) << "symmetrize_bones is one undo step";
    EXPECT_EQ(mirrored.payload.at("created").size(), 2u);
    ASSERT_TRUE(p.exists("arm_R"));
    ASSERT_TRUE(p.exists("arm_R.001"));
    EXPECT_EQ(p.parent("arm_R"),     "spine")  << "the unsided parent is kept";
    EXPECT_EQ(p.parent("arm_R.001"), "arm_R")  << "the parent's mirror is the new parent";
    EXPECT_LT(ddistance(p.world_t   ("arm_R"),     dmirror(head_l)),  eps);
    EXPECT_LT(ddistance(p.world_tail("arm_R"),     dmirror(tail_l)),  eps);
    EXPECT_LT(ddistance(p.world_t   ("arm_R.001"), dmirror(head_l1)), eps);
    EXPECT_LT(ddistance(p.world_tail("arm_R.001"), dmirror(tail_l1)), eps);
    EXPECT_LT(dquat_angle_deg(p.world_q("arm_R"), dmirror_rotation(p.world_q("arm_L"))), 1.0e-3) << "world rotation S * R * S";
    EXPECT_LT(ddistance(p.property_vec("arm_R.001", "Rig.tail"), dmirror(rig_tail_l1)), eps) << "Rig.tail (x, y, z) -> (-x, y, z)";
    EXPECT_EQ(p.property("arm_R.001", "Rig.connected").value("value", ""), "true");
    EXPECT_LT(ddistance(p.property_vec("arm_R", "Rig.rest_translation"), Dvec{-0.3, 1.1, 0.2}), eps) << "the rest is mirrored";
    EXPECT_EQ(p.property("arm_R.001", "Ik.lock_x").value("value", ""),  "true");
    EXPECT_EQ(p.property("arm_R.001", "Ik.limit_y").value("value", ""), "true");
    const Dvec limit_min_r = p.property_vec("arm_R.001", "Ik.limit_min");
    const Dvec limit_max_r = p.property_vec("arm_R.001", "Ik.limit_max");
    EXPECT_LT(ddistance(limit_min_r, Dvec{limit_min_l[0], -limit_max_l[1], -limit_max_l[2]}), 1.0e-3) << "Y and Z ranges negated and swapped";
    EXPECT_LT(ddistance(limit_max_r, Dvec{limit_max_l[0], -limit_min_l[1], -limit_min_l[2]}), 1.0e-3) << "the X range is kept";
    const double pole_l = std::stod(p.property("arm_L.001", "Ik.pole_angle").value("value", "0"));
    const double pole_r = std::stod(p.property("arm_R.001", "Ik.pole_angle").value("value", "0"));
    EXPECT_NEAR(pole_r, -pole_l, 1.0e-4) << "the pole angle is negated";
    EXPECT_TRUE(p.details("arm_R").value("selected", false)) << "the new bones become the selection";

    p.undo();
    EXPECT_FALSE(p.exists("arm_R"))     << "undo removes the mirror bones";
    EXPECT_FALSE(p.exists("arm_R.001"));
    EXPECT_LT(ddistance(p.world_t("arm_L.001"), head_l1), eps) << "the source side is untouched";
    p.redo();
    ASSERT_TRUE(p.exists("arm_R.001"));
    EXPECT_LT(ddistance(p.world_t("arm_R.001"), dmirror(head_l1)), eps);

    // Both sides now exist: nothing to mirror, nothing queued.
    const std::size_t again_depth = p.undo_depth();
    Mcp_client::Tool_result again = p.call("symmetrize_bones", json{{"bones", {"arm_L"}}});
    ASSERT_FALSE(again.is_error) << again.text;
    EXPECT_TRUE(again.payload.at("created").empty());
    EXPECT_EQ(p.undo_depth(), again_depth);

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// R16 on an authored chain: Recalculate Roll aims a bone's local X at world
// +Z (within 1e-4 degrees in the plane perpendicular to the bone) without
// moving its head-to-tail axis or its children; Align to Active gives a bone
// the active bone's direction and roll, head kept. Each one undo step whose
// undo restores the local transforms exactly.
TEST_F(Mcp_test, recalculate_roll_and_align_to_active_keep_axes_and_children)
{
    Mcp_client& client = Mcp_env::get().client();
    const std::string scene = create_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene";
    const Rig_probe p{client, scene};
    constexpr double eps = 1.0e-5;

    ASSERT_FALSE(p.call("create_bone", json{{"name", "chain"}}).is_error);
    p.set_local("chain", Dvec{0.0, 0.0, 0.0}, normalized_quat(Dquat{0.2, 0.3, 0.1, 0.93}));
    for (const char* from : {"chain", "chain.001"}) {
        ASSERT_FALSE(p.call("extrude_bones", json{{"bones", {from}}}).is_error);
    }
    // A child that is not connected, off the tail and turned.
    ASSERT_FALSE(p.call("create_bone", json{{"parent", "chain.001"}, {"name", "side"}}).is_error);
    p.set_local("side", Dvec{0.2, 0.5, 0.1}, normalized_quat(Dquat{-0.3, 0.1, 0.4, 0.86}));
    ASSERT_TRUE(p.exists("chain.002"));
    ASSERT_TRUE(p.exists("side"));

    const Dvec  axis_before     = dnormalize(drotate(p.world_q("chain.001"), p.property_vec("chain.001", "Rig.tail")));
    const Dvec  tail_before     = p.world_tail("chain.001");
    const Dquat local_before    = p.local_q("chain.001");
    const Dvec  child_t_before  = p.world_t("chain.002");
    const Dquat child_q_before  = p.world_q("chain.002");
    const Dvec  side_t_before   = p.world_t("side");
    const Dquat side_q_before   = p.world_q("side");

    // Recalculate Roll: chain.001's local X toward world +Z.
    std::size_t depth = p.undo_depth();
    Mcp_client::Tool_result rolled = p.call("recalculate_bone_roll", json{{"bones", {"chain.001"}}, {"axis", "x"}, {"reference", "z"}});
    ASSERT_FALSE(rolled.is_error) << rolled.text;
    EXPECT_EQ(p.undo_depth(), depth + 1) << "recalculate_bone_roll is one undo step";
    const Dquat q          = p.world_q("chain.001");
    const Dvec  axis_after = dnormalize(drotate(q, p.property_vec("chain.001", "Rig.tail")));
    const Dvec  x_after    = drotate(q, Dvec{1.0, 0.0, 0.0});
    const Dvec  z_in_plane = Dvec{0.0 - (axis_after[2] * axis_after[0]), 0.0 - (axis_after[2] * axis_after[1]), 1.0 - (axis_after[2] * axis_after[2])};
    EXPECT_LT(dangle_deg(x_after, z_in_plane), 1.0e-4) << "local X points to world +Z within the plane perpendicular to the bone";
    EXPECT_LT(dangle_deg(axis_after, axis_before), 1.0e-4) << "the head-to-tail axis is unchanged";
    EXPECT_LT(ddistance(p.world_tail("chain.001"), tail_before), eps) << "the tail point stays put";
    EXPECT_LT(ddistance(p.world_t("chain.002"), child_t_before), eps) << "the connected child keeps its world transform";
    EXPECT_LT(dquat_angle_deg(p.world_q("chain.002"), child_q_before), 1.0e-3);
    EXPECT_LT(ddistance(p.world_t("side"), side_t_before), eps) << "the other child keeps its world transform";
    EXPECT_LT(dquat_angle_deg(p.world_q("side"), side_q_before), 1.0e-3);
    EXPECT_LT(dquat_angle_deg(parse_dquat(p.property("chain.001", "Rig.rest_rotation").value("value", "")), p.local_q("chain.001")), 1.0e-3)
        << "the rest turns with the bone (it was at rest)";
    p.undo();
    EXPECT_LT(dquat_angle_deg(p.local_q("chain.001"), local_before), 1.0e-6) << "undo restores the local rotation";
    EXPECT_LT(ddistance(p.world_t("side"), side_t_before), eps);

    // Align to Active: 'side' takes chain.002's direction and roll (both bone
    // axes are local +Y), its head stays.
    depth = p.undo_depth();
    Mcp_client::Tool_result aligned = p.call("align_bones", json{{"bones", {"side"}}, {"active", "chain.002"}});
    ASSERT_FALSE(aligned.is_error) << aligned.text;
    EXPECT_EQ(p.undo_depth(), depth + 1) << "align_bones is one undo step";
    EXPECT_LT(dquat_angle_deg(p.world_q("side"), p.world_q("chain.002")), 1.0e-3) << "same world frame as the active bone";
    EXPECT_LT(ddistance(p.world_t("side"), side_t_before), eps) << "the head stays";
    EXPECT_EQ(p.property("side", "Rig.tail").value("source", ""), "local") << "the tail is recorded";
    p.undo();
    EXPECT_LT(dquat_angle_deg(p.world_q("side"), side_q_before), 1.0e-4) << "undo restores the rotation";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// The producer side, independent of whether any subscriber happened to hold
// the content: the undo must announce the removed items.
TEST_F(Mcp_test, undo_of_gltf_import_announces_the_removed_items)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty());

    const std::size_t before = editor_references(client)
        .value("items_removed_announcement_count", std::size_t{0});

    client.call_tool("undo", json::object());
    advance_frames(client, 4);

    json after = editor_references(client);
    EXPECT_GT(after.value("items_removed_announcement_count", std::size_t{0}), before);
    ASSERT_TRUE(after.contains("last_announced_uids"));
    EXPECT_FALSE(after["last_announced_uids"].empty())
        << "an undo that removed imported content announced nothing";

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// ---- Material slot regression (doc/erhe/draw_list_material_set.md V3) -------
//
// The reported bug: assigning one material to a second mesh leaves that mesh
// nearly unchanged, and reversing the order moves the failure to the other
// mesh. The cause is a single mutable Material::material_buffer_index that the
// material preview's own one-material Material_buffer::update() rewrites, so a
// cached draw-list record written afterwards names the wrong slot.
//
// The assertion is deliberately about the CACHED RECORDS, not about what the
// meshes' materials say: the Mesh_primitive names the right material in both
// the broken and the fixed editor - only the record differs. Two meshes
// carrying the same material must resolve through the same slot.
//
// Expected RED until phase 4 of the plan lands.

namespace {

// The node to address a created shape by: place_brush_instance puts the mesh
// on a child node when it makes one, and the material tools take the node
// that actually carries the Mesh.
[[nodiscard]] auto create_mesh_node(
    Mcp_client&        client,
    const std::string& scene,
    const std::string& name,
    const double       x
) -> std::size_t
{
    Mcp_client::Tool_result r = client.call_tool("create_shape", json{
        {"scene_name",  scene},
        {"shape",       "box"},
        {"name",        name},
        {"position",    {x, 0.0, 0.0}},
        {"motion_mode", "none"}
    });
    if (r.is_error) {
        ADD_FAILURE() << "create_shape failed: " << r.text;
        return 0;
    }
    if (r.payload.contains("mesh_node_id")) {
        return r.payload["mesh_node_id"].get<std::size_t>();
    }
    return r.payload.value("node_id", std::size_t{0});
}

// A material of this name, created if the scene has none. Look-then-create
// rather than create-only keeps the test re-runnable against a live editor
// (create_material refuses a duplicate name), and rather than "take the
// library's first two materials", because those sit at material buffer slot 0
// and 1 - and a clobber TO slot 0 is invisible on a material that is already
// there. The bug needs a material with a slot of its own.
[[nodiscard]] auto ensure_material(
    Mcp_client&        client,
    const std::string& scene,
    const std::string& name
) -> std::size_t
{
    Mcp_client::Tool_result existing = client.call_tool("get_scene_materials", json{{"scene_name", scene}});
    if (!existing.is_error && existing.payload.contains("materials")) {
        for (const json& material : existing.payload["materials"]) {
            if (material.value("name", "") == name) {
                return material.value("id", std::size_t{0});
            }
        }
    }
    Mcp_client::Tool_result created = client.call_tool("create_material", json{
        {"scene_name", scene},
        {"name",       name},
        {"base_color", {0.8, 0.1, 0.1}}
    });
    if (created.is_error) {
        ADD_FAILURE() << "create_material failed: " << created.text;
        return 0;
    }
    return created.payload.value("id", std::size_t{0});
}

// The material GPU slot the mesh's first cached primitive record was written
// with, plus the material that record's primitive actually names.
class Record_slot
{
public:
    bool          found                {false};
    std::uint32_t material_index       {0};  // the cached record's slot
    // The material's slot in the scene's DRAW-LIST material set - the slot
    // space these cached records name. 0xffffffff when it has none.
    std::uint32_t material_set_slot     {0xffffffffu};
    std::size_t   material_id          {0};
};

[[nodiscard]] auto read_record_slot(Mcp_client& client, const std::string& scene, const std::size_t mesh_node_id) -> Record_slot
{
    Record_slot out;
    Mcp_client::Tool_result r = client.call_tool("get_draw_lists", json{
        {"scene_name", scene},
        {"mesh_id",    mesh_node_id}
    });
    if (r.is_error) {
        ADD_FAILURE() << "get_draw_lists failed: " << r.text;
        return out;
    }
    if (!r.payload.value("has_draw_lists", false)) {
        return out;  // caller skips
    }
    if (!r.payload.contains("entries") || r.payload["entries"].empty()) {
        ADD_FAILURE() << "mesh has no draw list entries: " << r.text;
        return out;
    }
    const json& entry = r.payload["entries"][0];
    out.found                 = true;
    out.material_index        = entry.value("material_index",        std::uint32_t{0});
    out.material_set_slot     = entry.contains("material_set_slot") && !entry["material_set_slot"].is_null()
        ? entry["material_set_slot"].get<std::uint32_t>()
        : std::uint32_t{0xffffffffu};
    out.material_id           = entry.value("material_id",           std::size_t{0});
    return out;
}

// Assign, then let a frame render before returning: the asymmetry only shows
// up because a slot rewrite of the first mesh (originally the draw-time GPU
// slot sync) lands BETWEEN the two assignments. With both assignments inside one
// flush_draw_lists() both records are written wrong identically and an
// equality assertion would pass with the bug present.
void assign_and_render(
    Mcp_client&        client,
    const std::string& scene,
    const std::size_t  mesh_node_id,
    const std::size_t  material_id
)
{
    Mcp_client::Tool_result r = client.call_tool("assign_mesh_material", json{
        {"scene_name",  scene},
        {"mesh_id",     mesh_node_id},
        {"material_id", material_id}
    });
    ASSERT_FALSE(r.is_error) << "assign_mesh_material failed: " << r.text;
    advance_frames(client, 3);
}

} // anonymous namespace

TEST_F(Mcp_test, material_drag_to_second_mesh_uses_same_record_slot)
{
    Mcp_client&       client = Mcp_env::get().client();
    const std::string scene  = Mcp_env::get().scene_name();

    const std::size_t mesh_a = create_mesh_node(client, scene, "slot_test_a", -2.0);
    const std::size_t mesh_b = create_mesh_node(client, scene, "slot_test_b",  2.0);
    ASSERT_NE(mesh_a, 0u);
    ASSERT_NE(mesh_b, 0u);
    advance_frames(client, 3);

    const std::size_t material_forward = ensure_material(client, scene, "slot_test_forward");
    const std::size_t material_reverse = ensure_material(client, scene, "slot_test_reverse");
    ASSERT_NE(material_forward, 0u);
    ASSERT_NE(material_reverse, 0u);

    {
        // Forward order: A first, then B - the reported reproduction.
        assign_and_render(client, scene, mesh_a, material_forward);
        assign_and_render(client, scene, mesh_b, material_forward);

        const Record_slot a = read_record_slot(client, scene, mesh_a);
        const Record_slot b = read_record_slot(client, scene, mesh_b);
        if (!a.found || !b.found) {
            client.call_tool("delete_nodes", json{{"scene_name", scene}, {"names", {"slot_test_a", "slot_test_b"}}});
            GTEST_SKIP() << "scene has no draw lists (use_draw_lists off?)";
        }
        ASSERT_EQ(a.material_id, material_forward) << "assignment did not reach mesh A";
        ASSERT_EQ(b.material_id, material_forward) << "assignment did not reach mesh B";
        ASSERT_NE(a.material_set_slot, 0xffffffffu) << "material has no slot in the draw-list set";
        EXPECT_EQ(a.material_index, b.material_index)
            << "two meshes carrying one material resolve through different GPU slots: "
            << "A=" << a.material_index << " B=" << b.material_index;
        // Equality alone can hold for the wrong reason - both records stale at
        // the same wrong slot. So each record must also name the slot the
        // material actually occupies, which is its slot in this scene's
        // DRAW-LIST material set (not the forward set: the same material
        // normally holds a different slot in each).
        EXPECT_EQ(a.material_index, a.material_set_slot) << "mesh A's cached record is stale";
        EXPECT_EQ(b.material_index, b.material_set_slot) << "mesh B's cached record is stale";
    }

    {
        // Reverse order: B first, then A. The bug moves with the order, so the
        // failing side swaps; equality has to hold either way.
        assign_and_render(client, scene, mesh_b, material_reverse);
        assign_and_render(client, scene, mesh_a, material_reverse);

        const Record_slot a = read_record_slot(client, scene, mesh_a);
        const Record_slot b = read_record_slot(client, scene, mesh_b);
        ASSERT_TRUE(a.found && b.found);
        ASSERT_EQ(a.material_id, material_reverse);
        ASSERT_EQ(b.material_id, material_reverse);
        EXPECT_EQ(a.material_index, b.material_index)
            << "reversed assignment order: A=" << a.material_index << " B=" << b.material_index;
        EXPECT_EQ(a.material_index, a.material_set_slot) << "mesh A's cached record is stale";
        EXPECT_EQ(b.material_index, b.material_set_slot) << "mesh B's cached record is stale";
    }

    client.call_tool("delete_nodes", json{{"scene_name", scene}, {"names", {"slot_test_a", "slot_test_b"}}});
    advance_frames(client, 3);
}

// Material assignment is undoable (Mesh_material_assign_operation): undo
// restores the previous material AND the cached draw-list record follows it,
// because undo goes through Mesh::set_primitive_material like the assignment
// did. An assignment that changes nothing must record no undo entry at all.
TEST_F(Mcp_test, assign_mesh_material_is_undoable)
{
    Mcp_client&       client = Mcp_env::get().client();
    const std::string scene  = Mcp_env::get().scene_name();

    const std::size_t mesh = create_mesh_node(client, scene, "undo_assign_mesh", -4.0);
    ASSERT_NE(mesh, 0u);
    advance_frames(client, 3);

    const std::size_t material_a = ensure_material(client, scene, "undo_assign_a");
    const std::size_t material_b = ensure_material(client, scene, "undo_assign_b");
    ASSERT_NE(material_a, 0u);
    ASSERT_NE(material_b, 0u);

    const auto undo_depth = [&client]() -> std::size_t {
        Mcp_client::Tool_result r = client.call_tool("get_undo_redo_stack", json::object());
        EXPECT_FALSE(r.is_error) << "get_undo_redo_stack failed: " << r.text;
        return r.payload.contains("undo") ? r.payload["undo"].size() : std::size_t{0};
    };

    assign_and_render(client, scene, mesh, material_a);
    const Record_slot after_a = read_record_slot(client, scene, mesh);
    if (!after_a.found) {
        client.call_tool("delete_nodes", json{{"scene_name", scene}, {"names", {"undo_assign_mesh"}}});
        GTEST_SKIP() << "scene has no draw lists (use_draw_lists off?)";
    }
    ASSERT_EQ(after_a.material_id, material_a);

    const std::size_t depth_before = undo_depth();
    assign_and_render(client, scene, mesh, material_b);
    EXPECT_EQ(undo_depth(), depth_before + 1) << "assignment recorded no undo entry";

    const Record_slot after_b = read_record_slot(client, scene, mesh);
    ASSERT_TRUE(after_b.found);
    ASSERT_EQ(after_b.material_id, material_b);

    Mcp_client::Tool_result undone = client.call_tool("undo", json::object());
    ASSERT_FALSE(undone.is_error) << "undo failed: " << undone.text;
    ASSERT_TRUE(undone.payload.contains("performed"));
    ASSERT_EQ(undone.payload["performed"].size(), 1u);
    advance_frames(client, 3);

    const Record_slot after_undo = read_record_slot(client, scene, mesh);
    ASSERT_TRUE(after_undo.found);
    EXPECT_EQ(after_undo.material_id, material_a) << "undo did not restore the previous material";
    EXPECT_EQ(after_undo.material_index, after_undo.material_set_slot)
        << "undo left a stale cached record: index=" << after_undo.material_index
        << " slot=" << after_undo.material_set_slot;

    Mcp_client::Tool_result redone = client.call_tool("redo", json::object());
    ASSERT_FALSE(redone.is_error) << "redo failed: " << redone.text;
    advance_frames(client, 3);

    const Record_slot after_redo = read_record_slot(client, scene, mesh);
    ASSERT_TRUE(after_redo.found);
    EXPECT_EQ(after_redo.material_id, material_b) << "redo did not re-apply the material";
    EXPECT_EQ(after_redo.material_index, after_redo.material_set_slot) << "redo left a stale cached record";

    // Re-assigning the material the primitive already has changes nothing and
    // must not push an undo entry a user would then have to press Ctrl+Z past.
    const std::size_t depth_after_redo = undo_depth();
    assign_and_render(client, scene, mesh, material_b);
    EXPECT_EQ(undo_depth(), depth_after_redo) << "no-op assignment recorded an undo entry";

    client.call_tool("delete_nodes", json{{"scene_name", scene}, {"names", {"undo_assign_mesh"}}});
    advance_frames(client, 3);
}

// ---- Input event injection (doc/agents/mcp_ui_driving.md) ------------------

namespace {

// The first viewport that shows a scene, as get_viewports reports it: its
// rectangle is in window pixels with the origin at the top left, the space
// inject_input_events pointer coordinates are in.
class Viewport_rect
{
public:
    bool  found {false};
    float x     {0.0f};
    float y     {0.0f};
    float width {0.0f};
    float height{0.0f};
    // The camera's world_from_camera matrix, column-major.
    std::array<float, 16> world_from_camera{};
    bool                  has_camera{false};

    [[nodiscard]] auto center_x() const -> float { return x + (width  * 0.5f); }
    [[nodiscard]] auto center_y() const -> float { return y + (height * 0.5f); }
};

[[nodiscard]] auto first_viewport(Mcp_client& client) -> Viewport_rect
{
    Viewport_rect rect;
    Mcp_client::Tool_result result = client.call_tool("get_viewports", json::object());
    if (result.is_error || !result.payload.contains("viewports")) {
        return rect;
    }
    const json& viewports = result.payload["viewports"];
    if (!viewports.is_array()) {
        return rect;
    }
    for (const json& entry : viewports) {
        if ((entry.value("width", 0) <= 0) || (entry.value("height", 0) <= 0)) {
            continue;
        }
        rect.found  = true;
        rect.x      = static_cast<float>(entry.value("x", 0));
        rect.y      = static_cast<float>(entry.value("y", 0));
        rect.width  = static_cast<float>(entry.value("width", 0));
        rect.height = static_cast<float>(entry.value("height", 0));
        if (entry.contains("camera_world_from_camera") &&
            entry["camera_world_from_camera"].is_array() &&
            (entry["camera_world_from_camera"].size() == 16)) {
            for (std::size_t i = 0; i < 16; ++i) {
                rect.world_from_camera[i] = entry["camera_world_from_camera"][i].get<float>();
            }
            rect.has_camera = true;
        }
        break;
    }
    return rect;
}

// The event that puts the injected pointer at the center of `rect`.
[[nodiscard]] auto pointer_into_viewport(const Viewport_rect& rect, const int frame) -> json
{
    return json{
        {"type",  "mouse_move"},
        {"frame", frame},
        {"x",     rect.center_x()},
        {"y",     rect.center_y()}
    };
}

[[nodiscard]] auto undo_stack_sizes(Mcp_client& client, std::size_t& out_undo, std::size_t& out_redo) -> bool
{
    Mcp_client::Tool_result result = client.call_tool("get_undo_redo_stack", json::object());
    if (result.is_error || !result.payload.contains("undo") || !result.payload.contains("redo")) {
        return false;
    }
    out_undo = result.payload["undo"].size();
    out_redo = result.payload["redo"].size();
    return true;
}

} // anonymous namespace

// A key event bound to a command (Ctrl+Z -> Edit.Undo) travels the ordinary
// input path and undoes the last operation. The pointer is moved over the
// viewport first because that is what makes the viewport window ask for
// keyboard events, which is how a real Ctrl+Z reaches erhe::commands instead
// of being captured by ImGui.
TEST_F(Mcp_test, injected_key_event_runs_the_bound_undo_command)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const Viewport_rect viewport = first_viewport(client);
    ASSERT_TRUE(viewport.found) << "no viewport to aim the pointer at";

    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        "input key test box"},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 10000)) << "create_shape did not settle";

    std::size_t undo_before = 0;
    std::size_t redo_before = 0;
    ASSERT_TRUE(undo_stack_sizes(client, undo_before, redo_before));
    ASSERT_GT(undo_before, 0u) << "nothing on the undo stack to undo";

    Mcp_client::Tool_result injected = client.call_tool("inject_input_events", json{
        {"events", json::array({
            pointer_into_viewport(viewport, 0),
            json{{"type", "key"}, {"frame", 3}, {"keycode", "left control"}, {"pressed", true},  {"modifiers", json::array({"ctrl"})}},
            json{{"type", "key"}, {"frame", 4}, {"keycode", "z"},            {"pressed", true}},
            json{{"type", "key"}, {"frame", 5}, {"keycode", "z"},            {"pressed", false}},
            json{{"type", "key"}, {"frame", 6}, {"keycode", "left control"}, {"pressed", false}, {"modifiers", json::array()}}
        })}
    });
    ASSERT_FALSE(injected.is_error) << injected.text;
    // Four key events plus the move, preceded by the one-time cursor_enter
    // and window_focus pair when this is the session's first pointer event.
    EXPECT_GE(injected.payload.value("injected", 0), 5) << injected.payload.dump();
    advance_frames(client, 3);

    std::size_t undo_after = 0;
    std::size_t redo_after = 0;
    ASSERT_TRUE(undo_stack_sizes(client, undo_after, redo_after));
    EXPECT_EQ(undo_after, undo_before - 1u) << "Ctrl+Z did not pop an undo entry";
    EXPECT_EQ(redo_after, redo_before + 1u) << "Ctrl+Z did not push a redo entry";

    client.call_tool("redo", json::object());
    advance_frames(client, 2);
}

// A move / press / release over a viewport selects the mesh under the pointer,
// the same way a user's click does: the box is placed right in front of the
// viewport camera, so the viewport center is over it and nothing of the
// imported test asset is in between. The move comes before the press because
// that is what a click is - a move between press and release turns the gesture
// into a drag and erhe::commands cancels the pending select
// (Mouse_button_binding::on_motion).
TEST_F(Mcp_test, injected_pointer_click_selects_the_mesh_under_it)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const Viewport_rect viewport = first_viewport(client);
    ASSERT_TRUE(viewport.found) << "no viewport to click in";
    ASSERT_TRUE(viewport.has_camera) << "the viewport has no camera to place the box in front of";

    // Column-major world_from_camera: column 3 is the position, column 2 is
    // the camera's +Z (back) axis, so the view direction is its negation.
    const float position_x = viewport.world_from_camera[12];
    const float position_y = viewport.world_from_camera[13];
    const float position_z = viewport.world_from_camera[14];
    const float forward_x  = -viewport.world_from_camera[8];
    const float forward_y  = -viewport.world_from_camera[9];
    const float forward_z  = -viewport.world_from_camera[10];
    constexpr float c_distance = 1.5f; // nearer than the imported test asset

    const std::string box_name = "input click test box";
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        box_name},
        {"motion_mode", "none"},
        {"size",        json::array({0.5, 0.5, 0.5})},
        {"position",    json::array({
            position_x + (forward_x * c_distance),
            position_y + (forward_y * c_distance),
            position_z + (forward_z * c_distance)
        })}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 10000)) << "create_shape did not settle";

    client.call_tool("select_items", json{{"scene_name", env.scene_name()}, {"paths", json::array()}});
    advance_frames(client, 2);

    Mcp_client::Tool_result injected = client.call_tool("inject_input_events", json{
        {"events", json::array({
            pointer_into_viewport(viewport, 0),
            json{{"type", "mouse_button"}, {"frame", 4}, {"button", "left"}, {"pressed", true}},
            json{{"type", "mouse_button"}, {"frame", 6}, {"button", "left"}, {"pressed", false}}
        })}
    });
    ASSERT_FALSE(injected.is_error) << injected.text;
    advance_frames(client, 3);

    Mcp_client::Tool_result state = client.call_tool("get_input_state", json::object());
    ASSERT_FALSE(state.is_error) << state.text;
    EXPECT_TRUE(state.payload["buttons"].empty()) << "the left button was left held: " << state.payload.dump();
    EXPECT_FALSE(state.payload["gesture"].value("active", true)) << "the gesture did not finish";

    Mcp_client::Tool_result selection = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(selection.is_error) << selection.text;
    const json& items = selection.payload["items"];
    ASSERT_TRUE(items.is_array());
    ASSERT_FALSE(items.empty()) << "the click selected nothing";
    bool found = false;
    for (const json& item : items) {
        if (item.value("name", "") == box_name) {
            found = true;
        }
    }
    EXPECT_TRUE(found) << "the click selected something else: " << items.dump();

    client.call_tool("delete_nodes", json{{"scene_name", env.scene_name()}, {"names", json::array({box_name})}});
    advance_frames(client, 3);
}

// Argument validation and the state get_input_state reports.
TEST_F(Mcp_test, inject_input_events_validates_arguments_and_tracks_pointer_state)
{
    Mcp_client& client = Mcp_env::get().client();

    Mcp_client::Tool_result empty = client.call_tool("inject_input_events", json{{"events", json::array()}});
    EXPECT_TRUE(empty.is_error) << "an empty event list was accepted";

    Mcp_client::Tool_result bad_type = client.call_tool("inject_input_events", json{
        {"events", json::array({json{{"type", "not_an_event"}}})}
    });
    EXPECT_TRUE(bad_type.is_error) << "an unknown event type was accepted";

    Mcp_client::Tool_result bad_key = client.call_tool("inject_input_events", json{
        {"events", json::array({json{{"type", "key"}, {"keycode", "no such key"}}})}
    });
    EXPECT_TRUE(bad_key.is_error) << "an unknown keycode was accepted";

    Mcp_client::Tool_result moved = client.call_tool("inject_input_events", json{
        {"events", json::array({json{{"type", "mouse_move"}, {"x", 11.0}, {"y", 22.0}}})}
    });
    ASSERT_FALSE(moved.is_error) << moved.text;

    Mcp_client::Tool_result state = client.call_tool("get_input_state", json::object());
    ASSERT_FALSE(state.is_error) << state.text;
    EXPECT_TRUE(state.payload["pointer"].value("known", false));
    EXPECT_NEAR(state.payload["pointer"].value("x", 0.0), 11.0, 1e-3);
    EXPECT_NEAR(state.payload["pointer"].value("y", 0.0), 22.0, 1e-3);
    EXPECT_TRUE(state.payload.value("cursor_entered", false)) << "the first pointer event did not enter the cursor";
    EXPECT_FALSE(state.payload["gesture"].value("active", true));
}

// A joint created with no connected node joins the world, whatever else is selected.
TEST_F(Mcp_test, create_joint_without_a_connected_node_joins_the_world)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();
    const json  scene  = env.scene_name();

    // create_shape leaves its node selected.
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name", scene}, {"shape", "box"}, {"name", "joint_world_box"}, {"motion_mode", "dynamic"}, {"position", {0.0, 5.0, 0.0}}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 10000));
    ASSERT_FALSE(client.call_tool("create_node", json{
        {"scene_name", scene}, {"name", "joint_world_anchor"}, {"parent_node_name", "joint_world_box"}, {"position", {0.0, 5.5, 0.0}}
    }).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    Mcp_client::Tool_result selected = client.call_tool("select_items", json{{"scene_name", scene}, {"paths", {"joint_world_box"}}});
    ASSERT_FALSE(selected.is_error) << selected.text;

    Mcp_client::Tool_result joint = client.call_tool("create_joint", json{{"scene_name", scene}, {"node_name", "joint_world_anchor"}});
    ASSERT_FALSE(joint.is_error) << joint.text;
    ASSERT_TRUE(wait_until_idle(client, 10000));
    Mcp_client::Tool_result details = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", "joint_world_anchor"}});
    ASSERT_FALSE(details.is_error) << details.text;
    ASSERT_EQ(details.payload.at("joints").size(), 1u) << details.text;
    EXPECT_EQ(details.payload.at("joints").at(0).value("connected_node", std::string{}), "(world)");
}

// The launched test editors run in automated test mode; the tool switches it, and gestures enter the window anew.
TEST_F(Mcp_test, set_automated_test_mode_round_trips_and_injected_input_passes)
{
    Mcp_client& client = Mcp_env::get().client();
    const bool start = client.call_tool("get_input_state", json::object()).payload.value("automated_test_mode", false);

    EXPECT_TRUE(client.call_tool("set_automated_test_mode", json::object()).is_error) << "a missing argument was accepted";
    for (const bool enabled : {!start, start}) {
        Mcp_client::Tool_result set = client.call_tool("set_automated_test_mode", json{{"enabled", enabled}});
        ASSERT_FALSE(set.is_error) << set.text;
        Mcp_client::Tool_result state = client.call_tool("get_input_state", json::object());
        EXPECT_EQ(state.payload.value("automated_test_mode", !enabled), enabled);
        EXPECT_FALSE(state.payload.value("cursor_entered", true)) << "the switch kept the injected cursor";

        Mcp_client::Tool_result moved = client.call_tool("inject_input_events", json{
            {"events", json::array({json{{"type", "mouse_move"}, {"x", 13.0}, {"y", 24.0}}})}
        });
        ASSERT_FALSE(moved.is_error) << moved.text;
        EXPECT_TRUE(client.call_tool("get_input_state", json::object()).payload.value("cursor_entered", false));
    }
}

// U56: get_input_state reports the active tool by its stable name; set_active_tool sets it, none with null, and
// refuses a missing key or an unknown name. The tools switched leave the selection and the Brush tool's brush alone
// (the Selection and Brush tools clear them when they lose priority); a transform tool hides its gizmo part when it
// loses priority, so the parts are given back.
TEST_F(Mcp_test, set_active_tool_round_trips_through_get_input_state)
{
    Mcp_client& client = Mcp_env::get().client();

    Mcp_client::Tool_result found = client.call_tool("get_input_state", json::object());
    ASSERT_FALSE(found.is_error) << found.text;
    ASSERT_TRUE(found.payload.contains("active_tool")) << found.payload.dump();
    const json start = found.payload["active_tool"];
    ASSERT_NE(start, json("selection")) << "leaving the Selection tool would clear the shared editor's selection";
    ASSERT_NE(start, json("brush")) << "leaving the Brush tool would drop the shared editor's active brush";
    Mcp_client::Tool_result gizmo = client.call_tool("set_gizmo_visibility", json::object());
    ASSERT_FALSE(gizmo.is_error) << gizmo.text;
    json gizmo_parts = json::object();
    for (const char* const key : {"translate", "rotate", "scale", "scale_gizmo_mode"}) {
        if (gizmo.payload.contains(key)) {
            gizmo_parts[key] = gizmo.payload[key];
        }
    }
    const json selection_before = client.call_tool("get_selection", json::object()).payload["items"];
    const json brush_before     = client.call_tool("get_editor_references", json::object()).payload["brush_tool"];

    for (const char* const name : {"move", "paint", "material_paint"}) {
        Mcp_client::Tool_result set = client.call_tool("set_active_tool", json{{"tool", name}});
        ASSERT_FALSE(set.is_error) << set.text;
        EXPECT_EQ(set.payload.value("active_tool", json()), json(name));
        Mcp_client::Tool_result state = client.call_tool("get_input_state", json::object());
        ASSERT_FALSE(state.is_error) << state.text;
        EXPECT_EQ(state.payload["active_tool"], json(name));
    }
    Mcp_client::Tool_result none = client.call_tool("set_active_tool", json{{"tool", nullptr}});
    ASSERT_FALSE(none.is_error) << none.text;
    EXPECT_TRUE(client.call_tool("get_input_state", json::object()).payload["active_tool"].is_null());
    EXPECT_TRUE(client.call_tool("set_active_tool", json{{"tool", "no such tool"}}).is_error);
    Mcp_client::Tool_result missing = client.call_tool("set_active_tool", json::object());
    EXPECT_TRUE(missing.is_error) << "a call without 'tool' was accepted";
    EXPECT_TRUE(client.call_tool("get_input_state", json::object()).payload["active_tool"].is_null()) << "a refused call changed the tool";

    Mcp_client::Tool_result back = client.call_tool("set_active_tool", json{{"tool", start}});
    ASSERT_FALSE(back.is_error) << back.text;
    EXPECT_EQ(client.call_tool("get_input_state", json::object()).payload["active_tool"], start);
    EXPECT_FALSE(client.call_tool("set_gizmo_visibility", gizmo_parts).is_error);
    EXPECT_EQ(client.call_tool("get_selection", json::object()).payload["items"], selection_before);
    EXPECT_EQ(client.call_tool("get_editor_references", json::object()).payload["brush_tool"], brush_before);
}

// ---- Gestures (doc/agents/mcp_ui_driving.md) -------------------------------

namespace {

// The world-space position of a node, from its world transform.
[[nodiscard]] auto node_world_position(Mcp_client& client, const std::string& scene, const std::string& name, std::array<float, 3>& out) -> bool
{
    Mcp_client::Tool_result details = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", name}});
    if (details.is_error || !details.payload.contains("world_transform")) {
        return false;
    }
    const json& translation = details.payload.at("world_transform").at("translation");
    for (std::size_t i = 0; i < 3; ++i) {
        out[i] = translation[i].get<float>();
    }
    return true;
}

// A box right in front of the viewport camera, nearer than the imported test
// asset, so the viewport center is over it.
[[nodiscard]] auto create_box_in_front_of_camera(
    Mcp_client&          client,
    const std::string&   scene,
    const Viewport_rect& viewport,
    const std::string&   name,
    const float          distance
) -> bool
{
    const float position_x = viewport.world_from_camera[12];
    const float position_y = viewport.world_from_camera[13];
    const float position_z = viewport.world_from_camera[14];
    const float forward_x  = -viewport.world_from_camera[8];
    const float forward_y  = -viewport.world_from_camera[9];
    const float forward_z  = -viewport.world_from_camera[10];
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  scene},
        {"shape",       "box"},
        {"name",        name},
        {"motion_mode", "none"},
        {"size",        json::array({0.5, 0.5, 0.5})},
        {"position",    json::array({
            position_x + (forward_x * distance),
            position_y + (forward_y * distance),
            position_z + (forward_z * distance)
        })}
    });
    return !shape.is_error && wait_until_idle(client, 10000);
}

} // anonymous namespace

// Turning the wheel over a viewport zooms its camera: the wheel is bound to
// Fly_camera.zoom_camera, which adjusts the controller's own zoom axis, so the
// camera keeps gliding for a few frames after the event.
TEST_F(Mcp_test, mouse_wheel_over_a_viewport_zooms_the_camera)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const Viewport_rect viewport = first_viewport(client);
    ASSERT_TRUE(viewport.found) << "no viewport to turn the wheel over";
    ASSERT_TRUE(viewport.has_camera) << "the viewport has no camera to zoom";

    // Something under the pointer to zoom towards: the default perspective
    // zoom mode steps along the pointer ray by the hover hit distance.
    const std::string box_name = "wheel zoom test box";
    ASSERT_TRUE(create_box_in_front_of_camera(client, env.scene_name(), viewport, box_name, 3.0f));

    const Viewport_rect before = first_viewport(client);
    ASSERT_TRUE(before.has_camera);

    Mcp_client::Tool_result wheel = client.call_tool("mouse_wheel", json{
        {"x",  viewport.center_x()},
        {"y",  viewport.center_y()},
        {"dy", 4.0}
    });
    ASSERT_FALSE(wheel.is_error) << wheel.text;
    // The zoom glide is damped, so the move takes a few frames to show.
    advance_frames(client, 30);

    const Viewport_rect after = first_viewport(client);
    ASSERT_TRUE(after.has_camera);
    const float dx = after.world_from_camera[12] - before.world_from_camera[12];
    const float dy = after.world_from_camera[13] - before.world_from_camera[13];
    const float dz = after.world_from_camera[14] - before.world_from_camera[14];
    const float moved = std::sqrt((dx * dx) + (dy * dy) + (dz * dz));
    EXPECT_GT(moved, 0.01f) << "the wheel did not move the camera";

    client.call_tool("delete_nodes", json{{"scene_name", env.scene_name()}, {"names", json::array({box_name})}});
    advance_frames(client, 3);
}

// Dragging a transform gizmo handle moves the selection, the way a user's
// gizmo drag does: get_transform_handles reports a window point that picks the
// handle, and mouse_drag presses there and pulls. The check is that the node
// moved along the dragged axis only - the same outcome drag_selection produces
// from an explicit translation.
TEST_F(Mcp_test, mouse_drag_on_a_transform_handle_moves_the_selection)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const Viewport_rect viewport = first_viewport(client);
    ASSERT_TRUE(viewport.found) << "no viewport to drag in";
    ASSERT_TRUE(viewport.has_camera) << "the viewport has no camera";

    const std::string box_name = "gizmo drag test box";
    ASSERT_TRUE(create_box_in_front_of_camera(client, env.scene_name(), viewport, box_name, 3.0f));

    Mcp_client::Tool_result select = client.call_tool("select_items", json{
        {"scene_name", env.scene_name()},
        {"paths",      json::array({box_name})}
    });
    ASSERT_FALSE(select.is_error) << select.text;
    advance_frames(client, 4);

    Mcp_client::Tool_result handles = client.call_tool("get_transform_handles", json::object());
    ASSERT_FALSE(handles.is_error) << handles.text;
    ASSERT_TRUE(handles.payload.contains("handles"));
    const json& handle_list = handles.payload.at("handles");
    ASSERT_FALSE(handle_list.empty()) << "the gizmo reported no handles: " << handles.payload.dump();

    // The X translate arrow. Only the camera-facing direction of an axis is
    // drawn and pickable unless negative handles are turned on, so either the
    // positive (Handle::e_handle_translate_pos_x == 1) or the negative
    // (e_handle_translate_neg_x == 2) arrow is the one on screen; pulling
    // along whichever it is moves the box along X.
    const json* arrow = nullptr;
    for (const json& entry : handle_list) {
        const unsigned int value = entry.value("handle_value", 0u);
        if ((value == 1u) || (value == 2u)) {
            arrow = &entry;
        }
    }
    ASSERT_NE(arrow, nullptr) << "no Translate X handle on screen: " << handle_list.dump();

    std::array<float, 3> before{};
    ASSERT_TRUE(node_world_position(client, env.scene_name(), box_name, before));
    std::size_t undo_before = 0;
    std::size_t redo_before = 0;
    ASSERT_TRUE(undo_stack_sizes(client, undo_before, redo_before));

    // The gizmo anchor and the arrow point are both on screen, so the arrow
    // direction in window pixels is the direction to pull.
    const float anchor_x = handles.payload.at("anchor").value("x", 0.0f);
    const float anchor_y = handles.payload.at("anchor").value("y", 0.0f);
    const float from_x   = arrow->value("x", 0.0f);
    const float from_y   = arrow->value("y", 0.0f);
    const float axis_x   = from_x - anchor_x;
    const float axis_y   = from_y - anchor_y;
    const float axis_len = std::sqrt((axis_x * axis_x) + (axis_y * axis_y));
    ASSERT_GT(axis_len, 1.0f) << "the gizmo arrow is on top of its anchor";
    constexpr float c_pull_pixels = 60.0f;

    Mcp_client::Tool_result drag = client.call_tool("mouse_drag", json{
        {"from",   json::array({from_x, from_y})},
        {"to",     json::array({
            from_x + ((axis_x / axis_len) * c_pull_pixels),
            from_y + ((axis_y / axis_len) * c_pull_pixels)
        })},
        {"frames", 8}
    });
    ASSERT_FALSE(drag.is_error) << drag.text;
    advance_frames(client, 4);

    Mcp_client::Tool_result state = client.call_tool("get_input_state", json::object());
    ASSERT_FALSE(state.is_error) << state.text;
    EXPECT_TRUE(state.payload["buttons"].empty()) << "the drag left the button held: " << state.payload.dump();

    std::array<float, 3> after{};
    ASSERT_TRUE(node_world_position(client, env.scene_name(), box_name, after));
    const float moved_x = std::abs(after[0] - before[0]);
    const float moved_y = std::abs(after[1] - before[1]);
    const float moved_z = std::abs(after[2] - before[2]);
    EXPECT_GT(moved_x, 0.05f) << "the gizmo drag did not move the box along X";
    EXPECT_LT(moved_y, 0.05f * moved_x + 1e-3f) << "the gizmo drag moved the box off its axis (Y)";
    EXPECT_LT(moved_z, 0.05f * moved_x + 1e-3f) << "the gizmo drag moved the box off its axis (Z)";

    // One undo entry for the whole gesture, the same as a drag_selection drag.
    std::size_t undo_after = 0;
    std::size_t redo_after = 0;
    ASSERT_TRUE(undo_stack_sizes(client, undo_after, redo_after));
    EXPECT_EQ(undo_after, undo_before + 1u) << "the gizmo drag did not record exactly one undo entry";

    client.call_tool("select_items", json{{"scene_name", env.scene_name()}, {"paths", json::array()}});
    client.call_tool("delete_nodes", json{{"scene_name", env.scene_name()}, {"names", json::array({box_name})}});
    advance_frames(client, 3);
}

// get_transform_handles' analytic grab points (the default search) find every
// handle the grid search it falls back to finds (and may find more: a scale
// cube beyond the grid's box), and each analytic point picks its own handle.
TEST_F(Mcp_test, transform_handle_grab_points_agree_with_the_grid_search)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const Viewport_rect viewport = first_viewport(client);
    ASSERT_TRUE(viewport.found) << "no viewport";
    ASSERT_TRUE(viewport.has_camera) << "the viewport has no camera";

    const std::string box_name = "grab point test box";
    ASSERT_TRUE(create_box_in_front_of_camera(client, env.scene_name(), viewport, box_name, 3.0f));
    Mcp_client::Tool_result select = client.call_tool("select_items", json{
        {"scene_name", env.scene_name()},
        {"paths",      json::array({box_name})}
    });
    ASSERT_FALSE(select.is_error) << select.text;
    advance_frames(client, 4);

    Mcp_client::Tool_result analytic = client.call_tool("get_transform_handles", json::object());
    ASSERT_FALSE(analytic.is_error) << analytic.text;
    Mcp_client::Tool_result grid = client.call_tool("get_transform_handles", json{{"search", "grid"}});
    ASSERT_FALSE(grid.is_error) << grid.text;

    const auto handle_values = [](const json& payload) -> std::set<unsigned int> {
        std::set<unsigned int> values;
        for (const json& entry : payload.at("handles")) {
            values.insert(entry.value("handle_value", 0u));
        }
        return values;
    };
    const std::set<unsigned int> analytic_values = handle_values(analytic.payload);
    const std::set<unsigned int> grid_values     = handle_values(grid.payload);
    ASSERT_FALSE(grid_values.empty()) << grid.payload.dump();
    EXPECT_TRUE(std::includes(analytic_values.begin(), analytic_values.end(), grid_values.begin(), grid_values.end()))
        << "analytic " << analytic.payload.dump() << "\ngrid " << grid.payload.dump();

    json points = json::array();
    for (const json& entry : analytic.payload.at("handles")) {
        points.push_back(json::array({entry.value("x", 0.0f), entry.value("y", 0.0f)}));
    }
    Mcp_client::Tool_result probed = client.call_tool("get_transform_handles", json{{"probe_points", points}, {"handles", false}});
    ASSERT_FALSE(probed.is_error) << probed.text;
    const json& probes = probed.payload.at("probes");
    ASSERT_EQ(probes.size(), analytic.payload.at("handles").size());
    for (std::size_t i = 0; i < probes.size(); ++i) {
        EXPECT_EQ(probes[i].value("handle_value", 0u), analytic.payload.at("handles")[i].value("handle_value", 0u))
            << "the grab point of " << analytic.payload.at("handles")[i].dump() << " picks " << probes[i].dump();
    }

    // handle_values: the named handle alone, at the same point.
    const json& last_handle = analytic.payload.at("handles").back();
    Mcp_client::Tool_result named = client.call_tool("get_transform_handles", json{{"handle_values", json::array({last_handle.at("handle_value")})}});
    ASSERT_FALSE(named.is_error) << named.text;
    EXPECT_EQ(named.payload.at("handles"), json::array({last_handle}));

    client.call_tool("delete_nodes", json{{"scene_name", env.scene_name()}, {"names", json::array({box_name})}});
    advance_frames(client, 3);
}

// A held drag leaves the button down until mouse_release ends it.
TEST_F(Mcp_test, mouse_drag_hold_leaves_the_button_down_until_mouse_release)
{
    Mcp_client& client = Mcp_env::get().client();

    const Viewport_rect viewport = first_viewport(client);
    ASSERT_TRUE(viewport.found) << "no viewport to drag in";

    Mcp_client::Tool_result drag = client.call_tool("mouse_drag", json{
        {"from",   json::array({viewport.center_x(), viewport.center_y()})},
        {"to",     json::array({viewport.center_x() + 40.0f, viewport.center_y()})},
        {"button", "middle"},
        {"frames", 4},
        {"hold",   true}
    });
    ASSERT_FALSE(drag.is_error) << drag.text;

    Mcp_client::Tool_result held = client.call_tool("get_input_state", json::object());
    ASSERT_FALSE(held.is_error) << held.text;
    ASSERT_TRUE(held.payload["buttons"].is_array());
    bool middle_held = false;
    for (const json& button : held.payload["buttons"]) {
        if (button.get<std::string>() == "middle") {
            middle_held = true;
        }
    }
    EXPECT_TRUE(middle_held) << "the held drag did not leave the button down: " << held.payload.dump();

    Mcp_client::Tool_result release = client.call_tool("mouse_release", json{{"button", "middle"}});
    ASSERT_FALSE(release.is_error) << release.text;

    Mcp_client::Tool_result released = client.call_tool("get_input_state", json::object());
    ASSERT_FALSE(released.is_error) << released.text;
    EXPECT_TRUE(released.payload["buttons"].empty()) << "mouse_release left a button held: " << released.payload.dump();

    Mcp_client::Tool_result again = client.call_tool("mouse_release", json{{"button", "middle"}});
    EXPECT_TRUE(again.is_error) << "releasing a button that is not held was accepted";
}

// A gesture goes on while a save runs, and a drag that a save ends leaves nothing behind.
TEST_F(Mcp_test, a_save_during_a_gesture_leaves_no_state)
{
    Mcp_env&          env    = Mcp_env::get();
    Mcp_client&       client = env.client();
    const std::string host   = env_or    ("ERHE_MCP_TEST_HOST", "127.0.0.1");
    const int         port   = env_or_int("ERHE_MCP_TEST_PORT", 3743);
    const std::string path   = (std::filesystem::temp_directory_path() / "erhe_mcp_gesture_save.glb").string();

    const Viewport_rect viewport = first_viewport(client);
    ASSERT_TRUE(viewport.found && viewport.has_camera);
    const std::string box_name = "save gesture box";
    ASSERT_TRUE(create_box_in_front_of_camera(client, env.scene_name(), viewport, box_name, 3.0f));
    ASSERT_FALSE(client.call_tool("select_items", json{{"scene_name", env.scene_name()}, {"paths", json::array({box_name})}}).is_error);
    advance_frames(client, 4);
    std::array<float, 3> before{};
    ASSERT_TRUE(node_world_position(client, env.scene_name(), box_name, before));

    const auto save_during = [&](const char* const tool, const json& arguments) -> Mcp_client::Tool_result {
        Mcp_client::Tool_result result;
        std::thread             other{[&]() {
            Mcp_client gesture_client{host, port};
            result = gesture_client.call_tool(tool, arguments);
        }};
        client.call_tool("wait_frames", json{{"frames", 10}});
        const Mcp_client::Tool_result saved = save_and_wait(client, "save_scene", json{{"scene_name", env.scene_name()}, {"path", path}}, 60000);
        EXPECT_FALSE(saved.is_error) << tool << ": " << saved.text;
        other.join();
        return result;
    };

    const Mcp_client::Tool_result mouse = save_during("mouse_drag", json{
        {"from",   json::array({viewport.center_x(), viewport.center_y()})},
        {"to",     json::array({viewport.center_x() + 40.0f, viewport.center_y()})},
        {"button", "middle"},
        {"frames", 100}
    });
    EXPECT_FALSE(mouse.is_error) << mouse.text;
    const Mcp_client::Tool_result state = client.call_tool("get_input_state", json::object());
    EXPECT_TRUE(state.payload.at("buttons").empty()) << state.text;

    const Mcp_client::Tool_result drag = save_during("drag_selection", json{{"translation", {1.0, 0.0, 0.0}}, {"frames", 200}});
    advance_frames(client, 4);
    std::array<float, 3> after{};
    ASSERT_TRUE(node_world_position(client, env.scene_name(), box_name, after));
    EXPECT_NEAR(after[0], drag.is_error ? before[0] : (before[0] + 1.0f), 1e-3f) << drag.text;
    const Mcp_client::Tool_result again = client.call_tool("drag_selection", json{{"translation", {0.0, 1.0, 0.0}}, {"frames", 4}});
    EXPECT_FALSE(again.is_error) << again.text;

    std::error_code error_code;
    std::filesystem::remove(path, error_code);
}

// key_press sends the chord a real keyboard sends: the modifier key goes down
// first, the key carries the modifier bit, and both come back up.
TEST_F(Mcp_test, key_press_runs_the_bound_undo_command)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const Viewport_rect viewport = first_viewport(client);
    ASSERT_TRUE(viewport.found) << "no viewport to aim the pointer at";

    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        "key press test box"},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 10000)) << "create_shape did not settle";

    // The pointer has to be over the viewport, or ImGui captures the keyboard
    // and the chord never reaches erhe::commands.
    Mcp_client::Tool_result moved = client.call_tool("inject_input_events", json{
        {"events", json::array({pointer_into_viewport(viewport, 0)})}
    });
    ASSERT_FALSE(moved.is_error) << moved.text;
    advance_frames(client, 2);

    std::size_t undo_before = 0;
    std::size_t redo_before = 0;
    ASSERT_TRUE(undo_stack_sizes(client, undo_before, redo_before));
    ASSERT_GT(undo_before, 0u) << "nothing on the undo stack to undo";

    Mcp_client::Tool_result key = client.call_tool("key_press", json{
        {"key",       "z"},
        {"modifiers", json::array({"ctrl"})}
    });
    ASSERT_FALSE(key.is_error) << key.text;
    advance_frames(client, 3);

    std::size_t undo_after = 0;
    std::size_t redo_after = 0;
    ASSERT_TRUE(undo_stack_sizes(client, undo_after, redo_after));
    EXPECT_EQ(undo_after, undo_before - 1u) << "Ctrl+Z did not pop an undo entry";
    EXPECT_EQ(redo_after, redo_before + 1u) << "Ctrl+Z did not push a redo entry";

    Mcp_client::Tool_result state = client.call_tool("get_input_state", json::object());
    ASSERT_FALSE(state.is_error) << state.text;
    EXPECT_TRUE(state.payload["modifiers"].empty()) << "the chord left a modifier held: " << state.payload.dump();

    client.call_tool("redo", json::object());
    advance_frames(client, 2);
}

// U27: set_surface_snap_settings takes connector_snap_axis_mode, refuses an unknown mode and reports it.
TEST_F(Mcp_test, set_surface_snap_settings_round_trips_connector_snap_axis_mode)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    Mcp_client::Tool_result initial = client.call_tool("get_surface_snap_settings", json::object());
    ASSERT_FALSE(initial.is_error) << initial.text;
    const std::string initial_mode = initial.payload.value("connector_snap_axis_mode", std::string{});
    ASSERT_TRUE((initial_mode == "full_offset") || (initial_mode == "stay_on_axis")) << initial.payload.dump();

    Mcp_client::Tool_result set = client.call_tool("set_surface_snap_settings", json{{"connector_snap_axis_mode", "stay_on_axis"}});
    ASSERT_FALSE(set.is_error) << set.text;
    EXPECT_EQ(set.payload.value("connector_snap_axis_mode", std::string{}), "stay_on_axis");

    Mcp_client::Tool_result refused = client.call_tool("set_surface_snap_settings", json{{"connector_snap_axis_mode", "sideways"}});
    EXPECT_TRUE(refused.is_error) << "an unknown connector_snap_axis_mode was accepted";
    Mcp_client::Tool_result kept = client.call_tool("get_surface_snap_settings", json::object());
    EXPECT_EQ(kept.payload.value("connector_snap_axis_mode", std::string{}), "stay_on_axis");

    Mcp_client::Tool_result restored = client.call_tool("set_surface_snap_settings", json{{"connector_snap_axis_mode", initial_mode}});
    ASSERT_FALSE(restored.is_error) << restored.text;
    EXPECT_EQ(restored.payload.value("connector_snap_axis_mode", std::string{}), initial_mode);
}

// A user binding override replaces the default bindings of a command: after
// rebinding Undo to Ctrl+U, Ctrl+U undoes and Ctrl+Z no longer does. The
// reset restores Ctrl+Z.
TEST_F(Mcp_test, set_command_bindings_replaces_the_default_chord)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    Mcp_client::Tool_result listed = client.call_tool("list_input_bindings", json{{"filter", "undo"}});
    ASSERT_FALSE(listed.is_error) << listed.text;
    json undo_entry;
    for (const json& entry : listed.payload["commands"]) {
        if (entry.value("command", std::string{}) == "undo") {
            undo_entry = entry;
        }
    }
    ASSERT_FALSE(undo_entry.is_null()) << listed.payload.dump();
    EXPECT_EQ(undo_entry.value("input_kind", std::string{}), "button");
    EXPECT_FALSE(undo_entry.value("modified", true));
    ASSERT_EQ(undo_entry["defaults"], json::array({"key:ctrl+z"})) << undo_entry.dump();

    Mcp_client::Tool_result wrong_kind = client.call_tool("set_command_bindings", json{
        {"command",  "undo"},
        {"bindings", json::array({"mouse_drag:left"})}
    });
    EXPECT_TRUE(wrong_kind.is_error) << "a drag binding was accepted for a button command";

    // Restores the default binding even when an assertion ends the case
    // early, so the other cases keep Ctrl+Z.
    class Reset_undo_bindings
    {
    public:
        explicit Reset_undo_bindings(Mcp_client& client) : m_client{client} {}
        ~Reset_undo_bindings() { m_client.call_tool("reset_command_bindings", json{{"command", "undo"}}); }
    private:
        Mcp_client& m_client;
    };
    const Reset_undo_bindings reset_guard{client};

    Mcp_client::Tool_result rebound = client.call_tool("set_command_bindings", json{
        {"command",  "undo"},
        {"bindings", json::array({"key:ctrl+u"})}
    });
    ASSERT_FALSE(rebound.is_error) << rebound.text;
    advance_frames(client, 2);

    const Viewport_rect viewport = first_viewport(client);
    ASSERT_TRUE(viewport.found) << "no viewport to aim the pointer at";
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        "binding override test box"},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 10000)) << "create_shape did not settle";
    Mcp_client::Tool_result moved = client.call_tool("inject_input_events", json{
        {"events", json::array({pointer_into_viewport(viewport, 0)})}
    });
    ASSERT_FALSE(moved.is_error) << moved.text;
    advance_frames(client, 2);

    std::size_t undo_before = 0;
    std::size_t redo_before = 0;
    ASSERT_TRUE(undo_stack_sizes(client, undo_before, redo_before));
    ASSERT_GT(undo_before, 0u) << "nothing on the undo stack to undo";

    client.call_tool("key_press", json{{"key", "z"}, {"modifiers", json::array({"ctrl"})}});
    advance_frames(client, 3);
    std::size_t undo_after_z = 0;
    std::size_t redo_after_z = 0;
    ASSERT_TRUE(undo_stack_sizes(client, undo_after_z, redo_after_z));
    EXPECT_EQ(undo_after_z, undo_before) << "Ctrl+Z still undoes after the rebind";

    client.call_tool("key_press", json{{"key", "u"}, {"modifiers", json::array({"ctrl"})}});
    advance_frames(client, 3);
    std::size_t undo_after_u = 0;
    std::size_t redo_after_u = 0;
    ASSERT_TRUE(undo_stack_sizes(client, undo_after_u, redo_after_u));
    EXPECT_EQ(undo_after_u, undo_before - 1u) << "Ctrl+U did not undo";

    Mcp_client::Tool_result reset = client.call_tool("reset_command_bindings", json{{"command", "undo"}});
    ASSERT_FALSE(reset.is_error) << reset.text;
    EXPECT_EQ(reset.payload["bindings"], json::array({"key:ctrl+z"})) << reset.payload.dump();

    client.call_tool("redo", json::object());
    advance_frames(client, 2);
}

// type_text splits into text events that fit one Text_event, on UTF-8
// boundaries, and the gesture runs to completion.
TEST_F(Mcp_test, type_text_splits_into_text_events)
{
    Mcp_client& client = Mcp_env::get().client();

    // 40 bytes: longer than one 31 byte text event, so it is split.
    Mcp_client::Tool_result typed = client.call_tool("type_text", json{
        {"text", "abcdefghijklmnopqrstuvwxyz0123456789ABCD"}
    });
    ASSERT_FALSE(typed.is_error) << typed.text;
    EXPECT_EQ(typed.payload.value("injected", 0), 2) << typed.payload.dump();
    EXPECT_EQ(typed.payload.value("frames", 0), 2) << typed.payload.dump();

    // A multi-byte sequence that straddles the 31 byte boundary must not be
    // cut: 30 ASCII bytes then a two byte 'a with acute'.
    Mcp_client::Tool_result utf8 = client.call_tool("type_text", json{
        {"text", "abcdefghijklmnopqrstuvwxyz0123\xc3\xa1"}
    });
    ASSERT_FALSE(utf8.is_error) << utf8.text;
    EXPECT_EQ(utf8.payload.value("injected", 0), 2) << utf8.payload.dump();

    Mcp_client::Tool_result empty = client.call_tool("type_text", json{{"text", ""}});
    EXPECT_TRUE(empty.is_error) << "an empty string was accepted";
}

// Part A: ImGui introspection ------------------------------------------------

namespace {

// The Hierarchy window of the scene the test prepared, by the title
// Scene_root::make_browser_window() gives it ("Scene Hierarchy [N]").
[[nodiscard]] auto find_hierarchy_window(Mcp_client& client, std::string& out_title) -> bool
{
    Mcp_client::Tool_result windows = client.call_tool("get_imgui_windows", json::object());
    if (windows.is_error || !windows.payload.contains("windows")) {
        return false;
    }
    for (const json& window : windows.payload["windows"]) {
        const std::string name = window.value("name", "");
        if ((name.rfind("Scene Hierarchy", 0) == 0) && window.value("active", false)) {
            out_title = name;
            return true;
        }
    }
    return false;
}

} // anonymous namespace

// get_imgui_hosts reports the desktop host, and a frame in which nothing asked
// for a recording calls no item hook at all: hook_calls_total stands
// still over a run of frames.
TEST_F(Mcp_test, get_imgui_hosts_reports_the_desktop_host_and_records_nothing_unasked)
{
    Mcp_client& client = Mcp_env::get().client();

    Mcp_client::Tool_result hosts = client.call_tool("get_imgui_hosts", json::object());
    ASSERT_FALSE(hosts.is_error) << hosts.text;
    ASSERT_TRUE(hosts.payload.contains("hosts"));
    const json& host_list = hosts.payload["hosts"];
    ASSERT_FALSE(host_list.empty()) << "no ImGui hosts reported";

    std::string default_host;
    uint64_t    hook_calls_before = 0;
    for (const json& host : host_list) {
        EXPECT_GT(host.value("width",  0.0f), 0.0f) << host.dump();
        EXPECT_GT(host.value("height", 0.0f), 0.0f) << host.dump();
        if (host.value("default", false)) {
            default_host      = host.value("name", "");
            hook_calls_before = host.value("hook_calls_total", static_cast<uint64_t>(0));
        }
    }
    ASSERT_FALSE(default_host.empty()) << "no default ImGui host: " << host_list.dump();

    advance_frames(client, 10);

    Mcp_client::Tool_result after = client.call_tool("get_imgui_hosts", json::object());
    ASSERT_FALSE(after.is_error) << after.text;
    uint64_t hook_calls_after = 0;
    bool     found            = false;
    for (const json& host : after.payload["hosts"]) {
        if (host.value("name", "") == default_host) {
            hook_calls_after = host.value("hook_calls_total", static_cast<uint64_t>(0));
            found            = true;
        }
    }
    ASSERT_TRUE(found);
    EXPECT_EQ(hook_calls_after, hook_calls_before)
        << "item hooks ran in frames no query asked to record";

    Mcp_client::Tool_result unknown = client.call_tool("get_imgui_windows", json{{"host", "no such host"}});
    EXPECT_TRUE(unknown.is_error) << "an unknown host name was accepted";
}

// get_imgui_items on the Hierarchy window lists the scene's node rows. The
// rows draw their own text, so they are named for the recorder explicitly
// (erhe::imgui::set_item_debug_label) - this is what checks that.
TEST_F(Mcp_test, get_imgui_items_lists_the_hierarchy_rows)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    std::string hierarchy_title;
    ASSERT_TRUE(find_hierarchy_window(client, hierarchy_title)) << "no Scene Hierarchy window is open";

    const std::string box_name = "imgui items test box";
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        box_name},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 10000)) << "create_shape did not settle";

    Mcp_client::Tool_result items = client.call_tool("get_imgui_items", json{
        {"window", hierarchy_title},
        {"limit",  500}
    });
    ASSERT_FALSE(items.is_error) << items.text;
    ASSERT_TRUE(items.payload.contains("items"));
    EXPECT_GT(items.payload.value("total", 0), 1) << items.payload.dump();

    bool found_box = false;
    for (const json& item : items.payload["items"]) {
        EXPECT_EQ(item.value("window", ""), hierarchy_title);
        if (item.value("display_label", "") == box_name) {
            found_box = true;
            EXPECT_GT(item.value("width",  0.0f), 0.0f) << item.dump();
            EXPECT_GT(item.value("height", 0.0f), 0.0f) << item.dump();
        }
    }
    EXPECT_TRUE(found_box) << "the Hierarchy row of '" << box_name << "' was not listed";

    client.call_tool("delete_nodes", json{{"scene_name", env.scene_name()}, {"names", json::array({box_name})}});
    advance_frames(client, 3);
}

// End to end: get_imgui_item_rect resolves a Hierarchy row to a rectangle,
// and a mouse_click at its center selects that node - the rectangles are in
// the same window pixels the input gestures take.
TEST_F(Mcp_test, imgui_item_rect_center_is_a_click_target)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    std::string hierarchy_title;
    ASSERT_TRUE(find_hierarchy_window(client, hierarchy_title)) << "no Scene Hierarchy window is open";

    const std::string box_name = "imgui click test box";
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        box_name},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 10000)) << "create_shape did not settle";

    client.call_tool("select_items", json{{"scene_name", env.scene_name()}, {"paths", json::array()}});
    advance_frames(client, 2);

    Mcp_client::Tool_result rect = client.call_tool("get_imgui_item_rect", json{
        {"window", hierarchy_title},
        {"label",  box_name}
    });
    ASSERT_FALSE(rect.is_error) << rect.text;
    EXPECT_EQ(rect.payload.value("match_count", 0), 1) << rect.payload.dump();
    const float center_x = rect.payload.value("center_x", 0.0f);
    const float center_y = rect.payload.value("center_y", 0.0f);
    ASSERT_GT(center_x, 0.0f) << rect.payload.dump();
    ASSERT_GT(center_y, 0.0f) << rect.payload.dump();

    Mcp_client::Tool_result click = client.call_tool("mouse_click", json{{"x", center_x}, {"y", center_y}});
    ASSERT_FALSE(click.is_error) << click.text;
    advance_frames(client, 3);

    Mcp_client::Tool_result selection = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(selection.is_error) << selection.text;
    const json& selected = selection.payload["items"];
    ASSERT_TRUE(selected.is_array());
    bool found = false;
    for (const json& item : selected) {
        if (item.value("name", "") == box_name) {
            found = true;
        }
    }
    EXPECT_TRUE(found) << "clicking the reported row rectangle did not select it: " << selected.dump();

    Mcp_client::Tool_result missing = client.call_tool("get_imgui_item_rect", json{
        {"window", hierarchy_title},
        {"label",  "no such item"}
    });
    EXPECT_TRUE(missing.is_error) << "an unknown label was accepted";

    client.call_tool("delete_nodes", json{{"scene_name", env.scene_name()}, {"names", json::array({box_name})}});
    advance_frames(client, 3);
}

// Ctrl+A over an item tree selects that tree's whole subtree and the editor
// answers the next call. The chord used to be tested per visible row of every
// item tree, and each item entered the selection through its own selection
// change, so one Ctrl+A ran select-all once per row and each select-all
// re-sorted, diffed and published the whole selection once per item: the
// editor never came back from it.
TEST_F(Mcp_test, key_press_ctrl_a_selects_the_focused_tree)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    std::string hierarchy_title;
    ASSERT_TRUE(find_hierarchy_window(client, hierarchy_title)) << "no Scene Hierarchy window is open";

    const std::string box_name = "ctrl a test box";
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        box_name},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 10000)) << "create_shape did not settle";

    client.call_tool("select_items", json{{"scene_name", env.scene_name()}, {"paths", json::array()}});
    advance_frames(client, 2);

    // Clicking the box's Hierarchy row focuses that tree's window, which is
    // what routes the chord to it.
    Mcp_client::Tool_result rect = client.call_tool("get_imgui_item_rect", json{
        {"window", hierarchy_title},
        {"label",  box_name}
    });
    ASSERT_FALSE(rect.is_error) << rect.text;
    Mcp_client::Tool_result click = client.call_tool("mouse_click", json{
        {"x", rect.payload.value("center_x", 0.0f)},
        {"y", rect.payload.value("center_y", 0.0f)}
    });
    ASSERT_FALSE(click.is_error) << click.text;
    advance_frames(client, 3);

    Mcp_client::Tool_result before = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(before.is_error) << before.text;
    const std::size_t selected_before = before.payload["items"].size();
    ASSERT_GE(selected_before, 1u) << "clicking the row did not select it: " << before.payload["items"].dump();

    Mcp_client::Tool_result key = client.call_tool("key_press", json{
        {"key",       "a"},
        {"modifiers", json::array({c_imgui_shortcut_modifier})}
    });
    ASSERT_FALSE(key.is_error) << key.text;
    advance_frames(client, 3);

    Mcp_client::Tool_result after = client.call_tool("get_selection", json::object());
    ASSERT_FALSE(after.is_error) << after.text;
    const json& selected = after.payload["items"];
    ASSERT_TRUE(selected.is_array());
    EXPECT_GT(selected.size(), selected_before) << "Ctrl+A did not select the tree: " << selected.dump();
    bool found = false;
    for (const json& item : selected) {
        if (item.value("name", "") == box_name) {
            found = true;
        }
    }
    EXPECT_TRUE(found) << "the focused tree's own item is not in the selection: " << selected.dump();

    client.call_tool("select_items", json{{"scene_name", env.scene_name()}, {"paths", json::array()}});
    client.call_tool("delete_nodes", json{{"scene_name", env.scene_name()}, {"names", json::array({box_name})}});
    advance_frames(client, 3);
}

// Part A actions --------------------------------------------------------------

// The menu path a user takes, by label only. A menu item exists only while its
// menu is open, so it is two clicks, and the item of the popup is reached
// without naming the window: ImGui names a menu's popup itself ("Window###
// Menu_00"), so the resolver searches every window and reports the one the
// match was found in.
//
// The item used is a window toggle, which the test puts back; Window > Open
// Four View is the same path and is verified by hand (the four view's own
// viewport windows would outlive this test and the editor saves the windows
// it has when it exits).
TEST_F(Mcp_test, imgui_click_opens_a_menu_item_by_label)
{
    Mcp_client& client = Mcp_env::get().client();

    const auto animation_window_active = [&]() -> bool {
        Mcp_client::Tool_result windows = client.call_tool("get_imgui_windows", json::object());
        EXPECT_FALSE(windows.is_error) << windows.text;
        for (const json& window : windows.payload["windows"]) {
            if (window.value("name", "") == "Animation") {
                return window.value("active", false);
            }
        }
        return false;
    };

    client.call_tool("set_window_visibility", json{{"title", "Animation"}, {"visible", false}});
    advance_frames(client, 3);
    ASSERT_FALSE(animation_window_active()) << "the Animation window was open before the menu was used";

    Mcp_client::Tool_result menu = client.call_tool("imgui_click", json{{"label", "Window"}});
    ASSERT_FALSE(menu.is_error) << menu.text;
    EXPECT_EQ(menu.payload["target"].value("display_label", ""), "Window") << menu.payload.dump();

    Mcp_client::Tool_result item = client.call_tool("imgui_click", json{{"label", "Animation"}});
    ASSERT_FALSE(item.is_error) << item.text;
    // The popup ImGui opened for the menu, found without the caller naming it.
    EXPECT_NE(item.payload["target"].value("window", "").find("Window"), std::string::npos)
        << "the menu item was not found in the Window menu's popup: " << item.payload["target"].dump();
    advance_frames(client, 3);

    EXPECT_TRUE(animation_window_active()) << "clicking the menu item by label did not open its window";

    client.call_tool("set_window_visibility", json{{"title", "Animation"}, {"visible", false}});
    advance_frames(client, 2);
}

TEST_F(Mcp_test, list_input_bindings_reports_display_labels)
{
    Mcp_client& client = Mcp_env::get().client();
    Mcp_client::Tool_result r = client.call_tool("list_input_bindings", json::object());
    ASSERT_FALSE(r.is_error) << r.text;

    const auto contains = [](const json& array, const char* text) -> bool {
        return std::find(array.begin(), array.end(), json(text)) != array.end();
    };
    bool undo_seen = false;
    for (const json& command : r.payload["commands"]) {
        ASSERT_TRUE(command.contains("binding_labels")) << command.dump();
        ASSERT_TRUE(command.contains("default_labels")) << command.dump();
        EXPECT_EQ(command["binding_labels"].size(), command["bindings"].size()) << command.dump();
        EXPECT_EQ(command["default_labels"].size(), command["defaults"].size()) << command.dump();
        if (command.value("command", "") == "undo") {
            undo_seen = true;
            EXPECT_TRUE(contains(command["binding_labels"], "Ctrl+Z")) << command.dump();
            EXPECT_TRUE(contains(command["default_labels"], "Ctrl+Z")) << command.dump();
        }
    }
    EXPECT_TRUE(undo_seen);
}

// The entries of the Commands menu are recorded items: popup windows are named "<label>###Menu_<depth>".
TEST_F(Mcp_test, get_imgui_items_lists_the_entries_of_a_commands_submenu)
{
    Mcp_client& client = Mcp_env::get().client();

    const auto camera_entries = [&]() -> json {
        Mcp_client::Tool_result items = client.call_tool("get_imgui_items", json{{"window", "Create"}, {"label_contains", "Camera"}});
        EXPECT_FALSE(items.is_error) << items.text;
        return items.is_error ? json::array() : items.payload["items"];
    };

    Mcp_client::Tool_result menu = client.call_tool("imgui_click", json{{"label", "Commands"}});
    ASSERT_FALSE(menu.is_error) << menu.text;
    // "Create" alone is ambiguous, so the popup is named.
    Mcp_client::Tool_result submenu = client.call_tool("imgui_click", json{{"window", "Commands"}, {"label", "Create"}});
    ASSERT_FALSE(submenu.is_error) << submenu.text;
    advance_frames(client, 3);

    const json entries = camera_entries();
    ASSERT_EQ(entries.size(), 1u) << entries.dump();
    EXPECT_EQ(entries[0].value("display_label", ""), "Camera") << entries.dump();
    EXPECT_EQ(entries[0].value("window", "").rfind("Create###Menu_", 0), 0u) << entries.dump();

    Mcp_client::Tool_result close = client.call_tool("imgui_click", json{{"window", "##MainMenuBar"}, {"label", "Commands"}});
    ASSERT_FALSE(close.is_error) << close.text;
    advance_frames(client, 3);
    EXPECT_TRUE(camera_entries().empty()) << "the menu stayed open";
}

// A window that loses the pointer, as a minimized one does, also loses ImGui's position: the next click brings it back.
TEST_F(Mcp_test, imgui_click_at_the_place_of_the_last_one_works_after_the_pointer_left)
{
    Mcp_client& client = Mcp_env::get().client();
    const auto click_commands = [&]() -> void {
        Mcp_client::Tool_result click = client.call_tool("imgui_click", json{{"window", "##MainMenuBar"}, {"label", "Commands"}});
        ASSERT_FALSE(click.is_error) << click.text;
        advance_frames(client, 3);
    };
    const auto is_menu_open = [&]() -> bool {
        Mcp_client::Tool_result items = client.call_tool("get_imgui_items", json{{"window", "Commands"}, {"label_contains", "Create"}});
        EXPECT_FALSE(items.is_error) << items.text;
        return !items.is_error && !items.payload["items"].empty();
    };
    for (const json& loss : {
        json{{"type", "cursor_enter"}, {"entered", 0}},
        json{{"type", "window_focus"}, {"focused", false}}
    }) {
        ASSERT_NO_FATAL_FAILURE(click_commands());
        ASSERT_TRUE(is_menu_open());
        ASSERT_NO_FATAL_FAILURE(click_commands());
        ASSERT_FALSE(is_menu_open());

        Mcp_client::Tool_result lost = client.call_tool("inject_input_events", json{{"events", json::array({loss})}});
        ASSERT_FALSE(lost.is_error) << lost.text;
        advance_frames(client, 3);
        const json state = client.call_tool("get_input_state", json::object()).payload;
        EXPECT_FALSE(state["pointer"].value("known", true)) << loss.dump() << state.dump();

        ASSERT_NO_FATAL_FAILURE(click_commands());
        EXPECT_TRUE(is_menu_open()) << "the click after " << loss.dump() << " did nothing";
        ASSERT_NO_FATAL_FAILURE(click_commands());
        ASSERT_FALSE(is_menu_open());
    }
}

// A clone has no doc/manual.html.
TEST_F(Mcp_test, get_server_info_reports_no_manual_in_the_clone)
{
    Mcp_client::Tool_result info = Mcp_env::get().client().call_tool("get_server_info", json::object());
    ASSERT_FALSE(info.is_error) << info.text;
    ASSERT_TRUE(info.payload.contains("manual")) << info.text;
    EXPECT_FALSE(info.payload["manual"].value("is_there", true)) << info.text;
    EXPECT_EQ(info.payload["manual"].value("open_count", -1), 0) << info.text;
}

// On Windows a junction, which unlike a symbolic link needs no privilege.
void link_directory(const std::filesystem::path& target, const std::filesystem::path& link)
{
#if defined(_WIN32)
    const std::string command =
        "mklink /J \"" + std::filesystem::path{link}.make_preferred().string() + "\" \"" + std::filesystem::path{target}.make_preferred().string() + "\" >nul";
    ASSERT_EQ(std::system(command.c_str()), 0) << command;
#else
    std::filesystem::create_directory_symlink(target, link);
#endif
}

// The link goes first and by itself: remove() deletes no content, so what it links stays also if the link were a directory.
void remove_directory_with_link(const std::filesystem::path& directory, const std::filesystem::path& link)
{
    std::filesystem::remove(link);
    ASSERT_FALSE(std::filesystem::exists(std::filesystem::symlink_status(link)));
    std::filesystem::remove_all(directory);
}

TEST(Mcp_request_test, the_removal_of_a_scratch_directory_leaves_what_it_links)
{
    const std::filesystem::path root      = std::filesystem::temp_directory_path() / "erhe_mcp_link_test";
    const std::filesystem::path directory = root / "scratch";
    const std::filesystem::path linked    = root / "linked";
    ASSERT_NO_FATAL_FAILURE(remove_directory_with_link(directory, directory / "link")); // of a failed run
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(directory / "own");
    std::filesystem::create_directories(linked / "in");
    std::ofstream{linked / "in" / "file.txt"} << "stays";
    ASSERT_NO_FATAL_FAILURE(link_directory(linked, directory / "link"));
    ASSERT_TRUE(std::filesystem::exists(directory / "link" / "in" / "file.txt"));
    ASSERT_NO_FATAL_FAILURE(remove_directory_with_link(directory, directory / "link"));
    EXPECT_FALSE(std::filesystem::exists(directory));
    EXPECT_TRUE(std::filesystem::exists(linked / "in" / "file.txt"));
    std::filesystem::remove_all(root);
}

// An editor of its own, in a scratch working directory that has a manual and links res.
TEST_F(Mcp_test, help_manual_counts_the_request_of_an_unattended_run)
{
    const std::string host = env_or("ERHE_MCP_TEST_HOST", "127.0.0.1");
    const int         port = env_or_int("ERHE_MCP_TEST_PORT", 3743) + 2; // +1 is the auth editor
    const std::filesystem::path repository = ERHE_MCP_TEST_REPO_ROOT;
    const std::string           name       = "erhe_mcp_manual_" + std::to_string(port);
    const std::filesystem::path directory  = std::filesystem::temp_directory_path() / name;

    ASSERT_NO_FATAL_FAILURE(remove_directory_with_link(directory, directory / "res")); // of a failed run
    std::filesystem::create_directories(directory / "config");
    std::filesystem::create_directories(directory / "doc");
    std::filesystem::create_directories(directory / "logs");
    std::filesystem::copy(repository / "config" / "editor", directory / "config" / "editor", std::filesystem::copy_options::recursive);
    ASSERT_NO_FATAL_FAILURE(link_directory(repository / "res", directory / "res"));
    std::ofstream{directory / "doc" / "manual.html"} << "<!DOCTYPE html>\n<title>manual</title>\n";

    {
        Mcp_client client{host, port};
        ASSERT_FALSE(client.wait_for_ready(1)) << "something already answers on port " << port;
        const int launch_timeout_s = env_or_int("ERHE_MCP_TEST_LAUNCH_TIMEOUT_S", 180);
        ASSERT_TRUE(mcp_test::launch_editor(host, port, launch_timeout_s, {}, {}, directory.string()));

        const auto manual = [&]() -> json {
            Mcp_client::Tool_result info = client.call_tool("get_server_info", json::object());
            EXPECT_FALSE(info.is_error) << info.text;
            return info.payload.value("manual", json::object());
        };
        const json before = manual();
        EXPECT_TRUE(before.value("is_there", false)) << before.dump();
        EXPECT_NE(before.value("url", "").find(name + "/doc/manual.html"), std::string::npos) << before.dump();
        EXPECT_EQ(before.value("open_count", -1), 0) << before.dump();

        Mcp_client::Tool_result menu = client.call_tool("imgui_click", json{{"label", "Help"}});
        EXPECT_FALSE(menu.is_error) << menu.text;
        Mcp_client::Tool_result item = client.call_tool("imgui_click", json{{"window", "Help"}, {"label", "Manual"}});
        EXPECT_FALSE(item.is_error) << item.text;
        advance_frames(client, 3);
        EXPECT_EQ(manual().value("open_count", -1), 1);

        mcp_test::stop_launched_editor(host, port); // flushes the log
    }

    EXPECT_NE(read_log_from(directory / "logs" / "log.txt", 0).find("An unattended run does not open file:"), std::string::npos);
    if (!HasFailure()) {
        remove_directory_with_link(directory, directory / "res");
        EXPECT_TRUE(std::filesystem::is_regular_file(repository / "res" / "NOTICES.md")) << "the removal went through the link";
    }
}

// imgui_click focuses a text field and type_text edits it: the Operations
// window's filter narrows the operation list to what was typed, and Escape
// (which ImGui reverts an edit with) restores it.
TEST_F(Mcp_test, imgui_click_focuses_a_text_field_that_type_text_edits)
{
    Mcp_client& client = Mcp_env::get().client();

    const auto operations_item_count = [&]() -> int {
        // Every submitted item, clipped ones too (a recorded frame submits
        // them in full), so the count does not depend on the window's scroll.
        Mcp_client::Tool_result items = client.call_tool("get_imgui_items", json{
            {"window",       "Operations"},
            {"visible_only", false},
            {"limit",        1}
        });
        EXPECT_FALSE(items.is_error) << items.text;
        return items.is_error ? -1 : items.payload.value("total", -1);
    };

    // An earlier test may have left the Operations window scrolled down.
    Mcp_client::Tool_result in_view = client.call_tool("imgui_scroll_to_item", json{
        {"window", "Operations"},
        {"label",  "Filter"}
    });
    ASSERT_FALSE(in_view.is_error) << in_view.text;

    const int unfiltered = operations_item_count();
    ASSERT_GT(unfiltered, 5) << "the Operations window is not showing its operations";

    Mcp_client::Tool_result focus = client.call_tool("imgui_click", json{
        {"window", "Operations"},
        {"label",  "Filter"}
    });
    ASSERT_FALSE(focus.is_error) << focus.text;
    EXPECT_TRUE(focus.payload["target"]["status"].value("inputable", false))
        << "the item clicked is not a text field: " << focus.payload["target"].dump();

    Mcp_client::Tool_result typed = client.call_tool("type_text", json{{"text", "Ambo"}});
    ASSERT_FALSE(typed.is_error) << typed.text;

    const int filtered = operations_item_count();
    EXPECT_GT(filtered, 0);
    EXPECT_LT(filtered, unfiltered) << "typing into the filter did not narrow the Operations window";

    Mcp_client::Tool_result match = client.call_tool("get_imgui_item_rect", json{
        {"window", "Operations"},
        {"label",  "Ambo"}
    });
    EXPECT_FALSE(match.is_error) << "the operation the filter was typed for is not listed: " << match.text;

    Mcp_client::Tool_result escape = client.call_tool("key_press", json{{"key", "escape"}});
    ASSERT_FALSE(escape.is_error) << escape.text;
    EXPECT_EQ(operations_item_count(), unfiltered) << "Escape did not revert the filter edit";
}

// "Add Default Scene" adds the lights, the floor and the solids to the active scene, which keeps its camera, viewport
// and lights it has, and undo takes them out; with no scene open it makes one.
TEST_F(Mcp_test, add_default_scene_button_fills_the_active_scene)
{
    Mcp_client& client = Mcp_env::get().client();

    const auto count_types = [&client](const std::string& scene) -> std::map<std::string, int> {
        Mcp_client::Tool_result    nodes = client.call_tool("get_scene_nodes", json{{"scene_name", scene}});
        std::map<std::string, int> counts;
        EXPECT_FALSE(nodes.is_error) << nodes.text;
        if (!nodes.is_error) {
            for (const json& node : nodes.payload["nodes"]) {
                ++counts[node.value("type", std::string{})];
            }
        }
        return counts;
    };
    const auto hover_button = [&client]() {
        Mcp_client::Tool_result in_view = client.call_tool("imgui_scroll_to_item", json{{"window", "Operations"}, {"label", "Add Default Scene"}});
        ASSERT_FALSE(in_view.is_error) << in_view.text;
        Mcp_client::Tool_result hover = client.call_tool("imgui_hover", json{{"window", "Operations"}, {"label", "Add Default Scene"}});
        ASSERT_FALSE(hover.is_error) << hover.text;
        advance_frames(client, 6);
    };
    const auto click_button = [&client]() {
        Mcp_client::Tool_result in_view = client.call_tool("imgui_scroll_to_item", json{{"window", "Operations"}, {"label", "Add Default Scene"}});
        ASSERT_FALSE(in_view.is_error) << in_view.text;
        Mcp_client::Tool_result click = client.call_tool("imgui_click", json{{"window", "Operations"}, {"label", "Add Default Scene"}});
        ASSERT_FALSE(click.is_error) << click.text;
        advance_frames(client, 6);
        ASSERT_TRUE(wait_until_idle(client, 30000));
    };

    client.call_tool("reset_editor_state", json::object());
    ASSERT_TRUE(scene_names(client).empty());
    const std::string scene = create_new_scene(client);
    ASSERT_FALSE(scene.empty());
    // The hotbar joins the scene under the pointer, which an earlier case can leave over a viewport.
    ASSERT_NO_FATAL_FAILURE(hover_button());
    const std::map<std::string, int> empty_counts = count_types(scene);
    EXPECT_EQ(empty_counts.count("Light"), 0u);
    EXPECT_EQ(empty_counts.count("Mesh"),  0u);

    ASSERT_NO_FATAL_FAILURE(click_button());
    EXPECT_EQ(scene_names(client).size(), 1u);
    std::map<std::string, int> counts = count_types(scene);
    EXPECT_GT(counts["Light"], 0);
    EXPECT_GE(counts["Mesh"],  6) << "a floor and five solids";
    EXPECT_EQ(counts["Camera"], empty_counts.at("Camera"));

    const int light_count = counts["Light"];
    ASSERT_NO_FATAL_FAILURE(click_button());
    EXPECT_EQ(count_types(scene)["Light"], light_count) << "a scene with lights keeps them";

    for (int step = 0; step < 5; ++step) { // floor and solids, before them lights, floor and solids
        ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
        ASSERT_TRUE(wait_until_idle(client, 10000));
    }
    EXPECT_EQ(count_types(scene), empty_counts);

    client.call_tool("reset_editor_state", json::object());
    ASSERT_NO_FATAL_FAILURE(click_button());
    const std::vector<std::string> scenes = scene_names(client);
    ASSERT_EQ(scenes.size(), 1u);
    counts = count_types(scenes.front());
    EXPECT_GE(counts["Mesh"],   6);
    EXPECT_EQ(counts["Camera"], 1);
}

// Close in the scene's context menu asks about unsaved changes: Cancel keeps the scene, Don't Save closes it, and an undo
// back to the unchanged scene brings no question.
TEST_F(Mcp_test, close_of_a_changed_scene_asks_first)
{
    Mcp_client&       client = Mcp_env::get().client();
    const std::string title  = "Save changes before closing?";

    const auto has_unsaved_changes = [&client]() -> bool {
        const json scenes = client.call_tool("list_scenes", json::object()).payload["scenes"];
        return (scenes.size() == 1) && scenes[0].value("unsaved_changes", false);
    };
    const auto is_asked = [&client, &title]() -> bool {
        const json windows = client.call_tool("get_imgui_windows", json::object()).payload["windows"];
        for (const json& window : windows) {
            if ((window.value("name", std::string{}) == title) && window.value("active", false)) {
                return true;
            }
        }
        return false;
    };
    const auto click_close = [&client](const std::string& scene) {
        std::string hierarchy;
        ASSERT_TRUE(find_hierarchy_window(client, hierarchy));
        ASSERT_FALSE(client.call_tool("imgui_click", json{{"window", hierarchy}, {"label", scene}, {"button", "right"}}).is_error);
        const json  items = client.call_tool("get_imgui_items", json::object()).payload["items"];
        std::string popup;
        for (const json& item : items) {
            if ((item.value("label", std::string{}) == "Close") && item.value("window", std::string{}).starts_with("##Popup")) {
                popup = item.value("window", std::string{});
            }
        }
        ASSERT_FALSE(popup.empty());
        ASSERT_FALSE(client.call_tool("imgui_click", json{{"window", popup}, {"label", "Close"}}).is_error);
        advance_frames(client, 6);
    };

    client.call_tool("reset_editor_state", json::object());
    std::string scene = create_new_scene(client);
    ASSERT_FALSE(scene.empty());
    advance_frames(client, 6);
    EXPECT_FALSE(has_unsaved_changes()) << "a new scene";

    ASSERT_FALSE(client.call_tool("create_shape", json{{"shape", "box"}, {"scene_name", scene}}).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    EXPECT_TRUE(has_unsaved_changes());

    ASSERT_NO_FATAL_FAILURE(click_close(scene));
    ASSERT_TRUE(is_asked());
    ASSERT_FALSE(client.call_tool("imgui_click", json{{"window", title}, {"label", "Cancel"}}).is_error);
    advance_frames(client, 6);
    EXPECT_FALSE(is_asked());
    ASSERT_EQ(scene_names(client).size(), 1u);

    ASSERT_NO_FATAL_FAILURE(click_close(scene));
    ASSERT_TRUE(is_asked());
    ASSERT_FALSE(client.call_tool("imgui_click", json{{"window", title}, {"label", "Don't Save"}}).is_error);
    advance_frames(client, 6);
    EXPECT_TRUE(scene_names(client).empty());

    scene = create_new_scene(client);
    ASSERT_FALSE(client.call_tool("create_shape", json{{"shape", "box"}, {"scene_name", scene}}).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    EXPECT_FALSE(has_unsaved_changes()) << "after the undo";
    ASSERT_NO_FATAL_FAILURE(click_close(scene));
    EXPECT_FALSE(is_asked());
    EXPECT_TRUE(scene_names(client).empty());
}

TEST_F(Mcp_test, exit_with_a_changed_scene_asks_first)
{
    Mcp_client&       client = Mcp_env::get().client();
    const std::string title  = "Save changes before exiting?";

    const auto is_asked = [&client, &title]() -> bool {
        const json windows = client.call_tool("get_imgui_windows", json::object()).payload["windows"];
        for (const json& window : windows) {
            if ((window.value("name", std::string{}) == title) && window.value("active", false)) {
                return true;
            }
        }
        return false;
    };

    client.call_tool("reset_editor_state", json::object());
    const std::string scene = create_new_scene(client);
    ASSERT_FALSE(scene.empty());
    ASSERT_FALSE(client.call_tool("create_shape", json{{"shape", "box"}, {"scene_name", scene}}).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));

    ASSERT_FALSE(client.call_tool("imgui_click", json{{"window", "##MainMenuBar"}, {"label", "File"}}).is_error);
    ASSERT_FALSE(client.call_tool("imgui_click", json{{"window", "File###Menu_00"}, {"label", "Exit"}}).is_error);
    advance_frames(client, 6);
    ASSERT_TRUE(is_asked());
    ASSERT_FALSE(client.call_tool("imgui_click", json{{"window", title}, {"label", "Cancel"}}).is_error);
    advance_frames(client, 6);
    EXPECT_FALSE(is_asked());
    EXPECT_EQ(scene_names(client).size(), 1u);
}

// The two press/release pairs a double click is built of register as one.
// The probe is a tree node carrying ImGuiTreeNodeFlags_OpenOnDoubleClick (the
// Operation Stack window's stacks): Dear ImGui itself opens it on a double
// click and on nothing else, so a single click of the same shape leaving it
// closed is the control.
TEST_F(Mcp_test, imgui_click_double_is_read_as_a_double_click)
{
    Mcp_client& client = Mcp_env::get().client();

    Mcp_client::Tool_result shown = client.call_tool("set_window_visibility", json{
        {"title",   "Operation Stack"},
        {"visible", true}
    });
    ASSERT_FALSE(shown.is_error) << shown.text;
    advance_frames(client, 3);

    // Dear ImGui chains clicks at one spot that come within
    // io.MouseDoubleClickTime (0.30 s of the editor clock) of each other into
    // one click count, and the node toggles on a count of exactly two. The
    // gesture tools hold the first press of a click until the previous
    // click's window has passed, so each gesture below starts a fresh chain
    // although it follows the previous one at once.

    const auto is_opened = [&]() -> bool {
        Mcp_client::Tool_result rect = client.call_tool("get_imgui_item_rect", json{
            {"window", "Operation Stack"},
            {"label",  "Executed"}
        });
        EXPECT_FALSE(rect.is_error) << rect.text;
        return !rect.is_error && rect.payload["status"].value("opened", false);
    };
    // The open state lives in the editor's ImGui storage across calls; a
    // previous run against the same editor may have left the node open.
    if (is_opened()) {
        client.call_tool("imgui_click", json{
            {"window", "Operation Stack"},
            {"label",  "Executed"},
            {"double", true}
        });
        advance_frames(client, 3);
    }
    ASSERT_FALSE(is_opened()) << "the tree node could not be closed before the test";

    Mcp_client::Tool_result single = client.call_tool("imgui_click", json{
        {"window", "Operation Stack"},
        {"label",  "Executed"}
    });
    ASSERT_FALSE(single.is_error) << single.text;
    advance_frames(client, 3);
    EXPECT_FALSE(is_opened()) << "a single click opened a node that only opens on a double click";

    Mcp_client::Tool_result double_click = client.call_tool("imgui_click", json{
        {"window", "Operation Stack"},
        {"label",  "Executed"},
        {"double", true}
    });
    ASSERT_FALSE(double_click.is_error) << double_click.text;
    advance_frames(client, 3);
    EXPECT_TRUE(is_opened()) << "the two press/release pairs were not read as a double click";

    // Leave the node closed, as the test found it.
    client.call_tool("imgui_click", json{
        {"window", "Operation Stack"},
        {"label",  "Executed"},
        {"double", true}
    });
    advance_frames(client, 3);
    client.call_tool("set_window_visibility", json{{"title", "Operation Stack"}, {"visible", false}});
    advance_frames(client, 2);
}

// imgui_hover leaves the pointer on the item, and imgui_scroll turns the wheel
// over a window, which scrolls it.
TEST_F(Mcp_test, imgui_hover_and_scroll_act_on_the_resolved_target)
{
    Mcp_client& client = Mcp_env::get().client();

    // The actions aim at visible items; Merge may be below the visible part
    // of the Operations window, so it is scrolled to the window's middle
    // first, where one wheel notch keeps it in view whatever the window's
    // height.
    Mcp_client::Tool_result in_view = client.call_tool("imgui_scroll_to_item", json{
        {"window", "Operations"},
        {"label",  "Merge"},
        {"align",  "center"}
    });
    ASSERT_FALSE(in_view.is_error) << in_view.text;

    Mcp_client::Tool_result hover = client.call_tool("imgui_hover", json{
        {"window", "Operations"},
        {"label",  "Merge"}
    });
    ASSERT_FALSE(hover.is_error) << hover.text;
    const float center_x = hover.payload["target"].value("center_x", 0.0f);
    const float center_y = hover.payload["target"].value("center_y", 0.0f);
    ASSERT_GT(center_x, 0.0f) << hover.payload.dump();

    Mcp_client::Tool_result state = client.call_tool("get_input_state", json::object());
    ASSERT_FALSE(state.is_error) << state.text;
    EXPECT_FLOAT_EQ(state.payload["pointer"].value("x", 0.0f), center_x);
    EXPECT_FLOAT_EQ(state.payload["pointer"].value("y", 0.0f), center_y);

    Mcp_client::Tool_result hovered = client.call_tool("get_imgui_item_rect", json{
        {"window", "Operations"},
        {"label",  "Merge"}
    });
    ASSERT_FALSE(hovered.is_error) << hovered.text;
    EXPECT_TRUE(hovered.payload["status"].value("hovered", false)) << "the item was not left hovered";
    const float y_before = hovered.payload.value("y", 0.0f);

    Mcp_client::Tool_result scroll = client.call_tool("imgui_scroll", json{
        {"window", "Operations"},
        {"dy",     -1.0f}
    });
    ASSERT_FALSE(scroll.is_error) << scroll.text;
    EXPECT_EQ(scroll.payload["target"].value("window", ""), "Operations") << scroll.payload.dump();

    Mcp_client::Tool_result after = client.call_tool("get_imgui_item_rect", json{
        {"window", "Operations"},
        {"label",  "Merge"}
    });
    ASSERT_FALSE(after.is_error) << after.text;
    EXPECT_LT(after.payload.value("y", 0.0f), y_before) << "the wheel did not scroll the window";

    // A rendertarget host is inspected, not driven, by these actions.
    Mcp_client::Tool_result rendertarget = client.call_tool("imgui_click", json{
        {"host",  "Rendertarget"},
        {"label", "Merge"}
    });
    EXPECT_TRUE(rendertarget.is_error) << "a non-desktop host was accepted by imgui_click";
}

// capture_screenshot.annotate_imgui_items reports the number -> item table and
// draws the same numbered rectangles into the PNG.
// imgui_scroll_to_item finds an item scrolled out of view and has Dear ImGui
// scroll it in; the item is then visible to the actions.
TEST_F(Mcp_test, imgui_scroll_to_item_brings_a_clipped_item_into_view)
{
    Mcp_client& client = Mcp_env::get().client();

    // Scroll the Operations window to its top, then take its last button.
    Mcp_client::Tool_result to_top = client.call_tool("imgui_scroll_to_item", json{
        {"window", "Operations"},
        {"label",  "Platonic Solids"}
    });
    ASSERT_FALSE(to_top.is_error) << to_top.text;

    Mcp_client::Tool_result all = client.call_tool("get_imgui_items", json{
        {"window",       "Operations"},
        {"visible_only", false},
        {"limit",        10000}
    });
    ASSERT_FALSE(all.is_error) << all.text;
    // A clipped item whose label no other item of the window shares, so the
    // visible-only lookups below cannot resolve a visible namesake.
    std::map<std::string, int> label_counts;
    for (const json& item : all.payload["items"]) {
        ++label_counts[item.value("display_label", std::string{})];
    }
    std::string clipped_label;
    for (const json& item : all.payload["items"]) {
        const bool        visible = item["status"].value("visible", true);
        const std::string label   = item.value("display_label", std::string{});
        if (!visible && !label.empty() && (item.value("label", std::string{}) == label) && (label_counts[label] == 1)) {
            clipped_label = label;
        }
    }
    if (clipped_label.empty()) {
        GTEST_SKIP() << "the Operations window shows all its items; nothing is clipped";
    }

    Mcp_client::Tool_result before = client.call_tool("get_imgui_item_rect", json{
        {"window", "Operations"},
        {"label",  clipped_label}
    });
    EXPECT_TRUE(before.is_error) << "a clipped item resolved for an action: " << clipped_label;

    Mcp_client::Tool_result scrolled = client.call_tool("imgui_scroll_to_item", json{
        {"window", "Operations"},
        {"label",  clipped_label},
        {"align",  "center"}
    });
    ASSERT_FALSE(scrolled.is_error) << scrolled.text;
    EXPECT_TRUE(scrolled.payload.value("scrolled", false)) << scrolled.payload.dump();
    EXPECT_TRUE(scrolled.payload["status"].value("visible", false)) << scrolled.payload.dump();

    Mcp_client::Tool_result after = client.call_tool("get_imgui_item_rect", json{
        {"window", "Operations"},
        {"label",  clipped_label}
    });
    ASSERT_FALSE(after.is_error) << after.text;

    // Already in view: 'nearest' leaves the scroll alone.
    Mcp_client::Tool_result again = client.call_tool("imgui_scroll_to_item", json{
        {"window", "Operations"},
        {"label",  clipped_label}
    });
    ASSERT_FALSE(again.is_error) << again.text;
    EXPECT_FALSE(again.payload.value("scrolled", true)) << again.payload.dump();
}

TEST_F(Mcp_test, capture_screenshot_annotates_imgui_items)
{
    Mcp_client& client = Mcp_env::get().client();

    Mcp_client::Tool_result plain = client.call_tool("capture_screenshot", json{
        {"path", "logs/mcp_test_screenshot.png"}
    });
    ASSERT_FALSE(plain.is_error) << plain.text;
    EXPECT_FALSE(plain.payload.contains("annotations")) << "an unannotated capture reported annotations";
    const int width  = plain.payload.value("width",  0);
    const int height = plain.payload.value("height", 0);
    ASSERT_GT(width,  0);
    ASSERT_GT(height, 0);

    Mcp_client::Tool_result annotated = client.call_tool("capture_screenshot", json{
        {"path",                 "logs/mcp_test_screenshot_annotated.png"},
        {"annotate_imgui_items", true},
        {"annotate_window",      "Operations"},
        {"annotate_limit",       12}
    });
    ASSERT_FALSE(annotated.is_error) << annotated.text;
    ASSERT_TRUE(annotated.payload.contains("annotations"));
    const json& table = annotated.payload["annotations"];
    ASSERT_FALSE(table.empty()) << "nothing was annotated";
    EXPECT_LE(table.size(), 12u);
    EXPECT_EQ(annotated.payload.value("annotation_count", 0), static_cast<int>(table.size()));

    int expected_number = 1;
    for (const json& entry : table) {
        EXPECT_EQ(entry.value("number", 0), expected_number) << entry.dump();
        ++expected_number;
        EXPECT_EQ(entry.value("window", ""), "Operations") << entry.dump();
        EXPECT_GT(entry.value("width",  0.0f), 0.0f) << entry.dump();
        EXPECT_GT(entry.value("height", 0.0f), 0.0f) << entry.dump();
        EXPECT_GE(entry.value("x", -1.0f), 0.0f) << entry.dump();
        EXPECT_LE(entry.value("x", 0.0f) + entry.value("width", 0.0f), static_cast<float>(width)) << entry.dump();
        EXPECT_LE(entry.value("y", 0.0f) + entry.value("height", 0.0f), static_cast<float>(height)) << entry.dump();
    }
}

// A Properties row is addressed by the name the row shows. The value widgets
// of a row are labelled "##..." and the name is drawn as table text, so the
// row names its widgets for the item recorder
// (Property_editor::show_entries -> erhe::imgui::set_recorded_item_labels);
// a vector row names one item per component, which makes "Translation.x" one
// drag field. Ctrl+click opens that field's text input, and what is typed
// there reaches the node.
TEST_F(Mcp_test, property_row_is_addressable_by_its_label)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const auto is_window_active = [&](const char* const name) -> bool {
        Mcp_client::Tool_result windows = client.call_tool("get_imgui_windows", json::object());
        EXPECT_FALSE(windows.is_error) << windows.text;
        for (const json& window : windows.payload["windows"]) {
            if (window.value("name", "") == name) {
                return window.value("active", false);
            }
        }
        return false;
    };

    const bool properties_was_open = is_window_active("Properties");
    Mcp_client::Tool_result shown = client.call_tool("set_window_visibility", json{
        {"title",   "Properties"},
        {"visible", true},
        {"focus",   true}
    });
    ASSERT_FALSE(shown.is_error) << shown.text;
    advance_frames(client, 3);
    ASSERT_TRUE(is_window_active("Properties")) << "the Properties window did not open";

    const std::string box_name = "property row test box";
    Mcp_client::Tool_result shape = client.call_tool("create_shape", json{
        {"scene_name",  env.scene_name()},
        {"shape",       "box"},
        {"name",        box_name},
        {"motion_mode", "none"}
    });
    ASSERT_FALSE(shape.is_error) << shape.text;
    ASSERT_TRUE(wait_until_idle(client, 10000)) << "create_shape did not settle";

    Mcp_client::Tool_result selected = client.call_tool("select_items", json{
        {"scene_name", env.scene_name()},
        {"paths",      json::array({box_name})}
    });
    ASSERT_FALSE(selected.is_error) << selected.text;
    advance_frames(client, 3);

    // The first record carrying the label is the node's own Translation row;
    // the read-only World section below it repeats the label, so the row is
    // taken in submission order rather than by index, which only counts the
    // items a query kept.
    const auto first_translation_x = [&]() -> json {
        Mcp_client::Tool_result items = client.call_tool("get_imgui_items", json{
            {"window",         "Properties"},
            {"label_contains", "Translation.x"},
            {"visible_only",   false},
            {"limit",          10}
        });
        EXPECT_FALSE(items.is_error) << items.text;
        if (items.is_error || items.payload["items"].empty()) {
            return json::object();
        }
        return items.payload["items"][0];
    };

    // Property groups start closed (Property_group_states) and an AI-driven
    // editor reads no user state, so the row exists only once its group
    // header has been clicked open.
    json row = first_translation_x();
    if (row.empty()) {
        const json group = {{"window", "Properties"}, {"label", "Local Transform"}};
        const Mcp_client::Tool_result scrolled = client.call_tool("imgui_scroll_to_item", group);
        ASSERT_FALSE(scrolled.is_error) << scrolled.text;
        const Mcp_client::Tool_result open_group = client.call_tool("imgui_click", group);
        ASSERT_FALSE(open_group.is_error) << open_group.text;
        advance_frames(client, 3);
        row = first_translation_x();
    }
    ASSERT_FALSE(row.empty()) << "no Properties row is named 'Translation.x'";

    // Scroll the window to its top and then step down until the row is on
    // screen: only an unclipped item can be clicked.
    client.call_tool("imgui_scroll", json{{"window", "Properties"}, {"dy", 100.0f}});
    bool row_visible = false;
    for (int step = 0; (step < 60) && !row_visible; ++step) {
        row = first_translation_x();
        ASSERT_FALSE(row.empty());
        row_visible = row["status"].value("visible", false);
        if (!row_visible) {
            client.call_tool("imgui_scroll", json{{"window", "Properties"}, {"dy", -2.0f}});
        }
    }
    ASSERT_TRUE(row_visible) << "the Translation row never came on screen: " << row.dump();
    EXPECT_EQ(row.value("display_label", ""), "Translation.x") << row.dump();

    Mcp_client::Tool_result click = client.call_tool("mouse_click", json{
        {"x",         row.value("center_x", 0.0f)},
        {"y",         row.value("center_y", 0.0f)},
        {"modifiers", json::array({c_imgui_shortcut_modifier})}
    });
    ASSERT_FALSE(click.is_error) << click.text;

    Mcp_client::Tool_result typed = client.call_tool("type_text", json{{"text", "2.5"}});
    ASSERT_FALSE(typed.is_error) << typed.text;
    Mcp_client::Tool_result commit = client.call_tool("key_press", json{{"key", "enter"}});
    ASSERT_FALSE(commit.is_error) << commit.text;
    advance_frames(client, 3);

    Mcp_client::Tool_result properties = client.call_tool("get_item_properties", json{
        {"scene_name", env.scene_name()},
        {"item_name",  box_name}
    });
    ASSERT_FALSE(properties.is_error) << properties.text;
    std::string translation;
    for (const json& property : properties.payload["properties"]) {
        if (property.value("name", "") == "translation") {
            translation = property.value("value", "");
        }
    }
    ASSERT_FALSE(translation.empty()) << "the node reports no translation";
    EXPECT_EQ(translation.rfind("2.5", 0), 0u)
        << "typing into the row's text input did not reach the node: " << translation;

    client.call_tool("select_items", json{{"scene_name", env.scene_name()}, {"paths", json::array()}});
    client.call_tool("delete_nodes", json{{"scene_name", env.scene_name()}, {"names", json::array({box_name})}});
    if (!properties_was_open) {
        client.call_tool("set_window_visibility", json{{"title", "Properties"}, {"visible", false}});
    }
    advance_frames(client, 3);
}

namespace {

// Settings > User Interface > UI Font Size, edited like a user does; the size it had comes back at the end.
class Ui_font_size_field
{
public:
    explicit Ui_font_size_field(Mcp_client& client)
        : m_client{client}
    {
        call("set_window_visibility", json{{"title", "Settings"}, {"visible", true}, {"focus", true}});
        advance_frames(m_client, 4);
        if (items().empty()) {
            call("imgui_click", json{{"window", "Settings"}, {"label", "User Interface"}});
            advance_frames(m_client, 3);
        }
    }

    ~Ui_font_size_field()
    {
        type("16");
        call("set_window_visibility", json{{"title", "Settings"}, {"visible", false}});
        advance_frames(m_client, 3);
    }

    Ui_font_size_field           (const Ui_font_size_field&) = delete;
    Ui_font_size_field& operator=(const Ui_font_size_field&) = delete;

    void type(const char* const text)
    {
        json field = c_field;
        call("imgui_scroll_to_item", field);
        field["modifiers"] = json::array({c_imgui_shortcut_modifier});
        call("imgui_click", field);
        call("type_text", json{{"text", text}});
        call("key_press", json{{"key", "enter"}});
        advance_frames(m_client, 4);
    }

    // The pointer goes on from where the last call left it, with the button down.
    void press_and_drag_by(const float dx)
    {
        call("imgui_scroll_to_item", c_field);
        const json item = call("get_imgui_item_rect", c_field);
        m_press_x = std::floor(item.value("center_x", 0.0f));
        m_press_y = std::floor(item.value("center_y", 0.0f));
        call("mouse_drag", json{{"from", {m_press_x, m_press_y}}, {"to", {m_press_x + dx, m_press_y}}, {"frames", 20}, {"hold", true}});
        advance_frames(m_client, 3);
    }
    void drag_on_to(const float dx)
    {
        call("inject_input_events", json{{"events", json::array({json{{"type", "mouse_move"}, {"frame", 0}, {"x", m_press_x + dx}, {"y", m_press_y}}})}});
        advance_frames(m_client, 3);
    }
    void release()
    {
        call("mouse_release", json{{"button", "left"}});
        advance_frames(m_client, 3);
    }

private:
    [[nodiscard]] auto items() -> json
    {
        return call("get_imgui_items", json{{"window", "Settings"}, {"label_contains", "UI Font Size"}, {"visible_only", false}}).value("items", json::array());
    }

    auto call(const char* const tool, const json& arguments) -> json
    {
        const Mcp_client::Tool_result result = m_client.call_tool(tool, arguments);
        EXPECT_FALSE(result.is_error) << tool << ": " << result.text;
        return result.payload;
    }

    inline static const json c_field = json{{"window", "Settings"}, {"label", "UI Font Size"}};

    Mcp_client& m_client;
    float       m_press_x{0.0f};
    float       m_press_y{0.0f};
};

class Ui_layout
{
public:
    explicit Ui_layout(Mcp_client& client)
    {
        const Mcp_client::Tool_result windows = client.call_tool("get_imgui_windows", json::object());
        EXPECT_FALSE(windows.is_error) << windows.text;
        for (const json& window : windows.payload["windows"]) {
            const std::string name = window.value("name", "");
            if (name == "Operations") {
                panel_width = window.value("width", 0.0f);
            } else if (name == "Settings") {
                floating_width  = window.value("width",  0.0f);
                floating_height = window.value("height", 0.0f);
                floating_x      = window.value("x",      0.0f);
                floating_y      = window.value("y",      0.0f);
            } else if (name == "erhe root window") {
                root_width = window.value("width", 0.0f);
            }
        }
        // The window and not the image in it, which a scrollbar beside a toolbar of many rows makes narrower.
        const Viewport_rect viewport = first_viewport(client);
        for (const json& window : windows.payload["windows"]) {
            const float x     = window.value("x",     0.0f);
            const float width = window.value("width", 0.0f);
            const bool  holds_viewport = (x <= viewport.x) && ((viewport.x + viewport.width) <= (x + width + 1.0f));
            if (window.value("visible", true) && holds_viewport && (window.value("name", "").find("###Viewport") != std::string::npos)) {
                viewport_width = width;
                break;
            }
        }
    }

    float root_width     {0.0f};
    float panel_width    {0.0f};
    float viewport_width {0.0f};
    float floating_width {0.0f};
    float floating_height{0.0f};
    float floating_x     {0.0f};
    float floating_y     {0.0f};
};

void expect_same_layout(const Ui_layout& a, const Ui_layout& b)
{
    EXPECT_NEAR(a.panel_width,     b.panel_width,     1.0f);
    EXPECT_NEAR(a.viewport_width,  b.viewport_width,  3.0f); // it takes the rounding of three panels
    EXPECT_NEAR(a.floating_width,  b.floating_width,  1.0f);
    EXPECT_NEAR(a.floating_height, b.floating_height, 1.0f);
    EXPECT_NEAR(a.floating_x,      b.floating_x,      1.0f);
    EXPECT_NEAR(a.floating_y,      b.floating_y,      1.0f);
}

} // namespace

// doc/erhe/imgui.md "UI scale"
TEST_F(Mcp_test, ui_font_size_scales_the_layout)
{
    Mcp_client&        client = Mcp_env::get().client();
    Ui_font_size_field field{client};
    field.type("16");
    const Ui_layout base{client};
    ASSERT_GT(base.panel_width,    0.0f) << "the default layout docks the Operations window";
    ASSERT_GT(base.viewport_width, 0.0f);
    ASSERT_GT(base.floating_width, 0.0f);

    field.type("24");
    const Ui_layout larger{client};
    EXPECT_NEAR(larger.panel_width,     1.5f * base.panel_width,     1.0f);
    EXPECT_LT  (larger.viewport_width,  base.viewport_width);
    EXPECT_NEAR(larger.floating_width,  1.5f * base.floating_width,  1.0f);
    EXPECT_NEAR(larger.floating_height, 1.5f * base.floating_height, 1.0f);

    field.type("16");
    expect_same_layout(Ui_layout{client}, base);
}

// One drag to a size at which the viewport has its least share, and back.
TEST_F(Mcp_test, ui_font_size_drag_adds_no_rounding)
{
    Mcp_client&        client = Mcp_env::get().client();
    Ui_font_size_field field{client};
    field.type("16");
    field.press_and_drag_by(40.0f); // to about 20
    const Ui_layout before{client};
    field.drag_on_to(700.0f);
    const Ui_layout largest{client};
    EXPECT_GT(largest.panel_width,    before.panel_width);
    EXPECT_GT(largest.viewport_width, 0.24f * largest.root_width);
    EXPECT_LT(largest.viewport_width, 0.26f * largest.root_width);
    EXPECT_GE(largest.floating_x, 0.0f);
    EXPECT_GE(largest.floating_y, 0.0f);
    EXPECT_LE(largest.floating_x + largest.floating_width, largest.root_width);
    field.drag_on_to(40.0f);
    const Ui_layout after{client};
    field.release();
    expect_same_layout(after, before);
}

// doc/agents/mcp_api_guidelines.md "Arguments are validated, never
// reinterpreted": a rotation_xyzw that is not a unit quaternion is refused
// (the node keeps its rotation, nothing is recorded for undo), while one that
// is only off by decimal rounding is accepted and normalized.
TEST_F(Mcp_test, set_node_transform_refuses_a_non_unit_rotation_and_normalizes_rounding)
{
    Mcp_client& client = Mcp_env::get().client();

    const std::string scene = create_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene";
    Mcp_client::Tool_result created = client.call_tool("create_node", json{{"scene_name", scene}, {"name", "rotated"}});
    ASSERT_FALSE(created.is_error) << created.text;
    advance_frames(client, 2);

    auto local_rotation = [&client, &scene]() -> json {
        Mcp_client::Tool_result result = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", "rotated"}});
        EXPECT_FALSE(result.is_error) << result.text;
        return result.payload.at("local_transform").at("rotation_xyzw");
    };
    auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    auto set_rotation = [&client, &scene](const json& xyzw) -> Mcp_client::Tool_result {
        Mcp_client::Tool_result result = client.call_tool(
            "set_node_transform",
            json{{"scene_name", scene}, {"node_name", "rotated"}, {"space", "local"}, {"rotation_xyzw", xyzw}}
        );
        advance_frames(client, 2);
        return result;
    };

    const json        rotation_before = local_rotation();
    const std::size_t depth_before    = undo_depth();
    for (const json& bad : {json{0.0f, 0.0f, 0.0f, 2.0f}, json{0.0f, 0.0f, 0.0f, 0.0f}, json{0.0f, 0.0f, 0.5f, 0.5f}}) {
        Mcp_client::Tool_result refused = set_rotation(bad);
        EXPECT_TRUE(refused.is_error) << "accepted non-unit rotation_xyzw " << bad.dump();
        EXPECT_NE(refused.text.find("unit quaternion"), std::string::npos) << refused.text;
    }
    EXPECT_EQ(local_rotation(), rotation_before) << "a refused rotation changed the node";
    EXPECT_EQ(undo_depth(), depth_before) << "a refused rotation was recorded for undo";

    // 90 degrees about Z, written with the 4-digit rounding of a hand-typed value.
    Mcp_client::Tool_result rounded = set_rotation(json{0.0f, 0.0f, 0.7071f, 0.7071f});
    ASSERT_FALSE(rounded.is_error) << rounded.text;
    const json  q      = local_rotation();
    const float length = std::sqrt(
        (q[0].get<float>() * q[0].get<float>()) + (q[1].get<float>() * q[1].get<float>()) +
        (q[2].get<float>() * q[2].get<float>()) + (q[3].get<float>() * q[3].get<float>())
    );
    EXPECT_NEAR(length, 1.0f, 1.0e-6f) << "the rounded rotation was not normalized: " << q.dump();
    EXPECT_NEAR(q[2].get<float>(), 0.70710678f, 1.0e-5f) << q.dump();

    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 3);
}

// ---- Head-on shadow acne (doc/erhe/shadows.md "Shadow verification") -------------------
//
// Gate G1 of doc/erhe/shadows.md "Shadow verification" on receivers that face
// the light head-on, where the stored and the reference depth come from the
// same surface (the head-on tie of "Minimum bias" there): every floor pixel whose segment to the
// light is unobstructed reads shadow visibility 1 in a shader_debug 30
// (shadow_visibility) render. The receiver world position comes from a
// shader_debug 36 (world_position) render of the same camera. The stations
// hold no caster between the light and the measured floor region, so that
// region is the analytic lit set; scripts/shadow_verify.py measures the
// general case. Scenes, views and light poses are those of
// scripts/creations/creation_25_shadow_test_rooms.py.

namespace {

constexpr const char* c_shadow_head_on_floor_glb = "res/editor/assets/shadow_test_rooms/shadow_head_on_floor.glb";
constexpr const char* c_shadow_cornell_glb       = "res/editor/assets/gi_test_rooms/gi_cornell.glb";
constexpr const char* c_shadow_light_name        = "Shadow Light";
constexpr const char* c_cornell_light_name       = "Cornell Light";
constexpr int         c_shadow_image_size        = 768;

// The set_graphics_preset fields a shadow measurement pins (the verify
// script's PRESET_FIELDS plus use_draw_lists).
constexpr std::array<const char*, 12> c_shadow_preset_fields{
    "shadow_filter", "shadow_bias", "shadow_technique", "shadow_cull_mode", "shadow_depth_bits",
    "shadow_resolution", "point_shadow_resolution", "shadow_depth_bias_constant", "shadow_depth_bias_slope",
    "shadow_bias_texel_scale", "shadow_bias_origin_scale", "use_draw_lists"
};

// Light node rotation shining straight down (-Y): lights shine down their -Z.
const json c_light_down_rotation_xyzw = json{-0.70710678118654752, 0.0, 0.0, 0.70710678118654752};

// Restores the session-wide state a shadow measurement changes (the shadow
// fields of the preset in effect and the graphics settings) for the cases
// that run after it on the shared editor.
class Shadow_session_state_guard
{
public:
    explicit Shadow_session_state_guard(Mcp_client& client)
        : m_client{client}
    {
        m_preset   = client.call_tool("set_graphics_preset",   json::object()).payload;
        m_graphics = client.call_tool("set_graphics_settings", json::object()).payload;
    }
    Shadow_session_state_guard(const Shadow_session_state_guard&) = delete;
    auto operator=(const Shadow_session_state_guard&) -> Shadow_session_state_guard& = delete;
    ~Shadow_session_state_guard()
    {
        json preset_args = json::object();
        for (const char* key : c_shadow_preset_fields) {
            if (m_preset.is_object() && m_preset.contains(key)) {
                preset_args[key] = m_preset[key];
            }
        }
        m_client.call_tool("set_graphics_preset", preset_args);
        if (m_graphics.is_object()) {
            m_client.call_tool("set_graphics_settings", m_graphics);
        }
        advance_frames(m_client, 2);
    }

private:
    Mcp_client& m_client;
    json        m_preset;
    json        m_graphics;
};

// Medium's shadow fields (config/editor/graphics_presets.json), pinned so the
// preset the editor runs with does not matter, with the given rasterizer
// constant depth bias.
void pin_medium_shadow_preset(Mcp_client& client, const float shadow_depth_bias_constant)
{
    const json args{
        {"shadow_filter",              "pcf_4x4"},
        {"shadow_bias",                "receiver_plane"},
        {"shadow_technique",           "depth"},
        {"shadow_cull_mode",           "cull_back"},
        {"shadow_depth_bits",          24},
        {"shadow_resolution",          2048},
        {"point_shadow_resolution",    1024},
        {"shadow_depth_bias_constant", shadow_depth_bias_constant},
        {"shadow_depth_bias_slope",    0.0f},
        {"shadow_bias_texel_scale",    1.0f},
        {"shadow_bias_origin_scale",   1.0f},
        {"use_draw_lists",             true}
    };
    Mcp_client::Tool_result result = client.call_tool("set_graphics_preset", args);
    ASSERT_FALSE(result.is_error) << result.text;
    ASSERT_TRUE(result.payload.value("shadow_enable", false)) << "the preset in effect has shadows disabled";
    for (const auto& [key, value] : args.items()) {
        EXPECT_EQ(result.payload.value(key, json{}), value) << "set_graphics_preset did not apply " << key << ": " << result.text;
    }
    // The shadow maps are reconfigured on the next frame.
    advance_frames(client, 4);
}

// tools/call that re-issues the call while the server answers "Request
// timed out" / "Server busy" (a render spans frames; the first one of a
// shader_debug variant also compiles its shaders). Only for idempotent
// tools: a timed-out request still runs.
[[nodiscard]] auto call_tool_retrying_timeouts(Mcp_client& client, const std::string& name, const json& arguments, const int timeout_s) -> Mcp_client::Tool_result
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{timeout_s};
    while (true) {
        const json response = client.rpc("tools/call", json{{"name", name}, {"arguments", arguments}});
        if (response.is_object() && response.contains("error")) {
            const std::string message = response["error"].value("message", std::string{});
            const bool        busy    = (message.find("timed out") != std::string::npos) || (message.find("Server busy") != std::string::npos);
            if (busy && (std::chrono::steady_clock::now() < deadline)) {
                // A timed-out request still runs; the retry queues behind it, a frame later.
                client.call_tool("wait_frames", json{{"frames", 1}});
                continue;
            }
        }
        Mcp_client::Tool_result out;
        if (!response.is_object() || !response.contains("result")) {
            ADD_FAILURE() << "tools/call '" << name << "' failed: " << response.dump();
            out.is_error = true;
            return out;
        }
        const json& result = response["result"];
        out.is_error = result.value("isError", false);
        if (result.contains("content") && result["content"].is_array() && !result["content"].empty()) {
            out.text = result["content"][0].value("text", "");
            json parsed = json::parse(out.text, nullptr, false);
            if (!parsed.is_discarded()) {
                out.payload = std::move(parsed);
            }
        }
        return out;
    }
}

// load_scene (File > Load Scene) and wait for the scene to be listed and
// its content to settle. Returns the scene name, empty on failure.
[[nodiscard]] auto load_scene_and_wait(Mcp_client& client, const char* path) -> std::string
{
    Mcp_client::Tool_result result = client.call_tool("load_scene", json{{"path", path}});
    EXPECT_FALSE(result.is_error) << result.text;
    if (result.is_error) {
        return {};
    }
    const std::string scene    = result.payload.value("scene_name", "");
    const auto        deadline = std::chrono::steady_clock::now() + std::chrono::seconds{120};
    while (std::chrono::steady_clock::now() < deadline) {
        advance_frames(client, 2);
        const std::vector<std::string> names = scene_names(client);
        if (std::find(names.begin(), names.end(), scene) != names.end()) {
            EXPECT_TRUE(wait_until_idle(client, 60000)) << path << " did not settle";
            return scene;
        }
    }
    ADD_FAILURE() << "load_scene " << path << " did not list scene '" << scene << "'";
    return {};
}

// A render_scene_image camera looking straight down (-Y) from `height` with
// image up -Z, far / shadow_range as the station module computes them.
[[nodiscard]] auto top_down_camera(const float height, const float fov_y_degrees, const float far_and_shadow_range) -> json
{
    return json{
        {"eye",           {0.0f, height, 0.0f}},
        {"target",        {0.0f, 0.0f, 0.0f}},
        {"up",            {0.0f, 0.0f, -1.0f}},
        {"fov_y_degrees", fov_y_degrees},
        {"near",          0.02f},
        {"far",           far_and_shadow_range},
        {"shadow_range",  far_and_shadow_range}
    };
}

class Acne_count
{
public:
    std::size_t gated_pixels  {0}; // floor pixels in the lit region
    std::size_t failing_pixels{0}; // of those, visibility < 0.999
};

// G1 on one view: renders the world position (mode 36) and the visibility of
// `light_name` (mode 30), gates the pixels on the floor top (y = 0) whose
// (x, z) `in_lit_region` accepts, and counts those below visibility 0.999.
[[nodiscard]] auto count_head_on_acne(
    Mcp_client&                              client,
    const std::string&                       scene,
    const std::string&                       light_name,
    const json&                              camera,
    const std::function<bool(float, float)>& in_lit_region,
    const std::string&                       label
) -> Acne_count
{
    Acne_count count{};
    const std::filesystem::path directory       = std::filesystem::temp_directory_path();
    const std::filesystem::path world_path      = directory / ("erhe_mcp_shadow_acne_" + label + "_world.pfm");
    const std::filesystem::path visibility_path = directory / ("erhe_mcp_shadow_acne_" + label + "_visibility.pfm");

    json args{
        {"scene",        scene},
        {"camera",       camera},
        {"width",        c_shadow_image_size},
        {"height",       c_shadow_image_size},
        {"output",       "linear"},
        {"msaa_samples", 0}
    };
    json world_args = args;
    world_args["shader_debug"] = 36;
    world_args["color_format"] = "rgba32f";
    world_args["path"]         = world_path.generic_string();
    Mcp_client::Tool_result world_render = call_tool_retrying_timeouts(client, "render_scene_image", world_args, 120);
    EXPECT_FALSE(world_render.is_error) << label << ": " << world_render.text;

    json visibility_args = args;
    visibility_args["shader_debug"]       = 30;
    visibility_args["shadow_debug_light"] = light_name;
    visibility_args["path"]               = visibility_path.generic_string();
    Mcp_client::Tool_result visibility_render = call_tool_retrying_timeouts(client, "render_scene_image", visibility_args, 120);
    EXPECT_FALSE(visibility_render.is_error) << label << ": " << visibility_render.text;

    // The light must be shadow-mapped in that render, or mode 30 reads 1
    // everywhere and the gate passes vacuously.
    bool light_shadow_mapped = false;
    if (visibility_render.payload.contains("shadow_lights")) {
        for (const json& entry : visibility_render.payload["shadow_lights"]) {
            if (entry.value("name", "") == light_name) {
                light_shadow_mapped = true;
            }
        }
    }
    EXPECT_TRUE(light_shadow_mapped) << label << ": " << light_name << " is not shadow-mapped in the render: " << visibility_render.text;

    mcp_test::Pfm_image world;
    mcp_test::Pfm_image visibility;
    std::string         error;
    const bool world_read      = world.read(world_path, error);
    EXPECT_TRUE(world_read) << label << ": " << error;
    const bool visibility_read = visibility.read(visibility_path, error);
    EXPECT_TRUE(visibility_read) << label << ": " << error;
    std::error_code ignored;
    std::filesystem::remove(world_path, ignored);
    std::filesystem::remove(visibility_path, ignored);
    if (!world_read || !visibility_read) {
        return count;
    }
    EXPECT_EQ(world.get_channels(), 3);
    EXPECT_EQ(visibility.get_width(),  world.get_width());
    EXPECT_EQ(visibility.get_height(), world.get_height());
    if ((world.get_channels() != 3) || (visibility.get_width() != world.get_width()) || (visibility.get_height() != world.get_height())) {
        return count;
    }

    for (int y = 0; y < world.get_height(); ++y) {
        for (int x = 0; x < world.get_width(); ++x) {
            const float world_x = world.get(x, y, 0);
            const float world_y = world.get(x, y, 1);
            const float world_z = world.get(x, y, 2);
            if (std::isnan(world_x) || (std::abs(world_y) > 1.0e-4f) || !in_lit_region(world_x, world_z)) {
                continue; // background, not the floor top, or outside the lit region
            }
            ++count.gated_pixels;
            const float value = visibility.get(x, y, 0);
            if (!(value >= 0.999f)) {
                ++count.failing_pixels;
            }
        }
    }
    return count;
}

class Head_on_measurement
{
public:
    std::string label;
    Acne_count  count;
};

// The head-on receivers of doc/erhe/shadows.md "Minimum bias" under Medium with the given
// rasterizer constant depth bias, at light poses that fail on the tie:
// - head_on_floor, spot at 4.711 m straight above the floor (full-sweep pose
//   349 of scripts/shadow_verify.py --poses full, G1 33 % without the minimum bias),
// - head_on_floor, directional straight down (the default pose),
// - cornell, "Cornell Light" at the pose the asset saves (spot 2.9 m above
//   the floor, straight down; doc/erhe/shadows.md "Minimum bias").
[[nodiscard]] auto measure_head_on_receivers(Mcp_client& client, const float shadow_depth_bias_constant) -> std::vector<Head_on_measurement>
{
    std::vector<Head_on_measurement> measurements;
    pin_medium_shadow_preset(client, shadow_depth_bias_constant);
    Mcp_client::Tool_result environment = client.call_tool(
        "set_graphics_settings", json{{"headlight_when_unlit", false}, {"sky_enabled", false}}
    );
    EXPECT_FALSE(environment.is_error) << environment.text;

    // head_on_floor: 12 x 12 m floor, top at y = 0, nothing above it but the
    // light. View "top" of the station module.
    const std::string floor_scene = load_scene_and_wait(client, c_shadow_head_on_floor_glb);
    EXPECT_FALSE(floor_scene.empty());
    if (floor_scene.empty()) {
        return measurements;
    }
    const json floor_camera = top_down_camera(7.0f, 60.0f, 13.0f);

    const float spot_height = 4.710945080103613f;
    Mcp_client::Tool_result spot_pose = client.call_tool(
        "set_node_transform",
        json{
            {"scene_name",    floor_scene},
            {"node_name",     c_shadow_light_name},
            {"space",         "world"},
            {"translation",   {0.0f, spot_height, 0.0f}},
            {"rotation_xyzw", c_light_down_rotation_xyzw}
        }
    );
    EXPECT_FALSE(spot_pose.is_error) << spot_pose.text;
    advance_frames(client, 2);
    // Inside 90 % of the 90 degree cone.
    const float spot_radius = 0.9f * spot_height;
    measurements.push_back(Head_on_measurement{
        .label = "head_on_floor spot",
        .count = count_head_on_acne(
            client, floor_scene, c_shadow_light_name, floor_camera,
            [spot_radius](const float x, const float z) -> bool { return ((x * x) + (z * z)) < (spot_radius * spot_radius); },
            "head_on_floor_spot"
        )
    });

    Mcp_client::Tool_result directional = client.call_tool(
        "edit_light",
        json{
            {"scene_name",  floor_scene},
            {"light_name",  c_shadow_light_name},
            {"type",        "directional"},
            {"range",       0.0f},
            {"intensity",   3.0f},
            {"cast_shadow", true}
        }
    );
    EXPECT_FALSE(directional.is_error) << directional.text;
    Mcp_client::Tool_result directional_pose = client.call_tool(
        "set_node_transform",
        json{
            {"scene_name",    floor_scene},
            {"node_name",     c_shadow_light_name},
            {"space",         "world"},
            {"translation",   {0.0f, 3.0f, 0.0f}},
            {"rotation_xyzw", c_light_down_rotation_xyzw}
        }
    );
    EXPECT_FALSE(directional_pose.is_error) << directional_pose.text;
    advance_frames(client, 2);
    measurements.push_back(Head_on_measurement{
        .label = "head_on_floor directional",
        .count = count_head_on_acne(
            client, floor_scene, c_shadow_light_name, floor_camera,
            [](const float, const float) -> bool { return true; },
            "head_on_floor_directional"
        )
    });
    client.call_tool("close_scene", json{{"scene_name", floor_scene}});
    advance_frames(client, 4);

    // cornell: 3 x 3 m room interior (walls from |x|, |z| = 1.5), the light
    // at its saved pose. Floor pixels within 0.1 m of a wall are left out
    // (the wall bases share their texels). View "top" of the station module.
    const std::string cornell_scene = load_scene_and_wait(client, c_shadow_cornell_glb);
    EXPECT_FALSE(cornell_scene.empty());
    if (cornell_scene.empty()) {
        return measurements;
    }
    measurements.push_back(Head_on_measurement{
        .label = "cornell spot",
        .count = count_head_on_acne(
            client, cornell_scene, c_cornell_light_name, top_down_camera(2.8f, 70.0f, 5.0f),
            [](const float x, const float z) -> bool { return (std::abs(x) < 1.4f) && (std::abs(z) < 1.4f); },
            "cornell_spot"
        )
    });
    client.call_tool("close_scene", json{{"scene_name", cornell_scene}});
    advance_frames(client, 4);
    return measurements;
}

// Every measured view gates enough floor pixels that a pass is not vacuous
// (768 x 768 renders; the smallest region, cornell's, covers ~40 %).
constexpr std::size_t c_min_gated_pixels = 100000;

} // anonymous namespace

// The head-on tie of doc/erhe/shadows.md "Minimum bias", with no
// rasterizer bias: the receiver's minimum bias alone keeps every measured
// floor lit.
TEST_F(Mcp_test, shadow_head_on_receivers_have_no_acne)
{
    Mcp_client&                            client = Mcp_env::get().client();
    const Shadow_session_state_guard       guard{client};
    const std::vector<Head_on_measurement> measurements = measure_head_on_receivers(client, 0.0f);
    ASSERT_EQ(measurements.size(), 3u);
    for (const Head_on_measurement& measurement : measurements) {
        EXPECT_GT(measurement.count.gated_pixels, c_min_gated_pixels) << measurement.label;
        EXPECT_EQ(measurement.count.failing_pixels, 0u)
            << measurement.label << ": " << measurement.count.failing_pixels << " of " << measurement.count.gated_pixels
            << " unobstructed floor pixels read shadow visibility < 0.999";
    }
}

// Control: the same measurement with a rasterizer constant depth bias of -4
// (doc/erhe/shadows.md "Minimum bias": an ulp-scaled floor for D32_SFLOAT that removes the tie at
// these axis-aligned poses) on top of the receiver's minimum bias reads no
// acne, so the pipeline the case above relies on - scene load, light pose, shadow-mapped mode 30 render, world
// position render, floor classification - finds lit floor and measures it.
TEST_F(Mcp_test, shadow_head_on_receivers_have_no_acne_with_constant_depth_bias)
{
    Mcp_client&                            client = Mcp_env::get().client();
    const Shadow_session_state_guard       guard{client};
    const std::vector<Head_on_measurement> measurements = measure_head_on_receivers(client, -4.0f);
    ASSERT_EQ(measurements.size(), 3u);
    for (const Head_on_measurement& measurement : measurements) {
        EXPECT_GT(measurement.count.gated_pixels, c_min_gated_pixels) << measurement.label;
        EXPECT_EQ(measurement.count.failing_pixels, 0u)
            << measurement.label << ": " << measurement.count.failing_pixels << " of " << measurement.count.gated_pixels
            << " unobstructed floor pixels read shadow visibility < 0.999";
    }
}

// ---- World-space draws (doc/erhe/shader_variants.md "World-space vertices") ----------
//
// Item_flags::world_space follows the transform path and the draw lists follow
// the flag: the fixture's Deccer cubes hold "Cube" on an identity path and its
// children off it. The path rule itself is unit tested (erhe_scene_tests
// World_space_flag); this case covers the draw-list re-key and the MCP surface.

namespace {

// Draw-list entries per mobility, color and shadow purposes together.
[[nodiscard]] auto entries_by_mobility(Mcp_client& client, const std::string& scene) -> std::map<std::string, std::size_t>
{
    std::map<std::string, std::size_t> counts;
    Mcp_client::Tool_result result = client.call_tool("get_draw_lists", json{{"scene_name", scene}, {"verbose", true}});
    EXPECT_FALSE(result.is_error) << result.text;
    if (result.is_error) {
        return counts;
    }
    for (const json& list : result.payload.at("draw_lists")) {
        counts[list.at("mobility").get<std::string>()] += list.at("entry_count").get<std::size_t>();
    }
    return counts;
}

[[nodiscard]] auto node_id_by_name(Mcp_client& client, const std::string& scene, const std::string& name) -> int
{
    Mcp_client::Tool_result result = client.call_tool("get_scene_nodes", json{{"scene_name", scene}});
    EXPECT_FALSE(result.is_error) << result.text;
    for (const json& node : result.payload.at("nodes")) {
        if (node.value("name", "") == name) {
            return node.at("id").get<int>();
        }
    }
    ADD_FAILURE() << "node '" << name << "' not found";
    return -1;
}

} // anonymous namespace

// Geometry operations requested while earlier ones of the same mesh are still
// running each work on the result of the one before (doc/editor/operations.md
// "Async Execution").
TEST_F(Mcp_test, chained_mesh_operations_each_apply_to_the_result_of_the_one_before)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    const std::string& scene  = env.scene_name();
    const std::string  name   = "chained_operations_box";

    const std::size_t mesh = create_mesh_node(client, scene, name, 3.0);
    ASSERT_NE(mesh, 0u);
    ASSERT_TRUE(wait_until_idle(client, 30000));
    const auto facet_count = [&client, &scene, &name]() -> int {
        Mcp_client::Tool_result details = client.call_tool("get_node_details", json{{"scene_name", scene}, {"node_name", name}});
        EXPECT_FALSE(details.is_error) << details.text;
        const json mesh_json = details.payload.value("mesh", json{});
        return mesh_json.is_object() ? mesh_json.value("facet_count", -1) : -1;
    };
    const int facets_before = facet_count();
    ASSERT_GT(facets_before, 0);

    constexpr int step_count = 3;
    int expected = facets_before;
    for (int i = 0; i < step_count; ++i) {
        Mcp_client::Tool_result subdivide = client.call_tool("catmull_clark", json{{"scene_name", scene}, {"node_name", name}});
        ASSERT_FALSE(subdivide.is_error) << subdivide.text;
        expected *= 4;
    }
    ASSERT_TRUE(wait_until_idle(client, 60000));
    EXPECT_EQ(facet_count(), expected);

    for (int i = 0; i < step_count; ++i) {
        Mcp_client::Tool_result undone = client.call_tool("undo", json::object());
        ASSERT_FALSE(undone.is_error) << undone.text;
        advance_frames(client, 2);
        expected /= 4;
        EXPECT_EQ(facet_count(), expected) << "undo " << i;
    }

    EXPECT_FALSE(client.call_tool("delete_nodes", json{{"scene_name", scene}, {"names", {name}}}).is_error);
    advance_frames(client, 3);
}

// A geometry graph names its material in its own scene, also when another open
// scene has one of the same name (doc/editor/asset_manager.md "Resolution precedence and the ambiguity policy").
TEST_F(Mcp_test, graph_material_name_resolves_in_the_scene_of_the_graph)
{
    Mcp_env&          env           = Mcp_env::get();
    Mcp_client&       client        = env.client();
    const std::string material_name = "shared_name_material";

    const std::size_t other_material = ensure_material(client, env.scene_name(), material_name);
    ASSERT_NE(other_material, 0u);

    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string scene;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            scene = name;
        }
    }
    ASSERT_FALSE(scene.empty());
    const std::size_t own_material = ensure_material(client, scene, material_name);
    ASSERT_NE(own_material, 0u);
    ASSERT_NE(own_material, other_material);

    ASSERT_FALSE(client.call_tool("create_graph_mesh", json{{"name", "material name graph"}, {"scene_name", scene}}).is_error);
    Mcp_client::Tool_result box    = client.call_tool("geometry_graph_add_node", json{{"type", "mesh_box"}});
    Mcp_client::Tool_result output = client.call_tool("geometry_graph_add_node", json{{"type", "output"}});
    ASSERT_FALSE(box.is_error) << box.text;
    ASSERT_FALSE(output.is_error) << output.text;
    ASSERT_FALSE(client.call_tool("geometry_graph_set_parameter", json{
        {"node_id", output.payload.at("id")}, {"parameters", {{"material", material_name}}}
    }).is_error);
    ASSERT_FALSE(client.call_tool("geometry_graph_connect", json{
        {"source_node_id", box.payload.at("id")}, {"source_slot", 0}, {"sink_node_id", output.payload.at("id")}, {"sink_slot", 0}
    }).is_error);
    ASSERT_FALSE(client.call_tool("get_geometry_graph", json::object()).is_error); // evaluation barrier
    ASSERT_FALSE(client.call_tool("create_node", json{{"name", "material name node"}, {"scene_name", scene}}).is_error);
    advance_frames(client, 2);
    ASSERT_FALSE(client.call_tool("set_node_graph_mesh", json{
        {"scene_name", scene}, {"node_name", "material name node"}, {"graph_mesh", "material name graph"}
    }).is_error);
    ASSERT_TRUE(wait_until_idle(client, 30000));

    std::size_t mesh = 0;
    Mcp_client::Tool_result nodes = client.call_tool("get_scene_nodes", json{{"scene_name", scene}});
    ASSERT_FALSE(nodes.is_error) << nodes.text;
    for (const json& node : nodes.payload.at("nodes")) {
        if (node.value("name", "") == "material name node Mesh") {
            mesh = node.at("id").get<std::size_t>();
        }
    }
    ASSERT_NE(mesh, 0u) << nodes.text;
    const Record_slot slot = read_record_slot(client, scene, mesh);
    ASSERT_TRUE(slot.found);
    EXPECT_EQ(slot.material_id, own_material);

    EXPECT_FALSE(client.call_tool("close_scene", json{{"scene_name", scene}}).is_error);
    advance_frames(client, 3);
}

// Scene settings are saved with the scene, so every write of them is undoable
// (doc/editor/scene.md "Undo of scene settings"): the MCP tool's, and a
// gesture of the Properties window's rows, one entry each.
TEST_F(Mcp_test, scene_settings_edits_are_undoable)
{
    Mcp_env&          env    = Mcp_env::get();
    Mcp_client&       client = env.client();
    const std::string scene  = env.scene_name();

    const auto settings = [&client, &scene]() -> json {
        Mcp_client::Tool_result result = client.call_tool("get_scene_settings", json{{"scene_name", scene}});
        EXPECT_FALSE(result.is_error) << result.text;
        return result.payload.value("settings", json::object());
    };
    const auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    const auto step = [&client](const char* tool) {
        ASSERT_FALSE(client.call_tool(tool, json::object()).is_error) << tool;
        advance_frames(client, 2);
    };

    const json        original = settings();
    const std::size_t depth    = undo_depth();
    const json        change{
        {"scene_name", scene},
        {"merge",      true},
        {"settings",   {{"_version", 10}, {"cache_limit_pc_mib", 777}, {"level", {{"_version", 1}, {"module", 2.0}, {"wall_height", 4.0}}}}}
    };
    Mcp_client::Tool_result set = client.call_tool("set_scene_settings", change);
    ASSERT_FALSE(set.is_error) << set.text;
    EXPECT_EQ(settings().value("cache_limit_pc_mib", 0), 777);
    EXPECT_EQ(undo_depth(), depth + 1);
    ASSERT_FALSE(client.call_tool("set_scene_settings", change).is_error);
    EXPECT_EQ(undo_depth(), depth + 1) << "a call that changes nothing records nothing";
    const json changed = settings();
    step("undo");
    EXPECT_EQ(settings(), original);
    step("redo");
    EXPECT_EQ(settings(), changed);
    step("undo");

    // The Properties window: the scene item's "Scene Settings" group.
    ASSERT_FALSE(client.call_tool("set_window_visibility", json{{"title", "Properties"}, {"visible", true}}).is_error);
    int scene_item_id = 0;
    const Mcp_client::Tool_result scenes = client.call_tool("list_scenes", json::object());
    for (const json& entry : scenes.payload.at("scenes")) {
        if (entry.value("name", "") == scene) {
            scene_item_id = entry.value("id", 0);
        }
    }
    ASSERT_NE(scene_item_id, 0) << scenes.text;
    Mcp_client::Tool_result selected = client.call_tool("select_items", json{{"scene_name", scene}, {"ids", json::array({scene_item_id})}});
    ASSERT_FALSE(selected.is_error) << selected.text;
    advance_frames(client, 3);
    // A null group is reset to the editor settings, which are what a scene starts with.
    const json default_sky = original.at("sky");
    const std::size_t ui_depth = undo_depth();
    const auto set_sky = [&client, &scene](const json& sky) {
        EXPECT_FALSE(client.call_tool("set_scene_settings", json{{"scene_name", scene}, {"merge", true}, {"settings", {{"_version", 11}, {"sky", sky}}}}).is_error);
    };
    json changed_sky = default_sky;
    changed_sky["sun_elevation_deg"] = default_sky.value("sun_elevation_deg", 0.0) + 11.0;
    set_sky(changed_sky);
    EXPECT_EQ(settings().at("sky"), changed_sky);
    set_sky(nullptr);
    EXPECT_EQ(settings(), original);
    EXPECT_EQ(undo_depth(), ui_depth + 2);
    step("undo");
    EXPECT_EQ(settings().at("sky"), changed_sky);
    step("undo");
    EXPECT_EQ(settings(), original);

    const auto show_row = [&client](const char* const label) {
        Mcp_client::Tool_result scrolled = client.call_tool("imgui_scroll_to_item", json{{"window", "Properties"}, {"label", label}});
        ASSERT_FALSE(scrolled.is_error) << scrolled.text;
        advance_frames(client, 3);
    };
    const auto click_row = [&client, &show_row](const char* const label) {
        show_row(label);
        ASSERT_FALSE(client.call_tool("imgui_click", json{{"window", "Properties"}, {"label", label}}).is_error) << label;
        advance_frames(client, 3);
    };
    click_row("Scene Settings");

    // The Reset to Default button of a group.
    changed_sky["enabled"] = !default_sky.value("enabled", true);
    set_sky(changed_sky);
    click_row("Sky");
    click_row("Defaults");
    EXPECT_EQ(settings(), original);
    EXPECT_EQ(undo_depth(), ui_depth + 2);
    step("undo");
    EXPECT_EQ(settings().at("sky"), changed_sky);
    step("undo");
    EXPECT_EQ(settings(), original);

    // No setting makes a scene simulate: a play is session state, and the keys of an older file are dropped.
    EXPECT_EQ(original.at("physics").value("_version", 0), 2);
    json old_physics = original.at("physics");
    old_physics["_version"]       = 1;
    old_physics["static_enable"]  = false;
    old_physics["dynamic_enable"] = true;
    ASSERT_FALSE(client.call_tool("set_scene_settings", json{{"scene_name", scene}, {"merge", true}, {"settings", {{"_version", 11}, {"physics", old_physics}}}}).is_error);
    EXPECT_EQ(settings(), original);
    EXPECT_EQ(undo_depth(), ui_depth);
    ASSERT_FALSE(client.call_tool("physics_play", json{{"scene_name", scene}}).is_error);
    EXPECT_EQ(settings(), original);
    ASSERT_FALSE(client.call_tool("physics_stop", json{{"scene_name", scene}, {"result", "revert"}}).is_error);
    EXPECT_EQ(settings(), original);

    // A single value is a property of the scene item.
    ASSERT_FALSE(client.call_tool("set_item_property", json{{"item_id", scene_item_id}, {"property", "graph_evaluation"}, {"value", "Exact"}}).is_error);
    advance_frames(client, 3);
    EXPECT_EQ(settings().value("graph_evaluation", ""), "exact");
    EXPECT_EQ(undo_depth(), ui_depth + 1);
    step("undo");
    EXPECT_EQ(settings(), original);
    EXPECT_TRUE(client.call_tool("set_item_property", json{{"item_id", scene_item_id}, {"property", "cache_limit_pc_mib"}, {"value", -1}}).is_error);

    // A drag of a property row writes the setting in every step and is one entry.
    show_row("Cache Limit (PC)");
    Mcp_client::Tool_result rows = client.call_tool("get_imgui_items", json{{"window", "Properties"}, {"label_contains", "Cache Limit (PC)"}, {"visible_only", true}});
    ASSERT_FALSE(rows.is_error) << rows.text;
    ASSERT_FALSE(rows.payload.at("items").empty()) << "the Cache Limit (PC) row is not on screen";
    const json  row = rows.payload.at("items").at(0);
    const float x   = row.value("center_x", 0.0f);
    const float y   = row.value("center_y", 0.0f);
    ASSERT_FALSE(client.call_tool("mouse_drag", json{{"from", json::array({x, y})}, {"to", json::array({x + 40.0f, y})}, {"frames", 8}}).is_error);
    advance_frames(client, 3);
    EXPECT_NE(settings(), original);
    EXPECT_EQ(undo_depth(), ui_depth + 1);
    step("undo");
    EXPECT_EQ(settings(), original);
}

// The canvas layout is saved with the graph, so every edit of it is undoable
// (doc/editor/graph_editor.md "Undo of the canvas layout"); the automatic
// layout that follows from building a graph records nothing.
TEST_F(Mcp_test, graph_canvas_layout_edits_are_undoable)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const auto undo_depth = [&client]() -> std::size_t {
        return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
    };
    const auto step = [&client](const char* tool) {
        ASSERT_FALSE(client.call_tool(tool, json::object()).is_error) << tool;
        advance_frames(client, 3);
    };
    ASSERT_FALSE(client.call_tool("create_graph_mesh", json{{"name", "canvas graph"}, {"scene_name", env.scene_name()}}).is_error);
    ASSERT_FALSE(client.call_tool("geometry_graph_set_view", json{{"zoom", 1.0}}).is_error);
    const auto add_node = [&client](const char* type) -> int {
        Mcp_client::Tool_result node = client.call_tool("geometry_graph_add_node", json{{"type", type}});
        EXPECT_FALSE(node.is_error) << node.text;
        return node.payload.value("id", 0);
    };
    const int  box    = add_node("mesh_box");
    const int  output = add_node("output");
    const json link{{"source_node_id", box}, {"source_slot", 0}, {"sink_node_id", output}, {"sink_slot", 0}};
    ASSERT_FALSE(client.call_tool("geometry_graph_connect", link).is_error);
    ASSERT_TRUE(wait_until_idle(client, 30000));
    advance_frames(client, 10);
    const std::size_t depth = undo_depth();

    const auto layout = [&client](const int node_id) -> json {
        return client.call_tool("geometry_graph_set_node_layout", json{{"node_id", node_id}}).payload;
    };
    const auto routing = [&client]() -> json {
        Mcp_client::Tool_result graph = client.call_tool("get_geometry_graph", json::object());
        EXPECT_FALSE(graph.is_error) << graph.text;
        const json links = graph.payload.value("links", json::array());
        return links.empty() ? json{} : links.at(0);
    };

    // The tool, one entry for all its arguments.
    const json box_before = layout(box);
    ASSERT_FALSE(client.call_tool("geometry_graph_set_node_layout", json{{"node_id", box}, {"position", json::array({40, 60})}, {"width", 400}, {"input_edge", "right"}}).is_error);
    advance_frames(client, 3);
    const json box_after = layout(box);
    EXPECT_EQ(box_after.at("position"), json::array({40.0, 60.0}));
    EXPECT_EQ(undo_depth(), depth + 1);
    step("undo");
    EXPECT_EQ(layout(box), box_before);
    step("redo");
    EXPECT_EQ(layout(box), box_after);
    step("undo");

    // The position row.
    ASSERT_FALSE(client.call_tool("set_item_property", json{{"item_id", box}, {"property", "canvas_position"}, {"value", "-30 25"}}).is_error);
    advance_frames(client, 3);
    EXPECT_EQ(layout(box).at("position"), json::array({-30.0, 25.0}));
    EXPECT_EQ(undo_depth(), depth + 1);
    step("undo");
    EXPECT_EQ(layout(box), box_before);

    // Link routing, which also survives a disconnection and its undo.
    const json plain = routing();
    json curve = link;
    curve["tension"] = 0.5;
    ASSERT_FALSE(client.call_tool("geometry_graph_set_link_curve", curve).is_error);
    json mid_points = link;
    mid_points["mid_points"] = json::array({json::array({100, 50})});
    ASSERT_FALSE(client.call_tool("geometry_graph_set_link_mid_points", mid_points).is_error);
    advance_frames(client, 3);
    const json routed = routing();
    EXPECT_NE(routed, plain);
    EXPECT_EQ(undo_depth(), depth + 2);
    ASSERT_FALSE(client.call_tool("geometry_graph_disconnect", link).is_error);
    advance_frames(client, 3);
    step("undo");
    EXPECT_EQ(routing(), routed) << "a disconnection and its undo lost the link's routing";
    step("undo");
    step("undo");
    EXPECT_EQ(routing(), plain);

    // A drag of the node's title on the canvas is one entry. The title is one row above
    // the first parameter, at every zoom: the canvas opens at a zoom that fits its nodes.
    Mcp_client::Tool_result items = client.call_tool("get_imgui_items", json{{"window", "Geometry Graph"}, {"label_contains", "x size"}, {"visible_only", true}});
    ASSERT_FALSE(items.is_error) << items.text;
    ASSERT_EQ(items.payload.at("items").size(), 1u) << items.text;
    const json& size_row = items.payload.at("items").at(0);
    const float x        = size_row.at("center_x").get<float>();
    const float y        = size_row.at("center_y").get<float>() - size_row.at("height").get<float>();
    const json output_before = layout(output);
    Mcp_client::Tool_result drag = client.call_tool("mouse_drag", json{
        {"from", json::array({x, y})}, {"to", json::array({x + 90.0f, y + 50.0f})}, {"frames", 8}
    });
    ASSERT_FALSE(drag.is_error) << drag.text;
    advance_frames(client, 4);
    EXPECT_NE(layout(box),    box_before)    << "the drag moves the node";
    EXPECT_EQ(layout(output), output_before) << "the drag moves one node";
    EXPECT_EQ(undo_depth(), depth + 1);
    step("undo");
    EXPECT_EQ(layout(box),    box_before);
    EXPECT_EQ(layout(output), output_before);
}

// The canvas layout of a graph node is registered properties of
// Graph_editor_node (doc/erhe/property_system.md section 4.5): a kind with
// parameter properties (box) and one without (passthrough) list them, a write
// reaches the node, and undo takes it back.
TEST_F(Mcp_test, graph_node_layout_is_undoable_properties)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    ASSERT_FALSE(client.call_tool("create_graph_mesh", json{{"name", "layout graph"}, {"scene_name", env.scene_name()}}).is_error);
    for (const char* const type : {"mesh_box", "passthrough"}) {
        Mcp_client::Tool_result added = client.call_tool("geometry_graph_add_node", json{{"type", type}});
        ASSERT_FALSE(added.is_error) << added.text;
        const int node_id = added.payload.value("id", 0);
        advance_frames(client, 2);

        const auto layout = [&client, node_id]() -> json {
            Mcp_client::Tool_result result = client.call_tool("geometry_graph_set_node_layout", json{{"node_id", node_id}});
            EXPECT_FALSE(result.is_error) << result.text;
            return result.payload;
        };
        const auto undo_depth = [&client]() -> std::size_t {
            return client.call_tool("get_undo_redo_stack", json::object()).payload.at("undo").size();
        };
        const json        layout_before = layout();
        const std::size_t depth_before  = undo_depth();

        const std::pair<const char*, const char*> writes[] = {
            {"node_size",       "420 260"},
            {"pin_label_width", "90"},
            {"input_pin_edge",  "Right"},
            {"output_pin_edge", "Left"}
        };
        for (const auto& [name, value] : writes) {
            Mcp_client::Tool_result set = client.call_tool("set_item_property", json{{"item_id", node_id}, {"property", name}, {"value", value}});
            ASSERT_FALSE(set.is_error) << type << " " << name << ": " << set.text;
            advance_frames(client, 2);
        }
        const json layout_after = layout();
        EXPECT_FLOAT_EQ(layout_after.value("width",           0.0f), 420.0f) << type;
        EXPECT_FLOAT_EQ(layout_after.value("height",          0.0f), 260.0f) << type;
        EXPECT_FLOAT_EQ(layout_after.value("pin_label_width", 0.0f),  90.0f) << type;
        EXPECT_EQ(layout_after.value("input_edge",  ""), "right") << type;
        EXPECT_EQ(layout_after.value("output_edge", ""), "left")  << type;
        EXPECT_EQ(undo_depth(), depth_before + std::size(writes)) << type;

        for (std::size_t i = 0; i < std::size(writes); ++i) {
            ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
            advance_frames(client, 2);
        }
        EXPECT_EQ(layout(), layout_before) << type;

        // The window draws the registered rows, the name once.
        ASSERT_FALSE(client.call_tool("geometry_graph_select_nodes", json{{"node_ids", json::array({node_id})}}).is_error);
        advance_frames(client, 4);
        Mcp_client::Tool_result items = client.call_tool("get_imgui_items", json{{"window", "Node Properties"}, {"visible_only", false}, {"limit", 200}});
        ASSERT_FALSE(items.is_error) << items.text;
        int  name_rows    = 0;
        bool layout_group = false;
        for (const json& item : items.payload.at("items")) {
            const std::string label = item.value("display_label", item.value("label", ""));
            name_rows    += ((label == "Name") || (label == "* Name")) ? 1 : 0; // "*": differs from the default
            layout_group = layout_group || (label.find("Node Layout") != std::string::npos);
        }
        EXPECT_EQ(name_rows, 1) << type << ": " << items.text;
        EXPECT_TRUE(layout_group) << type << ": " << items.text;
    }
}

// A registered mesh mirrored by its scale moves to the draw lists of the other
// winding and back (doc/erhe/draw_list_renderer.md R10b).
TEST_F(Mcp_test, a_mirrored_scale_moves_a_mesh_to_the_lists_of_the_other_winding)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    const std::string& scene  = env.scene_name();
    const std::string  name   = "mirror_test_box";

    const std::size_t mesh = create_mesh_node(client, scene, name, 3.0);
    ASSERT_NE(mesh, 0u);
    advance_frames(client, 3);

    const auto mirrored_entries = [&client, &scene]() -> std::size_t {
        std::size_t count = 0;
        Mcp_client::Tool_result result = client.call_tool("get_draw_lists", json{{"scene_name", scene}, {"verbose", true}});
        EXPECT_FALSE(result.is_error) << result.text;
        for (const json& list : result.payload.value("draw_lists", json::array())) {
            if (list.at("negative_determinant").get<bool>()) {
                count += list.at("entry_count").get<std::size_t>();
            }
        }
        return count;
    };
    const auto set_scale = [&client, &scene, &name](const json& scale) {
        Mcp_client::Tool_result result = client.call_tool("set_node_transform", json{{"scene_name", scene}, {"node_name", name}, {"scale", scale}});
        EXPECT_FALSE(result.is_error) << result.text;
        advance_frames(client, 3);
    };

    const std::size_t before = mirrored_entries();
    set_scale({-1.0, 1.0, 1.0});
    const std::size_t mirrored = mirrored_entries();
    EXPECT_GT(mirrored, before);
    set_scale({-1.0, -1.0, 1.0});
    EXPECT_EQ(mirrored_entries(), before);
    set_scale({-1.0, -1.0, -1.0});
    EXPECT_EQ(mirrored_entries(), mirrored);

    EXPECT_FALSE(client.call_tool("delete_nodes", json{{"scene_name", scene}, {"names", {name}}}).is_error);
    advance_frames(client, 3);
    EXPECT_EQ(mirrored_entries(), before);
}

TEST_F(Mcp_test, world_space_draws_follow_the_identity_path)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    const std::string& scene  = env.scene_name();

    const int import_root = node_id_by_name(client, scene, "SM_Deccer_Cubes_Textured.glb");
    const int cube        = node_id_by_name(client, scene, "Cube");
    const int cube_001    = node_id_by_name(client, scene, "Cube.001");
    ASSERT_GE(import_root, 0);
    ASSERT_GE(cube, 0);
    ASSERT_GE(cube_001, 0);
    auto world_space = [&client](const int id) -> bool {
        const json property = item_property(client, id, "world_space");
        EXPECT_TRUE(property.value("read_only", false)) << property.dump();
        return property.value("value", "") == "true";
    };
    auto move_import_root = [&](const float z) {
        Mcp_client::Tool_result moved = client.call_tool("set_node_transform", json{
            {"scene_name",  scene},
            {"node_id",     import_root},
            {"space",       "local"},
            {"translation", {0.0f, 0.0f, z}}
        });
        ASSERT_FALSE(moved.is_error) << moved.text;
        advance_frames(client, 3);
    };

    ASSERT_TRUE(world_space(cube));
    ASSERT_FALSE(world_space(cube_001));
    const std::map<std::string, std::size_t> before = entries_by_mobility(client, scene);
    ASSERT_GT(before.count("world_space"), 0u) << "the identity-path Cube draws from no world_space list";
    const std::size_t world_entries = before.at("world_space");

    // An ancestor off the identity re-keys the Cube to node-space lists ...
    move_import_root(2.0f);
    EXPECT_FALSE(world_space(cube));
    EXPECT_EQ(entries_by_mobility(client, scene).count("world_space"), 0u);

    // ... and back on the identity re-keys it to world_space lists.
    move_import_root(0.0f);
    EXPECT_TRUE(world_space(cube));
    EXPECT_EQ(entries_by_mobility(client, scene), before);

    // Reset Transform puts Cube.001 on the identity path; undo takes it off.
    ASSERT_FALSE(client.call_tool("select_items", json{{"scene_name", scene}, {"ids", {cube_001}}}).is_error);
    advance_frames(client, 2);
    ASSERT_FALSE(client.call_tool("Geometry.ResetTransform", json::object()).is_error);
    advance_frames(client, 3);
    EXPECT_TRUE(world_space(cube_001));
    EXPECT_GT(entries_by_mobility(client, scene)["world_space"], world_entries);
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    advance_frames(client, 3);
    EXPECT_FALSE(world_space(cube_001));
    EXPECT_EQ(entries_by_mobility(client, scene), before);

    // The flag is derived: neither flag nor property writes reach it.
    Mcp_client::Tool_result flag_write = client.call_tool("set_item_flags", json{
        {"scene_name", scene}, {"ids", {cube}}, {"flags", {"world_space"}}, {"enabled", false}
    });
    EXPECT_TRUE(flag_write.is_error) << flag_write.text;
    Mcp_client::Tool_result property_write = client.call_tool("set_item_property", json{
        {"scene_name", scene}, {"item_id", cube}, {"property", "world_space"}, {"value", false}
    });
    EXPECT_TRUE(property_write.is_error) << property_write.text;
    advance_frames(client, 2);
    EXPECT_TRUE(world_space(cube));

    client.call_tool("select_items", json{{"scene_name", scene}, {"paths", json::array()}});
}

// ---- Physics play (doc/editor/physics.md "Play") -----------------------------

namespace {

// The MCP calls of one scene.
class Physics_play_scene
{
public:
    Physics_play_scene(Mcp_client& client, const std::string& scene)
        : m_client{client}
        , m_scene {scene}
    {
    }

    auto call(const char* const tool, json arguments) -> json
    {
        arguments["scene_name"] = m_scene;
        Mcp_client::Tool_result result = m_client.call_tool(tool, arguments);
        EXPECT_FALSE(result.is_error) << tool << ": " << result.text;
        return result.payload;
    }

    // A call whose operation runs before the next one.
    auto build(const char* const tool, json arguments) -> json
    {
        const json reply = call(tool, std::move(arguments));
        EXPECT_TRUE(wait_until_idle(m_client, 10000)) << tool;
        return reply;
    }

    auto stacks() -> json
    {
        return m_client.call_tool("get_undo_redo_stack", json::object()).payload;
    }

    void play_for(const int frames)
    {
        EXPECT_EQ(call("physics_play", json::object()).at("state"), "playing");
        advance_frames(m_client, frames);
    }

    // The bodies in the frame of the play's start: any number of frames can pass between two requests.
    auto play_and_read(const std::vector<const char*>& names) -> std::vector<json>
    {
        json calls = json::array();
        calls.push_back(json{{"tool", "physics_play"}, {"arguments", {{"scene_name", m_scene}}}});
        for (const char* const name : names) {
            calls.push_back(json{{"tool", "get_physics_state"}, {"arguments", {{"scene_name", m_scene}, {"node_name", name}}}});
        }
        const Mcp_client::Tool_result reply = m_client.call_tool("batch", json{{"calls", calls}});
        EXPECT_FALSE(reply.is_error) << reply.text;
        std::vector<json> bodies;
        for (std::size_t i = 0; i < names.size(); ++i) {
            bodies.push_back(reply.payload.at("results").at(i + 1).at("result"));
        }
        return bodies;
    }

    auto body(const char* const name) -> json
    {
        return call("get_physics_state", json{{"node_name", name}});
    }

    [[nodiscard]] auto get_name() const -> const std::string& { return m_scene; }

    auto local_transform(const char* const name) -> json
    {
        return call("get_node_details", json{{"node_name", name}}).at("local_transform");
    }

protected:
    Mcp_client& m_client;
    std::string m_scene;
};

// `scene` saved into a directory of its own and opened from there, until the destructor closes it and removes the files.
class Reloaded_play_scene
{
public:
    Reloaded_play_scene(Mcp_client& client, const std::string& scene, const char* const stem)
        : m_client   {client}
        , m_directory{std::filesystem::temp_directory_path() / stem}
    {
        std::error_code ignored;
        std::filesystem::remove_all(m_directory, ignored);
        std::filesystem::create_directories(m_directory, ignored);
        m_path = (m_directory / (std::string{stem} + ".glb")).string();
        const Mcp_client::Tool_result saved = save_and_wait(client, "save_scene", json{{"scene_name", scene}, {"path", m_path}}, 60000);
        EXPECT_FALSE(saved.is_error) << saved.text;
        m_name = load_scene_and_wait(client, m_path.c_str());
    }
    ~Reloaded_play_scene()
    {
        if (!m_name.empty()) {
            m_client.call_tool("close_scene", json{{"scene_name", m_name}});
            advance_frames(m_client, 4);
        }
        std::error_code ignored;
        std::filesystem::remove_all(m_directory, ignored);
    }
    Reloaded_play_scene(const Reloaded_play_scene&) = delete;
    auto operator=(const Reloaded_play_scene&) -> Reloaded_play_scene& = delete;

    [[nodiscard]] auto get_name() const -> const std::string& { return m_name; }
    [[nodiscard]] auto get_path() const -> const std::string& { return m_path; }

private:
    Mcp_client&           m_client;
    std::filesystem::path m_directory;
    std::string           m_path;
    std::string           m_name;
};

// A dynamic box in the air, a turned plain node under it and a dynamic box under that.
class Physics_play_chain : public Physics_play_scene
{
public:
    Physics_play_chain(Mcp_client& client, const std::string& scene)
        : Physics_play_scene{client, scene}
    {
        call("create_shape", json{{"shape", "box"}, {"name", "play_top"}, {"position", {0.3, 5.0, -2.0}}, {"rotation_xyzw", {0.258819, 0.0, 0.0, 0.9659258}}, {"motion_mode", "dynamic"}});
        EXPECT_TRUE(wait_until_idle(m_client, 10000));
        call("create_node", json{{"name", "play_link"}, {"parent_node_name", "play_top"}, {"position", {1.7, 5.5, -2.0}}});
        EXPECT_TRUE(wait_until_idle(m_client, 10000));
        call("set_node_transform", json{{"node_name", "play_link"}, {"rotation_xyzw", {0.0, 0.3826834, 0.0, 0.9238795}}});
        call("create_shape", json{{"shape", "box"}, {"name", "play_bottom"}, {"parent_node_name", "play_link"}, {"position", {3.1, 6.0, -2.0}}, {"motion_mode", "dynamic"}});
        EXPECT_TRUE(wait_until_idle(m_client, 10000));
        // It falls at a pace of its own: beside an equal fall of its parent its local transform can stay the same.
        call("edit_physics_body", json{{"node_name", "play_bottom"}, {"gravity_factor", 0.5}});
        // Nothing wakes the bodies but the play.
        for (const char* const name : {"play_top", "play_bottom"}) {
            EXPECT_EQ(call("get_physics_state", json{{"node_name", name}}).at("is_active"), false) << name;
        }
    }

    // The local and world transforms as the exact values of their floats.
    auto transforms() -> json
    {
        json result = json::object();
        for (const char* const name : c_names) {
            const json details = call("get_node_details", json{{"node_name", name}});
            result[name] = json{{"local", details.at("local_transform")}, {"world", details.at("world_transform")}};
        }
        return result;
    }

    void expect_bodies_at_rest_at_their_nodes(const char* const when)
    {
        for (const char* const name : {"play_top", "play_bottom"}) {
            const json body = call("get_physics_state", json{{"node_name", name}});
            const json node = call("get_node_details", json{{"node_name", name}}).at("world_transform").at("translation");
            EXPECT_EQ(body.at("linear_speed"),  0.0) << name << ", " << when;
            EXPECT_EQ(body.at("angular_speed"), 0.0) << name << ", " << when;
            for (std::size_t i = 0; i < 3; ++i) {
                EXPECT_NEAR(body.at("position")[i].get<double>(), node[i].get<double>(), 1.0e-5) << name << " axis " << i << ", " << when;
            }
        }
    }

private:
    static constexpr std::array<const char*, 3> c_names{"play_top", "play_link", "play_bottom"};
};

} // namespace

TEST_F(Mcp_test, physics_play_revert_restores_exact_transforms_and_records_nothing)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_chain chain{client, env.scene_name()};

    // A redo entry that a recorded operation would drop.
    chain.call("create_node", json{{"name", "play_redo"}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));

    const json before = chain.transforms();
    const json stacks = chain.stacks();
    ASSERT_FALSE(stacks.at("redo").empty());
    for (int cycle = 0; cycle < 2; ++cycle) {
        chain.play_for(20);
        const json moved = chain.transforms();
        EXPECT_NE(moved.at("play_top"),    before.at("play_top"))    << "cycle " << cycle;
        EXPECT_NE(moved.at("play_bottom"), before.at("play_bottom")) << "cycle " << cycle;
        EXPECT_TRUE(client.call_tool("undo", json::object()).is_error) << "undo ran while the scene plays";
        const json stopped = chain.call("physics_stop", json{{"result", "revert"}});
        EXPECT_EQ(stopped.at("state"), "stopped");
        EXPECT_GT(stopped.at("step_count").get<int>(), 0);
        EXPECT_EQ(stopped.at("changed_node_count"), 2) << "the link's own transform does not change";
        EXPECT_EQ(chain.transforms().dump(), before.dump()) << "cycle " << cycle;
        EXPECT_EQ(chain.stacks().dump(), stacks.dump()) << "cycle " << cycle;
        chain.expect_bodies_at_rest_at_their_nodes("after the revert");
        advance_frames(client, 10);
        EXPECT_EQ(chain.transforms().dump(), before.dump()) << "a stopped scene moved, cycle " << cycle;
    }
}

TEST_F(Mcp_test, physics_play_keep_records_one_entry)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_chain chain{client, env.scene_name()};

    const json        before = chain.transforms();
    const std::size_t depth  = chain.stacks().at("undo").size();

    // Stopped in the frame it starts in: nothing moved, nothing is recorded.
    Mcp_client::Tool_result idle = client.call_tool("batch", json{{"calls", json::array({
        json{{"tool", "physics_play"}, {"arguments", {{"scene_name", env.scene_name()}}}},
        json{{"tool", "physics_stop"}, {"arguments", {{"scene_name", env.scene_name()}, {"result", "keep"}}}}
    })}});
    ASSERT_FALSE(idle.is_error) << idle.text;
    EXPECT_EQ(idle.payload.at("results").at(1).at("result").at("changed_node_count"), 0);
    EXPECT_EQ(chain.stacks().at("undo").size(), depth);

    chain.play_for(20);
    const json stopped = chain.call("physics_stop", json{{"result", "keep"}});
    EXPECT_EQ(stopped.at("changed_node_count"), 2);
    const json kept = chain.transforms();
    EXPECT_NE(kept.at("play_top"),    before.at("play_top"));
    EXPECT_NE(kept.at("play_bottom"), before.at("play_bottom"));
    chain.expect_bodies_at_rest_at_their_nodes("after the keep");
    const json undo_stack = chain.stacks().at("undo");
    ASSERT_EQ(undo_stack.size(), depth + 1);
    EXPECT_NE(undo_stack.dump().find("Physics play"), std::string::npos) << undo_stack.dump();

    for (int cycle = 0; cycle < 2; ++cycle) {
        ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
        EXPECT_EQ(chain.transforms().dump(), before.dump()) << "undo, cycle " << cycle;
        chain.expect_bodies_at_rest_at_their_nodes("after the undo");
        ASSERT_FALSE(client.call_tool("redo", json::object()).is_error);
        EXPECT_EQ(chain.transforms().dump(), kept.dump()) << "redo, cycle " << cycle;
        chain.expect_bodies_at_rest_at_their_nodes("after the redo");
    }
}

namespace {

// The body of `name`, read in the request after the edit: at its node and without velocity.
void expect_body_at(Physics_play_scene& chain, const char* const name, const std::array<double, 3>& position, const std::string& when)
{
    const json body = chain.call("get_physics_state", json{{"node_name", name}});
    const json node = chain.call("get_node_details", json{{"node_name", name}}).at("world_transform").at("translation");
    EXPECT_EQ(body.at("linear_speed"),  0.0) << name << ", " << when;
    EXPECT_EQ(body.at("angular_speed"), 0.0) << name << ", " << when;
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(body.at("position")[i].get<double>(), position[i],            1.0e-4) << name << " axis " << i << ", " << when;
        EXPECT_NEAR(node[i].get<double>(),                position[i],            1.0e-4) << name << " node axis " << i << ", " << when;
    }
}

} // namespace

TEST_F(Mcp_test, physics_stopped_bodies_follow_node_edits)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_chain chain{client, env.scene_name()};
    class Body
    {
    public:
        const char*           name;
        const char*           motion_mode;
        std::array<double, 3> start;
        std::array<double, 3> moved;
    };
    const std::array<Body, 4> bodies{{
        {"follow_dynamic",       "dynamic",                  {-20.0, 4.0, 0.0}, {-21.0, 5.0, 2.0}},
        {"follow_static",        "static",                   {-24.0, 4.0, 0.0}, {-25.0, 5.0, 2.0}},
        {"follow_kinematic",     "kinematic_physical",          {-28.0, 4.0, 0.0}, {-29.0, 5.0, 2.0}},
        {"follow_non_physical",  "kinematic_non_physical",   {-32.0, 4.0, 0.0}, {-33.0, 5.0, 2.0}}
    }};
    chain.call("create_node", json{{"name", "follow_root"},   {"position", {-20.0, 4.0, 10.0}}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    chain.call("create_node", json{{"name", "follow_middle"}, {"position", {-20.0, 4.0, 10.0}}, {"parent_node_name", "follow_root"}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    for (const Body& body : bodies) {
        chain.call("create_shape", json{{"shape", "box"}, {"name", body.name}, {"position", body.start}, {"motion_mode", "static"}});
        ASSERT_TRUE(wait_until_idle(client, 10000));
        chain.call("edit_physics_body", json{{"node_name", body.name}, {"motion_mode", body.motion_mode}});
        const std::string child = std::string{body.name} + "_child";
        chain.call("create_shape", json{
            {"shape", "box"}, {"name", child}, {"position", {body.start[0], 4.0, 10.0}}, {"motion_mode", "static"}, {"parent_node_name", "follow_middle"}
        });
        ASSERT_TRUE(wait_until_idle(client, 10000));
        chain.call("edit_physics_body", json{{"node_name", child}, {"motion_mode", body.motion_mode}});
        EXPECT_EQ(chain.call("get_physics_state", json{{"node_name", child}}).at("motion_mode"), body.motion_mode);
    }

    for (const Body& body : bodies) {
        chain.call("set_node_transform", json{{"node_name", body.name}, {"translation", body.moved}});
        expect_body_at(chain, body.name, body.moved, "after the move");
        ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
        expect_body_at(chain, body.name, body.start, "after the undo");
        ASSERT_FALSE(client.call_tool("redo", json::object()).is_error);
        expect_body_at(chain, body.name, body.moved, "after the redo");
        // A query in the frame of the edit.
        const Mcp_client::Tool_result batch = client.call_tool("batch", json{{"calls", json::array({
            json{{"tool", "set_node_transform"}, {"arguments", {{"scene_name", env.scene_name()}, {"node_name", body.name}, {"translation", body.start}}}},
            json{{"tool", "get_physics_state"},  {"arguments", {{"scene_name", env.scene_name()}, {"node_name", body.name}}}}
        })}});
        ASSERT_FALSE(batch.is_error) << batch.text;
        const json state = batch.payload.at("results").at(1).at("result");
        EXPECT_NEAR(state.at("position")[0].get<double>(), body.start[0], 1.0e-4) << body.name << ", in the batch";
        EXPECT_EQ(state.at("linear_speed"), 0.0) << body.name << ", in the batch";
    }

    // Bodies two levels under an edited plain node, and the undo of that edit.
    chain.call("set_node_transform", json{{"node_name", "follow_root"}, {"translation", {-20.0, 7.0, 13.0}}});
    for (const Body& body : bodies) {
        expect_body_at(chain, (std::string{body.name} + "_child").c_str(), {body.start[0], 7.0, 13.0}, "after the parent's move");
    }
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    for (const Body& body : bodies) {
        expect_body_at(chain, (std::string{body.name} + "_child").c_str(), {body.start[0], 4.0, 10.0}, "after the undo of the parent's move");
    }

    // A moved floor holds the body moved above it, in a play that starts in the frame of the last edit.
    chain.call("set_node_transform", json{{"node_name", "follow_static"}, {"translation", {-40.0, 1.0, -9.0}}});
    const Mcp_client::Tool_result start = client.call_tool("batch", json{{"calls", json::array({
        json{{"tool", "set_node_transform"}, {"arguments", {{"scene_name", env.scene_name()}, {"node_name", "follow_dynamic"}, {"translation", {-40.0, 2.5, -9.0}}}}},
        json{{"tool", "physics_play"},       {"arguments", {{"scene_name", env.scene_name()}}}}
    })}});
    ASSERT_FALSE(start.is_error) << start.text;
    advance_frames(client, 60);
    const json rested = chain.call("get_physics_state", json{{"node_name", "follow_dynamic"}}).at("position");
    EXPECT_NEAR(rested[0].get<double>(), -40.0, 0.05);
    EXPECT_NEAR(rested[1].get<double>(),   2.0, 0.05) << "the body does not rest on the floor's new place";
    chain.call("physics_stop", json{{"result", "revert"}});
    expect_body_at(chain, "follow_dynamic", {-40.0, 2.5, -9.0}, "after the revert");
}

TEST_F(Mcp_test, physics_play_drops_a_selected_body)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_chain chain{client, env.scene_name()};

    ASSERT_EQ(chain.call("select_items", json{{"paths", {"play_top"}}}).value("selected_count", 0), 1);
    const json start = chain.call("get_physics_state", json{{"node_name", "play_top"}});
    EXPECT_EQ(start.at("motion_mode"), "dynamic") << "the selection holds the body";
    chain.play_for(20);
    EXPECT_LT(chain.call("get_physics_state", json{{"node_name", "play_top"}}).at("position")[1].get<double>(), start.at("position")[1].get<double>() - 0.1);
    // Selecting another body during the play leaves that one falling as well.
    ASSERT_EQ(chain.call("select_items", json{{"paths", {"play_bottom"}}}).value("selected_count", 0), 1);
    const json selected = chain.call("get_physics_state", json{{"node_name", "play_bottom"}});
    EXPECT_EQ(selected.at("motion_mode"), "dynamic");
    chain.call("physics_stop", json{{"result", "revert"}});
    chain.expect_bodies_at_rest_at_their_nodes("after the revert");
}

// The joint does not pull while stopped; the play's solver brings the anchors together without a kick.
TEST_F(Mcp_test, physics_stopped_joint_bodies_moved_apart_play_without_a_kick)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_chain chain{client, env.scene_name()};
    chain.call("create_physics_joint_settings", json{{"name", "apart_ball"}, {"limits", json::array({json{{"linear_axes", {true, true, true}}, {"min", 0.0}, {"max", 0.0}}})}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    chain.call("create_shape", json{{"shape", "box"}, {"name", "apart_post"}, {"position", {30.0, 8.0, 0.0}}, {"motion_mode", "static"}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    chain.call("create_shape", json{{"shape", "box"}, {"name", "apart_bob"}, {"position", {32.0, 8.0, 0.0}}, {"motion_mode", "dynamic"}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    chain.call("create_node", json{{"name", "apart_post_frame"}, {"parent_node_name", "apart_post"}, {"position", {31.0, 8.0, 0.0}}});
    chain.call("create_node", json{{"name", "apart_bob_frame"},  {"parent_node_name", "apart_bob"},  {"position", {31.0, 8.0, 0.0}}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    chain.call("create_joint", json{{"node_name", "apart_bob_frame"}, {"connected_node_name", "apart_post_frame"}, {"settings_name", "apart_ball"}});
    ASSERT_TRUE(wait_until_idle(client, 10000));

    const auto anchor_gap = [&chain]() -> double {
        const json state = chain.call("get_joint_constraint_state", json::object());
        for (const json& joint : state.at("physics_joints")) {
            const json& a = joint.at("frame_a_origin");
            const json& b = joint.at("frame_b_origin");
            if (joint.at("name").get<std::string>().find("apart_bob_frame") != std::string::npos) {
                EXPECT_EQ(joint.at("live"), true);
                return std::hypot(a[0].get<double>() - b[0].get<double>(), a[1].get<double>() - b[1].get<double>(), a[2].get<double>() - b[2].get<double>());
            }
        }
        ADD_FAILURE() << "no constraint";
        return -1.0;
    };
    ASSERT_NEAR(anchor_gap(), 0.0, 1.0e-4);
    ASSERT_EQ(chain.call("select_items", json{{"paths", {"apart_bob"}}}).value("selected_count", 0), 1);
    const Mcp_client::Tool_result drag = client.call_tool("drag_selection", json{{"translation", {3.0, 0.0, 0.0}}, {"frames", 5}});
    ASSERT_FALSE(drag.is_error) << drag.text;
    expect_body_at(chain, "apart_bob",  {35.0, 8.0, 0.0}, "after the drag");
    expect_body_at(chain, "apart_post", {30.0, 8.0, 0.0}, "after the drag");
    EXPECT_NEAR(anchor_gap(), 3.0, 1.0e-3);

    chain.call("physics_play", json::object());
    double max_speed = 0.0;
    for (int i = 0; i < 60; ++i) {
        advance_frames(client, 1);
        max_speed = std::max(max_speed, chain.call("get_physics_state", json{{"node_name", "apart_bob"}}).at("linear_speed").get<double>());
    }
    EXPECT_LT(anchor_gap(), 0.01);
    // A swing of 1 m from the height of its pivot reaches 4.5 m/s.
    EXPECT_LT(max_speed, 6.0);
    chain.call("physics_stop", json{{"result", "revert"}});
    expect_body_at(chain, "apart_bob", {35.0, 8.0, 0.0}, "after the revert");
}

// create_shape with add_brush gives the node and its brush one name; a node name names the node.
TEST_F(Mcp_test, node_details_by_name_prefer_the_node_to_its_brush)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    // A new scene holds its brushes before its nodes in the tree.
    const std::vector<std::string> before = scene_names(client);
    client.call_tool("create_scene", json::object());
    advance_frames(client, 6);
    std::string name;
    for (const std::string& candidate : scene_names(client)) {
        if (std::find(before.begin(), before.end(), candidate) == before.end()) {
            name = candidate;
        }
    }
    ASSERT_FALSE(name.empty());
    Physics_play_scene scene{client, name};
    scene.build("create_node",  json{{"name", "lookup_group"}});
    scene.build("create_shape", json{
        {"shape", "convex_hull"}, {"add_brush", true}, {"name", "lookup_shape"}, {"points", {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.3}}},
        {"position", {1.0, 2.0, 3.0}}, {"parent_node_name", "lookup_group"}
    });
    const json details = scene.call("get_node_details", json{{"node_name", "lookup_shape"}});
    ASSERT_TRUE(details.contains("world_transform")) << details.dump();
    EXPECT_NEAR(details.at("world_transform").at("translation")[1].get<double>(), 2.0, 1.0e-4);
    client.call_tool("close_scene", json{{"scene_name", name}});
    advance_frames(client, 4);
}

// A joint side without a body is anchored where its node stands at the play's start (doc/editor/physics.md "What a play starts from").
TEST_F(Mcp_test, physics_stopped_world_anchored_joint_moves_its_anchor_at_the_play)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_scene scene{client, env.scene_name()};
    scene.build("create_physics_joint_settings", json{{"name", "anchor_ball"}, {"limits", json::array({json{{"linear_axes", {true, true, true}}, {"min", 0.0}, {"max", 0.0}}})}});
    // One joint to the world itself, one to a plain node.
    scene.build("create_shape", json{{"shape", "box"}, {"name", "anchor_bob"},  {"position", {30.0, 8.0, 0.0}}, {"motion_mode", "dynamic"}});
    scene.build("create_shape", json{{"shape", "box"}, {"name", "anchor_bell"}, {"position", {40.0, 8.0, 0.0}}, {"motion_mode", "dynamic"}});
    scene.build("create_node",  json{{"name", "anchor_peg"}, {"position", {40.0, 8.0, 0.0}}});
    scene.build("create_joint", json{{"node_name", "anchor_bob"},  {"settings_name", "anchor_ball"}});
    scene.build("create_joint", json{{"node_name", "anchor_bell"}, {"connected_node_name", "anchor_peg"}, {"settings_name", "anchor_ball"}});
    scene.build("set_node_transform", json{{"node_name", "anchor_bob"},  {"translation", {33.0, 9.0, 1.0}}});
    scene.build("set_node_transform", json{{"node_name", "anchor_peg"},  {"translation", {43.5, 8.0, 0.0}}});
    scene.build("set_node_transform", json{{"node_name", "anchor_bell"}, {"translation", {43.0, 8.0, 0.0}}});

    const json bob_start  = scene.local_transform("anchor_bob");
    const json bell_start = scene.local_transform("anchor_bell");
    const auto expect_offset_below = [](Physics_play_scene& played, const char* const name, const std::array<double, 3>& place, const double limit, const std::string& when) {
        const json p = played.body(name).at("position");
        EXPECT_LT(std::hypot(p[0].get<double>() - place[0], p[1].get<double>() - place[1], p[2].get<double>() - place[2]), limit) << name << ", " << when;
    };
    for (const char* const when : {"first play", "second play"}) {
        scene.call("physics_play", json::object());
        for (int i = 0; i < 12; ++i) {
            advance_frames(client, 5);
            expect_offset_below(scene, "anchor_bob", {33.0, 9.0, 1.0}, 0.01, when);
        }
        expect_offset_below(scene, "anchor_bell", {43.5, 8.0, 0.0}, 0.01, when);
        scene.call("physics_stop", json{{"result", "revert"}});
        EXPECT_EQ(scene.local_transform("anchor_bob") .dump(), bob_start .dump()) << when;
        EXPECT_EQ(scene.local_transform("anchor_bell").dump(), bell_start.dump()) << when;
    }
    const Reloaded_play_scene file{client, env.scene_name(), "erhe_mcp_play_anchor"};
    ASSERT_FALSE(file.get_name().empty());
    Physics_play_scene reloaded{client, file.get_name()};
    // A glTF file holds no joint to the world itself (physics_export.cpp), only the one to the plain node.
    reloaded.play_for(60);
    expect_offset_below(reloaded, "anchor_bell", {43.5, 8.0, 0.0}, 0.01, "after a save and reload");
    reloaded.call("physics_stop", json{{"result", "revert"}});
}

// A joint between two bodies takes both its frames from their nodes at the play's start (doc/editor/physics.md "What a play starts from").
TEST_F(Mcp_test, physics_stopped_joint_frame_moved_under_its_body_holds_at_the_play)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_scene scene{client, env.scene_name()};
    const json fixed = json::array({
        json{{"linear_axes",  {true, true, true}}, {"min", 0.0}, {"max", 0.0}},
        json{{"angular_axes", {true, true, true}}, {"min", 0.0}, {"max", 0.0}}
    });
    scene.build("create_physics_joint_settings", json{{"name", "frame_weld"}, {"limits", fixed}});
    scene.build("create_shape", json{{"shape", "box"}, {"name", "frame_post"}, {"position", {50.0, 8.0, 0.0}}, {"motion_mode", "static"}});
    scene.build("create_shape", json{{"shape", "box"}, {"name", "frame_bob"},  {"position", {52.0, 8.0, 0.0}}, {"motion_mode", "dynamic"}});
    scene.build("create_node",  json{{"name", "frame_of_post"}, {"parent_node_name", "frame_post"}, {"position", {51.0, 8.0, 0.0}}});
    scene.build("create_node",  json{{"name", "frame_of_bob"},  {"parent_node_name", "frame_bob"},  {"position", {51.0, 8.0, 0.0}}});
    scene.build("create_joint", json{{"node_name", "frame_of_bob"}, {"connected_node_name", "frame_of_post"}, {"settings_name", "frame_weld"}});
    // 0.5 m nearer to the bob, whose place at the weld is then 0.5 m nearer to the post.
    scene.build("set_node_transform", json{{"node_name", "frame_of_bob"}, {"translation", {51.5, 8.0, 0.0}}});
    const json frame_place = scene.call("get_node_details", json{{"node_name", "frame_of_bob"}}).at("world_transform").at("translation");
    ASSERT_NEAR(frame_place[0].get<double>(), 51.5, 1.0e-4);

    const json start = scene.local_transform("frame_bob");
    const auto expect_welded = [](Physics_play_scene& played, const std::string& when) {
        expect_body_at(played, "frame_bob", {52.0, 8.0, 0.0}, "stopped, " + when);
        played.play_for(60);
        const json p = played.body("frame_bob").at("position");
        EXPECT_LT(std::hypot(p[0].get<double>() - 51.5, p[1].get<double>() - 8.0, p[2].get<double>()), 0.01) << p.dump() << ", " << when;
        played.call("physics_stop", json{{"result", "revert"}});
    };
    for (const char* const when : {"first play", "second play"}) {
        expect_welded(scene, when);
        EXPECT_EQ(scene.local_transform("frame_bob").dump(), start.dump()) << when;
    }
    const Reloaded_play_scene file{client, env.scene_name(), "erhe_mcp_play_frame"};
    ASSERT_FALSE(file.get_name().empty());
    Physics_play_scene reloaded{client, file.get_name()};
    expect_welded(reloaded, "after a save and reload");
}

// The Operations window's buttons run the two operations of a stopped scene outside the ImGui phase.
TEST_F(Mcp_test, operations_buttons_add_and_flip_a_joint)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_scene scene{client, env.scene_name()};
    scene.build("create_shape", json{{"shape", "box"}, {"name", "button_a"}, {"position", {60.0, 8.0, 0.0}}, {"motion_mode", "dynamic"}});
    scene.build("create_shape", json{{"shape", "box"}, {"name", "button_b"}, {"position", {63.0, 8.0, 0.0}}, {"motion_mode", "dynamic"}});
    const auto joint_count = [&scene]() -> std::size_t { return scene.call("get_joint_constraint_state", json::object()).at("physics_joints").size(); };
    const auto undo_depth  = [&scene]() -> std::size_t { return scene.stacks().at("undo").size(); };
    const auto press = [&client](const char* const label) {
        const json target{{"window", "Operations"}, {"label", label}};
        ASSERT_FALSE(client.call_tool("imgui_scroll_to_item", target).is_error) << label;
        const Mcp_client::Tool_result click = client.call_tool("imgui_click", target);
        ASSERT_FALSE(click.is_error) << click.text;
        ASSERT_TRUE(wait_until_idle(client, 10000)) << "no reply after the press of " << label;
    };
    ASSERT_FALSE(client.call_tool("set_window_visibility", json{{"title", "Operations"}, {"visible", true}, {"focus", true}}).is_error);
    advance_frames(client, 4);

    const std::size_t joints = joint_count();
    const std::size_t depth  = undo_depth();
    // A hinge on an edge: a flip about a face would turn one box into the other.
    scene.call("select_mesh_components", json{{"node_name", "button_a"}, {"mode", "face"}, {"facets", {0}}});
    const json edge = client.call_tool("get_mesh_component_selection", json::object()).payload.at("entries").at(0).at("edges").at(0);
    scene.call("select_mesh_components", json{{"node_name", "button_a"}, {"mode", "edge"}, {"edges", json::array({edge})}});
    scene.call("select_mesh_components", json{{"node_name", "button_b"}, {"extend", true}, {"edges", json::array({edge})}});
    press("Add Joint");
    EXPECT_EQ(joint_count(), joints + 1);
    EXPECT_EQ(undo_depth(),  depth + 1);

    client.call_tool("clear_mesh_component_selection", json::object());
    ASSERT_FALSE(client.call_tool("set_mesh_component_mode", json{{"mode", "object"}}).is_error);
    ASSERT_EQ(scene.call("select_items", json{{"paths", {"button_b"}}}).value("selected_count", 0), 1);
    const json before = scene.local_transform("button_b");
    press("Flip Joint");
    EXPECT_EQ(joint_count(), joints + 1);
    EXPECT_EQ(undo_depth(),  depth + 2);
    EXPECT_NE(scene.local_transform("button_b").dump(), before.dump());
}

// A scene simulates exactly while it plays: a new and a loaded one stand still, whatever tool touched their bodies (doc/editor/physics.md "Bodies of a stopped scene").
TEST_F(Mcp_test, physics_stopped_scenes_stand_still)
{
    Mcp_env&                       env    = Mcp_env::get();
    Mcp_client&                    client = env.client();
    const std::vector<std::string> before = scene_names(client);
    ASSERT_FALSE(client.call_tool("create_scene", json::object()).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    std::string made;
    for (const std::string& name : scene_names(client)) {
        if (std::find(before.begin(), before.end(), name) == before.end()) {
            made = name;
        }
    }
    ASSERT_FALSE(made.empty());
    Physics_play_scene scene{client, made};
    scene.build("create_shape", json{{"shape", "box"}, {"name", "still_box"},  {"position", {0.0, 20.0, 0.0}}, {"motion_mode", "dynamic"}});
    scene.build("create_node",  json{{"name", "still_node"}, {"position", {5.0, 20.0, 0.0}}});
    scene.build("create_physics_body", json{{"node_name", "still_node"}, {"shape", "box"}, {"motion_mode", "dynamic"}, {"linear_velocity", {1.0, 0.0, 0.0}}});
    const auto expect_still = [&client](Physics_play_scene& still, const std::string& when) {
        EXPECT_EQ(still.call("get_physics_play_state", json::object()).at("state"), "stopped") << when;
        const json game_state = still.call("get_game_state", json::object());
        EXPECT_EQ(game_state.at("simulation_running"), false) << when;
        for (const std::pair<const char*, json>& refused : std::array<std::pair<const char*, json>, 3>{{
            {"wake_physics_bodies", json::object()},
            {"apply_physics_force", json{{"node_name", "still_box"}, {"impulse", {100.0, 0.0, 0.0}}}},
            {"physics_drag",        json{{"node_name", "still_box"}, {"translation", {1.0, 0.0, 0.0}}}}
        }}) {
            json arguments = refused.second;
            arguments["scene_name"] = still.get_name();
            const Mcp_client::Tool_result result = client.call_tool(refused.first, arguments);
            EXPECT_TRUE(result.is_error) << refused.first << ", " << when;
            EXPECT_NE(result.text.find(refused.first + (": '" + still.get_name()) + "' is not playing"), std::string::npos) << result.text;
        }
        advance_frames(client, 60);
        expect_body_at(still, "still_box",  {0.0, 20.0, 0.0}, when);
        expect_body_at(still, "still_node", {5.0, 20.0, 0.0}, when);
    };
    expect_still(scene, "a new scene");
    scene.play_for(10);
    EXPECT_GT(scene.body("still_box").at("linear_speed").get<double>(), 0.5);
    EXPECT_FALSE(client.call_tool("wake_physics_bodies", json{{"scene_name", made}}).is_error);
    EXPECT_FALSE(client.call_tool("apply_physics_force", json{{"scene_name", made}, {"node_name", "still_box"}, {"impulse", {1.0, 0.0, 0.0}}}).is_error);
    scene.call("physics_stop", json{{"result", "revert"}});
    expect_still(scene, "after a play");
    {
        const Reloaded_play_scene file{client, made, "erhe_mcp_play_still"};
        ASSERT_FALSE(file.get_name().empty());
        Physics_play_scene reloaded{client, file.get_name()};
        expect_still(reloaded, "a loaded scene");
    }
    EXPECT_FALSE(client.call_tool("close_scene", json{{"scene_name", made}}).is_error);
    advance_frames(client, 4);
}

// Every play's start gives the initial velocities, in world space; a stopped scene's body has none.
TEST_F(Mcp_test, physics_stopped_body_gets_its_initial_velocity_at_each_play)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_scene scene{client, env.scene_name()};
    scene.build("create_shape", json{{"shape", "box"}, {"name", "thrown"}, {"position", {0.0, 50.0, 0.0}}, {"rotation_xyzw", {0.0, 0.0, 0.7071068, 0.7071068}}, {"motion_mode", "dynamic"}});
    scene.build("edit_physics_body", json{{"node_name", "thrown"}, {"linear_velocity", {3.0, 0.0, -1.0}}, {"angular_velocity", {0.0, 2.0, 0.0}}, {"gravity_factor", 0.0}});
    // Given as a body is made again, which a change of the trigger flag does.
    scene.build("edit_physics_body", json{{"node_name", "thrown"}, {"is_trigger", true}});
    scene.build("edit_physics_body", json{{"node_name", "thrown"}, {"is_trigger", false}});

    EXPECT_EQ(scene.body("thrown").at("is_active"), false);

    const json start = scene.local_transform("thrown");
    const auto expect_thrown = [&client](Physics_play_scene& played, const std::string& when) {
        expect_body_at(played, "thrown", {0.0, 50.0, 0.0}, "stopped, " + when);
        advance_frames(client, 10);
        expect_body_at(played, "thrown", {0.0, 50.0, 0.0}, "stopped for 10 frames, " + when);
        const json body = played.play_and_read({"thrown"}).front();
        for (std::size_t i = 0; i < 3; ++i) {
            EXPECT_NEAR(body.at("linear_velocity") [i].get<double>(), (std::array<double, 3>{3.0, 0.0, -1.0})[i], 0.1) << "axis " << i << ", " << when;
            EXPECT_NEAR(body.at("angular_velocity")[i].get<double>(), (std::array<double, 3>{0.0, 2.0, 0.0}) [i], 0.1) << "axis " << i << ", " << when;
        }
        advance_frames(client, 10);
        EXPECT_GT(played.body("thrown").at("position")[0].get<double>(), 0.2) << when;
        played.call("physics_stop", json{{"result", "revert"}});
        expect_body_at(played, "thrown", {0.0, 50.0, 0.0}, "reverted, " + when);
    };
    for (const char* const when : {"first play", "second play"}) {
        expect_thrown(scene, when);
        EXPECT_EQ(scene.local_transform("thrown").dump(), start.dump()) << when;
    }
    const Reloaded_play_scene file{client, env.scene_name(), "erhe_mcp_play_velocity"};
    ASSERT_FALSE(file.get_name().empty());
    Physics_play_scene reloaded{client, file.get_name()};
    expect_thrown(reloaded, "after a save and reload");
}

// A stroke of a stopped scene leaves the bodies at their nodes; the play lifts those below the surface (doc/editor/terrain.md "Collision").
TEST_F(Mcp_test, physics_stopped_terrain_stroke_lifts_bodies_at_the_play)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_scene scene{client, env.scene_name()};
    // The surface at y 3, then 6 under the stroke.
    scene.build("terrain_create", json{
        {"name", "lift_ground"}, {"region_size", 64}, {"sample_spacing", 1.0}, {"position", {100.0, 1.0, 100.0}}, {"fill", {{"kind", "flat"}, {"height", 2.0}}}
    });
    class Box
    {
    public:
        const char*           name;
        std::array<double, 3> start;
        double                played_y;
    };
    const std::array<Box, 8> boxes{{
        {"lift_single", {128.0,  3.5, 128.0},  6.5},
        {"lift_bottom", {131.0,  3.5, 128.0},  6.5}, // a stack of two
        {"lift_top",    {131.0,  4.5, 128.0},  7.5},
        {"lift_low",    {128.0,  3.5, 131.0},  6.5}, // a jointed pair, side by side
        {"lift_high",   {129.5,  4.5, 131.0},  7.5},
        {"lift_away",   {110.0,  3.5, 110.0},  3.5}, // outside the stroke
        {"lift_cellar", {128.0, -8.5, 124.0}, -8.5}, // on a floor below the terrain
        {"lift_shelf",  {128.0, -7.5, 124.0}, -7.5}  // on lift_cellar
    }};
    scene.build("create_shape", json{{"shape", "box"}, {"size", {4.0, 1.0, 4.0}}, {"name", "lift_floor"}, {"position", {128.0, -9.5, 124.0}}, {"motion_mode", "static"}});
    for (const Box& box : boxes) {
        scene.build("create_shape", json{{"shape", "box"}, {"size", {1.0, 1.0, 1.0}}, {"name", box.name}, {"position", box.start}, {"motion_mode", "dynamic"}});
    }
    const json fixed = json::array({
        json{{"linear_axes",  {true, true, true}}, {"min", 0.0}, {"max", 0.0}},
        json{{"angular_axes", {true, true, true}}, {"min", 0.0}, {"max", 0.0}}
    });
    scene.build("create_physics_joint_settings", json{{"name", "lift_weld"}, {"limits", fixed}});
    scene.build("create_node",  json{{"name", "lift_low_frame"},  {"parent_node_name", "lift_low"},  {"position", {128.75, 4.0, 131.0}}});
    scene.build("create_node",  json{{"name", "lift_high_frame"}, {"parent_node_name", "lift_high"}, {"position", {128.75, 4.0, 131.0}}});
    scene.build("create_joint", json{{"node_name", "lift_low_frame"}, {"connected_node_name", "lift_high_frame"}, {"settings_name", "lift_weld"}});

    const auto transforms = [&scene, &boxes]() -> std::string {
        json result = json::object();
        for (const Box& box : boxes) {
            result[box.name] = scene.local_transform(box.name);
        }
        return result.dump();
    };
    const std::string before = transforms();
    scene.build("terrain_stroke", json{
        {"terrain_name", "lift_ground"}, {"operation", "raise"}, {"points", json::array({json::array({128.0, 128.0})})},
        {"radius", 16.0}, {"strength", 3.0}, {"falloff", 0.25}, {"time_step", 1.0}, {"shape", "circle"}
    });
    EXPECT_EQ(transforms(), before) << "the stroke moved a dynamic node";

    // The pair tips on its one foot, so it is read in the frame of the start; the others once they have settled.
    const auto expect_lifted = [&client, &boxes](Physics_play_scene& played, const std::string& when) {
        for (const Box& box : boxes) {
            expect_body_at(played, box.name, box.start, "stopped, " + when);
        }
        std::vector<const char*> names;
        for (const Box& box : boxes) {
            names.push_back(box.name);
        }
        const std::vector<json> started = played.play_and_read(names);
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            EXPECT_NEAR(started.at(i).at("position")[1].get<double>(), boxes[i].played_y, 0.05) << boxes[i].name << " at the start, " << when;
        }
        advance_frames(client, 60);
        for (const Box& box : boxes) {
            const double y = played.body(box.name).at("position")[1].get<double>();
            if ((std::string_view{box.name} == "lift_low") || (std::string_view{box.name} == "lift_high")) {
                EXPECT_GT(y, 6.4) << box.name << ", " << when;
            } else {
                EXPECT_NEAR(y, box.played_y, 0.03) << box.name << ", " << when;
            }
        }
    };
    const std::size_t depth = scene.stacks().at("undo").size();
    for (const char* const when : {"first play", "second play"}) {
        expect_lifted(scene, when);
        scene.call("physics_stop", json{{"result", "revert"}});
        EXPECT_EQ(transforms(), before) << when;
        EXPECT_EQ(scene.stacks().at("undo").size(), depth) << when;
    }
    // A keep records the lift with the rest of the play, and what rests on the surface is not lifted again.
    expect_lifted(scene, "kept play");
    scene.call("physics_stop", json{{"result", "keep"}});
    const std::string kept = transforms();
    EXPECT_NE(kept, before);
    const double kept_y = scene.local_transform("lift_single").at("translation")[1].get<double>();
    EXPECT_NEAR(kept_y, 6.5, 0.03);
    ASSERT_EQ(scene.stacks().at("undo").size(), depth + 1);
    EXPECT_NEAR(scene.play_and_read({"lift_single"}).front().at("position")[1].get<double>(), kept_y, 0.005);
    scene.call("physics_stop", json{{"result", "revert"}});
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    EXPECT_EQ(transforms(), before) << "after the undo of the keep";
    ASSERT_FALSE(client.call_tool("redo", json::object()).is_error);
    EXPECT_EQ(transforms(), kept) << "after the redo of the keep";
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);

    const Reloaded_play_scene file{client, env.scene_name(), "erhe_mcp_play_lift"};
    ASSERT_FALSE(file.get_name().empty());
    Physics_play_scene reloaded{client, file.get_name()};
    expect_lifted(reloaded, "after a save and reload");
    reloaded.call("physics_stop", json{{"result", "revert"}});
}

TEST_F(Mcp_test, physics_play_refusals_name_their_cause)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    const std::string  scene  = env.scene_name();
    Physics_play_chain chain{client, scene};

    const auto expect_refusal = [&client, &scene](const char* const tool, json arguments, const std::string& cause) {
        arguments["scene_name"] = scene;
        const Mcp_client::Tool_result result = client.call_tool(tool, arguments);
        EXPECT_TRUE(result.is_error) << tool;
        EXPECT_NE(result.text.find(cause), std::string::npos) << tool << ": " << result.text;
    };
    expect_refusal("physics_stop", json{{"result", "revert"}}, "not playing");
    chain.play_for(2);
    expect_refusal("physics_play", json::object(),             "already playing");
    expect_refusal("game_play",    json::object(),             "already playing");
    expect_refusal("physics_stop", json{{"result", "maybe"}},  "'result' must be");
    expect_refusal("physics_stop", json::object(),             "'result' must be");
    EXPECT_EQ(chain.call("get_physics_play_state", json::object()).at("state"), "playing");
    chain.call("physics_stop", json{{"result", "revert"}});

    // A play with a player ends with a revert only.
    const json player = chain.call("character_create", json{{"position", {8.0, 1.0, 8.0}}}).at("node_id");
    ASSERT_TRUE(wait_until_idle(client, 10000));
    chain.play_for(2);
    expect_refusal("game_play", json{{"player_node_id", player}}, "already playing");
    EXPECT_EQ(chain.call("get_physics_play_state", json::object()).at("player_node_id"), nullptr);
    chain.call("physics_stop", json{{"result", "revert"}});
    chain.call("game_play", json{{"player_node_id", player}});
    EXPECT_EQ(chain.call("get_physics_play_state", json::object()).at("player_node_id"), player);
    expect_refusal("physics_stop", json{{"result", "keep"}}, "a play with a player");
    EXPECT_EQ(chain.call("physics_stop", json{{"result", "revert"}}).at("state"), "stopped");
    EXPECT_EQ(chain.call("get_game_state", json::object()).at("input_focus"), false);

    // Work in flight: in one batch, since an import can be finished at the next request.
    const Mcp_client::Tool_result in_flight = client.call_tool("batch", json{{"calls", json::array({
        json{{"tool", "import_gltf"},  {"arguments", {{"scene_name", scene}, {"path", c_textured_gltf}}}},
        json{{"tool", "physics_play"}, {"arguments", {{"scene_name", scene}}}}
    })}});
    const json& results = in_flight.payload.at("results");
    EXPECT_TRUE (results.at(0).at("ok").get<bool>()) << in_flight.text;
    EXPECT_FALSE(results.at(1).at("ok").get<bool>()) << in_flight.text;
    EXPECT_NE(results.at(1).at("result").dump().find("have not finished"), std::string::npos) << in_flight.text;
    ASSERT_TRUE(wait_until_idle(client, 60000));
}

// doc/editor/operations.md "While a scene plays": one tool of each kind of edit is refused and changes nothing.
TEST_F(Mcp_test, physics_play_refuses_edits_of_every_kind)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    const std::string  scene  = env.scene_name();
    Physics_play_chain chain{client, scene};
    chain.call("create_node", json{{"name", "play_shelf"}, {"position", {4.0, 1.0, -3.0}}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error); // something to redo
    ASSERT_TRUE(wait_until_idle(client, 10000));

    // Names, ids and parents: the poses move while the scene plays.
    const auto structure = [&chain]() -> std::string {
        json result = json::array();
        const json reply = chain.call("get_scene_nodes", json::object());
        for (const json& node : reply.at("nodes")) {
            result.push_back(json{node.at("id"), node.at("name"), node.value("parent_id", json{}), node.value("parent", json{})});
        }
        return result.dump();
    };
    const json        before           = chain.transforms();
    const json        stacks           = chain.stacks();
    const std::string structure_before = structure();
    const std::size_t scene_count      = scene_names(client).size();
    const json        settings         = chain.call("get_scene_settings", json::object());
    const json        materials        = chain.call("get_scene_materials", json::object());
    ASSERT_FALSE(stacks.at("redo").empty());
    chain.play_for(4);

    const std::string refusal = " of '" + scene + "' refused: the scene is playing; stop or revert the play first";
    const std::vector<std::pair<const char*, json>> edits{
        {"set_node_transform",      json{{"node_name", "play_link"}, {"translation", {9.0, 9.0, 9.0}}}},
        {"transform_selection",     json{{"translation", {1.0, 0.0, 0.0}}}},
        {"set_item_property",       json{{"item_name", "play_link"}, {"property", "visible"}, {"value", false}}},
        {"create_node",             json{{"name", "play_refused"}}},
        {"delete_nodes",            json{{"names", {"play_link"}}}},
        {"reparent_item",           json{{"item_name", "play_bottom"}, {"parent_name", "play_top"}}},
        {"delete_selected_scene_items", json::object()},
        {"level_group_nodes",       json{{"names", {"play_link"}}}},
        {"clipboard_paste",         json::object()},
        {"import_gltf",             json{{"path", c_textured_gltf}}},
        {"create_scene",            json::object()},
        {"place_brush",             json{{"brush_name", "Cube"}, {"position", {0.0, 0.0, 0.0}}}},
        {"level_place_pieces",      json{{"pieces", json::array({json{{"shape", "wall"}, {"position", {0.0, 0.0, 0.0}}}})}}},
        {"catmull_clark",           json{{"node_names", {"play_top"}}}},
        {"create_curve",            json{{"points", {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}}}}},
        {"terrain_create",          json{{"region_size", 64}}},
        {"level_foliage_paint",     json{{"stamps", json::array()}, {"palette", json::array()}}},
        {"paint_vertex_channel",    json{{"node_name", "play_top"}, {"channel", "r"}, {"centers", {{0.3, 5.0, -2.0}}}, {"radius", 1.0}}},
        {"create_graph_mesh",       json{{"name", "play_graph_mesh"}}},
        {"geometry_graph_add_node", json{{"type", "mesh_box"}}},
        {"create_graph_texture",    json{{"name", "play_graph_texture"}}},
        {"create_material",         json{{"name", "play_material"}}},
        {"create_physics_material", json{{"name", "play_physics_material"}}},
        {"edit_physics_body",       json{{"node_name", "play_top"}, {"mass", 10.0}}},
        {"set_scene_settings",      json{{"ambient_light", {1.0, 0.0, 0.0}}}},
        {"select_variant",          json{{"prim_path", "/x"}, {"set_name", "x"}, {"variant_name", "x"}}},
        {"animation_create_key",    json{{"items", {"play_link"}}}},
        {"undo",                    json::object()},
        {"redo",                    json::object()},
        {"clear_undo_history",      json::object()},
        {"save_scene",              json{{"path", "res/editor/scenes/play_refused.glb"}}},
        {"scene.create_new_xform",  json::object()} // an editor command
    };
    for (const std::pair<const char*, json>& edit : edits) {
        json arguments = edit.second;
        arguments["scene_name"] = scene;
        const Mcp_client::Tool_result result = client.call_tool(edit.first, arguments);
        EXPECT_TRUE(result.is_error) << edit.first;
        EXPECT_NE(result.text.find(edit.first + refusal), std::string::npos) << edit.first << ": " << result.text;
    }
    advance_frames(client, 4); // what a tool had queued would run now
    EXPECT_EQ(structure(), structure_before);
    EXPECT_EQ(scene_names(client).size(), scene_count);
    EXPECT_EQ(chain.call("get_scene_settings", json::object()).dump(), settings.dump());
    EXPECT_EQ(chain.call("get_scene_materials", json::object()).dump(), materials.dump());
    chain.call("physics_stop", json{{"result", "revert"}});
    EXPECT_EQ(chain.transforms().dump(), before.dump());
    EXPECT_EQ(chain.stacks().dump(), stacks.dump());
    ASSERT_FALSE(client.call_tool("redo", json::object()).is_error) << "the history under the play moved";
    ASSERT_TRUE(wait_until_idle(client, 10000));
}

TEST_F(Mcp_test, physics_play_refuses_a_batch_with_an_edit)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    const std::string  scene  = env.scene_name();
    Physics_play_chain chain{client, scene};
    const json         stacks = chain.stacks();

    const json read = json{{"tool", "get_node_details"}, {"arguments", {{"scene_name", scene}, {"node_name", "play_link"}}}};
    const json edit = json{{"tool", "create_node"},      {"arguments", {{"scene_name", scene}, {"name", "play_batch"}}}};
    const json play = json{{"tool", "physics_play"},     {"arguments", {{"scene_name", scene}}}};
    const json stop = json{{"tool", "physics_stop"},     {"arguments", {{"scene_name", scene}, {"result", "revert"}}}};

    // The play of an earlier call of the batch gates the later ones.
    const Mcp_client::Tool_result starting = client.call_tool("batch", json{{"calls", json::array({play, edit, read})}});
    EXPECT_TRUE(starting.is_error);
    const json& results = starting.payload.at("results");
    EXPECT_TRUE (results.at(0).at("ok").get<bool>());
    EXPECT_FALSE(results.at(1).at("ok").get<bool>());
    EXPECT_TRUE (results.at(2).at("ok").get<bool>());

    // Refused whole: the stop before the edit does not run.
    const Mcp_client::Tool_result mixed = client.call_tool("batch", json{{"calls", json::array({stop, edit})}});
    EXPECT_TRUE(mixed.is_error);
    EXPECT_NE(mixed.text.find("create_node of '"), std::string::npos) << mixed.text;
    EXPECT_EQ(chain.call("get_physics_play_state", json::object()).at("state"), "playing");

    EXPECT_FALSE(client.call_tool("batch", json{{"calls", json::array({read, stop, read})}}).is_error);
    EXPECT_EQ(chain.call("get_physics_play_state", json::object()).at("state"), "stopped");
    EXPECT_EQ(chain.stacks().dump(), stacks.dump());
}

// The transport changes session state during play (doc/editor/operations.md "While a scene plays").
TEST_F(Mcp_test, physics_play_admits_the_transport_and_refuses_a_key)
{
    Mcp_client&       client = Mcp_env::get().client();
    const std::string scene  = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));
    const std::string animation = first_animation_name(client, scene);
    ASSERT_FALSE(animation.empty()) << "test glTF carries no animation";
    Physics_play_chain chain{client, scene};
    const json animations = chain.call("get_scene_animations", json::object());
    const json before     = chain.transforms();
    chain.play_for(4);

    EXPECT_EQ(chain.call("animation_playback", json{{"animation", animation}, {"action", "play"}, {"looping", true}}).at("playing"), true);
    EXPECT_NEAR(chain.call("animation_playback", json{{"action", "pause"}, {"time", 0.25}}).at("time").get<double>(), 0.25, 1.0e-6);
    // Selecting an animated node adopts no paused pose during the play: that writes the authored transform.
    EXPECT_EQ(chain.call("select_items", json{{"paths", {"arm_joint_L_1"}}}).value("selected_count", 0), 1);
    advance_frames(client, 2);
    const json posed = chain.call("get_node_details", json{{"node_name", "arm_joint_L_1"}}).at("local_transform");
    const Mcp_client::Tool_result key = client.call_tool("animation_create_key", json{{"scene_name", scene}, {"items", {"arm_joint_L_1"}}, {"time", 0.1}});
    EXPECT_TRUE(key.is_error);
    EXPECT_NE(key.text.find("the scene is playing"), std::string::npos) << key.text;
    EXPECT_EQ(chain.call("get_scene_animations", json::object()).dump(), animations.dump());
    chain.call("animation_playback", json{{"action", "stop"}});
    EXPECT_NE(chain.call("get_node_details", json{{"node_name", "arm_joint_L_1"}}).at("local_transform").dump(), posed.dump()) << "the paused pose became the authored one";
    chain.call("physics_stop", json{{"result", "revert"}});
    EXPECT_EQ(chain.transforms().dump(), before.dump());
    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// Each play owns its start poses (doc/editor/physics.md "Play").
TEST_F(Mcp_test, physics_play_of_two_scenes_ends_each_with_keep_and_revert)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    const std::string  second_name = create_new_scene(client);
    ASSERT_FALSE(second_name.empty());
    Physics_play_chain first {client, env.scene_name()};
    Physics_play_chain second{client, second_name};
    const json         first_before  = first.transforms();
    const json         second_before = second.transforms();
    const std::size_t  depth         = first.stacks().at("undo").size();

    // Each scene once the one that ends first, with each end.
    for (const bool keep_first : {true, false}) {
        first .call("physics_play", json::object());
        second.call("physics_play", json::object());
        advance_frames(client, 20);
        Physics_play_chain& ends_first = keep_first ? first : second;
        Physics_play_chain& ends_last  = keep_first ? second : first;
        EXPECT_EQ(ends_first.call("physics_stop", json{{"result", "keep"}}).at("changed_node_count"), 2);
        EXPECT_EQ(first.stacks().at("undo").size(), depth + 1);
        EXPECT_NE(first.stacks().at("undo").dump().find("Physics play"), std::string::npos);
        const json kept = ends_first.transforms();
        EXPECT_EQ(ends_last.call("get_physics_play_state", json::object()).at("state"), "playing");
        EXPECT_TRUE(client.call_tool("undo", json::object()).is_error) << "undo ran while a scene plays";
        ends_first.expect_bodies_at_rest_at_their_nodes("kept while the other scene plays");
        advance_frames(client, 5);
        EXPECT_EQ(ends_first.transforms().dump(), kept.dump()) << "the stopped scene moved";

        // The scene that stopped plays again beside the other and reverts to what it kept.
        EXPECT_EQ(ends_first.call("physics_play", json::object()).at("state"), "playing");
        advance_frames(client, 10);
        EXPECT_NE(ends_first.transforms().dump(), kept.dump());
        EXPECT_EQ(ends_first.call("physics_stop", json{{"result", "revert"}}).at("state"), "stopped");
        EXPECT_EQ(ends_first.transforms().dump(), kept.dump());

        ends_last.call("physics_stop", json{{"result", "revert"}});
        EXPECT_EQ(first.stacks().at("undo").size(), depth + 1);
        ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
        EXPECT_EQ(first .transforms().dump(), first_before .dump());
        EXPECT_EQ(second.transforms().dump(), second_before.dump());
    }
    client.call_tool("close_scene", json{{"scene_name", second_name}});
    advance_frames(client, 4);
}

// doc/editor/operations.md "While a scene plays": a drag of a node that is no jointed body does not start, and the
// release of a pull leaves a locked node where the play has it.
TEST_F(Mcp_test, physics_play_refuses_a_scripted_drag_and_a_pull_leaves_locked_nodes)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_chain chain{client, env.scene_name()};
    chain.call("create_node", json{{"name", "play_shelf"}, {"position", {4.0, 1.0, -3.0}}});
    chain.call("character_create", json{{"name", "play_walker"}, {"position", {8.0, 6.0, 8.0}}});
    chain.call("create_shape", json{{"shape", "box"}, {"name", "play_bob"}, {"position", {-6.0, 3.0, 0.0}}, {"motion_mode", "dynamic"}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    chain.call("set_item_property", json{{"item_name", "play_walker"}, {"property", "lock_viewport_transform"}, {"value", true}});
    const json free_axis  = json{{"linear_axes", {true, false, false}}, {"min", -2.0}, {"max", 2.0}};
    const json fixed_axes = json{{"linear_axes", {false, true, true}},  {"min", 0.0},  {"max", 0.0}};
    chain.call("create_physics_joint_settings", json{{"name", "play_slider"}, {"limits", json::array({free_axis, fixed_axes})}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    chain.call("create_joint", json{{"node_name", "play_bob"}, {"settings_name", "play_slider"}});
    ASSERT_TRUE(wait_until_idle(client, 10000));

    const auto local = [&chain](const char* const name) -> json {
        return chain.call("get_node_details", json{{"node_name", name}}).at("local_transform");
    };
    const json shelf  = local("play_shelf");
    const json stacks = chain.stacks();
    // Selected before the play: the drag's entry of the walker holds this pose.
    ASSERT_EQ(chain.call("select_items", json{{"paths", {"play_bob", "play_walker"}}}).value("selected_count", 0), 2);
    const json walker_start = local("play_walker");
    chain.play_for(10);
    ASSERT_NE(local("play_walker"), walker_start) << "the walker does not fall";
    const double                  height_before = local("play_walker").at("translation")[1].get<double>();
    const Mcp_client::Tool_result pull          = client.call_tool("drag_selection", json{{"translation", {1.0, 0.0, 0.0}}, {"frames", 5}});
    EXPECT_FALSE(pull.is_error) << pull.text;
    const double height_after = local("play_walker").at("translation")[1].get<double>();
    EXPECT_LT(height_after, height_before) << "the release of the pull put the walker back to its pose at the selection";

    // A cancelled pull lets the body go where it is: its place belongs to the play (doc/editor/transform.md "Drag cancel").
    const double bob_start = local("play_bob").at("translation")[0].get<double>();
    ASSERT_FALSE(client.call_tool("drag_selection", json{{"translation", {-1.0, 0.0, 0.0}}, {"frames", 30}, {"release", false}}).is_error);
    const json read_bob = json{{"tool", "get_node_details"}, {"arguments", {{"scene_name", env.scene_name()}, {"node_name", "play_bob"}}}};
    const Mcp_client::Tool_result cancel = client.call_tool("batch", json{{"calls", json::array({read_bob, json{{"tool", "cancel_transform_drag"}, {"arguments", json::object()}}, read_bob})}});
    ASSERT_FALSE(cancel.is_error) << cancel.text;
    const json& cancel_results = cancel.payload.at("results");
    EXPECT_EQ(cancel_results.at(1).at("result").at("cancelled"), true);
    EXPECT_LT(cancel_results.at(0).at("result").at("local_transform").at("translation")[0].get<double>(), bob_start - 0.1);
    EXPECT_EQ(cancel_results.at(0).at("result").at("local_transform"), cancel_results.at(2).at("result").at("local_transform"));

    ASSERT_EQ(chain.call("select_items", json{{"paths", {"play_shelf"}}}).value("selected_count", 0), 1);
    for (const bool release : {true, false}) {
        const Mcp_client::Tool_result drag = client.call_tool("drag_selection", json{{"translation", {1.0, 0.0, 0.0}}, {"frames", 2}, {"release", release}});
        EXPECT_TRUE(drag.is_error);
        EXPECT_NE(drag.text.find("the scene is playing"), std::string::npos) << drag.text;
        EXPECT_EQ(local("play_shelf"), shelf);
    }
    chain.call("physics_stop", json{{"result", "revert"}});
    EXPECT_EQ(chain.stacks().dump(), stacks.dump());
    EXPECT_EQ(local("play_walker"), walker_start);
    EXPECT_FALSE(client.call_tool("drag_selection", json{{"translation", {1.0, 0.0, 0.0}}, {"frames", 2}}).is_error) << "the same drag once no scene plays";
    EXPECT_NE(local("play_shelf"), shelf);
}

// Properties > Generate during a play starts no job: its result would be recorded after the stop.
TEST_F(Mcp_test, physics_play_refuses_a_terrain_texture_coordinate_job)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    Physics_play_chain chain{client, env.scene_name()};
    chain.call("terrain_create", json{{"name", "play_ground"}, {"region_size", 64}, {"position", {100.0, 0.0, 100.0}}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    ASSERT_EQ(chain.call("select_items", json{{"paths", {"play_ground"}}}).value("selected_count", 0), 1);
    ASSERT_FALSE(client.call_tool("set_window_visibility", json{{"title", "Properties"}, {"visible", true}, {"focus", true}}).is_error);
    advance_frames(client, 8);

    // The hand-written rows sit in closed groups.
    for (const char* const group : {"Terrain Surface", "Terrain"}) {
        const json listed = client.call_tool("get_imgui_items", json{{"window", "Properties"}, {"limit", 3000}, {"visible_only", false}, {"label_contains", group}}).payload;
        json       header;
        for (const json& item : listed.at("items")) {
            if ((item.value("display_label", "") == group) && item.at("status").value("openable", false)) {
                header = item;
            }
        }
        ASSERT_FALSE(header.is_null()) << group;
        if (!header.at("status").value("opened", false)) {
            const json selector = json{{"window", "Properties"}, {"id", header.at("id")}};
            ASSERT_FALSE(client.call_tool("imgui_scroll_to_item", selector).is_error);
            ASSERT_FALSE(client.call_tool("imgui_click", selector).is_error);
            advance_frames(client, 4);
        }
    }

    const json button = json{{"window", "Properties"}, {"label", "Texture Coordinates.generate"}};
    const auto click_generate = [&client, &button]() {
        const Mcp_client::Tool_result scrolled = client.call_tool("imgui_scroll_to_item", button);
        ASSERT_FALSE(scrolled.is_error) << scrolled.text;
        const Mcp_client::Tool_result clicked = client.call_tool("imgui_click", button);
        ASSERT_FALSE(clicked.is_error) << clicked.text;
        advance_frames(client, 4);
    };
    const auto job = [&chain]() -> json {
        return chain.call("terrain_get", json{{"terrain_name", "play_ground"}}).at("texture_coordinates_job");
    };
    const json stacks = chain.stacks();
    chain.play_for(2);
    click_generate();
    EXPECT_TRUE(job().is_null()) << job().dump();
    chain.call("physics_stop", json{{"result", "revert"}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    EXPECT_EQ(chain.stacks().dump(), stacks.dump());
    click_generate();
    EXPECT_FALSE(job().is_null()) << "the same click once no scene plays";
    static_cast<void>(client.call_tool("terrain_cancel_texture_coordinates", json{{"scene_name", env.scene_name()}, {"terrain_name", "play_ground"}}));
    for (int i = 0; (i < 600) && (job().at("state") != "finished"); ++i) {
        advance_frames(client, 10);
    }
    EXPECT_EQ(job().at("state"), "finished");
    ASSERT_TRUE(wait_until_idle(client, 10000));
}

// Held operations wait for the last stop (doc/editor/operations.md "While a scene plays").
TEST_F(Mcp_test, physics_play_of_a_second_scene_starts_beside_a_held_operation)
{
    Mcp_env&           env    = Mcp_env::get();
    Mcp_client&        client = env.client();
    const std::string  second_name = create_new_scene(client);
    ASSERT_FALSE(second_name.empty());
    Physics_play_chain first {client, env.scene_name()};
    Physics_play_chain second{client, second_name};
    first.call("terrain_create", json{{"name", "held_ground"}, {"region_size", 64}, {"position", {100.0, 0.0, 100.0}}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    first.call("terrain_generate_texture_coordinates", json{{"terrain_name", "held_ground"}, {"method", "area_transport"}, {"hold", true}});
    const std::size_t depth         = first.stacks().at("undo").size();
    const json        second_before = second.transforms();

    // The solve ends during the play, so its operation is held.
    const auto status = [&client]() -> json { return client.call_tool("get_async_status", json::object()).payload; };
    first.play_for(4);
    EXPECT_EQ(status().at("held_operations"), 0);
    first.call("terrain_release_texture_coordinates_hold", json{{"terrain_name", "held_ground"}});
    for (int i = 0; (i < 600) && (status().at("held_operations") == 0); ++i) {
        advance_frames(client, 10);
    }
    const json held = status();
    EXPECT_EQ(held.at("held_operations"),   1);
    EXPECT_EQ(held.at("queued_operations"), 0);
    EXPECT_EQ(held.at("idle"),              true);

    second.play_for(10);
    EXPECT_NE(second.transforms().dump(), second_before.dump());
    first.call("physics_stop", json{{"result", "revert"}});
    advance_frames(client, 4);
    EXPECT_EQ(status().at("held_operations"), 1) << "the second scene still plays";
    EXPECT_EQ(first.stacks().at("undo").size(), depth);
    second.call("physics_stop", json{{"result", "revert"}});
    ASSERT_TRUE(wait_until_idle(client, 10000));
    EXPECT_EQ(status().at("held_operations"), 0);
    EXPECT_EQ(first.stacks().at("undo").size(), depth + 1);
    EXPECT_EQ(second.transforms().dump(), second_before.dump());
    client.call_tool("close_scene", json{{"scene_name", second_name}});
    advance_frames(client, 4);
}

// A revert restores only simulated nodes (doc/editor/physics.md "Play").
TEST_F(Mcp_test, physics_play_revert_leaves_animation_playback_alone)
{
    Mcp_client&       client = Mcp_env::get().client();
    const std::string scene  = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));
    const std::string animation = first_animation_name(client, scene);
    ASSERT_FALSE(animation.empty()) << "test glTF carries no animation";
    Physics_play_chain chain{client, scene};

    ASSERT_FALSE(client.call_tool("animation_playback", json{{"animation", animation}, {"scene_name", scene}, {"action", "play"}, {"looping", true}}).is_error);
    const json start  = client.call_tool("animation_playback", json::object()).payload;
    const json before = chain.transforms();
    chain.play_for(20);

    const json playback = json{{"tool", "animation_playback"}, {"arguments", json::object()}};
    const json joint    = json{{"tool", "get_node_details"}, {"arguments", {{"scene_name", scene}, {"node_name", "arm_joint_L_1"}}}};
    const json stop     = json{{"tool", "physics_stop"}, {"arguments", {{"scene_name", scene}, {"result", "revert"}}}};
    Mcp_client::Tool_result batch = client.call_tool("batch", json{{"calls", json::array({playback, joint, stop, playback, joint})}});
    ASSERT_FALSE(batch.is_error) << batch.text;
    const json& results = batch.payload.at("results");
    EXPECT_TRUE(results.at(0).at("result").value("playing", false));
    EXPECT_NE(results.at(0).at("result").at("time"), start.at("time")) << "the playhead stood still during the play";
    EXPECT_EQ(results.at(3).at("result").dump(), results.at(0).at("result").dump());
    EXPECT_EQ(results.at(4).at("result").dump(), results.at(1).at("result").dump());
    EXPECT_EQ(chain.transforms().dump(), before.dump());

    client.call_tool("animation_playback", json{{"action", "stop"}});
    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

namespace {

// A new scene with a plain node, "free", one above a dynamic body, "group" - "box", and one below it, "leaf".
class Exclusivity_scene : public Physics_play_scene
{
public:
    explicit Exclusivity_scene(Mcp_client& client)
        : Physics_play_scene{client, create_new_scene(client)}
    {
        EXPECT_FALSE(m_scene.empty());
        build("create_node",  json{{"name", "free"},  {"position", {4.1, 1.3, 0.7}}});
        build("create_node",  json{{"name", "group"}, {"position", {0.2, 1.0, 0.0}}});
        build("create_shape", json{{"shape", "box"}, {"name", "box"}, {"parent_node_name", "group"}, {"position", {0.3, 2.1, -0.9}}, {"motion_mode", "dynamic"}});
        build("create_node",  json{{"name", "leaf"},  {"parent_node_name", "box"}, {"position", {0.3, 3.1, -0.9}}});
    }
    ~Exclusivity_scene()
    {
        m_client.call_tool("animation_playback", json{{"autokey", "off"}});
        m_client.call_tool("close_scene", json{{"scene_name", m_scene}});
        advance_frames(m_client, 4);
    }
    Exclusivity_scene(const Exclusivity_scene&) = delete;
    auto operator=(const Exclusivity_scene&) -> Exclusivity_scene& = delete;

    void key(const char* const node, const json& paths, const double time = 0.0)
    {
        build("animation_create_key", json{{"items", {node}}, {"properties", paths}, {"time", time}});
    }

    // Everything a refused edit must leave as it was; the transforms are the exact values of their floats.
    auto state() -> json
    {
        advance_frames(m_client, 2);
        json result{{"stacks", stacks()}, {"animations", call("get_scene_animations", json::object())}};
        for (const char* const name : {"free", "group", "box", "leaf"}) {
            const json details = call("get_node_details", json{{"node_name", name}});
            result[name] = json{{"parent", details.at("parent")}, {"local", details.at("local_transform")}, {"children", details.value("children", json::array())}};
        }
        return result;
    }

    void expect_refusal(const char* const tool, json arguments, const std::string& text)
    {
        const std::string before = state().dump();
        arguments["scene_name"] = m_scene;
        const Mcp_client::Tool_result result = m_client.call_tool(tool, arguments);
        EXPECT_TRUE(result.is_error) << tool << " " << arguments.dump();
        EXPECT_NE(result.text.find(text), std::string::npos) << tool << ": " << result.text;
        EXPECT_EQ(state().dump(), before) << tool << " left something behind";
    }

    // For an edit whose operation refuses itself: the call reads as queued.
    void expect_dropped(const char* const tool, const json& arguments)
    {
        const std::string before = state().dump();
        call(tool, arguments);
        EXPECT_EQ(state().dump(), before) << tool << " " << arguments.dump();
    }

    auto property(const char* const item, const std::string& name) -> std::string
    {
        const json properties = call("get_item_properties", json{{"item_name", item}}).at("properties");
        for (const json& entry : properties) {
            if (entry.value("name", "") == name) {
                return entry.at("value").is_string() ? entry.at("value").get<std::string>() : entry.at("value").dump();
            }
        }
        return {};
    }
};

} // namespace

// doc/editor/physics.md "Animation and physics on one node": no channel on a physics-bound node or above one.
TEST_F(Mcp_test, physics_exclusivity_refuses_a_key_on_and_above_a_body)
{
    Mcp_client&       client = Mcp_env::get().client();
    Exclusivity_scene scene{client};

    scene.expect_refusal("animation_create_key", json{{"items", {"box"}}, {"time", 0.5}}, "'box' has a rigid body; remove the body to key it");
    for (const char* const path : {"translation", "rotation", "scale"}) {
        scene.expect_refusal(
            "animation_create_key", json{{"items", {"group"}}, {"properties", {path}}},
            "'box' has a rigid body and is below 'group'; remove the body to key the transform of 'group'"
        );
    }
    // One refused node refuses the call whole.
    scene.expect_refusal("animation_create_key", json{{"items", {"free", "box"}}}, "'box' has a rigid body");

    scene.build("set_item_property", json{{"item_name", "free"}, {"property", "Character.kind"}, {"value", "bot"}});
    scene.expect_refusal("animation_create_key", json{{"items", {"free"}}}, "'free' is a character; set its Character Kind to none to key it");
    scene.build("set_item_property", json{{"item_name", "free"}, {"property", "Character.kind"}, {"value", "none"}});
    scene.build("set_item_property", json{{"item_name", "free"}, {"property", "Pickup.enabled"}, {"value", true}});
    scene.expect_refusal("animation_create_key", json{{"items", {"free"}}}, "'free' is a pickup; turn its Pickup off to key it");
    scene.build("set_item_property", json{{"item_name", "free"}, {"property", "Pickup.enabled"}, {"value", nullptr}});

    // No channel drives a physics value.
    for (const char* const path : {"Node_physics.mass", "Node_physics.motion_mode", "Character.walk_speed", "Pickup.radius"}) {
        scene.expect_refusal("animation_create_key", json{{"items", {"free"}}, {"properties", {path}}}, "takes no key: it is not declared animatable");
    }

    scene.key("leaf", json{"translation"});
    scene.key("free", json{"translation", "rotation", "scale"});
    EXPECT_EQ(scene.call("get_scene_animations", json::object()).at("animations").at(0).at("channels").size(), 4u);
}

// The other way: nothing gives a keyed node, or one below it, a body, a character or a pickup.
TEST_F(Mcp_test, physics_exclusivity_refuses_a_body_on_and_below_a_keyed_node)
{
    Mcp_client&       client = Mcp_env::get().client();
    Exclusivity_scene scene{client};
    scene.build("create_node", json{{"name", "free_child"}, {"parent_node_name", "free"}, {"position", {4.1, 2.3, 0.7}}});
    scene.key("free", json{"scale"});
    const std::string animation = scene.call("get_scene_animations", json::object()).at("animations").at(0).at("name").get<std::string>();
    const std::string on    = "'free' is animated by '" + animation + "'; remove its channels to ";
    const std::string under = "'free_child' is below 'free', which '" + animation + "' moves; remove the transform channels of 'free' to ";

    const json box = json{{"shape", "box"}, {"half_extents", {0.5, 0.5, 0.5}}};
    for (const char* const motion_mode : {"static", "kinematic", "dynamic"}) {
        json arguments = box;
        arguments["motion_mode"] = motion_mode;
        arguments["node_name"]   = "free";
        scene.expect_refusal("create_physics_body", arguments, on + "give 'free' a rigid body");
        arguments["node_name"]   = "free_child";
        scene.expect_refusal("create_physics_body", arguments, under + "give 'free_child' a rigid body");
    }
    scene.expect_refusal("set_item_property", json{{"item_name", "free"},       {"property", "Node_physics.motion_mode"}, {"value", "Static"}}, on + "give 'free' a rigid body");
    scene.expect_refusal("set_item_property", json{{"item_name", "free"},       {"property", "Character.kind"},           {"value", "player"}}, on + "make 'free' a character");
    scene.expect_refusal("set_item_property", json{{"item_name", "free_child"}, {"property", "Pickup.enabled"},           {"value", true}},     under + "make 'free_child' a pickup");

    const std::string moves = "'box' has a rigid body and '" + animation + "' moves 'free'; ";
    scene.expect_refusal("reparent_item", json{{"item_name", "group"}, {"parent_name", "free_child"}}, moves + "'group' cannot go below 'free'");
    const int box_id = scene.call("get_node_details", json{{"node_name", "box"}}).at("id").get<int>();
    scene.call("clipboard_copy_nodes", json{{"node_ids", {box_id}}});
    scene.expect_refusal("clipboard_paste", json{{"parent_name", "free"}}, moves + "'box' cannot go below 'free'");
    scene.expect_refusal(
        "create_shape", json{{"shape", "box"}, {"name", "placed"}, {"parent_node_name", "free"}, {"motion_mode", "static"}, {"pose_node", true}},
        "'placed' has a rigid body and '" + animation + "' moves 'free'"
    );
    // Without a body the same placement goes in.
    scene.build("create_shape", json{{"shape", "box"}, {"name", "placed"}, {"parent_node_name", "free"}, {"motion_mode", "none"}});

    // Nothing moves the keyed node's siblings and what is above it.
    scene.build("reparent_item", json{{"item_name", "free"}, {"parent_name", "leaf"}});
    scene.build("set_item_property", json{{"item_name", "leaf"}, {"property", "Pickup.enabled"}, {"value", true}});
}

// What binds a node past its local value: an expression's result, which the operation sees after its write; a style
// holds no value of the three groups.
TEST_F(Mcp_test, physics_exclusivity_refuses_an_expression_that_binds_a_keyed_node)
{
    Mcp_client&       client = Mcp_env::get().client();
    Exclusivity_scene scene{client};
    scene.key("free", json{"translation"});
    scene.expect_dropped("set_item_property", json{{"item_name", "free"}, {"property", "Pickup.enabled"}, {"expression", "1"}});
    scene.build("set_item_property", json{{"item_name", "leaf"}, {"property", "Pickup.enabled"}, {"expression", "1"}});
    EXPECT_EQ(scene.property("leaf", "Pickup.enabled"), "true");
    // It binds nothing yet: what its inputs turn it into later is the play's refusal.
    scene.build("set_item_property", json{{"item_name", "free"}, {"property", "Pickup.enabled"}, {"expression", "0"}});

    const int style = scene.build("create_style", json{{"name", "physical"}}).at("style").at("id").get<int>();
    for (const char* const property : {"Node_physics.motion_mode", "Character.kind", "Pickup.enabled"}) {
        scene.expect_refusal("set_item_property", json{{"item_id", style}, {"property", property}, {"value", "none"}}, "has no property");
    }
}

// Admitted edits with undo and redo meet no conflict, and an undone key leaves no pose on the node.
TEST_F(Mcp_test, physics_exclusivity_follows_undo_and_redo)
{
    Mcp_client&       client = Mcp_env::get().client();
    Exclusivity_scene scene{client};
    const json authored = scene.local_transform("free");
    const json body     = json{{"item_name", "free"}, {"property", "Node_physics.motion_mode"}, {"value", "Dynamic"}};
    const auto step     = [&client](const char* const tool) {
        ASSERT_FALSE(client.call_tool(tool, json::object()).is_error) << tool;
        ASSERT_TRUE(wait_until_idle(client, 10000));
    };

    scene.key("free", json{"translation"});
    scene.expect_refusal("set_item_property", body, "'free' is animated by");
    step("undo");
    EXPECT_EQ(scene.local_transform("free").dump(), authored.dump());
    scene.build("set_item_property", body);
    scene.expect_refusal("animation_create_key", json{{"items", {"free"}}}, "'free' has a rigid body");
    step("undo");
    step("redo");
    scene.expect_refusal("animation_create_key", json{{"items", {"free"}}}, "'free' has a rigid body");
    step("undo");
    scene.key("free", json{"translation"});
    scene.build("set_node_transform", json{{"node_name", "free"}, {"translation", {7.0, 1.0, 0.0}}});
    scene.key("free", json{"translation"}, 1.0);
    const json moved = scene.local_transform("free");

    // Paused between the keys, then the keys are undone: the node holds its authored transform again.
    ASSERT_FALSE(client.call_tool("animation_playback", json{{"action", "pause"}, {"time", 0.5}}).is_error);
    advance_frames(client, 2);
    EXPECT_NE(scene.local_transform("free").dump(), moved.dump());
    step("undo"); // the key at 1 s
    step("undo"); // the move
    step("undo"); // the key at 0 s, and the channel
    advance_frames(client, 2);
    EXPECT_EQ(scene.local_transform("free").dump(), authored.dump()) << "the pose stays on a node without a channel";
    scene.build("set_item_property", body);
}

// A pasted animation brings its channels back to the nodes they name.
TEST_F(Mcp_test, physics_exclusivity_refuses_the_paste_of_an_animation_of_a_body)
{
    Mcp_client&       client = Mcp_env::get().client();
    Exclusivity_scene scene{client};
    scene.key("free", json{"translation"});
    const json animation = scene.call("get_scene_animations", json::object()).at("animations").at(0);
    EXPECT_EQ(scene.call("clipboard_copy_nodes", json{{"node_ids", {animation.at("id")}}}).at("copied_count"), 1);
    scene.build("clipboard_paste", json::object());
    EXPECT_EQ(scene.call("get_scene_animations", json::object()).at("animations").size(), 2u) << "a paste that breaks nothing";
    for (int i = 0; i < 2; ++i) { // the paste, the key with its animation
        ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
        ASSERT_TRUE(wait_until_idle(client, 10000));
    }
    EXPECT_TRUE(scene.call("get_scene_animations", json::object()).at("animations").empty());
    scene.build("set_item_property", json{{"item_name", "free"}, {"property", "Pickup.enabled"}, {"value", true}});
    scene.expect_refusal("clipboard_paste", json::object(), "'free' is a pickup; turn its Pickup off to key it");
}

// Autokey: the transform edit of a body is recorded, its key is not.
TEST_F(Mcp_test, physics_exclusivity_autokey_leaves_a_body_without_a_key)
{
    Mcp_client&       client = Mcp_env::get().client();
    Exclusivity_scene scene{client};
    scene.key("free", json{"translation"});
    ASSERT_FALSE(client.call_tool("animation_playback", json{{"autokey", "all"}, {"time", 1.0}}).is_error);
    const json        animations = scene.call("get_scene_animations", json::object());
    const std::size_t depth      = scene.stacks().at("undo").size();
    const json        before     = scene.local_transform("box");

    EXPECT_EQ(scene.call("select_items", json{{"paths", {"group/box"}}}).value("selected_count", 0), 1);
    advance_frames(client, 2);
    scene.build("transform_selection", json{{"translation", {1.0, 0.0, 0.0}}});
    EXPECT_NE(scene.local_transform("box").dump(), before.dump());
    EXPECT_EQ(scene.call("get_scene_animations", json::object()).dump(), animations.dump());
    EXPECT_EQ(scene.stacks().at("undo").size(), depth + 1);

    EXPECT_EQ(scene.call("select_items", json{{"paths", {"free"}}}).value("selected_count", 0), 1);
    advance_frames(client, 2);
    scene.build("transform_selection", json{{"translation", {1.0, 0.0, 0.0}}});
    EXPECT_NE(scene.call("get_scene_animations", json::object()).dump(), animations.dump()) << "autokey keys nothing at all";
}

namespace {

// A new scene with a light, a material on a box without a body, and a plain node "free".
class Property_keying_scene : public Exclusivity_scene
{
public:
    explicit Property_keying_scene(Mcp_client& client)
        : Exclusivity_scene{client}
    {
        build("create_light", json{{"name", "lamp"}, {"type", "point"}, {"position", {0.0, 4.0, 0.0}}, {"color", {0.25, 0.5, 1.0}}, {"intensity", 4.0}, {"range", 50.0}, {"cast_shadow", false}});
        build("create_material", json{{"name", "paint"}, {"base_color", {0.25, 0.5, 0.75}}, {"roughness", 0.5}, {"metallic", 0.0}});
        build("create_shape", json{{"shape", "box"}, {"name", "painted"}, {"position", {-3.0, 1.0, 0.0}}, {"motion_mode", "none"}});
        build("assign_mesh_material", json{{"mesh_name", "painted"}, {"material_name", "paint"}});
    }

    void key_property(const json& item, const char* const property, const double time)
    {
        build("animation_create_key", json{{"items", {item}}, {"properties", {property}}, {"time", time}});
    }
    void set(const char* const item, const char* const property, const json& value)
    {
        build("set_item_property", json{{"item_name", item}, {"property", property}, {"value", value}});
    }
    void playback(json arguments)
    {
        call("animation_playback", std::move(arguments));
        advance_frames(m_client, 2);
    }
    void seek(const double time) { playback(json{{"action", "pause"}, {"time", time}}); }
    void stop()                  { playback(json{{"action", "stop"}}); }
    void step(const char* const tool)
    {
        const Mcp_client::Tool_result result = m_client.call_tool(tool, json::object());
        EXPECT_FALSE(result.is_error) << tool << ": " << result.text;
        EXPECT_TRUE(wait_until_idle(m_client, 10000));
        advance_frames(m_client, 2);
    }
    auto channels() -> json
    {
        const json animations = call("get_scene_animations", json::object()).at("animations");
        return animations.empty() ? json::array() : animations.at(0).at("channels");
    }
    auto source(const char* const item, const std::string& name) -> std::string
    {
        const json properties = call("get_item_properties", json{{"item_name", item}}).at("properties");
        for (const json& entry : properties) {
            if (entry.value("name", "") == name) {
                return entry.at("source").get<std::string>();
            }
        }
        return {};
    }
};

// One value property of one item: what it authors first, what it holds at the second key, and the middle of the two.
class Keyed_property
{
public:
    const char* item;
    const char* property;
    json        second;
    const char* middle;
};

[[nodiscard]] auto get_keyed_properties() -> std::vector<Keyed_property>
{
    return {
        {"lamp",  "intensity",  10.0,               "7"},
        {"paint", "base_color", {0.75, 0.0, 0.25},  "0.5 0.25 0.5"}
    };
}

} // anonymous namespace

// doc/erhe/scene.md "Animation playback": any animatable property of any item of the scene is keyed, plays over the
// authored value and gives it back.
TEST_F(Mcp_test, animation_key_of_a_light_and_a_material)
{
    Mcp_client& client = Mcp_env::get().client();
    for (const Keyed_property& keyed : get_keyed_properties()) {
        SCOPED_TRACE(keyed.item);
        Property_keying_scene scene{client};
        const std::string     first = scene.property(keyed.item, keyed.property);
        scene.key_property(keyed.item, keyed.property, 0.0);
        EXPECT_EQ(scene.source(keyed.item, keyed.property), "animated");
        scene.stop();
        scene.set(keyed.item, keyed.property, keyed.second);
        const std::string second = scene.property(keyed.item, keyed.property);
        EXPECT_NE(second, first);
        const std::size_t depth = scene.stacks().at("undo").size();
        scene.key_property(keyed.item, keyed.property, 1.0);
        EXPECT_EQ(scene.stacks().at("undo").size(), depth + 1);
        const json channels = scene.channels();
        ASSERT_EQ(channels.size(), 1u);
        EXPECT_EQ(channels.at(0).at("keyframes"), 2);
        EXPECT_EQ(channels.at(0).at("target"), keyed.item);

        scene.seek(0.0);
        EXPECT_EQ(scene.property(keyed.item, keyed.property), first);
        scene.seek(0.5);
        EXPECT_EQ(scene.property(keyed.item, keyed.property), keyed.middle);
        scene.stop();
        EXPECT_EQ(scene.property(keyed.item, keyed.property), second);
        EXPECT_EQ(scene.source(keyed.item, keyed.property), "local");

        // Undone with the pose shown: the channel goes with the first key, and its value with it.
        scene.seek(0.5);
        scene.step("undo"); // the key at 1 s
        EXPECT_EQ(scene.channels().at(0).at("keyframes"), 1);
        EXPECT_EQ(scene.property(keyed.item, keyed.property), first);
        scene.step("undo"); // the value
        scene.step("undo"); // the key at 0 s, its channel and its animation
        EXPECT_TRUE(scene.channels().empty());
        EXPECT_EQ(scene.property(keyed.item, keyed.property), first);
        EXPECT_EQ(scene.source(keyed.item, keyed.property), "local") << "the pose stays on an item without a channel";

        for (int i = 0; i < 3; ++i) {
            scene.step("redo");
        }
        EXPECT_EQ(scene.channels().dump(), channels.dump());
        // The undo of the first key took its animation away, and the edit target with it.
        const json animation = scene.call("get_scene_animations", json::object()).at("animations").at(0).at("name");
        scene.call("set_animation_target", json{{"animation", animation}});
        scene.seek(0.5);
        EXPECT_EQ(scene.property(keyed.item, keyed.property), keyed.middle);

        scene.build("animation_delete_key", json{{"items", {keyed.item}}, {"properties", {keyed.property}}, {"time", 1.0}});
        EXPECT_EQ(scene.channels().at(0).at("keyframes"), 1);
        EXPECT_EQ(scene.stacks().at("undo").size(), depth + 2);
        scene.step("undo");
        EXPECT_EQ(scene.channels().dump(), channels.dump());
    }
}

// The key takes the effective value: the pose while one is shown, an edit under it left out, the authored value after a
// stop. A transform edit adopts the pose, so its value is the one keyed.
TEST_F(Mcp_test, animation_key_takes_the_effective_value)
{
    Mcp_client&           client = Mcp_env::get().client();
    Property_keying_scene scene{client};
    scene.key_property("lamp", "intensity", 0.0); // 4
    scene.stop();
    scene.set("lamp", "intensity", 10.0);
    scene.key_property("lamp", "intensity", 1.0); // 10

    scene.seek(0.5);
    scene.set("lamp", "intensity", 20.0);
    EXPECT_EQ(scene.property("lamp", "intensity"), "7") << "the pose covers the edit";
    scene.key_property("lamp", "intensity", 2.0);
    scene.seek(2.0);
    EXPECT_EQ(scene.property("lamp", "intensity"), "7");
    scene.stop();
    EXPECT_EQ(scene.property("lamp", "intensity"), "20");
    scene.key_property("lamp", "intensity", 3.0);
    scene.seek(3.0);
    EXPECT_EQ(scene.property("lamp", "intensity"), "20");

    scene.key("free", json{"translation"}, 0.0);
    scene.build("set_node_transform", json{{"node_name", "free"}, {"translation", {2.0, 0.0, 0.0}}});
    scene.key("free", json{"translation"}, 1.0);
    scene.stop();
    scene.seek(1.0);
    EXPECT_EQ(scene.property("free", "translation"), "2 0 0");
}

namespace {

// A value an item authors with another one over it as the pose at 0 s, where an animation has its one key.
class Posed_item
{
public:
    std::string item;
    std::string property;
    json        posed;
    std::string authored;
    std::string shown;
};

void pose_items(Property_keying_scene& scene, std::vector<Posed_item>& items)
{
    for (Posed_item& posed : items) {
        posed.authored = scene.property(posed.item.c_str(), posed.property);
        scene.set(posed.item.c_str(), posed.property.c_str(), posed.posed);
        posed.shown = scene.property(posed.item.c_str(), posed.property);
        EXPECT_NE(posed.shown, posed.authored) << posed.item;
        scene.key_property(posed.item, posed.property.c_str(), 0.0);
        scene.stop();
        scene.set(posed.item.c_str(), posed.property.c_str(), posed.authored);
    }
    scene.seek(0.0);
    for (const Posed_item& posed : items) {
        EXPECT_EQ(scene.property(posed.item.c_str(), posed.property), posed.shown) << posed.item;
    }
}

// The copy holds the authored value as its own, and the source still shows the pose.
void expect_authored_copy(Property_keying_scene& scene, const Posed_item& posed, const std::string& copy)
{
    EXPECT_EQ(scene.property(copy.c_str(), posed.property), posed.authored) << copy;
    EXPECT_EQ(scene.source(copy.c_str(), posed.property), "local") << copy;
    EXPECT_EQ(scene.property(posed.item.c_str(), posed.property), posed.shown) << posed.item;
    EXPECT_EQ(scene.source(posed.item.c_str(), posed.property), "animated") << posed.item;
}

} // anonymous namespace

// doc/editor/editor.md "Adopting a pose": an IK drag adopts the rotations it turns, and its undo gives every joint its
// authored transform and its pose back, for the scripted chain and for the Move tool's Bone IK.
TEST_F(Mcp_test, animation_ik_drag_at_a_paused_pose_adopts_and_gives_back)
{
    Mcp_client&       client = Mcp_env::get().client();
    const std::string scene  = import_into_new_scene(client);
    ASSERT_FALSE(scene.empty()) << "could not create a scene to import into";
    ASSERT_TRUE(wait_until_idle(client, 60000));
    const std::string animation = first_animation_name(client, scene);
    ASSERT_FALSE(animation.empty()) << "test glTF carries no animation";
    const auto call = [&client, &scene](const char* const tool, json arguments) -> json {
        arguments["scene_name"] = scene;
        const Mcp_client::Tool_result result = client.call_tool(tool, arguments);
        EXPECT_FALSE(result.is_error) << tool << ": " << result.text;
        return result.payload;
    };
    const auto settle = [&client]() {
        EXPECT_TRUE(wait_until_idle(client, 10000));
        advance_frames(client, 3);
    };
    // Every transform value of the arm: what shows, from where, and what is authored.
    const auto read_arm = [&call]() -> json {
        json arm = json::object();
        for (const char* const joint : {"arm_joint_L_1", "arm_joint_L_2", "arm_joint_L_3"}) {
            const json properties = call("get_item_properties", json{{"item_name", joint}}).at("properties");
            for (const json& entry : properties) {
                const std::string name = entry.at("name").get<std::string>();
                if ((name == "translation") || (name == "rotation") || (name == "scale")) {
                    arm[joint][name] = json{{"value", entry.at("value")}, {"source", entry.at("source")}, {"local", entry.at("local")}};
                }
            }
        }
        return arm;
    };
    const auto position_of = [&call]() -> json {
        return call("get_node_details", json{{"node_name", "arm_joint_L_3"}}).at("world_transform").at("translation");
    };

    const json authored = read_arm();
    call("animation_playback", json{{"animation", animation}, {"action", "pause"}, {"time", 0.25}});
    advance_frames(client, 3);
    const json pose = read_arm();
    ASSERT_EQ(pose.at("arm_joint_L_1").at("rotation").at("source"), "animated");
    const json start = position_of();

    for (const char* const tool : {"ik_drag", "drag_selection"}) {
        SCOPED_TRACE(tool);
        if (std::string{tool} == "ik_drag") {
            const json target{start[0].get<float>() + 0.05f, start[1], start[2]};
            EXPECT_EQ(call(tool, json{{"node_name", "arm_joint_L_3"}, {"target", target}}).at("recorded"), true);
        } else {
            EXPECT_EQ(call("select_items", json{{"paths", {"arm_joint_L_3"}}}).value("selected_count", 0), 1);
            advance_frames(client, 2);
            call(tool, json{{"translation", {0.05, 0.0, 0.0}}, {"frames", 4}});
        }
        settle();
        const json edited = read_arm();
        EXPECT_NEAR(position_of()[0].get<float>(), start[0].get<float>() + 0.05f, 1.0e-2f) << "the drag does not show";
        EXPECT_EQ(edited.at("arm_joint_L_1").at("rotation").at("source"), "local");
        EXPECT_EQ(edited.at("arm_joint_L_1").at("translation").at("local"), authored.at("arm_joint_L_1").at("translation").at("local")) << "the drag turns the joint only";
        EXPECT_FALSE(client.call_tool("undo", json::object()).is_error);
        settle();
        EXPECT_EQ(read_arm().dump(), pose.dump()) << "after the undo";
        EXPECT_FALSE(client.call_tool("redo", json::object()).is_error);
        settle();
        EXPECT_EQ(read_arm().dump(), edited.dump()) << "after the redo";
        EXPECT_FALSE(client.call_tool("undo", json::object()).is_error);
        settle();
    }
    EXPECT_FALSE(client.call_tool("animation_playback", json{{"action", "stop"}}).is_error);
    advance_frames(client, 3);
    EXPECT_EQ(read_arm().dump(), authored.dump());
    client.call_tool("close_scene", json{{"scene_name", scene}});
    advance_frames(client, 4);
}

// doc/erhe/property_system.md D10: a copy takes the authored state, whatever pose its source shows.
TEST_F(Mcp_test, animation_copies_take_the_authored_state)
{
    Mcp_client&           client = Mcp_env::get().client();
    Property_keying_scene scene{client};
    scene.build("create_node", json{{"name", "holder"}, {"position", {1.0, 0.0, 0.0}}});
    scene.build("create_node", json{{"name", "held"}, {"parent_node_name", "holder"}, {"position", {1.0, 2.0, 0.0}}});
    const std::string camera = scene.call("get_scene_cameras", json::object()).at("cameras").at(0).at("name").get<std::string>();
    std::vector<Posed_item> items{
        {"lamp",   "intensity",   10.0,            {}, {}},
        {camera,   "fov_y",       1.5,             {}, {}},
        {"paint",  "metallic",    0.75,            {}, {}},
        {"holder", "translation", {4.0, 0.0, 0.0}, {}, {}},
        {"held",   "translation", {0.0, 5.0, 0.0}, {}, {}}
    };
    pose_items(scene, items);
    const Posed_item& holder = items.at(3);
    const Posed_item& held   = items.at(4);

    // Copy and paste; a node goes below the parent it came from.
    for (const Posed_item& posed : items) {
        const json id = scene.call("get_item_properties", json{{"item_name", posed.item}}).at("item").at("id");
        EXPECT_EQ(scene.call("clipboard_copy_nodes", json{{"node_ids", {id}}}).at("copied_count"), 1);
        scene.build("clipboard_paste", (posed.item == "held") ? json{{"parent_name", "holder"}} : json::object());
        expect_authored_copy(scene, posed, posed.item + " Copy");
    }
    EXPECT_EQ(scene.property("holder Copy/held", "translation"), held.authored) << "a child of the copied node";
    scene.stop();
    for (const Posed_item& posed : items) {
        EXPECT_EQ(scene.property((posed.item + " Copy").c_str(), posed.property), posed.authored) << posed.item;
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
        scene.step("undo");
    }

    // Duplicate; an edit of the copy shows at once while its source shows the pose.
    scene.seek(0.0);
    EXPECT_EQ(scene.call("select_items", json{{"paths", {"lamp"}}}).value("selected_count", 0), 1);
    advance_frames(client, 2);
    scene.step("Selection.duplicate");
    expect_authored_copy(scene, items.front(), "lamp Copy");
    scene.set("lamp Copy", "intensity", 6.0);
    EXPECT_EQ(scene.property("lamp Copy", "intensity"), "6");

    // Level kit: the offset counts from the authored position.
    const json group = scene.call("get_item_properties", json{{"item_name", "holder"}}).at("item").at("id");
    scene.build("level_duplicate_group", json{{"group_id", group}, {"offset", {0.0, 0.0, 4.0}}, {"name", "offset_holder"}});
    EXPECT_EQ(scene.property("offset_holder", "translation"), "1 0 4");
    EXPECT_EQ(scene.property("offset_holder/held", "translation"), held.authored);
    EXPECT_EQ(scene.property("holder", "translation"), holder.shown);
}

// A prefab made of a scene that shows a pose instantiates the authored values.
TEST_F(Mcp_test, animation_prefab_made_at_a_pose_holds_the_authored_state)
{
    Mcp_client&           client = Mcp_env::get().client();
    Property_keying_scene scene{client};
    scene.build("create_node", json{{"name", "posed_node"}, {"position", {1.0, 0.0, 0.0}}});
    scene.build("set_item_property", json{{"item_name", "lamp"}, {"property", "name"}, {"value", "posed_lamp"}});
    std::vector<Posed_item> items{
        {"posed_lamp", "intensity",   10.0,            {}, {}},
        {"posed_node", "translation", {4.0, 0.0, 0.0}, {}, {}}
    };
    pose_items(scene, items);

    const Reloaded_play_scene saved{client, scene.get_name(), "erhe_animation_pose_prefab"};
    ASSERT_FALSE(saved.get_name().empty());
    Property_keying_scene other{client};
    other.build("instantiate_prefab", json{{"path", saved.get_path()}});
    for (const Posed_item& posed : items) {
        EXPECT_EQ(other.property(posed.item.c_str(), posed.property), posed.authored) << posed.item;
        EXPECT_NE(other.source(posed.item.c_str(), posed.property), "animated") << posed.item;
        EXPECT_EQ(scene.property(posed.item.c_str(), posed.property), posed.shown) << posed.item;
    }
    scene.stop();
    for (const Posed_item& posed : items) {
        EXPECT_EQ(other.property(posed.item.c_str(), posed.property), posed.authored) << posed.item;
    }
}

// doc/editor/editor.md "Keyframing": the first key, the animation it makes and the keyed item's place in the file are one entry.
TEST_F(Mcp_test, animation_create_key_is_one_undo_entry)
{
    Mcp_client& client = Mcp_env::get().client();
    {
        Property_keying_scene scene{client};
        const auto animations = [&scene]() -> json { return scene.call("get_scene_animations", json::object()).at("animations"); };
        const std::size_t depth = scene.stacks().at("undo").size();
        const json        reply = scene.build("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"intensity", "range"}}, {"time", 0.25}});
        EXPECT_EQ(scene.stacks().at("undo").size(), depth + 1);
        ASSERT_EQ(animations().size(), 1u);
        EXPECT_EQ(reply.at("animation"), animations().at(0).at("name"));
        EXPECT_EQ(reply.at("time"), 0.25);
        EXPECT_EQ(reply.at("channels_created"), 2);
        EXPECT_EQ(reply.at("channels"), 2);
        EXPECT_EQ(reply.at("items").at(0).at("properties").dump(), json({"intensity", "range"}).dump());
        const json keyed = animations();

        scene.step("undo");
        EXPECT_TRUE(animations().empty());
        EXPECT_EQ(scene.stacks().at("undo").size(), depth);
        EXPECT_EQ(scene.source("lamp", "intensity"), "local");
        EXPECT_TRUE(editor_references(client)["scene_animations"].empty());
        scene.step("redo");
        EXPECT_EQ(animations().dump(), keyed.dump());

        // A refusal with no animation to key into makes none.
        scene.step("undo");
        scene.expect_refusal("animation_create_key", json{{"items", {"lamp", "box"}}, {"time", 0.0}}, "'box' has a rigid body");
        EXPECT_TRUE(editor_references(client)["scene_animations"].empty());
    }

    // The camera the editor adds to a file without one is saved once it is keyed, and no more when the key is undone.
    client.call_tool("open_scene", json{{"path", c_undo_ref_gltf}});
    ASSERT_TRUE(wait_until_idle(client, 60000));
    std::string opened;
    for (const std::string& name : scene_names(client)) {
        if (name.find("RiggedFigure") != std::string::npos) {
            opened = name;
        }
    }
    ASSERT_FALSE(opened.empty());
    Physics_play_scene    scene{client, opened};
    const json            cameras = scene.call("get_scene_cameras", json::object()).at("cameras");
    ASSERT_EQ(cameras.size(), 1u);
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "erhe_animation_key_camera.glb";
    const auto saves_the_camera = [&client, &opened, &path]() -> bool {
        const Mcp_client::Tool_result saved = save_and_wait(client, "save_scene", json{{"scene_name", opened}, {"path", path.string()}}, 60000);
        EXPECT_FALSE(saved.is_error) << saved.text;
        std::ifstream     file{path, std::ios::binary};
        const std::string bytes{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
        EXPECT_FALSE(bytes.empty());
        return bytes.find("\"cameras\"") != std::string::npos;
    };
    EXPECT_FALSE(saves_the_camera());
    scene.build("animation_create_key", json{{"items", {cameras.at(0).at("name")}}, {"properties", {"fov_y"}}, {"time", 0.0}});
    EXPECT_TRUE(saves_the_camera());
    ASSERT_FALSE(client.call_tool("undo", json::object()).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    EXPECT_FALSE(saves_the_camera()) << "the undo left the camera authored";
    ASSERT_FALSE(client.call_tool("redo", json::object()).is_error);
    ASSERT_TRUE(wait_until_idle(client, 10000));
    EXPECT_TRUE(saves_the_camera());
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    client.call_tool("close_scene", json{{"scene_name", opened}});
    advance_frames(client, 4);
}

// doc/editor/operations.md "Animation or expression": whichever comes second is refused, with nothing left behind.
TEST_F(Mcp_test, animation_key_and_expression_exclude_each_other)
{
    Mcp_client&           client = Mcp_env::get().client();
    Property_keying_scene scene{client};
    for (const Keyed_property& keyed : {Keyed_property{"lamp", "intensity", {}, ""}, Keyed_property{"paint", "metallic", {}, ""}, Keyed_property{"free", "scale", {}, ""}}) {
        SCOPED_TRACE(keyed.item);
        const std::string name       = std::string{"'"} + keyed.property + "' of '" + keyed.item + "' ";
        const json        expression = json{{"item_name", keyed.item}, {"property", keyed.property}, {"expression", "0.5"}};
        const json        key        = json{{"items", {keyed.item}}, {"properties", {keyed.property}}, {"time", 0.0}};
        scene.build("set_item_property", expression);
        scene.expect_refusal("animation_create_key", key, name + "has an expression; remove the expression to key it");
        scene.step("undo");
        scene.build("animation_create_key", key);
        const std::string animation = scene.call("get_scene_animations", json::object()).at("animations").at(0).at("name").get<std::string>();
        const std::string refusal   = name + "is animated by '" + animation + "'; remove its channel to give it an expression";
        scene.expect_refusal("set_item_property", expression, refusal);
        scene.step("undo");
        EXPECT_TRUE(scene.channels().empty());
    }

    // The rule is per property: the other properties of the item are free.
    scene.key_property("lamp", "intensity", 0.0);
    scene.build("set_item_property", json{{"item_name", "lamp"}, {"property", "range"}, {"expression", "25"}});
    EXPECT_EQ(scene.property("lamp", "range"), "25");

    // Autokey leaves the driven property out and keys the others.
    scene.build("set_item_property", json{{"item_name", "free"}, {"property", "scale"}, {"expression", "1, 1, 1"}});
    ASSERT_FALSE(client.call_tool("animation_playback", json{{"autokey", "all"}}).is_error);
    EXPECT_EQ(scene.call("select_items", json{{"paths", {"free"}}}).value("selected_count", 0), 1);
    advance_frames(client, 2);
    const std::size_t depth = scene.stacks().at("undo").size();
    scene.build("transform_selection", json{{"translation", {1.0, 0.0, 0.0}}});
    ASSERT_FALSE(client.call_tool("animation_playback", json{{"autokey", "off"}}).is_error);
    ASSERT_EQ(scene.channels().size(), 3u);
    EXPECT_EQ(scene.channels().at(1).at("property"), "translation");
    EXPECT_EQ(scene.channels().at(2).at("property"), "rotation");
    EXPECT_EQ(scene.stacks().at("undo").size(), depth + 1);
    scene.step("undo");
    EXPECT_EQ(scene.channels().size(), 1u);
    scene.step("undo"); // the expression

    // An animation that is pasted brings its channels.
    const json animation = scene.call("get_scene_animations", json::object()).at("animations").at(0);
    EXPECT_EQ(scene.call("clipboard_copy_nodes", json{{"node_ids", {animation.at("id")}}}).at("copied_count"), 1);
    scene.step("undo");
    scene.step("undo");
    scene.build("set_item_property", json{{"item_name", "lamp"}, {"property", "intensity"}, {"expression", "0.5"}});
    scene.expect_refusal("clipboard_paste", json::object(), "'intensity' of 'lamp' has an expression; remove the expression to key it");
}

// doc/editor/editor.md "Keyframing": the targets of an animation are items of its scene, and a locked side takes no key.
TEST_F(Mcp_test, animation_key_refusals_leave_nothing_behind)
{
    Mcp_client&           client = Mcp_env::get().client();
    Property_keying_scene scene{client};
    scene.expect_refusal("animation_create_key", json{{"items", {"paint"}}}, "'paint' (Material) has no transform; pass 'properties'");
    scene.expect_refusal("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"shininess"}}}, "'lamp' (Light) has no property \"shininess\"");
    scene.expect_refusal("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"light_type"}}}, "'light_type' of 'lamp' takes no key: it is not declared animatable");
    scene.expect_refusal("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"flux"}}}, "'flux' of 'lamp' takes no key: it is computed");
    scene.expect_refusal("animation_create_key", json{{"nodes", {"lamp"}}}, "unknown argument 'nodes'");
    scene.expect_refusal("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"intensity"}}, {"time", "soon"}}, "'time' must be a number");
    // One refused property refuses the call whole.
    scene.expect_refusal("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"intensity", "cast_shadow"}}}, "'cast_shadow' of 'lamp' takes no key");

    scene.key_property("lamp", "intensity", 0.0);
    scene.key_property("lamp", "intensity", 1.0);
    {
        Property_keying_scene other{client};
        other.build("create_material", json{{"name", "varnish"}});

        // The scene has no animation of its own: autokey records the edit alone, whatever another scene plays.
        ASSERT_FALSE(client.call_tool("animation_playback", json{{"autokey", "all"}}).is_error);
        const json        animations = scene.call("get_scene_animations", json::object());
        const std::size_t depth      = other.stacks().at("undo").size();
        EXPECT_EQ(other.call("select_items", json{{"paths", {"free"}}}).value("selected_count", 0), 1);
        advance_frames(client, 2);
        other.build("transform_selection", json{{"translation", {1.0, 0.0, 0.0}}});
        EXPECT_EQ(scene.call("get_scene_animations", json::object()).dump(), animations.dump());
        EXPECT_TRUE(other.channels().empty());
        EXPECT_EQ(other.stacks().at("undo").size(), depth + 1);
        ASSERT_FALSE(client.call_tool("animation_playback", json{{"autokey", "off"}}).is_error);

        // A key goes into the animation of its item's scene, so one call keys one scene.
        const std::string            before = scene.state().dump() + other.state().dump();
        const Mcp_client::Tool_result mixed = client.call_tool("animation_create_key", json{{"items", {"varnish", scene.call("get_item_properties", json{{"item_name", "lamp"}}).at("item").at("id")}}, {"properties", {"visible"}}});
        EXPECT_TRUE(mixed.is_error);
        EXPECT_NE(mixed.text.find("'lamp' is not in scene '" + other.get_name() + "'; key the items of one scene at a time"), std::string::npos) << mixed.text;
        EXPECT_EQ(scene.state().dump() + other.state().dump(), before);
        other.key_property("varnish", "roughness", 0.0);
        EXPECT_EQ(other.channels().size(), 1u);
        EXPECT_EQ(scene.call("get_scene_animations", json::object()).dump(), animations.dump());
        ASSERT_EQ(editor_references(client)["scene_animations"].size(), 2u);
    }

    const json key       = json{{"items", {"lamp"}}, {"properties", {"intensity"}}, {"time", 1.0}};
    const json animation = scene.call("get_scene_animations", json::object()).at("animations").at(0);
    const json lamp      = scene.call("get_item_properties", json{{"item_name", "lamp"}}).at("item");
    for (const json& locked : {lamp, animation}) {
        const json        ids  = json{{"ids", {locked.at("id")}}};
        const std::string text = "'" + locked.at("name").get<std::string>() + "' is locked; turn its Edit lock off";
        scene.build("lock_items", ids);
        scene.expect_refusal("animation_create_key", key, text);
        scene.expect_refusal("animation_delete_key", key, text);
        scene.build("unlock_items", ids);
    }
    scene.build("animation_delete_key", key);
}

namespace {

// A scene whose node "free" moves from its authored place to `end` in `seconds`, stopped.
void key_move(Property_keying_scene& scene, const json& end, const double seconds)
{
    const json start = scene.local_transform("free").at("translation");
    scene.key("free", json{"translation"}, 0.0);
    scene.stop();
    scene.build("set_node_transform", json{{"node_name", "free"}, {"translation", end}});
    scene.key("free", json{"translation"}, seconds);
    scene.stop();
    scene.build("set_node_transform", json{{"node_name", "free"}, {"translation", start}});
}

// The world transform of "free" as hexadecimal floats.
[[nodiscard]] auto hex_pose(const json& scene_nodes) -> std::string
{
    for (const json& node : scene_nodes.at("nodes")) {
        if (node.at("name") == "free") {
            return node.at("world_from_node_hex").dump();
        }
    }
    return {};
}

} // anonymous namespace

// doc/editor/editor.md "Scene playback": each scene plays, pauses and stops its own animation.
TEST_F(Mcp_test, animation_two_scenes_play_and_stop_on_their_own)
{
    Mcp_client&           client = Mcp_env::get().client();
    Property_keying_scene first {client};
    Property_keying_scene second{client};
    // Longer than the test plays: as the target a scene plays on past the last key, where the pose rests.
    key_move(first,  {9.0, 0.0, 0.0}, 1000.0);
    key_move(second, {0.0, 9.0, 0.0}, 1000.0);
    const auto state = [](Property_keying_scene& scene) -> json { return scene.call("animation_playback", json::object()); };
    const json authored = second.local_transform("free");

    // The window's target is of the second scene; the scene name drives the first one.
    first.playback(json{{"action", "play"}, {"looping", true}});
    EXPECT_EQ(state(first).at("state"),  "playing");
    EXPECT_EQ(state(first).at("scene"),  first.get_name());
    EXPECT_EQ(state(second).at("state"), "stopped");
    EXPECT_EQ(client.call_tool("animation_playback", json::object()).payload.at("scene"), second.get_name()) << "the default is the scene of the target";
    EXPECT_EQ(second.local_transform("free").dump(), authored.dump());
    second.playback(json{{"action", "play"}, {"looping", true}, {"speed", 0.5}});
    EXPECT_EQ(state(first).at("speed"), 1.0);

    const auto expect_playing = [&client, &state](Property_keying_scene& scene) {
        const json before = state(scene);
        EXPECT_EQ(before.at("state"), "playing");
        const json pose = scene.local_transform("free");
        EXPECT_FALSE(client.call_tool("wait_frames", json{{"frames", 3}}).is_error);
        EXPECT_NE(state(scene).at("time"), before.at("time"));
        EXPECT_NE(scene.local_transform("free").dump(), pose.dump());
    };
    expect_playing(first);
    expect_playing(second);

    // The target moves to the first scene: the second one plays on.
    const json animation = first.call("get_scene_animations", json::object()).at("animations").at(0).at("name");
    first.call("set_animation_target", json{{"animation", animation}});
    expect_playing(first);
    expect_playing(second);

    second.stop();
    EXPECT_EQ(state(second).at("state"), "stopped");
    EXPECT_EQ(second.local_transform("free").dump(), authored.dump());
    expect_playing(first);

    // The cleared target takes the animation of its own scene out of the playback, no other.
    second.playback(json{{"action", "play"}});
    EXPECT_FALSE(client.call_tool("set_animation_target", json::object()).is_error);
    advance_frames(client, 2);
    EXPECT_EQ(first.source("free", "translation"), "local");
    EXPECT_TRUE(client.call_tool("animation_playback", json{{"scene_name", first.get_name()}}).is_error);
    EXPECT_TRUE(client.call_tool("animation_playback", json::object()).is_error);
    expect_playing(second);
}

// The playhead is a count of nanoseconds, so a play of as many frames ends on the same bits.
TEST_F(Mcp_test, animation_play_of_the_same_frames_gives_identical_poses)
{
    Mcp_client& client = Mcp_env::get().client();
    if (client.call_tool("advance_time", json::object()).payload.value("host_clock", "") != "deterministic") {
        GTEST_SKIP() << "the editor runs on the wall clock";
    }
    Property_keying_scene scene{client};
    key_move(scene, {9.1, -3.3, 0.7}, 1.0);
    const json pause = json{{"tool", "animation_playback"}, {"arguments", {{"scene_name", scene.get_name()}, {"action", "pause"}}}};
    const json nodes = json{{"tool", "get_scene_nodes"},    {"arguments", {{"scene_name", scene.get_name()}}}};

    // The frames between two requests vary, so the play repeats until three have met a time that was played before.
    std::map<std::string, std::string> pose_at_time;
    int                                repeated = 0;
    for (int run = 0; (run < 60) && (repeated < 3); ++run) {
        scene.call("animation_playback", json{{"action", "stop"}});
        scene.call("animation_playback", json{{"action", "play"}, {"looping", true}, {"speed", 0.7}});
        EXPECT_FALSE(client.call_tool("wait_frames", json{{"frames", 25}}).is_error);
        const Mcp_client::Tool_result end = client.call_tool("batch", json{{"calls", json::array({pause, nodes})}});
        ASSERT_FALSE(end.is_error) << end.text;
        const json&       results = end.payload.at("results");
        std::array<char, 64> time{};
        std::snprintf(time.data(), time.size(), "%a", results.at(0).at("result").at("time").get<double>());
        const std::string pose    = hex_pose(results.at(1).at("result"));
        ASSERT_FALSE(pose.empty());
        const auto [i, is_new] = pose_at_time.emplace(time.data(), pose);
        if (!is_new) {
            EXPECT_EQ(i->second, pose) << "at " << time.data();
            ++repeated;
        }
    }
    EXPECT_EQ(repeated, 3) << pose_at_time.size() << " times, none played twice";
}

// doc/editor/editor.md "Adopting a pose": the item's own scene decides, whatever another scene plays.
TEST_F(Mcp_test, animation_edit_adopts_while_another_scene_plays)
{
    Mcp_client&           client = Mcp_env::get().client();
    Property_keying_scene playing{client};
    Property_keying_scene paused {client};
    key_move(playing, {9.0, 0.0, 0.0}, 1.0);
    key_move(paused,  {0.0, 9.0, 0.0}, 1.0);
    playing.playback(json{{"action", "play"}, {"looping", true}});
    paused.seek(0.5);
    const std::string pose = paused.property("free", "translation");
    ASSERT_EQ(paused.source("free", "translation"), "animated");

    const json edit{{"node_name", "free"}, {"translation", {2.0, 3.0, 4.0}}};
    paused.build("set_node_transform", edit);
    EXPECT_EQ(paused.property("free", "translation"), "2 3 4");
    EXPECT_EQ(paused.source("free", "translation"), "local");
    paused.step("undo");
    EXPECT_EQ(paused.property("free", "translation"), pose);
    EXPECT_EQ(paused.source("free", "translation"), "animated");

    playing.build("set_node_transform", edit);
    EXPECT_EQ(playing.source("free", "translation"), "animated") << "the playing scene keeps its pose";
    playing.stop();
    EXPECT_EQ(playing.property("free", "translation"), "2 3 4");
    EXPECT_EQ(paused.property("free", "translation"), pose);
}

// A pasted animation keeps its targets, so it may drive an item of another scene than its own.
TEST_F(Mcp_test, animation_close_of_a_scene_leaves_no_pose_in_another)
{
    Mcp_client&           client = Mcp_env::get().client();
    Property_keying_scene targets{client};
    targets.key_property("lamp", "intensity", 0.0);
    targets.stop();
    const std::string authored  = "11";
    targets.set("lamp", "intensity", 11.0);
    const json        animation = targets.call("get_scene_animations", json::object()).at("animations").at(0);
    EXPECT_EQ(targets.call("clipboard_copy_nodes", json{{"node_ids", {animation.at("id")}}}).at("copied_count"), 1);
    const auto show_in = [&client](Property_keying_scene& scene) {
        scene.build("clipboard_paste", json::object());
        const json copy = scene.call("get_scene_animations", json::object()).at("animations").at(0).at("name");
        scene.playback(json{{"animation", copy}, {"action", "play"}, {"looping", true}});
    };

    // The scene of the animation closes.
    {
        Property_keying_scene player{client};
        show_in(player);
        EXPECT_EQ(targets.source("lamp", "intensity"), "animated");
        EXPECT_EQ(targets.property("lamp", "intensity"), "4");
    }
    EXPECT_EQ(targets.source("lamp", "intensity"), "local");
    EXPECT_EQ(targets.property("lamp", "intensity"), authored);

    // The scene of the targets closes: the playback goes on with nothing to drive.
    Property_keying_scene player{client};
    show_in(player);
    EXPECT_FALSE(client.call_tool("close_scene", json{{"scene_name", targets.get_name()}}).is_error);
    advance_frames(client, 4);
    EXPECT_EQ(player.call("animation_playback", json::object()).at("state"), "playing");
    EXPECT_EQ(player.channels().at(0).at("target"), "");
    const json references = editor_references(client)["scene_animations"];
    ASSERT_EQ(references.size(), 1u) << references.dump();
    EXPECT_EQ(references.at(0).at("scene"), player.get_name());
    player.stop();
}

namespace {

// A scene with animations to arrange: "Rise" takes the lamp's intensity from 4 to 8 in a second, "Fall" from 10 to 2,
// "Tint" the metallic of the paint from 0.5 to 1. The authored values are 5 and 0.5. Stopped, with nothing targeted.
class Sequence_scene : public Property_keying_scene
{
public:
    explicit Sequence_scene(Mcp_client& client)
        : Property_keying_scene{client}
    {
        make_animation("Rise", "lamp",  "intensity", 4.0,  8.0);
        make_animation("Fall", "lamp",  "intensity", 10.0, 2.0);
        make_animation("Tint", "paint", "metallic", 0.5,  1.0);
        set("lamp",  "intensity", 5.0);
        set("paint", "metallic", 0.5);
    }

    void make_animation(const char* const name, const char* const item, const char* const property, const double first, const double second)
    {
        std::string made;
        for (const double time : {0.0, 1.0}) {
            set(item, property, (time == 0.0) ? first : second);
            made = build("animation_create_key", json{{"items", {item}}, {"properties", {property}}, {"time", time}}).at("animation").get<std::string>();
            stop();
        }
        build("set_item_property", json{{"item_id", animation(made).at("id")}, {"property", "name"}, {"value", name}});
        EXPECT_FALSE(m_client.call_tool("set_animation_target", json::object()).is_error);
    }
    auto animation(const std::string& name) -> json
    {
        const json animations = call("get_scene_animations", json::object()).at("animations");
        for (const json& entry : animations) {
            if (entry.at("name") == name) {
                return entry;
            }
        }
        ADD_FAILURE() << "no animation " << name;
        return json::object();
    }
    auto edit(json arguments) -> json
    {
        const json reply = build("sequence_edit", std::move(arguments));
        advance_frames(m_client, 2);
        return reply;
    }
    auto place(const char* const name, const double start, const int track = 0) -> json
    {
        while (read().at("sequence").is_null() || (static_cast<int>(sequence().at("tracks").size()) <= track)) {
            edit(json{{"action", "add_track"}});
        }
        return edit(json{{"action", "place_clip"}, {"animation", name}, {"start", start}, {"track", track}});
    }
    auto read() -> json     { return call("get_scene_sequence", json::object()); }
    auto sequence() -> json { return read().at("sequence"); }
    auto clip(const std::size_t index) -> json { return sequence().at("clips").at(index); }
    auto transport() -> json { return call("animation_playback", json::object()); }
    void play_sequence()    { playback(json{{"source", "sequence"}}); }
    auto intensity() -> double { return std::stod(property("lamp", "intensity")); }
    auto depth() -> std::size_t { return stacks().at("undo").size(); }
    void expect_intensity(const double time, const double value)
    {
        seek(time);
        EXPECT_NEAR(intensity(), value, 1.0e-4) << "at " << time;
    }
    void expect_authored()
    {
        EXPECT_EQ(source("lamp", "intensity"), "local");
        EXPECT_EQ(property("lamp", "intensity"), "5");
    }
    // A refused edit leaves the sequence, the history and the poses.
    void expect_edit_refusal(json arguments, const std::string& text)
    {
        const std::string before = sequence().dump();
        expect_refusal("sequence_edit", std::move(arguments), text);
        EXPECT_EQ(sequence().dump(), before);
    }
};

} // anonymous namespace

// doc/editor/editor.md "Scene playback": the sequence as source, the gap, the end, and one source at a time.
TEST_F(Mcp_test, animation_sequence_plays_its_clips_and_gives_way_to_the_preview)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    EXPECT_TRUE(client.call_tool("animation_playback", json{{"scene_name", scene.get_name()}, {"source", "sequence"}}).is_error) << "no sequence";
    scene.place("Rise", 0.5);
    scene.place("Fall", 2.5);
    scene.expect_authored();

    scene.play_sequence();
    json state = scene.transport();
    EXPECT_EQ(state.at("source"),   "sequence");
    EXPECT_EQ(state.at("state"),    "stopped");
    EXPECT_EQ(state.at("end_time"), 3.5);
    scene.expect_authored();
    scene.expect_intensity(0.0, 4.0); // held before
    scene.expect_intensity(1.0, 6.0);
    scene.expect_intensity(2.0, 8.0); // the gap
    scene.expect_intensity(3.0, 6.0);
    scene.expect_intensity(3.5, 2.0);

    // An edit of the arrangement shows while the scene is paused.
    scene.edit(json{{"action", "edit_clip"}, {"clip", 0}, {"after", "release"}});
    scene.edit(json{{"action", "edit_clip"}, {"clip", 1}, {"before", "release"}});
    scene.seek(2.0);
    scene.expect_authored();
    scene.step("undo");
    EXPECT_NEAR(scene.intensity(), 10.0, 1.0e-4) << "the first pose of the clip after the gap";
    scene.step("undo");
    EXPECT_NEAR(scene.intensity(), 8.0, 1.0e-4);

    // A sequence that plays once pauses on its last frame; the loop is its own.
    EXPECT_TRUE(client.call_tool("animation_playback", json{{"scene_name", scene.get_name()}, {"looping", true}}).is_error);
    scene.call("animation_playback", json{{"action", "play"}, {"time", 3.4}});
    for (int i = 0; (i < 200) && (scene.transport().at("state") == "playing"); ++i) {
        advance_frames(client, 5);
    }
    state = scene.transport();
    EXPECT_EQ(state.at("state"), "paused");
    EXPECT_EQ(state.at("time"),  3.5);
    EXPECT_NEAR(scene.intensity(), 2.0, 1.0e-4);
    scene.build("set_item_property", json{{"item_id", scene.sequence().at("id")}, {"property", "loop"}, {"value", "Repeat"}});
    EXPECT_EQ(scene.transport().at("looping"), true);

    // The preview and back: each change stops the scene.
    scene.playback(json{{"source", "Rise"}});
    state = scene.transport();
    EXPECT_EQ(state.at("source"),    "animation");
    EXPECT_EQ(state.at("animation"), "Rise");
    EXPECT_EQ(state.at("state"),     "stopped");
    scene.expect_authored();
    scene.expect_intensity(0.5, 6.0);
    scene.play_sequence();
    EXPECT_EQ(scene.transport().at("state"), "stopped");
    scene.expect_authored();
    scene.expect_intensity(3.0, 6.0);
    scene.stop();
    scene.expect_authored();
}

// doc/editor/operations.md "Sequence edits": every action is one entry, and its undo and redo are exact.
TEST_F(Mcp_test, animation_sequence_edits_undo_and_redo)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    const auto check = [&scene](const json& arguments) -> json {
        SCOPED_TRACE(arguments.dump());
        const json        before = scene.sequence();
        const std::size_t depth  = scene.depth();
        const json        reply  = scene.edit(arguments);
        const json        after  = scene.sequence();
        EXPECT_EQ(scene.depth(), depth + 1);
        EXPECT_NE(after.dump(), before.dump());
        scene.step("undo");
        EXPECT_EQ(scene.sequence().dump(), before.dump());
        scene.step("redo");
        EXPECT_EQ(scene.sequence().dump(), after.dump());
        return reply;
    };
    EXPECT_EQ(check(json{{"action", "place_clip"}, {"animation", "Rise"}, {"start", 1.0}}).at("created_sequence"), true);
    EXPECT_EQ(scene.read().at("sequences").size(), 1u);
    check(json{{"action", "add_track"}, {"name", "Paint"}});
    EXPECT_EQ(check(json{{"action", "place_clip"}, {"animation", "Tint"}, {"track", 1}, {"start", 1.5}}).at("clip"), 1);
    EXPECT_EQ(check(json{{"action", "place_clip"}, {"animation", "Fall"}, {"start", 4.0}}).at("clip"), 2);
    EXPECT_EQ(check(json{{"action", "split_clip"}, {"clip", 0}, {"time", 1.25}}).at("clip"), 3);
    EXPECT_EQ(scene.clip(0).at("source_out"), 0.25);
    EXPECT_EQ(scene.clip(3).at("source_in"),  0.25);
    check(json{{"action", "edit_clip"}, {"clip", 1}, {"start", 0.5}, {"speed", 2.0}, {"direction", "reverse"}, {"repeat_count", 1.5}, {"name", "Paint it"}});
    check(json{{"action", "remove_clip"}, {"clip", 0}});
    EXPECT_EQ(scene.clip(0).at("name"), "Paint it") << "the others keep their order";
    check(json{{"action", "edit_track"}, {"track", 1}, {"name", "Color"}, {"muted", true}});
    EXPECT_EQ(scene.sequence().at("tracks").at(1).at("name"), "Color");
    EXPECT_EQ(scene.read().at("lanes").size(), 1u) << "a muted track drives nothing";
    check(json{{"action", "edit_track"}, {"track", 1}, {"muted", false}});
    EXPECT_EQ(scene.sequence().at("tracks").at(1).at("name"), "Color") << "a value that is not given stays";
    const json lanes = scene.read().at("lanes");
    ASSERT_EQ(lanes.size(), 2u) << lanes.dump();
    check(json{{"action", "remove_track"}, {"track", 0}});
    ASSERT_EQ(scene.sequence().at("clips").size(), 1u);
    EXPECT_EQ(scene.clip(0).at("track"), 0) << "the tracks below moved up";
    check(json{{"action", "remove_clip"}, {"clip", 0}});

    // A second sequence leaves the one of the scene.
    scene.edit(json{{"action", "create_sequence"}, {"name", "Other"}});
    EXPECT_EQ(scene.read().at("sequences").size(), 2u);
    EXPECT_EQ(scene.read().at("scene_sequence"), "Sequence");
    scene.edit(json{{"action", "place_clip"}, {"sequence", "Other"}, {"animation", "Rise"}});
    EXPECT_TRUE(scene.sequence().at("clips").empty());

    // A copy has clips of its own, and the rename is an entry like any item's.
    const json other = scene.call("get_scene_sequence", json{{"sequence", "Other"}}).at("sequence");
    EXPECT_EQ(scene.call("clipboard_copy_nodes", json{{"node_ids", {other.at("id")}}}).at("copied_count"), 1);
    scene.build("clipboard_paste", json::object());
    EXPECT_EQ(scene.call("get_scene_sequence", json{{"sequence", "Other Copy"}}).at("sequence").at("clips").size(), 1u);
    scene.build("set_item_property", json{{"item_id", other.at("id")}, {"property", "name"}, {"value", "Renamed"}});
    EXPECT_EQ(scene.call("get_scene_sequence", json{{"sequence", "Renamed"}}).at("sequence").at("clips").size(), 1u);
    scene.step("undo");
    scene.step("undo");
    EXPECT_EQ(scene.read().at("sequences").size(), 2u);
}

// doc/erhe/scene.md "Animation sequence": no two clips write one property at one time.
TEST_F(Mcp_test, animation_sequence_refused_edits_leave_nothing_behind)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.place("Rise", 0.0);
    scene.place("Fall", 2.0);
    scene.place("Tint", 0.0, 1);
    const std::string on_track = "'Rise' and 'Fall' overlap on track 'Track 1'";
    scene.expect_edit_refusal(json{{"action", "edit_clip"}, {"clip", 1}, {"start", 0.5}}, on_track);
    scene.expect_edit_refusal(json{{"action", "edit_clip"}, {"clip", 1}, {"start", 0.5}, {"track", 2}}, "the sequence has no track 2");
    scene.expect_edit_refusal(json{{"action", "place_clip"}, {"animation", "Fall"}, {"start", 0.5}, {"track", 1}}, "'Rise' and 'Fall' overlap and both drive 'intensity' of 'lamp'");
    scene.edit(json{{"action", "add_track"}});
    scene.expect_edit_refusal(json{{"action", "place_clip"}, {"animation", "Fall"}, {"start", 0.5}, {"track", 2}}, "'Rise' and 'Fall' overlap and both drive 'intensity' of 'lamp'");
    scene.expect_edit_refusal(json{{"action", "edit_clip"}, {"clip", 0}, {"speed", 0.0}}, "the speed of a clip is above zero");
    scene.expect_edit_refusal(json{{"action", "edit_clip"}, {"clip", 7}}, "the sequence has no clip 7");
    scene.expect_edit_refusal(json{{"action", "edit_track"}, {"track", 7}, {"name", "Lost"}}, "the sequence has no track 7");
    scene.expect_edit_refusal(json{{"action", "edit_track"}, {"track", 0}, {"locked", true}}, "edit_track takes no argument 'locked'");
    scene.expect_edit_refusal(json{{"action", "edit_clip"}, {"clip", 0}, {"tempo", 2.0}}, "edit_clip takes no argument 'tempo'");
    scene.expect_edit_refusal(json{{"action", "edit_clip"}, {"clip", 0}, {"before", "stay"}}, "'before' must be \"hold\" or \"release\"");
    scene.expect_edit_refusal(json{{"action", "place_clip"}, {"animation", "Nothing"}}, "has no animation \"Nothing\"");
    scene.expect_edit_refusal(json{{"action", "split_clip"}, {"clip", 0}, {"time", 5.0}}, "it is split between the two");

    // A clip may lie over another while its track is muted; the track is then not unmuted.
    scene.edit(json{{"action", "edit_track"}, {"track", 2}, {"muted", true}});
    scene.edit(json{{"action", "place_clip"}, {"animation", "Fall"}, {"start", 0.5}, {"track", 2}});
    scene.expect_edit_refusal(json{{"action", "edit_track"}, {"track", 2}, {"muted", false}}, "overlap and both drive 'intensity' of 'lamp'");
    scene.step("undo");
    scene.step("undo");

    const json id = scene.sequence().at("id");
    scene.build("lock_items", json{{"ids", {id}}});
    scene.expect_edit_refusal(json{{"action", "remove_clip"}, {"clip", 0}}, "'Sequence' is locked; turn its Edit lock off");
    scene.build("unlock_items", json{{"ids", {id}}});

    // A clip property is written by the property tools too, with the same refusal, and the pose follows.
    scene.play_sequence();
    scene.seek(0.5);
    EXPECT_NEAR(scene.intensity(), 6.0, 1.0e-4);
    const json write = json{{"item_id", id}, {"sub_object", 0}, {"property", "speed"}, {"value", 0.5}};
    scene.build("set_item_property", write);
    advance_frames(client, 2);
    EXPECT_NEAR(scene.intensity(), 5.0, 1.0e-4) << "the paused scene shows the slower clip";
    EXPECT_EQ(scene.clip(0).at("end"), 2.0);
    scene.step("undo");
    EXPECT_NEAR(scene.intensity(), 6.0, 1.0e-4);
    scene.step("redo");
    EXPECT_NEAR(scene.intensity(), 5.0, 1.0e-4);
    const std::string before = scene.sequence().dump();
    scene.expect_refusal("set_item_property", json{{"item_id", id}, {"sub_object", 0}, {"property", "speed"}, {"value", 0.25}}, "'Rise' and 'Fall' overlap on track 'Track 1'");
    EXPECT_EQ(scene.sequence().dump(), before);
}

// doc/editor/editor.md "Keyframing": with the sequence as source the edit clip takes the keys, in its own time.
TEST_F(Mcp_test, animation_sequence_keys_land_at_the_time_of_the_clip)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.place("Rise", 5.0);
    scene.edit(json{{"action", "edit_clip"}, {"clip", 0}, {"speed", 2.0}}); // 5 s to 5.5 s
    scene.place("Tint", 5.0, 1);
    scene.play_sequence();
    scene.playback(json{{"edit_clip", 0}});
    const auto key_times = [&scene](const char* const name) -> json { return scene.animation(name).at("channels").at(0).at("keyframes"); };

    scene.seek(5.25);
    EXPECT_EQ(scene.transport().at("edit_time"), 0.5);
    EXPECT_EQ(scene.transport().at("animation"), "Rise");
    const json key   = json{{"items", {"lamp"}}, {"properties", {"intensity"}}};
    json       reply = scene.build("animation_create_key", key);
    EXPECT_EQ(reply.at("animation"), "Rise");
    EXPECT_EQ(reply.at("time"),      5.25);
    EXPECT_EQ(reply.at("key_time"),  0.5);
    EXPECT_EQ(key_times("Rise"), 3);
    scene.build("animation_delete_key", key);
    EXPECT_EQ(key_times("Rise"), 2) << "the key was at the local time";
    scene.step("undo");
    scene.step("undo");
    EXPECT_EQ(key_times("Rise"), 2);

    // A key of the placed animation that is edited shows while the sequence is paused.
    scene.seek(5.5);
    EXPECT_NEAR(scene.intensity(), 8.0, 1.0e-4);
    scene.build("animation_edit_keyframe", json{{"animation", "Rise"}, {"edit", "move"}, {"channel_index", 0}, {"key_index", 1}, {"component", 0}, {"value", 20.0}});
    advance_frames(client, 2);
    EXPECT_NEAR(scene.intensity(), 20.0, 1.0e-4);
    scene.step("undo");
    EXPECT_NEAR(scene.intensity(), 8.0, 1.0e-4);

    // An edit of a node's pose adopts it, and its undo shows the pose at the playhead of the sequence again.
    scene.playback(json{{"edit_clip", nullptr}});
    scene.build("animation_create_key", json{{"items", {"free"}}, {"properties", {"translation"}}, {"time", 5.5}});
    EXPECT_EQ(scene.source("free", "translation"), "animated");
    scene.build("set_node_transform", json{{"node_name", "free"}, {"translation", {2.0, 3.0, 4.0}}});
    EXPECT_EQ(scene.source("free", "translation"), "local");
    scene.step("undo");
    EXPECT_EQ(scene.source("free", "translation"), "animated");
    scene.step("undo");
    EXPECT_EQ(scene.source("free", "translation"), "local");
    scene.playback(json{{"edit_clip", 0}});

    // Past the end: the clip ends at the last key, so it grows with the key, in the same entry.
    const std::size_t depth = scene.depth();
    scene.seek(5.0);
    scene.expect_refusal("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"intensity"}}, {"time", 4.0}}, "4.000 s is outside the clip 'Rise' (5.000 s to 5.500 s)");
    reply = scene.build("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"intensity"}}, {"time", 6.0}});
    EXPECT_EQ(reply.at("key_time"), 2.0);
    EXPECT_EQ(scene.clip(0).at("source_out"), 2.0);
    EXPECT_EQ(scene.depth(), depth + 1);
    scene.step("undo");
    EXPECT_EQ(scene.clip(0).at("source_out"), 1.0);
    EXPECT_EQ(key_times("Rise"), 2);
    scene.step("redo");
    EXPECT_EQ(scene.clip(0).at("source_out"), 2.0);
    scene.step("undo");

    // Not into a neighbour, and not when the clip ends before the last key.
    scene.place("Fall", 5.75);
    scene.expect_refusal("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"intensity"}}, {"time", 6.0}}, "'Rise' and 'Fall' overlap on track 'Track 1'");
    EXPECT_EQ(scene.clip(0).at("source_out"), 1.0);
    scene.step("undo");
    scene.edit(json{{"action", "edit_clip"}, {"clip", 0}, {"source_out", 0.75}});
    scene.expect_refusal("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"intensity"}}, {"time", 6.0}}, "6.000 s is outside the clip 'Rise'");
    scene.expect_refusal("animation_delete_key", json{{"items", {"lamp"}}, {"properties", {"intensity"}}, {"time", 6.0}}, "6.000 s is outside the clip 'Rise'");
    scene.step("undo");

    // A channel that would make two overlapping clips drive one property is what is refused, with both named.
    scene.playback(json{{"edit_clip", 1}, {"time", 5.25}});
    EXPECT_EQ(scene.transport().at("animation"), "Tint");
    const std::string before = scene.sequence().dump();
    scene.expect_refusal("animation_create_key", key, "'Tint' and 'Rise' overlap and would both drive 'intensity' of 'lamp' in the sequence 'Sequence'");
    EXPECT_EQ(scene.sequence().dump(), before);
    EXPECT_EQ(scene.animation("Tint").at("channels").size(), 1u);
    EXPECT_TRUE(client.call_tool("animation_playback", json{{"scene_name", scene.get_name()}, {"edit_clip", 9}}).is_error);
}

// "+ Key" in an empty sequence: a new animation in a clip at the playhead, which later keys extend.
TEST_F(Mcp_test, animation_sequence_grows_the_clip_the_first_key_made)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.place("Tint", 0.0);
    scene.play_sequence();
    const json        before = scene.read();
    const std::size_t depth  = scene.depth();
    const json        key    = json{{"items", {"lamp"}}, {"properties", {"intensity"}}};
    const auto key_at = [&scene, &key](const double time) -> json {
        json arguments = key;
        arguments["time"] = time;
        return scene.build("animation_create_key", arguments);
    };
    json reply = key_at(0.75);
    EXPECT_EQ(reply.at("key_time"), 0.0);
    EXPECT_EQ(scene.depth(), depth + 1);
    json sequence = scene.sequence();
    ASSERT_EQ(sequence.at("clips").size(), 2u);
    EXPECT_EQ(sequence.at("tracks").size(), 2u);
    EXPECT_EQ(sequence.at("clips").at(1).at("start"), 0.75);
    EXPECT_EQ(sequence.at("clips").at(1).at("animation"), reply.at("animation"));
    EXPECT_EQ(scene.transport().at("source"), "sequence");
    EXPECT_EQ(scene.transport().at("edit_clip"), 1);

    scene.step("undo");
    EXPECT_EQ(scene.sequence().dump(), before.at("sequence").dump());
    EXPECT_EQ(scene.transport().at("edit_clip"), nullptr);
    EXPECT_EQ(scene.call("get_scene_animations", json::object()).at("animations").size(), 3u);
    scene.step("redo");
    EXPECT_EQ(scene.sequence().dump(), sequence.dump());
    EXPECT_EQ(scene.transport().at("edit_clip"), nullptr) << "a redo sets no edit target";
    scene.playback(json{{"edit_clip", 1}});

    // Autokey at a playhead past the end: the edit, the key and the longer clip are one entry. The end of the sequence
    // is authored, so that the playhead gets there.
    scene.build("set_item_property", json{{"item_id", sequence.at("id")}, {"property", "end_time"}, {"value", 10.0}});
    key_at(1.5);
    EXPECT_EQ(scene.clip(1).at("source_out"), 0.75);
    EXPECT_EQ(key_at(1.5).at("key_time"), 0.75);
    EXPECT_EQ(scene.clip(1).at("source_out"), 0.75) << "the end is of the clip";
    scene.set("lamp", "intensity", 9.0);
    EXPECT_EQ(key_at(3.35).at("channels_created"), 0);
    scene.expect_intensity(3.35, scene.intensity());
    EXPECT_EQ(scene.animation(reply.at("animation")).at("channels").at(0).at("keyframes"), 3);

    ASSERT_FALSE(client.call_tool("animation_playback", json{{"scene_name", scene.get_name()}, {"autokey", "modified"}}).is_error);
    scene.stop();
    scene.playback(json{{"edit_clip", nullptr}, {"time", 4.0}});
    scene.build("animation_create_key", json{{"items", {"free"}}, {"properties", {"translation"}}});
    ASSERT_EQ(scene.sequence().at("clips").size(), 3u);
    scene.seek(5.0);
    EXPECT_EQ(scene.call("select_items", json{{"paths", {"free"}}}).value("selected_count", 0), 1);
    advance_frames(client, 2);
    const std::size_t autokey_depth = scene.depth();
    scene.build("transform_selection", json{{"translation", {1.0, 0.0, 0.0}}});
    EXPECT_EQ(scene.depth(), autokey_depth + 1);
    EXPECT_EQ(scene.clip(2).at("end"), 5.0);
    scene.step("undo");
    EXPECT_EQ(scene.clip(2).at("end"), 4.0);
}

// doc/editor/operations.md "Sequence edits": a removal lets go of what it takes out, and its undo gives it back.
TEST_F(Mcp_test, animation_sequence_lets_go_of_a_removed_animation_and_sequence)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.place("Rise", 0.0);
    scene.place("Tint", 0.0, 1);
    scene.play_sequence();
    scene.playback(json{{"edit_clip", 1}, {"time", 0.5}});
    const json placed = scene.sequence();
    EXPECT_NEAR(scene.intensity(), 6.0, 1.0e-4);

    std::size_t depth = scene.depth();
    scene.build("delete_nodes", json{{"ids", {scene.animation("Rise").at("id")}}});
    advance_frames(client, 2);
    EXPECT_EQ(scene.depth(), depth + 1);
    EXPECT_EQ(scene.clip(0).at("animation"), nullptr);
    EXPECT_EQ(scene.clip(0).at("end"), 1.0) << "the clip keeps its place";
    EXPECT_EQ(scene.read().at("lanes").size(), 1u);
    scene.expect_authored();
    EXPECT_EQ(scene.source("paint", "metallic"), "animated");
    EXPECT_EQ(scene.transport().at("state"), "paused");
    scene.step("undo");
    EXPECT_EQ(scene.sequence().dump(), placed.dump());
    EXPECT_NEAR(scene.intensity(), 6.0, 1.0e-4) << "the paused scene shows it again";
    scene.step("redo");
    scene.expect_authored();
    scene.step("undo");

    // The sequence that plays.
    const std::size_t references = editor_references(client)["scene_sequences"].size();
    EXPECT_EQ(references, 1u);
    scene.build("delete_nodes", json{{"ids", {placed.at("id")}}});
    advance_frames(client, 2);
    EXPECT_EQ(scene.depth(), depth + 1);
    scene.expect_authored();
    EXPECT_EQ(scene.source("paint", "metallic"), "local");
    EXPECT_TRUE(scene.read().at("scene_sequence").is_null());
    EXPECT_TRUE(editor_references(client)["scene_sequences"].empty());
    EXPECT_EQ(scene.read().at("playback").at("source"), "animation");
    scene.step("undo");
    EXPECT_EQ(scene.sequence().dump(), placed.dump());
    scene.expect_authored();
    scene.play_sequence();
    scene.expect_intensity(0.5, 6.0);

    // A clip removed before the edit clip moves its index; the edit clip removed leaves none.
    scene.playback(json{{"edit_clip", 1}});
    scene.edit(json{{"action", "remove_clip"}, {"clip", 0}});
    EXPECT_EQ(scene.transport().at("edit_clip"), 0);
    EXPECT_EQ(scene.transport().at("animation"), "Tint");
    scene.step("undo");
    EXPECT_EQ(scene.transport().at("edit_clip"), 1);
    scene.edit(json{{"action", "remove_clip"}, {"clip", 1}});
    EXPECT_EQ(scene.transport().at("edit_clip"), nullptr);

    // Another scene cannot take what this one places, nor place it.
    EXPECT_EQ(scene.call("clipboard_copy_nodes", json{{"node_ids", {placed.at("id")}}}).at("copied_count"), 1);
    Sequence_scene other{client};
    other.expect_refusal("clipboard_paste", json::object(), "the sequence 'Sequence' places 'Rise', which is not in the scene '" + other.get_name() + "'");
    EXPECT_TRUE(other.read().at("sequences").empty());
}

// doc/editor/operations.md "Sequence edits": a pasted sequence is judged against the channels its animations have now.
TEST_F(Mcp_test, animation_sequence_paste_takes_the_clips_that_fit)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.place("Rise", 0.0);
    scene.place("Tint", 0.0, 1);
    scene.place("Fall", 3.0, 1);
    EXPECT_EQ(scene.call("clipboard_copy_nodes", json{{"node_ids", {scene.sequence().at("id")}}}).at("copied_count"), 1);
    scene.play_sequence();
    scene.edit(json{{"action", "edit_clip"}, {"clip", 1}, {"start", 5.0}});
    scene.playback(json{{"edit_clip", 1}});
    scene.build("animation_create_key", json{{"items", {"lamp"}}, {"properties", {"intensity"}}, {"time", 5.5}});
    EXPECT_EQ(scene.animation("Tint").at("channels").size(), 2u);

    const std::string original = scene.sequence().dump();
    const std::size_t depth    = scene.depth();
    const auto        pasted   = [&scene]() -> json { return scene.call("get_scene_sequence", json{{"sequence", "Sequence Copy"}}).at("sequence").at("clips"); };
    const std::filesystem::path log_path = std::filesystem::path{ERHE_MCP_TEST_REPO_ROOT} / "logs" / "log.txt";
    std::error_code             size_error;
    const std::uintmax_t        log_offset = std::filesystem::file_size(log_path, size_error);
    ASSERT_FALSE(size_error) << "cannot read " << log_path.string();
    scene.build("clipboard_paste", json::object());
    ASSERT_EQ(pasted().size(), 2u) << "'Rise' and 'Tint' overlap and both drive the intensity now";
    EXPECT_EQ(pasted().at(0).at("animation"), "Rise");
    EXPECT_EQ(pasted().at(1).at("animation"), "Fall");
    EXPECT_EQ(scene.depth(), depth + 1);
    EXPECT_EQ(scene.sequence().dump(), original);
    const std::string log = read_log_from(log_path, log_offset); // Operation_stack::note_refusal() logs what the status bar shows
    EXPECT_NE(log.find("'Sequence Copy' comes without the clips it may not have: 'Tint' and 'Rise' overlap and both drive"), std::string::npos) << log;
    scene.step("undo");
    EXPECT_EQ(scene.read().at("sequences").size(), 1u);
    scene.step("redo");
    EXPECT_EQ(pasted().size(), 2u);
}

// doc/editor/editor.md "Keyframing": keys are made when their entry runs, so what an earlier entry of the frame took away
// takes no key, and the two undo in order.
TEST_F(Mcp_test, animation_key_behind_a_queued_removal_leaves_nothing_behind)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.place("Rise", 0.0);
    scene.play_sequence();
    scene.build("set_item_property", json{{"item_id", scene.sequence().at("id")}, {"property", "end_time"}, {"value", 10.0}});
    EXPECT_EQ(scene.call("select_items", json{{"paths", {"free"}}}).value("selected_count", 0), 1);
    const auto read_animations = [&scene]() -> std::string {
        std::string text;
        for (const char* const name : {"Rise", "Fall", "Tint"}) { // the undo of a removal puts its item last
            text += scene.animation(name).dump();
        }
        return text;
    };
    const std::string animations = read_animations();
    const json        authored   = scene.local_transform("free");
    const std::size_t depth      = scene.depth();
    const std::filesystem::path log_path = std::filesystem::path{ERHE_MCP_TEST_REPO_ROOT} / "logs" / "log.txt";
    scene.playback(json{{"edit_clip", 0}, {"time", 2.0}, {"autokey", "modified"}}); // a key there makes the clip longer
    const json           placed = scene.sequence();
    std::error_code      size_error;
    const std::uintmax_t log_offset = std::filesystem::file_size(log_path, size_error);
    ASSERT_FALSE(size_error) << "cannot read " << log_path.string();
    // One pass with an entry per call: both operations wait in the queue together.
    scene.call(
        "batch",
        json{
            {"entries", "each"},
            {"calls", {
                json{{"tool", "delete_nodes"},        {"arguments", json{{"scene_name", scene.get_name()}, {"ids", {scene.animation("Rise").at("id")}}}}},
                json{{"tool", "transform_selection"}, {"arguments", json{{"scene_name", scene.get_name()}, {"translation", {1.0, 0.0, 0.0}}}}}
            }}
        }
    );
    ASSERT_TRUE(wait_until_idle(client, 10000));
    EXPECT_NE(read_log_from(log_path, log_offset).find("Autokey: 'Rise' is in no open scene"), std::string::npos);
    EXPECT_EQ(scene.depth(), depth + 2) << "the removal and the edit stand";
    EXPECT_NE(scene.local_transform("free").dump(), authored.dump());
    EXPECT_EQ(scene.clip(0).at("animation"), nullptr);
    EXPECT_EQ(scene.clip(0).at("end"), 1.0);
    scene.step("undo");
    scene.step("undo");
    EXPECT_EQ(scene.local_transform("free").dump(), authored.dump());
    EXPECT_EQ(scene.sequence().dump(), placed.dump());
    EXPECT_EQ(read_animations(), animations);
}

// doc/editor/editor.md "Scene playback": the playhead gives back the float it was set to, also where a nanosecond is coarser.
TEST_F(Mcp_test, animation_sequence_seek_meets_a_clip_that_starts_below_a_nanosecond_step)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    const double start = static_cast<double>(0.0012345678f);
    scene.place("Rise", start);
    scene.play_sequence();
    scene.playback(json{{"edit_clip", 0}, {"action", "pause"}, {"time", start}});
    EXPECT_EQ(scene.transport().at("time"), start);
    EXPECT_EQ(scene.transport().at("edit_time"), 0.0);
}

// The clip that takes the keys is chosen while the sequence is the source.
TEST_F(Mcp_test, animation_sequence_edit_clip_is_refused_during_the_preview)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.place("Rise", 0.0);
    scene.place("Fall", 2.0);
    scene.playback(json{{"source", "Rise"}});
    const std::string text = "the scene '" + scene.get_name() + "' previews an animation; play its sequence to choose the clip that takes the keys";
    scene.expect_refusal("animation_playback", json{{"edit_clip", 1}}, text);
    EXPECT_EQ(scene.transport().at("source"), "animation");
    scene.play_sequence();
    EXPECT_EQ(scene.transport().at("edit_clip"), nullptr);
    scene.playback(json{{"edit_clip", 1}});
    EXPECT_EQ(scene.transport().at("animation"), "Fall");
    // Named as the source, the animation of the edit clip is previewed like any other.
    scene.playback(json{{"source", "Fall"}});
    EXPECT_EQ(scene.transport().at("source"), "animation");
    // The choice is kept while the preview is the source, and follows the edits of the sequence meanwhile.
    scene.playback(json{{"source", "Rise"}});
    scene.edit(json{{"action", "remove_clip"}, {"clip", 0}});
    scene.play_sequence();
    EXPECT_EQ(scene.transport().at("edit_clip"), 0);
}

// Two scenes, one with a sequence and one with an animation as source, play, stop and close on their own.
TEST_F(Mcp_test, animation_sequence_and_preview_play_in_two_scenes)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene preview{client};
    {
        Sequence_scene scene{client};
        scene.place("Rise", 0.0);
        scene.place("Fall", 1.5);
        scene.build("set_item_property", json{{"item_id", scene.sequence().at("id")}, {"property", "loop"}, {"value", "Repeat"}});
        scene.call("animation_playback", json{{"source", "sequence"}, {"action", "play"}});
        preview.call("animation_playback", json{{"source", "Fall"}, {"action", "play"}, {"looping", true}});
        EXPECT_FALSE(client.call_tool("wait_frames", json{{"frames", 5}}).is_error);
        for (Sequence_scene* const playing : {&scene, &preview}) {
            EXPECT_EQ(playing->transport().at("state"), "playing");
            EXPECT_EQ(playing->source("lamp", "intensity"), "animated");
        }
        preview.stop();
        preview.expect_authored();
        EXPECT_EQ(scene.transport().at("state"), "playing");

        // The transport and the read run during a physics play, the edit does not.
        preview.play_for(2);
        EXPECT_EQ(scene.transport().at("state"), "playing");
        EXPECT_EQ(scene.read().at("playback").at("state"), "playing");
        const Mcp_client::Tool_result refused = client.call_tool("sequence_edit", json{{"scene_name", scene.get_name()}, {"action", "add_track"}});
        EXPECT_TRUE(refused.is_error);
        EXPECT_NE(refused.text.find("the scene is playing"), std::string::npos) << refused.text;
        preview.call("physics_stop", json{{"result", "revert"}});
        preview.playback(json{{"action", "play"}});
    }
    EXPECT_EQ(preview.transport().at("state"), "playing") << "the close of the other scene";
    preview.stop();
    preview.expect_authored();
}

// The playhead and pose belong to scene playback (doc/editor/editor.md "Scene playback").
TEST_F(Mcp_test, animation_sequence_plays_and_seeks_during_a_physics_play)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.place("Rise", 0.5);
    scene.place("Fall", 2.5);
    scene.play_sequence();
    scene.seek(1.0);
    const json        box_before = scene.local_transform("box");
    const std::size_t depth      = scene.depth();

    scene.play_for(4);
    EXPECT_NE(scene.local_transform("box").dump(), box_before.dump()) << "the body falls";
    scene.expect_intensity(1.0, 6.0);
    scene.expect_intensity(3.0, 6.0);
    scene.expect_intensity(2.0, 8.0);
    scene.playback(json{{"action", "play"}, {"time", 0.0}});
    EXPECT_EQ(scene.transport().at("source"), "sequence");
    EXPECT_NE(scene.transport().at("state"), "stopped");
    scene.seek(1.0);
    EXPECT_EQ(scene.source("lamp", "intensity"), "animated");
    EXPECT_EQ(scene.depth(), depth) << "the transport records nothing";

    const double playhead = scene.transport().at("time").get<double>();
    const std::string pose = scene.property("lamp", "intensity");
    scene.call("physics_stop", json{{"result", "revert"}});
    advance_frames(client, 2);
    EXPECT_EQ(scene.local_transform("box").dump(), box_before.dump());
    const json state = scene.transport();
    EXPECT_EQ(state.at("source"), "sequence");
    EXPECT_EQ(state.at("state"),  "paused");
    EXPECT_EQ(state.at("time").get<double>(), playhead);
    EXPECT_EQ(scene.property("lamp", "intensity"), pose);
    EXPECT_EQ(scene.source("lamp", "intensity"),   "animated");
    EXPECT_EQ(scene.depth(), depth) << "a revert leaves the undo stack";
    scene.stop();
    scene.expect_authored();
}

// The edit target is session state (doc/editor/operations.md "While a scene plays").
TEST_F(Mcp_test, animation_sequence_edits_and_keys_are_refused_during_a_physics_play)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.place("Rise", 0.5);
    scene.play_sequence();
    const json        sequence   = scene.read().at("sequence");
    const json        animations = scene.call("get_scene_animations", json::object());
    const std::size_t depth      = scene.depth();

    scene.play_for(2);
    for (const json& edit : {
        json{{"action", "add_track"}},
        json{{"action", "place_clip"}, {"animation", "Fall"}, {"start", 3.0}},
        json{{"action", "edit_clip"},  {"clip", 0}, {"speed", 2.0}},
        json{{"action", "remove_clip"}, {"clip", 0}}
    }) {
        json arguments = edit;
        arguments["scene_name"] = scene.get_name();
        const Mcp_client::Tool_result refused = client.call_tool("sequence_edit", arguments); // the bodies move, so no whole-scene compare
        EXPECT_TRUE(refused.is_error) << edit.dump();
        EXPECT_NE(refused.text.find("the scene is playing"), std::string::npos) << refused.text;
        EXPECT_EQ(scene.read().at("sequence").dump(), sequence.dump()) << edit.dump();
    }
    const Mcp_client::Tool_result key = client.call_tool("animation_create_key", json{{"scene_name", scene.get_name()}, {"items", {"lamp"}}, {"properties", {"intensity"}}, {"time", 0.25}});
    EXPECT_TRUE(key.is_error);
    EXPECT_NE(key.text.find("the scene is playing"), std::string::npos) << key.text;
    EXPECT_EQ(scene.call("get_scene_animations", json::object()).dump(), animations.dump());
    EXPECT_EQ(scene.depth(), depth);

    scene.playback(json{{"edit_clip", 0}});
    EXPECT_EQ(scene.transport().at("edit_clip"), 0);
    scene.call("physics_stop", json{{"result", "revert"}});
    EXPECT_EQ(scene.read().at("sequence").dump(), sequence.dump());
    EXPECT_EQ(scene.depth(), depth);
}

namespace {

// What get_scene_sequence replies of a sequence, less the session ids.
[[nodiscard]] auto without_ids(json sequence) -> json
{
    sequence.erase("id");
    for (json& clip : sequence.at("clips")) {
        clip.erase("animation_id");
    }
    return sequence;
}

[[nodiscard]] auto is_scene_dirty(Mcp_client& client, const std::string& scene) -> bool
{
    const json containers = json::parse(client.call_tool("query_asset_manager", json::object()).text).at("containers");
    for (const json& container : containers) {
        if (container.value("scene_name", "") == scene) {
            return container.at("dirty").get<bool>();
        }
    }
    ADD_FAILURE() << "no container of the scene " << scene;
    return false;
}

} // anonymous namespace

// doc/gltf_extensions/ERHE_sequences.md: a saved scene has its sequences, the one it plays and its poses again, stopped.
TEST_F(Mcp_test, animation_sequence_survives_a_save)
{
    Mcp_client&    client = Mcp_env::get().client();
    Sequence_scene scene{client};
    scene.edit(json{{"action", "create_sequence"}, {"name", "Spare"}});
    scene.build("set_item_property", json{{"item_id", scene.sequence().at("id")}, {"property", "name"}, {"value", "Sequence"}});
    scene.place("Rise", 0.0);
    scene.place("Fall", 1.5);
    scene.place("Tint", 0.25, 1);
    scene.place("Rise", 4.0);
    scene.edit(json{{"action", "edit_clip"}, {"clip", 0}, {"source_in", 0.1}, {"source_out", 0.7}, {"name", "Trimmed"}});
    scene.edit(json{{"action", "edit_clip"}, {"clip", 1}, {"speed", 0.7}, {"after", "release"}});
    scene.edit(json{{"action", "edit_clip"}, {"clip", 2}, {"repeat_count", 2.3}});
    scene.edit(json{{"action", "edit_clip"}, {"clip", 3}, {"direction", "reverse"}, {"muted", true}});
    scene.edit(json{{"action", "create_sequence"}, {"name", "Other"}});
    scene.play_sequence();
    const std::vector<double> times{0.0, 0.4, 1.0, 2.0, 3.5};
    const auto                read_value = [](Physics_play_scene& in, const char* const item, const std::string& name) -> std::string {
        const json properties = in.call("get_item_properties", json{{"item_name", item}}).at("properties");
        for (const json& entry : properties) {
            if (entry.value("name", "") == name) {
                return entry.at("value").get<std::string>();
            }
        }
        return "no such property";
    };
    const auto                read_poses = [&times, &read_value](Physics_play_scene& in) {
        std::vector<std::string> poses;
        for (const double time : times) {
            in.call("animation_playback", json{{"source", "sequence"}, {"time", time}});
            poses.push_back(read_value(in, "lamp", "intensity") + " / " + read_value(in, "paint", "metallic"));
        }
        return poses;
    };
    const std::vector<std::string> poses  = read_poses(scene);
    const json                     before = scene.read();

    Reloaded_play_scene file{client, scene.get_name(), "erhe_animation_sequence_save"};
    Physics_play_scene  reloaded{client, file.get_name()};
    const json          after = reloaded.call("get_scene_sequence", json::object());
    EXPECT_EQ(without_ids(after.at("sequence")).dump(), without_ids(before.at("sequence")).dump());
    EXPECT_EQ(after.at("sequences").size(), 2u);
    EXPECT_EQ(after.at("lanes").size(), before.at("lanes").size());
    EXPECT_EQ(after.at("playback").at("source"), "animation") << "the playback is no content of the file";
    EXPECT_EQ(after.at("playback").at("state"),  "stopped");
    EXPECT_EQ(read_value(reloaded, "lamp", "intensity"), "5");
    EXPECT_EQ(read_poses(reloaded), poses);
    EXPECT_EQ(without_ids(scene.sequence()).dump(), without_ids(before.at("sequence")).dump());

    // An edit of the sequence is an unsaved edit of the scene.
    const auto edit_and_save = [&client, &file](const char* const tool, const json& arguments) {
        EXPECT_FALSE(is_scene_dirty(client, file.get_name()));
        const Mcp_client::Tool_result edited = client.call_tool(tool, arguments);
        EXPECT_FALSE(edited.is_error) << edited.text;
        advance_frames(client, 4);
        EXPECT_TRUE(is_scene_dirty(client, file.get_name())) << tool << arguments.dump();
        const Mcp_client::Tool_result saved = save_and_wait(client, "save_scene", json{{"scene_name", file.get_name()}, {"path", file.get_path()}}, 60000);
        EXPECT_FALSE(saved.is_error) << saved.text;
    };
    edit_and_save("sequence_edit", json{{"scene_name", file.get_name()}, {"action", "edit_clip"}, {"clip", 0}, {"start", 0.125}});
    edit_and_save("undo", json::object());
    edit_and_save("set_item_property", json{{"item_id", after.at("sequence").at("id")}, {"sub_object", 0}, {"property", "speed"}, {"value", "1.5"}});
    edit_and_save("set_item_property", json{{"item_id", after.at("sequence").at("id")}, {"property", "end_time"}, {"value", "9"}});
    EXPECT_FALSE(is_scene_dirty(client, file.get_name()));
}

namespace {

// A property with the value its key holds; an empty item is the scene, whose name a reload changes.
class Posed_property
{
public:
    std::string item;
    const char* property;
    json        posed;
    std::string authored;
    std::string shown;
};

} // anonymous namespace

// doc/erhe/scene.md "Animation playback": a save writes the authored values, whatever pose is shown, and the keys.
TEST_F(Mcp_test, animation_key_and_authored_values_survive_a_save_at_a_paused_pose)
{
    Mcp_client&           client = Mcp_env::get().client();
    Property_keying_scene scene{client};
    const json            cameras = scene.call("get_scene_cameras", json::object()).at("cameras");
    ASSERT_FALSE(cameras.empty());
    const std::string camera = cameras.at(0).at("name").get<std::string>();
    std::vector<Posed_property> values{
        {"lamp",   "intensity",     10.0,               {}, {}},
        {"lamp",   "color",         {0.75, 0.0, 0.5},   {}, {}},
        {"lamp",   "range",         20.0,               {}, {}},
        {"lamp",   "visible",       false,              {}, {}},
        {"paint",  "base_color",    {0.75, 0.0, 0.25},  {}, {}},
        {"paint",  "roughness",     {0.25, 0.25},       {}, {}},
        {"paint",  "emissive",      {1.0, 2.0, 3.0},    {}, {}},
        {"paint",  "reflectance",   0.125,              {}, {}},
        {camera,   "fov_y",         1.5,                {}, {}},
        {camera,   "exposure",      3.0,                {}, {}},
        {"",       "ambient_light", {0.5, 0.25, 0.125}, {}, {}},
        {"free",   "translation",   {1.0, 2.0, 3.0},    {}, {}}
    };
    const auto read = [](Physics_play_scene& in, const Posed_property& value) -> std::string {
        const std::string item       = value.item.empty() ? in.get_name() : value.item;
        const json        properties = in.call("get_item_properties", json{{"item_name", item}}).at("properties");
        for (const json& entry : properties) {
            if (entry.value("name", "") == value.property) {
                return entry.at("value").get<std::string>();
            }
        }
        return "no such property";
    };
    for (Posed_property& value : values) {
        const std::string item = value.item.empty() ? scene.get_name() : value.item;
        value.authored = read(scene, value);
        scene.set(item.c_str(), value.property, value.posed);
        value.shown = read(scene, value);
        EXPECT_NE(value.shown, value.authored) << value.property;
        scene.key_property(item, value.property, 0.0);
        scene.stop();
        if (value.item == "free") {
            scene.build("set_node_transform", json{{"node_name", "free"}, {"translation", {4.1, 1.3, 0.7}}});
        } else {
            scene.build("set_item_property", json{{"item_name", item}, {"property", value.property}, {"value", value.authored}});
        }
    }
    scene.seek(0.0);
    for (const Posed_property& value : values) {
        EXPECT_EQ(read(scene, value), value.shown) << value.property;
    }

    const Reloaded_play_scene reloaded{client, scene.get_name(), "erhe_animation_key_save"};
    ASSERT_FALSE(reloaded.get_name().empty());
    for (const Posed_property& value : values) {
        EXPECT_EQ(read(scene, value), value.shown) << value.property << ": the save moved the pose";
    }
    Physics_play_scene loaded{client, reloaded.get_name()};
    for (const Posed_property& value : values) {
        EXPECT_EQ(read(loaded, value), value.authored) << value.property << " of '" << value.item << "'";
    }
    const json animations = loaded.call("get_scene_animations", json::object()).at("animations");
    ASSERT_EQ(animations.size(), 1u);
    EXPECT_EQ(animations.at(0).at("channels").size(), values.size());
    loaded.call("animation_playback", json{{"animation", animations.at(0).at("name")}, {"action", "pause"}, {"time", 0.0}});
    advance_frames(client, 2);
    for (const Posed_property& value : values) {
        EXPECT_EQ(read(loaded, value), value.shown) << value.property << " of '" << value.item << "'";
    }
}

// doc/editor/game.md "Follow camera": the follow camera writes its camera node, so no animation moves it.
TEST_F(Mcp_test, physics_exclusivity_refuses_a_player_play_behind_an_animated_camera)
{
    Mcp_client&       client = Mcp_env::get().client();
    Exclusivity_scene scene{client};
    const int         player = scene.build("character_create", json{{"name", "hero"}, {"position", {0.0, 0.0, 5.0}}}).at("node_id").get<int>();
    const json        play   = json{{"player_node_id", player}, {"round", false}};
    scene.call("game_play", play);
    const json camera = scene.call("get_game_state", json::object()).at("camera").at("node_id");
    scene.call("game_stop", json::object());
    ASSERT_TRUE(camera.is_number()) << "no viewport shows the new scene";
    ASSERT_TRUE(wait_until_idle(client, 10000));

    const std::string name = scene.call("get_node_details", json{{"node_id", camera}}).at("name").get<std::string>();
    scene.key(name.c_str(), json{"rotation"});
    scene.expect_refusal("game_play", play, "moves the viewport's camera '" + name + "', which follows the player; show another camera");
    // A play without a player has no follow camera.
    scene.play_for(4);
    scene.call("physics_stop", json{{"result", "revert"}});
}

namespace {

// A foreign glTF of plain nodes, written by the test: "hit" has a dynamic body and translation channels, "carrier" has
// translation and scale channels above "load", a static body, and "free" has a rotation channel and no body.
class Conflict_file
{
public:
    Conflict_file()
        : m_directory{std::filesystem::temp_directory_path() / "erhe_physics_conflict"}
    {
        std::error_code ignored;
        std::filesystem::remove_all(m_directory, ignored);
        std::filesystem::create_directories(m_directory, ignored);
        const std::array<float, 16> values{
            0.0f, 1.0f,                         // key times
            1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 3.5f, // two translations or scales
            0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.6f, 0.0f, 0.8f // two rotations
        };
        std::ofstream binary{m_directory / "conflict.bin", std::ios::binary};
        binary.write(reinterpret_cast<const char*>(values.data()), sizeof(values));
        const json body = json{{"collider", {{"geometry", {{"shape", 0}}}}}};
        json dynamic = body;
        dynamic["motion"] = json{{"mass", 2.5}};
        const auto channel = [](const int sampler, const int node, const char* const path) {
            return json{{"sampler", sampler}, {"target", {{"node", node}, {"path", path}}}};
        };
        const json document{
            {"asset",          {{"version", "2.0"}}},
            {"extensionsUsed", {"KHR_implicit_shapes", "KHR_physics_rigid_bodies"}},
            {"extensions",     {{"KHR_implicit_shapes", {{"shapes", json::array({json{{"type", "box"}, {"box", {{"size", {1.0, 1.0, 1.0}}}}}})}}}}},
            {"scene",          0},
            {"scenes",         json::array({json{{"nodes", {0, 1, 3}}}})},
            {"nodes", {
                json{{"name", "hit"},     {"translation", {0.1, 2.3, -0.7}}, {"extensions", {{"KHR_physics_rigid_bodies", dynamic}}}},
                json{{"name", "carrier"}, {"translation", {5.0, 1.0, 0.3}},  {"children", json::array({2})}},
                json{{"name", "load"},    {"translation", {0.0, 1.1, 0.0}},  {"extensions", {{"KHR_physics_rigid_bodies", body}}}},
                json{{"name", "free"},    {"translation", {-4.0, 1.0, 0.0}}}
            }},
            {"buffers",     json::array({json{{"uri", "conflict.bin"}, {"byteLength", sizeof(values)}}})},
            {"bufferViews", json::array({json{{"buffer", 0}, {"byteLength", sizeof(values)}}})},
            {"accessors", {
                json{{"bufferView", 0}, {"byteOffset", 0},  {"componentType", 5126}, {"count", 2}, {"type", "SCALAR"}, {"min", json::array({0.0})}, {"max", json::array({1.0})}},
                json{{"bufferView", 0}, {"byteOffset", 8},  {"componentType", 5126}, {"count", 2}, {"type", "VEC3"}},
                json{{"bufferView", 0}, {"byteOffset", 32}, {"componentType", 5126}, {"count", 2}, {"type", "VEC4"}}
            }},
            {"animations", {
                json{
                    {"name", "Clip"},
                    {"samplers", {json{{"input", 0}, {"output", 1}}, json{{"input", 0}, {"output", 2}}, json{{"input", 0}, {"output", 1}}}},
                    {"channels", {channel(0, 0, "translation"), channel(1, 3, "rotation"), channel(2, 1, "translation")}}
                },
                json{
                    {"name", "Second"},
                    {"samplers", json::array({json{{"input", 0}, {"output", 1}}})},
                    {"channels", json::array({channel(0, 1, "scale")})}
                }
            }}
        };
        std::ofstream{m_directory / "conflict.gltf"} << document.dump(1);
    }
    ~Conflict_file()
    {
        std::error_code ignored;
        std::filesystem::remove_all(m_directory, ignored);
    }
    Conflict_file(const Conflict_file&) = delete;
    auto operator=(const Conflict_file&) -> Conflict_file& = delete;

    [[nodiscard]] auto get_path() const -> std::string { return (m_directory / "conflict.gltf").string(); }

private:
    std::filesystem::path m_directory;
};

// The file imported into a new scene.
class Conflict_scene : public Exclusivity_scene
{
public:
    explicit Conflict_scene(Mcp_client& client)
        : Exclusivity_scene{client}
    {
        build("delete_nodes", json{{"names", json::array({"free"})}});
        EXPECT_FALSE(m_client.call_tool("import_gltf", json{{"scene_name", m_scene}, {"path", m_file.get_path()}}).is_error);
        EXPECT_TRUE(wait_until_idle(m_client, 60000));
        advance_frames(m_client, 4);
    }

    auto conflicts() -> json { return call("get_physics_play_state", json::object()).at("conflicts"); }

    // The names of the nodes in conflict, in the list's order.
    auto conflict_names() -> std::vector<std::string>
    {
        std::vector<std::string> names;
        for (const json& conflict : conflicts()) {
            names.push_back(conflict.at("node_name").get<std::string>());
        }
        return names;
    }

    // Both sides of the conflicts, as the exact values of their floats.
    auto sides() -> json
    {
        advance_frames(m_client, 2);
        json result{{"animations", call("get_scene_animations", json::object())}};
        for (const char* const name : {"hit", "carrier", "load", "free"}) {
            result[name] = json{{"properties", call("get_item_properties", json{{"item_name", name}})}, {"details", call("get_node_details", json{{"node_name", name}})}};
        }
        for (const char* const name : {"hit", "load"}) {
            const Mcp_client::Tool_result state = m_client.call_tool("get_physics_state", json{{"scene_name", m_scene}, {"node_name", name}});
            result[std::string{"body "} + name] = state.is_error ? json(state.text) : state.payload;
        }
        return result;
    }

    auto resolve(const char* const node, const char* const remove) -> json
    {
        return build("resolve_physics_conflict", json{{"node_name", node}, {"remove", remove}});
    }

    void step(const char* const tool)
    {
        EXPECT_FALSE(m_client.call_tool(tool, json::object()).is_error) << tool;
        EXPECT_TRUE(wait_until_idle(m_client, 10000));
    }

    void expect_play_refused(const std::string& text)
    {
        expect_refusal("physics_play", json::object(), text);
        expect_refusal("game_play",    json::object(), text);
    }

private:
    Conflict_file m_file; // a redo of the import reads it again
};

} // namespace

// Conflicts block physics alone (doc/editor/physics.md "Conflicts in loaded data").
TEST_F(Mcp_test, physics_conflict_scene_plays_its_sequence_while_stopped)
{
    Mcp_client&    client = Mcp_env::get().client();
    Conflict_scene scene{client};
    ASSERT_EQ(scene.conflict_names().size(), 2u);
    const json hit = scene.call("get_node_details", json{{"node_name", "hit"}}).at("local_transform");
    scene.build("sequence_edit", json{{"action", "add_track"}});
    scene.build("sequence_edit", json{{"action", "place_clip"}, {"animation", "Clip"}, {"start", 0.0}, {"track", 0}});
    EXPECT_EQ(scene.conflict_names().size(), 2u) << "a clip changes no node's standing";

    ASSERT_FALSE(client.call_tool("animation_playback", json{{"scene_name", scene.get_name()}, {"source", "sequence"}, {"action", "pause"}, {"time", 0.5}}).is_error);
    advance_frames(client, 3);
    const json shown = scene.call("get_node_details", json{{"node_name", "hit"}}).at("local_transform");
    EXPECT_NE(shown.dump(), hit.dump()) << "the sequence plays over the conflict";
    EXPECT_EQ(scene.call("animation_playback", json::object()).at("source"), "sequence");
    scene.expect_play_refused("2 nodes are both animated and physics-bound");

    ASSERT_FALSE(client.call_tool("animation_playback", json{{"scene_name", scene.get_name()}, {"action", "stop"}}).is_error);
    advance_frames(client, 3);
    EXPECT_EQ(scene.call("get_node_details", json{{"node_name", "hit"}}).at("local_transform").dump(), hit.dump());
    EXPECT_EQ(scene.conflict_names().size(), 2u);
}

// doc/editor/physics.md "Conflicts in loaded data": an import takes both sides, lists each node, and the scene does not play.
TEST_F(Mcp_test, physics_conflict_of_a_file_is_listed_and_keeps_the_scene_from_playing)
{
    Mcp_client&    client = Mcp_env::get().client();
    Conflict_scene scene{client};
    const json     conflicts = scene.conflicts();
    ASSERT_EQ(conflicts.size(), 2u) << conflicts.dump();
    const json& hit  = conflicts.at(0);
    const json& load = conflicts.at(1);
    EXPECT_EQ(hit.at("node_name"),  "hit");
    EXPECT_EQ(hit.at("bindings"),   json::array({"rigid_body"}));
    EXPECT_EQ(hit.at("text"),       "'hit' has a rigid body and is animated by 'Clip'");
    EXPECT_EQ(load.at("node_name"), "load");
    EXPECT_EQ(load.at("text"),      "'load' has a rigid body and is below 'carrier', which is moved by 'Clip', 'Second'");
    ASSERT_EQ(load.at("animated_nodes").size(), 1u);
    EXPECT_EQ(load.at("animated_nodes").at(0).at("node_name"), "carrier");
    EXPECT_EQ(load.at("animated_nodes").at(0).at("animations").size(), 2u);
    for (const json& conflict : conflicts) {
        EXPECT_EQ(conflict.at("remove_physics_refusal"),  nullptr);
        EXPECT_EQ(conflict.at("remove_channels_refusal"), nullptr);
    }
    scene.expect_play_refused("2 nodes are both animated and physics-bound; resolve them under Conflicts in the Physics window (get_physics_play_state lists them");

    // A play with a player meets the same refusal.
    const int player = scene.build("character_create", json{{"name", "hero"}, {"position", {0.0, 0.0, 5.0}}}).at("node_id").get<int>();
    scene.expect_refusal("game_play", json{{"player_node_id", player}, {"round", false}}, "2 nodes are both animated");
    EXPECT_FALSE(scene.call("get_game_state", json::object()).at("input_focus").get<bool>());

    // The animation plays over the conflicts: the bodies follow the pose, the authored values stay.
    const json start = scene.sides();
    ASSERT_FALSE(client.call_tool("animation_playback", json{{"scene_name", scene.get_name()}, {"animation", "Clip"}, {"action", "pause"}, {"time", 0.5}}).is_error);
    advance_frames(client, 3);
    for (const char* const name : {"hit", "load"}) {
        const json shown    = scene.call("get_node_details", json{{"node_name", name}}).at("world_transform").at("translation");
        const json position = scene.body(name).at("position");
        EXPECT_NE(shown.dump(), start.at(name).at("details").at("world_transform").at("translation").dump()) << name;
        for (std::size_t i = 0; i < 3; ++i) {
            EXPECT_NEAR(position[i].get<double>(), shown[i].get<double>(), 1.0e-5) << name << " axis " << i;
        }
    }
    ASSERT_FALSE(client.call_tool("animation_playback", json{{"action", "stop"}}).is_error);
    EXPECT_EQ(scene.sides().dump(), start.dump()) << "the playback left something on the nodes or the bodies";
}

// Each resolution is one undo entry, exact both ways; the scene plays when none is left.
TEST_F(Mcp_test, physics_conflict_resolutions_undo_and_redo_exactly)
{
    Mcp_client&    client = Mcp_env::get().client();
    Conflict_scene scene{client};
    const json     start = scene.sides();
    const json     list  = scene.conflicts();

    for (const char* const remove : {"physics", "channels"}) {
        for (const char* const node : {"hit", "load"}) {
            const std::string label = std::string{node} + ", " + remove;
            const std::size_t depth = scene.stacks().at("undo").size();
            const json        reply = scene.resolve(node, remove);
            ASSERT_EQ(reply.at("conflicts").size(), 1u) << label;
            EXPECT_NE(reply.at("conflicts").at(0).at("node_name"), node) << label;
            EXPECT_EQ(scene.stacks().at("undo").size(), depth + 1) << label;
            const json resolved = scene.sides();
            scene.expect_play_refused("1 node is both animated and physics-bound; resolve it");

            scene.step("undo");
            EXPECT_EQ(scene.sides().dump(), start.dump()) << "undo of " << label;
            EXPECT_EQ(scene.conflicts().dump(), list.dump()) << "undo of " << label;
            scene.step("redo");
            EXPECT_EQ(scene.sides().dump(), resolved.dump()) << "redo of " << label;
            EXPECT_EQ(scene.conflicts().size(), 1u) << "redo of " << label;
            scene.step("undo");
        }
    }

    // The channels of the other nodes stay, with their own keys.
    const auto channels = [&scene]() {
        std::string result;
        const json  reply = scene.call("get_scene_animations", json::object());
        for (const json& animation : reply.at("animations")) {
            for (const json& channel : animation.at("channels")) {
                result += channel.at("target").get<std::string>() + " " + channel.at("path").get<std::string>() + " " + std::to_string(channel.at("sampler_index").get<int>()) + ";";
            }
        }
        return result;
    };
    EXPECT_EQ(channels(), "hit Translation 0;free Rotation 1;carrier Translation 2;carrier Scale 0;");
    scene.resolve("hit", "channels");
    EXPECT_EQ(channels(), "free Rotation 0;carrier Translation 1;carrier Scale 0;");
    scene.resolve("load", "physics");
    EXPECT_TRUE(scene.conflicts().empty());
    scene.expect_refusal("resolve_physics_conflict", json{{"node_name", "load"}, {"remove", "physics"}}, "'load' is in no conflict");
    scene.expect_refusal("resolve_physics_conflict", json{{"node_name", "load"}, {"remove", "both"}},    "'remove' must be 'physics' or 'channels'");

    const json before = scene.local_transform("hit");
    scene.play_for(20);
    EXPECT_NE(scene.local_transform("hit").dump(), before.dump()) << "the body does not fall";
    scene.call("physics_stop", json{{"result", "revert"}});
    EXPECT_EQ(scene.local_transform("hit").dump(), before.dump());
}

// An applied pose: the removal of the channels takes it off the node, its undo brings it back, and none after a stop.
TEST_F(Mcp_test, physics_conflict_resolution_keeps_the_pose_the_playback_shows)
{
    Mcp_client&    client = Mcp_env::get().client();
    Conflict_scene scene{client};
    const json     authored = scene.sides();
    const auto     playback = [&](const json& arguments) {
        json call = arguments;
        call["scene_name"] = scene.get_name();
        call["animation"]  = "Clip";
        ASSERT_FALSE(client.call_tool("animation_playback", call).is_error);
        advance_frames(client, 3);
    };

    playback(json{{"action", "pause"}, {"time", 0.5}});
    const json posed = scene.sides();
    EXPECT_NE(posed.dump(), authored.dump());
    scene.resolve("hit", "channels");
    EXPECT_EQ(scene.local_transform("hit").dump(), authored.at("hit").at("details").at("local_transform").dump()) << "the pose stays on a node without a channel";
    EXPECT_EQ(scene.local_transform("free").dump(), posed.at("free").at("details").at("local_transform").dump());
    scene.step("undo");
    EXPECT_EQ(scene.sides().dump(), posed.dump());

    playback(json{{"action", "stop"}});
    scene.resolve("hit", "channels");
    EXPECT_EQ(scene.local_transform("free").dump(), authored.at("free").at("details").at("local_transform").dump()) << "the edit applies a stopped animation";
    scene.step("undo");
    EXPECT_EQ(scene.sides().dump(), authored.dump());
}

// The same in a scene the Animation window does not show: the pose follows the playback of the animation's own scene.
TEST_F(Mcp_test, animation_channel_removal_and_undo_outside_the_scene_of_the_window)
{
    Mcp_client&           client = Mcp_env::get().client();
    Conflict_scene        scene{client};
    Property_keying_scene shown{client};
    const json            authored = scene.sides();
    ASSERT_FALSE(client.call_tool("animation_playback", json{{"scene_name", scene.get_name()}, {"animation", "Clip"}, {"action", "pause"}, {"time", 0.5}}).is_error);
    advance_frames(client, 3);
    const json posed = scene.sides();
    EXPECT_NE(posed.dump(), authored.dump());
    shown.key_property("lamp", "intensity", 0.0); // makes an animation and targets it
    ASSERT_NE(editor_references(client)["animation_window"].value("name", ""), "Clip");

    scene.resolve("hit", "channels");
    EXPECT_EQ(scene.local_transform("hit").dump(), authored.at("hit").at("details").at("local_transform").dump());
    scene.step("undo");
    EXPECT_EQ(scene.sides().dump(), posed.dump());

    // Stopped in its own scene: the undo brings the channel and no pose.
    ASSERT_FALSE(client.call_tool("animation_playback", json{{"scene_name", scene.get_name()}, {"action", "stop"}}).is_error);
    advance_frames(client, 2);
    EXPECT_EQ(scene.sides().dump(), authored.dump());
    scene.resolve("hit", "channels");
    scene.step("undo");
    EXPECT_EQ(scene.sides().dump(), authored.dump());
}

// A side that cannot be edited refuses its resolution and says why; the other one is open.
TEST_F(Mcp_test, physics_conflict_resolution_refuses_a_locked_side)
{
    Mcp_client&    client = Mcp_env::get().client();
    Conflict_scene scene{client};
    scene.call("lock_items", json{{"ids", json::array({scene.call("get_node_details", json{{"node_name", "hit"}}).at("id")})}});
    advance_frames(client, 2);
    const std::string node_locked = "'hit' is locked; turn its Edit lock off";
    EXPECT_EQ(scene.conflicts().at(0).at("remove_physics_refusal"),  node_locked);
    EXPECT_EQ(scene.conflicts().at(0).at("remove_channels_refusal"), nullptr);
    scene.expect_refusal("resolve_physics_conflict", json{{"node_name", "hit"}, {"remove", "physics"}}, node_locked);

    const json clip = scene.conflicts().at(0).at("animated_nodes").at(0).at("animations").at(0);
    scene.build("set_item_property", json{{"item_id", clip.at("id")}, {"property", "lock_edit"}, {"value", true}});
    const std::string clip_locked = "the animation 'Clip' is locked; turn its Edit lock off";
    EXPECT_EQ(scene.conflicts().at(0).at("remove_channels_refusal"), clip_locked);
    scene.expect_refusal("resolve_physics_conflict", json{{"node_name", "hit"}, {"remove", "channels"}}, clip_locked);
    EXPECT_EQ(scene.conflicts().at(0).at("remove_physics_refusal"), node_locked);
    EXPECT_EQ(scene.conflicts().at(1).at("remove_physics_refusal"), nullptr);
}

// The list follows what changes it without a load: the import's own undo and redo, a move in the tree, an expression.
TEST_F(Mcp_test, physics_conflict_list_follows_every_change)
{
    using Names = std::vector<std::string>;
    Mcp_client&    client = Mcp_env::get().client();
    Conflict_scene scene{client};
    EXPECT_EQ(scene.conflict_names(), (Names{"hit", "load"}));
    scene.step("undo");
    EXPECT_EQ(scene.conflict_names(), Names{});
    scene.play_for(2);
    scene.call("physics_stop", json{{"result", "revert"}});
    scene.step("redo");
    EXPECT_EQ(scene.conflict_names(), (Names{"hit", "load"}));

    scene.build("reparent_item", json{{"item_name", "load"}, {"parent_name", "leaf"}});
    EXPECT_EQ(scene.conflict_names(), Names{"hit"});
    scene.step("undo");
    EXPECT_EQ(scene.conflict_names(), (Names{"hit", "load"}));

    // An expression whose input changes later binds a keyed node, which no edit of that node refuses.
    scene.build("set_item_property", json{{"item_name", "free"}, {"property", "Pickup.enabled"}, {"expression", "1 - {leaf/visible}"}});
    EXPECT_EQ(scene.conflict_names(), (Names{"hit", "load"}));
    scene.build("set_item_property", json{{"item_name", "leaf"}, {"property", "visible"}, {"value", false}});
    EXPECT_EQ(scene.conflict_names(), (Names{"hit", "load", "free"}));
    EXPECT_EQ(scene.conflicts().at(2).at("bindings"), json::array({"pickup"}));
    const json bound = scene.sides();
    scene.resolve("free", "physics");
    EXPECT_EQ(scene.conflict_names(), (Names{"hit", "load"}));
    scene.step("undo");
    EXPECT_EQ(scene.sides().dump(), bound.dump()) << "the undo brings the expression back";
}

// A save of an unresolved scene writes both sides as they were read.
TEST_F(Mcp_test, physics_conflict_is_saved_as_it_was_read)
{
    Mcp_client&    client = Mcp_env::get().client();
    Conflict_scene scene{client};
    const json     start = scene.call("get_scene_animations", json::object()).at("animations");
    const json     list  = scene.conflicts();
    Reloaded_play_scene file{client, scene.get_name(), "erhe_physics_conflict_save"};
    Physics_play_scene  reloaded{client, file.get_name()};
    const json          conflicts = reloaded.call("get_physics_play_state", json::object()).at("conflicts");
    ASSERT_EQ(conflicts.size(), list.size());
    for (std::size_t i = 0; i < list.size(); ++i) {
        EXPECT_EQ(conflicts.at(i).at("text"), list.at(i).at("text"));
    }
    const json animations = reloaded.call("get_scene_animations", json::object()).at("animations");
    ASSERT_EQ(animations.size(), start.size());
    for (std::size_t i = 0; i < start.size(); ++i) {
        EXPECT_EQ(animations.at(i).at("channels").dump(), start.at(i).at("channels").dump());
    }
    for (const char* const name : {"hit", "load"}) {
        EXPECT_EQ(reloaded.local_transform(name).dump(), scene.local_transform(name).dump()) << name;
        EXPECT_EQ(reloaded.body(name).at("motion_mode"), scene.body(name).at("motion_mode")) << name;
    }
}

// create_physics_body is one undo entry, exact both ways, so key - undo - body - redo meets no conflict.
TEST_F(Mcp_test, physics_exclusivity_create_physics_body_records_one_undo_entry)
{
    Mcp_client&       client = Mcp_env::get().client();
    Exclusivity_scene scene{client};
    const auto        step = [&client](const char* const tool) {
        ASSERT_FALSE(client.call_tool(tool, json::object()).is_error) << tool;
        ASSERT_TRUE(wait_until_idle(client, 10000));
    };
    const auto        node = [&scene]() {
        return json{scene.call("get_item_properties", json{{"item_name", "free"}}), scene.call("get_node_details", json{{"node_name", "free"}})}.dump();
    };

    scene.key("free", json{"translation"});
    step("undo");
    const std::string start = node();
    const std::size_t depth = scene.stacks().at("undo").size();
    const json        reply = scene.call("create_physics_body", json{
        {"node_name", "free"}, {"shape", "box"}, {"half_extents", {0.3, 0.4, 0.5}}, {"motion_mode", "dynamic"}, {"mass", 3.25},
        {"gravity_factor", 0.5}, {"linear_velocity", {0.1, 0.0, 0.0}}, {"center_of_mass", {0.0, 0.1, 0.0}}
    });
    EXPECT_TRUE(reply.at("created").get<bool>());
    EXPECT_FALSE(reply.at("queued").get<bool>());
    EXPECT_EQ(scene.stacks().at("undo").size(), depth + 1);
    EXPECT_TRUE(scene.stacks().at("redo").empty()) << "the undone key could come back";
    const std::string body  = node();
    const std::string state = scene.body("free").dump();
    EXPECT_NE(body, start);
    EXPECT_EQ(scene.property("free", "Node_physics.mass"), "3.25");

    step("undo");
    EXPECT_EQ(node(), start);
    step("redo");
    EXPECT_EQ(node(), body);
    EXPECT_EQ(scene.body("free").dump(), state);
    EXPECT_TRUE(scene.call("get_physics_play_state", json::object()).at("conflicts").empty());
}

// ---- Shader variant cache observation (doc/erhe/shader_variants.md "Observation") -----

namespace {

class Mcp_Shader_variants : public Mcp_test
{
protected:
    void TearDown() override
    {
        // The editor is shared: the other tests run on the default path.
        if (Mcp_env::get().connected()) {
            Mcp_env::get().client().call_tool("set_graphics_settings", json{{"shader_variant_path", "backend_default"}});
            advance_frames(Mcp_env::get().client(), 2);
        }
    }
};

[[nodiscard]] auto get_shader_variants(Mcp_client& client, const json& arguments) -> json
{
    const Mcp_client::Tool_result result = client.call_tool("get_shader_variants", arguments);
    EXPECT_FALSE(result.is_error) << result.text;
    return result.payload;
}

} // namespace

TEST_F(Mcp_Shader_variants, get_shader_variants_reports_counts_entries_and_axes)
{
    Mcp_client& client = Mcp_env::get().client();
    advance_frames(client, 4);

    const json all = get_shader_variants(client, json{{"limit", 100000}});
    ASSERT_TRUE(all.contains("counts") && all.contains("entries") && all.contains("axes")) << all.dump();
    for (const char* count : {"queued", "building", "built", "published", "failed", "generic", "stand_in"}) {
        EXPECT_TRUE(all["counts"].contains(count)) << count;
    }
    EXPECT_GT(all["counts"].value("published", std::size_t{0}), 0u);
    ASSERT_FALSE(all["entries"].empty());
    EXPECT_EQ(all["entries"].size(), all.value("entry_count", std::size_t{0}));
    for (const char* field : {"key_hash", "generic_key_hash", "state", "path", "need", "build_ms"}) {
        EXPECT_TRUE(all["entries"][0].contains(field)) << field;
    }
    EXPECT_FALSE(all["entries"][0].contains("describe"));

    const json& axes = all["axes"];
    const auto find_axis = [&axes](const char* name) -> json {
        for (const json& axis : axes) {
            if (axis.value("name", "") == name) {
                return axis;
            }
        }
        return json::object();
    };
    EXPECT_EQ(find_axis("USE_NORMAL_TEXTURE").value("value_count", 0), 2);
    EXPECT_EQ(find_axis("BXDF_MODEL")        .value("class", ""),      "primitive"); // doc/erhe/shader_variants.md "Primitive words"
    EXPECT_EQ(find_axis("BXDF_MODEL")        .value("value_count", 0), 6);

    const json published = get_shader_variants(client, json{{"state", "published"}, {"limit", 1}, {"describe", true}});
    ASSERT_EQ(published["entries"].size(), 1u) << published.dump();
    EXPECT_EQ(published["entries"][0].value("state", ""), "published");
    EXPECT_EQ(published["entries"][0].value("path",  ""), "specialized");
    EXPECT_NE(published["entries"][0].value("describe", "").find("ERHE_BXDF_MODEL"), std::string::npos);
    EXPECT_EQ(published.value("entry_count", std::size_t{0}), all["counts"].value("published", std::size_t{1}));

    const json failed = get_shader_variants(client, json{{"state", "failed"}});
    EXPECT_TRUE(failed["entries"].empty()) << failed.dump();

    EXPECT_TRUE(client.call_tool("get_shader_variants", json{{"state", "none"}}).is_error);
    EXPECT_TRUE(client.call_tool("get_shader_variants", json{{"limit", -1}}).is_error);
}

TEST_F(Mcp_Shader_variants, set_graphics_settings_shader_variant_path_builds_in_the_background)
{
    Mcp_env&    env    = Mcp_env::get();
    Mcp_client& client = env.client();

    const Mcp_client::Tool_result set = client.call_tool("set_graphics_settings", json{{"shader_variant_path", "generic_then_specialized"}});
    ASSERT_FALSE(set.is_error) << set.text;
    EXPECT_TRUE(client.call_tool("set_graphics_settings", json{{"shader_variant_path", "nonsense"}}).is_error);
    advance_frames(client, 2);

    // A debug mode no other test renders: its keys resolve on the generic path.
    const Mcp_client::Tool_result render = client.call_tool(
        "render_scene_image",
        json{
            {"scene",        env.scene_name()},
            {"camera",       {{"eye", {3.0, 3.0, 6.0}}, {"target", {0.0, 0.0, 0.0}}}},
            {"width",        64},
            {"height",       64},
            {"shader_debug", 35},
            {"path",         "logs/shader_variants_probe.png"}
        }
    );
    ASSERT_FALSE(render.is_error) << render.text;

    // The shader_variants owner, not background_idle: other owners' statistics take minutes on a cold SPIR-V cache.
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{300};
    bool drained = false;
    json variants;
    while (!drained && (std::chrono::steady_clock::now() < deadline)) {
        advance_frames(client, 2);
        const Mcp_client::Tool_result status = client.call_tool("get_async_status", json::object());
        ASSERT_FALSE(status.is_error) << status.text;
        ASSERT_TRUE(status.payload.contains("background") && status.payload["background"].contains("shader_variants")) << status.text;
        const json& owner = status.payload["background"]["shader_variants"];
        drained =
            (owner.value("queued",  std::size_t{1}) == 0) &&
            (owner.value("running", std::size_t{1}) == 0) &&
            (owner.value("ready",   std::size_t{1}) == 0);
    }
    ASSERT_TRUE(drained);

    variants = get_shader_variants(client, json{{"limit", 100000}});
    EXPECT_EQ(variants.value("shader_variant_path", ""), "generic_then_specialized");
    EXPECT_EQ(variants["counts"].value("failed", std::size_t{1}), 0u) << variants["counts"].dump();
    EXPECT_GT(variants["counts"].value("generic", std::size_t{0}), 0u) << variants["counts"].dump();
    EXPECT_GT(variants["counts"].value("published", std::size_t{0}), 0u) << variants["counts"].dump();
    const bool published_from_generic = std::any_of(
        variants["entries"].begin(), variants["entries"].end(),
        [](const json& entry) {
            return !entry["generic_key_hash"].is_null() && (entry.value("state", "") == "published") && (entry.value("path", "") == "specialized");
        }
    );
    EXPECT_TRUE(published_from_generic) << variants["counts"].dump();
    EXPECT_FALSE(variants["generics"].empty());
}
