#include "assets/asset_fetch.hpp"

#include "app_context.hpp"
#include "asset_browser/asset_browser.hpp"
#include "assets/asset_paths.hpp"
#include "editor_log.hpp"
#include "scene/scene_commit_queue.hpp"

#include "erhe_defer/defer.hpp"
#include "erhe_file/file.hpp"
#include "erhe_gltf/gltf_uri.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <exception>
#include <optional>
#include <set>
#include <system_error>
#include <vector>

namespace editor {

namespace {

// The same archive scripts/bistro_frame_bench.py fetches.
constexpr const char* c_bistro_google_drive_file_id = "1GlmOPAURKOgwAshlP8hhiUwg-US-l9JI";

constexpr std::uint64_t c_mebibyte = 1024 * 1024;

// The last commit that changed Models/Sponza, so the fetched file set is fixed.
constexpr const char* c_khronos_sample_assets_url =
    "https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/4995a638c96dbc94376d3d6164e70fee3ac7f7a2";

// Directory, glTF and license inside the Sponza base scene archive.
constexpr const char* c_sponza_base_entry_prefix = "main_sponza";
constexpr const char* c_sponza_base_gltf         = "NewSponza_Main_glTF_003.gltf";
constexpr const char* c_sponza_base_license      = "credits_license.txt";

auto make_host_gltf(const Asset_fetch_source& source) -> std::string
{
    const std::filesystem::path host_directory = source.host_path.parent_path();
    nlohmann::json files            = nlohmann::json::array();
    nlohmann::json external_assets  = nlohmann::json::array();
    nlohmann::json nodes            = nlohmann::json::array();
    nlohmann::json scene_nodes      = nlohmann::json::array();
    for (std::size_t i = 0, end = source.host_instances.size(); i < end; ++i) {
        const Asset_fetch_host_instance& instance = source.host_instances[i];
        files.push_back({{"uri", erhe::gltf::make_gltf_file_uri(instance.path.lexically_relative(host_directory))}, {"mimeType", "model/gltf+json"}});
        external_assets.push_back({{"file", i}, {"name", instance.name}});
        nodes.push_back({{"name", instance.name}, {"externalAsset", i}});
        scene_nodes.push_back(i);
    }
    const nlohmann::json host = {
        {"asset",          {{"version", "2.1"}, {"minVersion", "2.1"}, {"generator", "erhe asset fetch"}}},
        {"files",          files},
        {"externalAssets", external_assets},
        {"nodes",          nodes},
        {"scenes",         nlohmann::json::array({{{"name", source.name}, {"nodes", scene_nodes}}})},
        {"scene",          0}
    };
    return host.dump(4);
}

} // anonymous namespace

auto get_bistro_fetch_source() -> Asset_fetch_source
{
    const std::filesystem::path gltf_path = std::filesystem::path{"bistro_lights_compressed"} / "bistro_lights_c.gltf";
    return Asset_fetch_source{
        .name         = "Bistro",
        .license      = "not stated by the download",
        .archive_root = c_asset_directory,
        .marker_path  = gltf_path,
        .archives     = {
            Asset_fetch_archive{
                .google_drive_file_id = c_bistro_google_drive_file_id,
                .selection            = Archive_selection::all_entries,
                .gltf_path            = gltf_path,
                .max_received_bytes   = 512 * c_mebibyte, // 268 MB
                .max_extracted_bytes  = 2048 * c_mebibyte // 945 MB
            }
        }
    };
}

// Intel Sample Library (CC BY 4.0); both archives share one Y-up space.
auto get_intel_sponza_fetch_source() -> Asset_fetch_source
{
    const std::filesystem::path sponza_directory{"sponza"};
    const std::filesystem::path base_gltf    {c_sponza_base_gltf};
    const std::filesystem::path curtains_gltf{"NewSponza_Curtains_glTF.gltf"};
    return Asset_fetch_source{
        .name         = "Intel Sponza",
        .license      = "CC BY 4.0",
        .archive_root = c_asset_directory,
        .marker_path  = sponza_directory / "sponza.gltf",
        .archives     = {
            Asset_fetch_archive{
                .url                 = "https://cdrdv2.intel.com/v1/dl/getContent/830833",
                .entry_prefix        = c_sponza_base_entry_prefix,
                .selection           = Archive_selection::gltf_dependencies,
                .gltf_path           = base_gltf,
                .extra_paths         = {c_sponza_base_license},
                .destination         = sponza_directory / "base",
                .max_received_bytes  = 5120 * c_mebibyte, // 3988 MB
                .max_extracted_bytes = 4096 * c_mebibyte  // 2.2 GB of the 6.7 GB
            },
            Asset_fetch_archive{
                .url                 = "https://cdrdv2.intel.com/v1/dl/getContent/726650",
                .entry_prefix        = "pkg_a_curtains",
                .selection           = Archive_selection::gltf_dependencies,
                .gltf_path           = curtains_gltf,
                .extra_paths         = {"credits_license.txt"},
                .destination         = sponza_directory / "curtains",
                .max_received_bytes  = 1536 * c_mebibyte, // 787 MB
                .max_extracted_bytes = 3072 * c_mebibyte
            }
        },
        .host_path      = sponza_directory / "sponza.gltf",
        .host_instances = {
            Asset_fetch_host_instance{.name = "Sponza",          .path = sponza_directory / "base" / base_gltf},
            Asset_fetch_host_instance{.name = "Sponza Curtains", .path = sponza_directory / "curtains" / curtains_gltf}
        }
    };
}

// Khronos glTF Sample Assets at a pinned commit; model files under the Cryengine Limited License Agreement.
auto get_khronos_sponza_fetch_source() -> Asset_fetch_source
{
    const std::filesystem::path sponza_directory{"khronos_sponza"};
    return Asset_fetch_source{
        .name         = "Khronos Sponza",
        .license      = "Cryengine Limited License Agreement",
        .archive_root = c_asset_directory,
        .marker_path  = sponza_directory / "Sponza.gltf",
        .archives     = {
            Asset_fetch_archive{
                .packaging          = Archive_packaging::loose_files,
                .url                = c_khronos_sample_assets_url,
                .entry_prefix       = std::filesystem::path{"Models"} / "Sponza" / "glTF",
                .selection          = Archive_selection::gltf_dependencies,
                .gltf_path          = "Sponza.gltf",
                .root_extra_paths   = {
                    std::filesystem::path{"Models"} / "Sponza" / "LICENSE.md",
                    std::filesystem::path{"LICENSES"} / "LicenseRef-CRYENGINE-Agreement.txt"
                },
                .destination        = sponza_directory,
                .max_received_bytes = 128 * c_mebibyte // 52.7 MB
            }
        }
    };
}

auto c_str(const Asset_fetch_state state) -> const char*
{
    switch (state) {
        case Asset_fetch_state::idle:            return "idle";
        case Asset_fetch_state::already_present: return "already present";
        case Asset_fetch_state::downloading:     return "downloading";
        case Asset_fetch_state::extracting:      return "extracting";
        case Asset_fetch_state::completed:       return "completed";
        case Asset_fetch_state::failed:          return "failed";
        case Asset_fetch_state::cancelled:       return "cancelled";
        default:                                 return "?";
    }
}

Asset_fetch::Asset_fetch(App_context& context, Asset_browser& asset_browser)
    : m_context      {context}
    , m_asset_browser{asset_browser}
{
}

Asset_fetch::~Asset_fetch() noexcept
{
    request_cancel();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void Asset_fetch::fetch(const Asset_fetch_source& source)
{
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        if (m_running) {
            log_asset->info("Fetch {}: a fetch is already running", source.name);
            return;
        }
    }
    // A worker that has finished may still await its main-thread completion.
    if (m_thread.joinable()) {
        m_thread.join();
    }

    const std::filesystem::path marker = source.archive_root / source.marker_path;
    std::error_code error_code;
    if (std::filesystem::is_regular_file(marker, error_code)) {
        log_asset->info("Fetch {}: {} exists, nothing to fetch", source.name, erhe::file::to_string(marker));
        std::lock_guard<std::mutex> lock{m_mutex};
        m_status = Asset_fetch_status{
            .state       = Asset_fetch_state::already_present,
            .source_name = source.name,
            .message     = fmt::format("{} exists", erhe::file::to_string(marker))
        };
        return;
    }

    {
        std::lock_guard<std::mutex> lock{m_mutex};
        m_running          = true;
        m_status           = Asset_fetch_status{
            .state         = Asset_fetch_state::downloading,
            .source_name   = source.name,
            .archive_count = source.archives.size()
        };
    }
    m_download.reset();
    log_asset->info("Fetch {}: {} archive(s)", source.name, source.archives.size());
    m_thread = std::thread{[this, source]() { run(source); }};
}

void Asset_fetch::request_cancel()
{
    m_download.cancel();
}

void Asset_fetch::imgui(const Asset_fetch_source& source, const float button_width)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    ImGui::PushID(source.name.c_str());
    ERHE_DEFER( ImGui::PopID(); );
    const bool this_source = (m_status.source_name == source.name);
    if (m_running && this_source) {
        const float fraction = (m_status.bytes_total > 0)
            ? static_cast<float>(static_cast<double>(m_status.bytes_done) / static_cast<double>(m_status.bytes_total))
            : 0.0f;
        char overlay[64];
        const bool by_file = (m_status.file_count > 0);
        const fmt::format_to_n_result<char*> overlay_end = fmt::format_to_n(
            overlay, sizeof(overlay) - 1, "{} {}/{}", c_str(m_status.state),
            (by_file ? m_status.file_index : m_status.archive_index) + 1,
            by_file ? m_status.file_count : m_status.archive_count
        );
        *overlay_end.out = '\0';
        ImGui::ProgressBar(fraction, ImVec2{button_width, 0.0f}, overlay);
        if (!m_download.is_cancelled() && ImGui::SmallButton("Cancel Fetch")) {
            m_download.cancel();
        }
        return;
    }
    char label[128];
    const fmt::format_to_n_result<char*> label_end = fmt::format_to_n(label, sizeof(label) - 1, "Fetch {} Scene", source.name);
    *label_end.out = '\0';
    ImGui::BeginDisabled(m_running);
    if (ImGui::Button(label, ImVec2{button_width, 0.0f})) {
        m_context.imgui_windows->queue([this, source]() { fetch(source); }); // out of the ImGui iteration: starts a thread
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("License: %s", source.license.c_str());
    if ((m_status.state != Asset_fetch_state::idle) && this_source) {
        if (m_status.message.empty()) {
            ImGui::TextUnformatted(c_str(m_status.state));
        } else {
            ImGui::TextWrapped("%s: %s", c_str(m_status.state), m_status.message.c_str());
        }
    }
}

auto Asset_fetch::get_status() const -> Asset_fetch_status
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return m_status;
}

auto Asset_fetch::is_running() const -> bool
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return m_running;
}

void Asset_fetch::set_state(const Asset_fetch_state state, const std::string& message)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    m_status.state   = state;
    m_status.message = message;
}

void Asset_fetch::set_archive_index(const std::size_t archive_index)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    m_status.archive_index = archive_index;
    m_status.file_index    = 0;
    m_status.file_count    = 0;
    m_status.bytes_done    = 0;
    m_status.bytes_total   = 0;
}

void Asset_fetch::set_file_index(const std::size_t file_index, const std::size_t file_count)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    m_status.file_index  = file_index;
    m_status.file_count  = file_count;
    m_status.bytes_done  = 0;
    m_status.bytes_total = 0;
}

void Asset_fetch::set_progress(const std::uint64_t bytes_done, const std::uint64_t bytes_total)
{
    std::lock_guard<std::mutex> lock{m_mutex};
    m_status.bytes_done  = bytes_done;
    m_status.bytes_total = bytes_total;
}

// Worker thread; staging and the final move: doc/editor/asset_fetch.md "Flow".
void Asset_fetch::run(const Asset_fetch_source& source)
{
    const std::filesystem::path staging_directory = source.archive_root / fmt::format(".fetch_{}", source.name);
    std::string error;
    try {
        error = fetch_to_root(source, staging_directory);
    } catch (const std::exception& e) {
        error = fmt::format("exception: {}", e.what());
    }
    std::error_code error_code;
    std::filesystem::remove_all(staging_directory, error_code);

    if (error.empty()) {
        log_asset->info("Fetch {}: completed", source.name);
        set_state(Asset_fetch_state::completed, erhe::file::to_string(source.archive_root / source.marker_path));
    } else if (m_download.is_cancelled()) {
        log_asset->info("Fetch {}: cancelled", source.name);
        set_state(Asset_fetch_state::cancelled, {});
    } else {
        log_asset->error("Fetch {}: {}", source.name, error);
        set_state(Asset_fetch_state::failed, error);
    }

    m_context.scene_commit_queue->enqueue([this]() { on_worker_done(); });
}

auto Asset_fetch::fetch_to_root(const Asset_fetch_source& source, const std::filesystem::path& staging_directory) -> std::string
{
    const std::filesystem::path archive_path      = staging_directory / "archive.zip";
    const std::filesystem::path extract_directory = staging_directory / "extracted";

    std::error_code error_code;
    std::filesystem::remove_all(staging_directory, error_code);
    std::filesystem::create_directories(extract_directory, error_code);

    std::string error;
    if (error_code) {
        error = fmt::format("cannot create {}: {}", erhe::file::to_string(extract_directory), error_code.message());
    }
    for (std::size_t i = 0, end = source.archives.size(); (i < end) && error.empty(); ++i) {
        const Asset_fetch_archive& archive = source.archives[i];
        set_archive_index(i);
        set_state(Asset_fetch_state::downloading, {});
        if (archive.packaging == Archive_packaging::loose_files) {
            error = download_loose_files(archive, extract_directory);
            continue;
        }
        error = download_archive(archive, archive_path);
        if (error.empty()) {
            log_asset->info("Fetch {}: archive {} downloaded, {} bytes", source.name, i, std::filesystem::file_size(archive_path, error_code));
            set_state(Asset_fetch_state::extracting, {});
            error = extract_archive(
                archive_path, archive, extract_directory,
                Archive_extract_monitor{
                    .is_cancelled = [this]() { return m_download.is_cancelled(); },
                    .on_progress  = [this](const std::uint64_t bytes_done, const std::uint64_t bytes_total) { set_progress(bytes_done, bytes_total); }
                }
            );
        }
        std::filesystem::remove(archive_path, error_code);
    }
    if (error.empty() && !source.host_path.empty()) {
        if (!erhe::file::write_file_via_temp(extract_directory / source.host_path, make_host_gltf(source))) {
            error = fmt::format("cannot write {}", erhe::file::to_string(extract_directory / source.host_path));
        }
    }
    if (error.empty()) {
        std::vector<std::filesystem::path> top_level_entries;
        for (const std::filesystem::directory_entry& entry : erhe::file::list_directory(extract_directory, error_code)) {
            top_level_entries.push_back(entry.path());
        }
        if (error_code) {
            error = fmt::format("cannot read {}: {}", erhe::file::to_string(extract_directory), error_code.message());
        }
        for (const std::filesystem::path& entry : top_level_entries) {
            if (!error.empty()) {
                break;
            }
            const std::filesystem::path destination = source.archive_root / entry.filename();
            if (std::filesystem::exists(destination, error_code)) {
                error = fmt::format("{} exists without {}; remove it to fetch again", erhe::file::to_string(destination), erhe::file::to_string(source.marker_path));
                break;
            }
        }
        for (const std::filesystem::path& entry : top_level_entries) {
            if (!error.empty()) {
                break;
            }
            const std::filesystem::path destination = source.archive_root / entry.filename();
            std::filesystem::rename(entry, destination, error_code);
            if (error_code) {
                error = fmt::format("cannot move {} to {}: {}", erhe::file::to_string(entry), erhe::file::to_string(destination), error_code.message());
            }
        }
    }

    return error;
}

// Main thread, from the scene commit queue flush.
void Asset_fetch::on_worker_done()
{
    if (m_thread.joinable()) {
        m_thread.join();
    }
    bool completed = false;
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        m_running = false;
        completed = (m_status.state == Asset_fetch_state::completed);
    }
    if (completed) {
        m_asset_browser.scan();
    }
}

auto Asset_fetch::download_file(const Download_url& url, const std::filesystem::path& target_path, const std::uint64_t max_bytes, const std::string& sha256) -> Download_result
{
    return m_download.get(
        Download_request{
            .url         = url,
            .target_path = target_path,
            .max_bytes   = max_bytes,
            .sha256      = sha256,
            .on_progress = [this](const std::uint64_t bytes_done, const std::uint64_t bytes_total) { set_progress(bytes_done, bytes_total); }
        }
    );
}

auto Asset_fetch::download_archive(const Asset_fetch_archive& archive, const std::filesystem::path& target_path) -> std::string
{
    // A large file on Google Drive first answers with the virus-scan page; its form is the download.
    const bool        google_drive = archive.url.empty();
    const std::string text         = google_drive
        ? fmt::format("https://drive.google.com/uc?export=download&id={}", erhe::gltf::percent_encode_uri_segment(archive.google_drive_file_id))
        : archive.url;
    Download_url url{};
    std::string error = parse_download_url(text, url);
    if (!error.empty()) {
        return fmt::format("{}: {}", text, error);
    }
    Download_result result = download_file(url, target_path, archive.max_received_bytes, archive.sha256);
    if (google_drive && result.error.empty() && !result.page.empty()) {
        error = parse_google_drive_page(result.page, url);
        if (!error.empty()) {
            return fmt::format("Google Drive did not offer a download for {}: {}: {}", archive.google_drive_file_id, error, result.page.substr(0, 200));
        }
        result = download_file(url, target_path, archive.max_received_bytes, archive.sha256);
    }
    if (result.error.empty() && !result.page.empty()) {
        return fmt::format("{} answered with a page instead of the archive: {}", text, result.page.substr(0, 200));
    }
    return result.error;
}

// The glTF, then each file it names, extra_paths and root_extra_paths, over one connection.
auto Asset_fetch::download_loose_files(const Asset_fetch_archive& archive, const std::filesystem::path& extract_root) -> std::string
{
    if (archive.selection != Archive_selection::gltf_dependencies) {
        return fmt::format("{}: loose files take the glTF dependency selection only", archive.url);
    }
    std::uint64_t remaining_bytes = archive.max_received_bytes;

    const std::filesystem::path target_directory = extract_root / archive.destination;
    const auto download = [&](const std::filesystem::path& remote_path, const std::filesystem::path& local_path, const std::uint64_t max_bytes) -> std::string {
        if (m_download.is_cancelled()) {
            return "cancelled";
        }
        std::error_code error_code;
        std::filesystem::create_directories(local_path.parent_path(), error_code);
        if (error_code) {
            return fmt::format("cannot create {}: {}", erhe::file::to_string(local_path.parent_path()), error_code.message());
        }
        const std::string text = archive.url + "/" + erhe::gltf::make_gltf_file_uri(remote_path);
        Download_url url{};
        const std::string url_error = parse_download_url(text, url);
        if (!url_error.empty()) {
            return fmt::format("{}: {}", text, url_error);
        }
        const Download_result result = download_file(url, local_path, std::min(max_bytes, remaining_bytes), {});
        if (result.error.empty() && !result.page.empty()) {
            return fmt::format("{} answered with a page instead of the file: {}", text, result.page.substr(0, 200));
        }
        remaining_bytes -= result.byte_count;
        return result.error;
    };

    const std::filesystem::path gltf_path = archive.gltf_path.lexically_normal();
    if (!is_safe_relative_path(gltf_path)) {
        return fmt::format("{} is not a relative path", erhe::file::to_string(gltf_path));
    }
    set_file_index(0, 1);
    std::string error = download(archive.entry_prefix / gltf_path, target_directory / gltf_path, c_max_gltf_text_size);
    if (!error.empty()) {
        return error;
    }
    const std::optional<std::string> gltf_text = erhe::file::read("fetched glTF", target_directory / gltf_path);
    if (!gltf_text.has_value()) {
        return fmt::format("cannot read {}", erhe::file::to_string(target_directory / gltf_path));
    }

    // The glTF is downloaded data: each path it names is checked like a zip entry name.
    std::set<std::filesystem::path> paths;
    for (const std::filesystem::path& dependency : get_gltf_dependencies(gltf_text.value(), error)) {
        const std::filesystem::path path = (gltf_path.parent_path() / dependency).lexically_normal();
        if (!is_safe_relative_path(path)) {
            return fmt::format("{} names {}, outside its directory", erhe::file::to_string(gltf_path), erhe::file::to_string(dependency));
        }
        paths.insert(path);
    }
    if (!error.empty()) {
        return fmt::format("{}: {}", erhe::file::to_string(gltf_path), error);
    }
    for (const std::filesystem::path& extra_path : archive.extra_paths) {
        paths.insert(extra_path.lexically_normal());
    }
    paths.erase(gltf_path);

    class File_download
    {
    public:
        std::filesystem::path remote_path;
        std::filesystem::path local_path;
    };
    std::vector<File_download> downloads;
    for (const std::filesystem::path& path : paths) {
        downloads.push_back(File_download{.remote_path = archive.entry_prefix / path, .local_path = target_directory / path});
    }
    for (const std::filesystem::path& root_extra_path : archive.root_extra_paths) {
        downloads.push_back(File_download{.remote_path = root_extra_path, .local_path = target_directory / root_extra_path.filename()});
    }
    const std::size_t file_count = 1 + downloads.size();
    if (file_count > c_max_archive_file_count) {
        return fmt::format("{} names {} files, at most {} are taken", erhe::file::to_string(gltf_path), file_count, c_max_archive_file_count);
    }
    for (std::size_t i = 0, end = downloads.size(); i < end; ++i) {
        set_file_index(1 + i, file_count);
        error = download(downloads[i].remote_path, downloads[i].local_path, remaining_bytes);
        if (!error.empty()) {
            return error;
        }
    }
    log_asset->info("Fetch: {} file(s) from {}", file_count, archive.url);
    return {};
}

}
