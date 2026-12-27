#include "editor_launcher.hpp"

#include <httplib.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#if defined(_WIN32)
#   define WIN32_LEAN_AND_MEAN
#   include <windows.h>
#else
#   include <csignal>
#   include <fcntl.h>
#   include <sys/types.h>
#   include <sys/wait.h>
#   include <unistd.h>
#endif

namespace mcp_test {

namespace {

// One editor started by launch_editor(), for stop_launched_editors().
class Launched_editor
{
public:
    std::string host;
    int         port{0};
    std::string token;
#if defined(_WIN32)
    HANDLE      process{nullptr};
#else
    pid_t       pid{0};
#endif
};

std::vector<Launched_editor> s_launched;

auto make_client(const std::string& host, const int port, const std::string& token) -> httplib::Client
{
    httplib::Client client{host, port};
    client.set_connection_timeout(2, 0);
    client.set_read_timeout      (10, 0);
    client.set_write_timeout     (10, 0);
    if (!token.empty()) {
        client.set_default_headers({{"Authorization", "Bearer " + token}});
    }
    return client;
}

// What GET /health says about the editor on a port: nothing answers,
// the HTTP thread is up but the main loop is not yet serving requests
// (503), or requests are served (200).
enum class Health : unsigned int {
    unreachable = 0,
    starting    = 1,
    ready       = 2
};

auto probe_health(httplib::Client& client) -> Health
{
    httplib::Result res = client.Get("/health");
    if (!res) {
        return Health::unreachable;
    }
    return (res->status == 200) ? Health::ready : Health::starting;
}

auto health_ok(httplib::Client& client) -> bool
{
    return probe_health(client) == Health::ready;
}

auto wait_for_health(httplib::Client& client, const int timeout_seconds, const Health expected) -> bool
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{timeout_seconds};
    while (std::chrono::steady_clock::now() < deadline) {
        if (probe_health(client) == expected) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{250});
    }
    return false;
}

auto process_is_alive(const Launched_editor& editor) -> bool
{
#if defined(_WIN32)
    return (editor.process != nullptr) && (WaitForSingleObject(editor.process, 0) == WAIT_TIMEOUT);
#else
    if (editor.pid <= 0) {
        return false;
    }
    int status = 0;
    return waitpid(editor.pid, &status, WNOHANG) == 0;
#endif
}

void terminate_process(Launched_editor& editor)
{
#if defined(_WIN32)
    if (editor.process != nullptr) {
        if (process_is_alive(editor)) {
            TerminateProcess(editor.process, 1);
            WaitForSingleObject(editor.process, 10000);
        }
        CloseHandle(editor.process);
        editor.process = nullptr;
    }
#else
    if (editor.pid > 0) {
        if (process_is_alive(editor)) {
            kill(editor.pid, SIGKILL);
        }
        int status = 0;
        waitpid(editor.pid, &status, 0);
        editor.pid = 0;
    }
#endif
}

// What the editor prints on its standard streams, crash reports among it.
auto get_output_file_name(const int port) -> std::string
{
    return "mcp_editor_" + std::to_string(port) + "_output.txt";
}

#if defined(_WIN32)
// Starts the editor with stdout and stderr in the file output_path. That file is the only handle the editor
// inherits: with ctest's output pipe, ctest would wait for the editor to exit.
auto create_process_with_output(
    const std::string&           editor_path,
    std::string&                 command_line,
    const std::string&           working_directory,
    const std::filesystem::path& output_path,
    PROCESS_INFORMATION&         process_info
) -> bool
{
    std::error_code error;
    std::filesystem::create_directories(output_path.parent_path(), error); // CreateFileW reports a missing directory
    SECURITY_ATTRIBUTES inheritable{};
    inheritable.nLength        = sizeof(inheritable);
    inheritable.bInheritHandle = TRUE;
    HANDLE output = CreateFileW(
        output_path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        &inheritable,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (output == INVALID_HANDLE_VALUE) {
        std::cerr << "mcp_server_tests: cannot write " << output_path.string() << " (error " << GetLastError() << ")\n";
        return false;
    }

    SIZE_T attribute_list_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attribute_list_size); // gives the size
    std::vector<unsigned char> attribute_list_storage(attribute_list_size);
    STARTUPINFOEXA startup_info{};
    startup_info.StartupInfo.cb         = sizeof(startup_info);
    startup_info.StartupInfo.dwFlags    = STARTF_USESTDHANDLES;
    startup_info.StartupInfo.hStdOutput = output;
    startup_info.StartupInfo.hStdError  = output;
    startup_info.lpAttributeList        = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attribute_list_storage.data());

    BOOL  created    = FALSE;
    DWORD last_error = 0;
    if (InitializeProcThreadAttributeList(startup_info.lpAttributeList, 1, 0, &attribute_list_size) != FALSE) {
        created =
            (UpdateProcThreadAttribute(startup_info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &output, sizeof(output), nullptr, nullptr) != FALSE) &&
            (CreateProcessA(
                editor_path.c_str(),
                command_line.data(),
                nullptr,
                nullptr,
                TRUE,
                CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                nullptr,
                working_directory.c_str(),
                &startup_info.StartupInfo,
                &process_info
            ) != FALSE);
        last_error = GetLastError();
        DeleteProcThreadAttributeList(startup_info.lpAttributeList);
    } else {
        last_error = GetLastError();
    }
    CloseHandle(output);
    if (created == FALSE) {
        std::cerr << "mcp_server_tests: CreateProcess failed for " << editor_path << " (error " << last_error << ")\n";
        return false;
    }
    return true;
}
#endif

// Spawns the editor (--headless) detached from this process (no inherited handles, own
// process group, no console window) with the given working directory and
// the MCP port (and token file, when not empty) and the variables of
// doc/testing.md "mcp_server_tests" in its environment. Fills the process
// handle of editor. Returns false with the reason on stderr.
auto spawn_editor(
    const std::string& editor_path,
    const std::string& working_directory,
    const int          port,
    const std::string& token_file,
    Launched_editor&   editor
) -> bool
{
    const std::string port_text = std::to_string(port);
#if defined(_WIN32)
    // The child receives a copy of this process's environment block.
    SetEnvironmentVariableA("ERHE_MCP_PORT",       port_text.c_str());
    SetEnvironmentVariableA("ERHE_AI_DRIVER",      "1");
    SetEnvironmentVariableA("ERHE_DETERMINISTIC_CLOCK", "1");
    SetEnvironmentVariableA("ERHE_DEFAULT_LAYOUT", "1");
    SetEnvironmentVariableA("ERHE_AUTOMATED_TEST", "1");
    SetEnvironmentVariableA("ERHE_DISABLE_POWER_SAVE", "1");
    SetEnvironmentVariableA("ERHE_FRAME_PACING_ENFORCE", "0");
    SetEnvironmentVariableA("ERHE_MCP_TOKEN_FILE", token_file.empty() ? nullptr : token_file.c_str());

    std::string command_line = "\"" + editor_path + "\" --headless";
    PROCESS_INFORMATION process_info{};
    const std::filesystem::path output_path = std::filesystem::path{working_directory} / "logs" / get_output_file_name(port);
    if (!create_process_with_output(editor_path, command_line, working_directory, output_path, process_info)) {
        return false;
    }
    CloseHandle(process_info.hThread);
    editor.process = process_info.hProcess;
    return true;
#else
    const std::filesystem::path logs_directory = std::filesystem::path{working_directory} / "logs";
    std::error_code             error;
    std::filesystem::create_directories(logs_directory, error);
    const std::string output_path = (logs_directory / get_output_file_name(port)).string();
    const pid_t pid = fork();
    if (pid < 0) {
        std::cerr << "mcp_server_tests: fork failed for " << editor_path << "\n";
        return false;
    }
    if (pid == 0) {
        setsid();
        // Not the pipe of ctest, which would wait for the editor to exit.
        const int null_fd   = open("/dev/null", O_RDONLY);
        const int output_fd = open(output_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
        if (null_fd >= 0) {
            dup2(null_fd, STDIN_FILENO);
        }
        if (output_fd >= 0) {
            dup2(output_fd, STDOUT_FILENO);
            dup2(output_fd, STDERR_FILENO);
        }
        for (const int fd : {null_fd, output_fd}) {
            if (fd > STDERR_FILENO) {
                close(fd);
            }
        }
        if (chdir(working_directory.c_str()) != 0) {
            _exit(127);
        }
        setenv("ERHE_MCP_PORT",  port_text.c_str(), 1);
        setenv("ERHE_AI_DRIVER", "1", 1);
        setenv("ERHE_DETERMINISTIC_CLOCK", "1", 1);
        setenv("ERHE_DEFAULT_LAYOUT", "1", 1);
        setenv("ERHE_AUTOMATED_TEST", "1", 1);
        setenv("ERHE_DISABLE_POWER_SAVE", "1", 1);
        setenv("ERHE_FRAME_PACING_ENFORCE", "0", 1);
        if (token_file.empty()) {
            unsetenv("ERHE_MCP_TOKEN_FILE");
        } else {
            setenv("ERHE_MCP_TOKEN_FILE", token_file.c_str(), 1);
        }
        execl(editor_path.c_str(), editor_path.c_str(), "--headless", static_cast<char*>(nullptr));
        _exit(127);
    }
    editor.pid = pid;
    return true;
#endif
}

#if defined(ERHE_MCP_TEST_REPO_ROOT)
// The next editor overwrites logs/log.txt: the log of one that did not shut down is kept beside it.
void keep_log_of_ended_editor(const std::filesystem::path& directory, const int port)
{
    const std::filesystem::path log_path = directory / "logs" / "log.txt";
    std::ifstream in{log_path, std::ios::binary};
    if (!in) {
        return;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    if (buffer.str().find("MCP server: stopped") != std::string::npos) {
        return;
    }
    const std::filesystem::path kept_path = directory / "logs" / ("mcp_editor_" + std::to_string(port) + "_ended.txt");
    std::error_code error;
    std::filesystem::copy_file(log_path, kept_path, std::filesystem::copy_options::overwrite_existing, error);
    std::cerr << "mcp_server_tests: the previous editor did not shut down; its log "
              << (error ? "could not be kept: " + error.message() : "is " + kept_path.string()) << "\n";
    std::ifstream output{directory / "logs" / get_output_file_name(port), std::ios::binary};
    if (output) {
        std::stringstream text;
        text << output.rdbuf();
        std::ofstream{directory / "logs" / ("mcp_editor_" + std::to_string(port) + "_ended_output.txt"), std::ios::binary} << text.str();
        constexpr std::size_t shown_size = 4000;
        std::cerr << "mcp_server_tests: the end of its output:\n" << text.str().substr(text.str().size() - std::min(text.str().size(), shown_size)) << "\n";
    }
}
#endif

} // namespace

auto compiled_in_token_file() -> std::string
{
#if defined(ERHE_MCP_TEST_TOKEN_FILE)
    return ERHE_MCP_TEST_TOKEN_FILE;
#else
    return {};
#endif
}

auto read_token_file(const std::string& path) -> std::string
{
    if (path.empty()) {
        return {};
    }
    std::ifstream in{path};
    if (!in) {
        return {};
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    std::string token = buffer.str();
    while (!token.empty() && ((token.back() == '\n') || (token.back() == '\r') || (token.back() == ' ') || (token.back() == '\t'))) {
        token.pop_back();
    }
    return token;
}

auto wait_for_editor(const std::string& host, const int port, const int timeout_seconds) -> bool
{
    httplib::Client client = make_client(host, port, {});
    return wait_for_health(client, timeout_seconds, Health::ready);
}

auto launch_editor(
    const std::string& host,
    const int          port,
    const int          timeout_seconds,
    const std::string& token_file,
    const std::string& token,
    const std::string& working_directory
) -> bool
{
#if !defined(ERHE_MCP_TEST_EDITOR_PATH) || !defined(ERHE_MCP_TEST_REPO_ROOT)
    static_cast<void>(host);
    static_cast<void>(port);
    static_cast<void>(timeout_seconds);
    static_cast<void>(token_file);
    static_cast<void>(token);
    static_cast<void>(working_directory);
    std::cerr << "mcp_server_tests: no editor path compiled in; start the editor first\n";
    return false;
#else
    for (const Launched_editor& editor : s_launched) {
        if ((editor.host == host) && (editor.port == port)) {
            std::cerr << "mcp_server_tests: an editor on " << host << ":" << port << " was already launched by this process\n";
            return false;
        }
    }
    const std::string editor_path       = ERHE_MCP_TEST_EDITOR_PATH;
    const std::string directory         = working_directory.empty() ? std::string{ERHE_MCP_TEST_REPO_ROOT} : working_directory;
    std::cout << "mcp_server_tests: no MCP server at " << host << ":" << port
              << "; launching " << editor_path << " from " << directory
              << (token_file.empty() ? "" : " with token file " + token_file) << "\n";

    keep_log_of_ended_editor(directory, port);

    Launched_editor editor;
    editor.host  = host;
    editor.port  = port;
    editor.token = token;
    if (!spawn_editor(editor_path, directory, port, token_file, editor)) {
        return false;
    }

    httplib::Client client = make_client(host, port, {});
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{timeout_seconds};
    while (std::chrono::steady_clock::now() < deadline) {
        if (health_ok(client)) {
            std::cout << "mcp_server_tests: launched editor on port " << port << " is ready\n";
            s_launched.push_back(editor);
            return true;
        }
        if (!process_is_alive(editor)) {
            std::cerr << "mcp_server_tests: launched editor exited before its MCP server came up; see logs/log.txt and logs/" << get_output_file_name(port) << "\n";
            terminate_process(editor);
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{250});
    }
    std::cerr << "mcp_server_tests: launched editor did not answer /health within " << timeout_seconds
              << " s (is port " << port << " free? grep logs/log.txt for 'MCP server: listening on')\n";
    terminate_process(editor);
    return false;
#endif
}

auto start_editor_and_wait(const std::string& host, const int port, const int timeout_seconds, const std::string& token_file) -> int
{
    {
        httplib::Client client = make_client(host, port, {});
        if (probe_health(client) != Health::unreachable) {
            std::cerr << "mcp_server_tests: something already answers on " << host << ":" << port
                      << " (a leftover editor?); stop it before starting the fixture editor\n";
            return 1;
        }
    }
    const std::string token = read_token_file(token_file);
    if (!launch_editor(host, port, timeout_seconds, token_file, token, {})) {
        return 1;
    }
    // Leave the editor running: forget it so nothing in this process can
    // stop it on the way out.
#if defined(_WIN32)
    for (Launched_editor& editor : s_launched) {
        if (editor.process != nullptr) {
            CloseHandle(editor.process);
        }
    }
#endif
    s_launched.clear();
    return 0;
}

auto request_exit_and_wait(const std::string& host, const int port, const std::string& token) -> int
{
    httplib::Client client = make_client(host, port, token);
    if (probe_health(client) == Health::unreachable) {
        std::cout << "mcp_server_tests: no MCP server at " << host << ":" << port << "; nothing to stop\n";
        return 0;
    }
    // A fixture stop can run right after its start (no case in between
    // matched the filter): the editor is up but not yet serving. Wait for
    // it rather than mistake "starting" for "gone" and leave it running.
    if (!wait_for_health(client, 60, Health::ready)) {
        std::cerr << "mcp_server_tests: editor at " << host << ":" << port << " still starting after 60 s\n";
        return 1;
    }

    const std::string body =
        R"({"jsonrpc":"2.0","id":"fixture-stop","method":"tools/call","params":{"name":"request_exit","arguments":{}}})";
    httplib::Result res = client.Post("/mcp", body, "application/json");
    if (!res || (res->status != 200)) {
        std::cerr << "mcp_server_tests: request_exit call failed at " << host << ":" << port
                  << " (HTTP " << (res ? res->status : 0) << (token.empty() ? ", no token presented" : "") << ")\n";
        return 1;
    }

    if (wait_for_health(client, 60, Health::unreachable)) {
        std::cout << "mcp_server_tests: editor at " << host << ":" << port << " has exited\n";
        return 0;
    }
    std::cerr << "mcp_server_tests: editor at " << host << ":" << port << " still answering /health after 60 s\n";
    return 1;
}

void stop_launched_editor(const std::string& host, const int port)
{
    for (std::size_t i = 0; i < s_launched.size(); ++i) {
        Launched_editor& editor = s_launched[i];
        if ((editor.host == host) && (editor.port == port)) {
            request_exit_and_wait(editor.host, editor.port, editor.token);
            terminate_process(editor);
            s_launched.erase(s_launched.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

void stop_launched_editors()
{
    for (Launched_editor& editor : s_launched) {
        request_exit_and_wait(editor.host, editor.port, editor.token);
        terminate_process(editor);
    }
    s_launched.clear();
}

} // namespace mcp_test
