// The viewport overdraw visualization's MCP tools
// (doc/plans/overdraw_visualization.md O4, O5): set_overdraw_visualization
// turns a viewport's overdraw visualization on or off
// (Scene_views::set_overdraw_mode()), get_overdraw_stats reports the counts
// of the newest retired frame.

#include "mcp/mcp_server.hpp"
#include "mcp/mcp_server_shared.hpp"
#include "json_read.hpp"
#include "app_context.hpp"
#include "renderers/shader_analytics.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "windows/viewport_window.hpp"
#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#endif

#include "erhe_scene_renderer/overdraw_counter.hpp"

#include <fmt/format.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <nlohmann/json.hpp>

namespace editor {

using json = nlohmann::json;
using namespace mcp_server_detail;

namespace {

// The viewport window titled viewport_title, the first one with a scene
// view when the title is empty; null when there is none.
[[nodiscard]] auto find_viewport_window(Scene_views* scene_views, const std::string& viewport_title) -> std::shared_ptr<Viewport_window>
{
    if (scene_views == nullptr) {
        return {};
    }
    for (const std::shared_ptr<Viewport_window>& viewport_window : scene_views->get_viewport_windows()) {
        if (!viewport_window->viewport_scene_view()) {
            continue;
        }
        if (viewport_title.empty() || (viewport_window->get_title() == viewport_title)) {
            return viewport_window;
        }
    }
    return {};
}

constexpr const char* c_mode_names[] = { "off", "shaded", "rasterized", "cost" };

[[nodiscard]] auto get_mode_name(const Overdraw_mode mode) -> const char*
{
    return c_mode_names[static_cast<std::size_t>(mode)];
}

[[nodiscard]] auto viewport_not_found(const std::string& viewport_title) -> std::string
{
    return make_error_content(
        viewport_title.empty()
            ? std::string{"No viewport window with a scene view"}
            : fmt::format("No viewport window titled '{}' (see get_viewports)", viewport_title)
    );
}

// The headset view when viewport_title names it ("Headset", OpenXR only).
[[nodiscard]] auto find_headset_view(App_context& context, const std::string& viewport_title) -> Scene_view*
{
#if defined(ERHE_XR_LIBRARY_OPENXR)
    if ((viewport_title == "Headset") && context.OpenXR && (context.headset_view != nullptr)) {
        return context.headset_view;
    }
#else
    static_cast<void>(context);
    static_cast<void>(viewport_title);
#endif
    return nullptr;
}

} // anonymous namespace

auto Mcp_server::action_set_overdraw_visualization(const json& args) -> std::string
{
    if (!args.contains("mode") || !args["mode"].is_string()) {
        return make_error_content("Missing required argument: mode (\"off\", \"shaded\", \"rasterized\" or \"cost\")");
    }
    const std::string mode_name = args["mode"].get<std::string>();
    std::optional<Overdraw_mode> mode{};
    for (std::size_t i = 0; i < std::size(c_mode_names); ++i) {
        if (mode_name == c_mode_names[i]) {
            mode = static_cast<Overdraw_mode>(i);
        }
    }
    if (!mode.has_value()) {
        return make_error_content(fmt::format("mode '{}' is not one of \"off\", \"shaded\", \"rasterized\", \"cost\"", mode_name));
    }
    // The cost mode (doc/plans/shader_cost.md B2) weighs by a metric of the loaded analytics.
    Shader_analytics* const analytics = m_context.shader_analytics;
    if (mode.value() == Overdraw_mode::cost) {
        std::string error;
        if (!select_shader_cost_metric(analytics, args, error).has_value()) {
            return make_error_content(error);
        }
    } else if (args.contains("metric") || args.contains("max_value")) {
        return make_error_content("metric and max_value apply to mode cost only");
    }
    const std::string viewport_title = args.value("viewport", std::string{});
    Scene_view* const headset_view   = find_headset_view(m_context, viewport_title);
    const std::shared_ptr<Viewport_window> viewport_window = (headset_view == nullptr)
        ? find_viewport_window(m_context.scene_views, viewport_title)
        : std::shared_ptr<Viewport_window>{};
    if ((headset_view == nullptr) && !viewport_window) {
        return viewport_not_found(viewport_title);
    }
    Scene_view* const scene_view = (headset_view != nullptr)
        ? headset_view
        : static_cast<Scene_view*>(viewport_window->viewport_scene_view().get());
    if ((mode.value() != Overdraw_mode::off) && !scene_view->is_overdraw_supported()) {
        return make_error_content(
            "Overdraw visualization is not supported on this device: the counting needs fragment stage buffer stores "
            "and atomics (Device_info::fragment_stores_and_atomics) and the overdraw_reduce compute pipeline"
        );
    }
    if (args.contains("max_count")) {
        int max_count = 1;
        const std::string count_error = read_integer(args, "max_count", 1, std::numeric_limits<int>::max(), max_count);
        if (!count_error.empty()) {
            return make_error_content(count_error);
        }
        scene_view->set_overdraw_max_count(static_cast<uint32_t>(max_count));
    }
    if (mode.value() == Overdraw_mode::cost) {
        const Shader_cost_metric metric = analytics->get_selected_metric();
        if (args.contains("max_value")) {
            if (!args["max_value"].is_number() || (args["max_value"].get<double>() <= 0.0)) {
                return make_error_content("max_value must be a number > 0 (metric units)");
            }
            const double weight_units = args["max_value"].get<double>() / Shader_analytics::get_weight_scale(metric);
            scene_view->set_overdraw_max_count(std::max(uint32_t{1}, static_cast<uint32_t>(std::lround(weight_units))));
        } else if (!args.contains("max_count")) {
            scene_view->set_overdraw_max_count(get_default_shader_cost_max(*analytics, metric));
        }
    }
#if defined(ERHE_XR_LIBRARY_OPENXR)
    if (headset_view != nullptr) {
        // MCP requests run in the prepare phase: set directly.
        m_context.headset_view->set_overdraw_mode(mode.value());
    } else
#endif
    {
        m_context.scene_views->set_overdraw_mode(viewport_window->viewport_scene_view().get(), mode.value());
    }
    json result{
        {"viewport",  (headset_view != nullptr) ? std::string{"Headset"} : viewport_window->get_title()},
        {"mode",      get_mode_name(scene_view->get_overdraw_mode())},
        {"max_count", scene_view->get_overdraw_max_count()}
    };
    if (mode.value() == Overdraw_mode::cost) {
        const Shader_cost_metric metric = analytics->get_selected_metric();
        result["metric"]       = c_str(metric);
        result["metric_title"] = analytics->get_metric_title(metric);
        result["weight_scale"] = Shader_analytics::get_weight_scale(metric);
        result["max_value"]    = static_cast<double>(scene_view->get_overdraw_max_count()) * Shader_analytics::get_weight_scale(metric);
    }
    return make_json_content(result).dump();
}

auto Mcp_server::query_overdraw_stats(const json& args) -> std::string
{
    const std::string viewport_title = args.value("viewport", std::string{});
    Scene_view* const headset_view   = find_headset_view(m_context, viewport_title);
    const std::shared_ptr<Viewport_window> viewport_window = (headset_view == nullptr)
        ? find_viewport_window(m_context.scene_views, viewport_title)
        : std::shared_ptr<Viewport_window>{};
    if ((headset_view == nullptr) && !viewport_window) {
        return viewport_not_found(viewport_title);
    }
    const Scene_view* const scene_view = (headset_view != nullptr)
        ? headset_view
        : static_cast<const Scene_view*>(viewport_window->viewport_scene_view().get());
    const Overdraw_mode mode = scene_view->get_overdraw_mode();
    const erhe::scene_renderer::Overdraw_statistics statistics = scene_view->get_overdraw_statistics();
    json result = {
        {"viewport", (headset_view != nullptr) ? std::string{"Headset"} : viewport_window->get_title()},
        {"mode",     get_mode_name(mode)},
        {"valid",    statistics.valid}
    };
    if (!statistics.valid) {
        result["message"] = (mode != Overdraw_mode::off)
            ? "No counted frame has retired yet; call again after a few frames"
            : "Overdraw visualization is off for this viewport (set_overdraw_visualization)";
        return make_json_content(result).dump();
    }
    if ((statistics.overdraw == erhe::scene_renderer::Overdraw_count::cost) && (m_context.shader_analytics != nullptr)) {
        add_overdraw_cost_statistics(statistics, *m_context.shader_analytics, m_context.shader_analytics->get_selected_metric(), result);
        return make_json_content(result).dump();
    }
    add_overdraw_count_statistics(statistics, result);
    return make_json_content(result).dump();
}

namespace mcp_server_detail {

auto select_shader_cost_metric(Shader_analytics* const analytics, const json& args, std::string& error) -> std::optional<Shader_cost_metric>
{
    if ((analytics == nullptr) || !analytics->is_loaded()) {
        error = "mode cost needs shader analytics: load_shader_analytics (or --shader-analytics) first, or wait for the background analysis (load_shader_analytics reports its service)";
        return std::nullopt;
    }
    Shader_cost_metric metric = analytics->get_selected_metric();
    if (args.contains("metric")) {
        const std::string name = args["metric"].is_string() ? args["metric"].get<std::string>() : args["metric"].dump();
        const std::optional<Shader_cost_metric> parsed = parse_shader_cost_metric(name);
        if (!parsed.has_value()) {
            error = fmt::format("metric '{}' is not a shader cost metric (load_shader_analytics lists them)", name);
            return std::nullopt;
        }
        metric = parsed.value();
    }
    if (!analytics->has_metric(metric)) {
        error = fmt::format("the loaded analytics have no {} core for metric {}", c_str(get_compiler(metric)), c_str(metric));
        return std::nullopt;
    }
    analytics->select_metric(metric);
    return metric;
}

void add_overdraw_cost_statistics(
    const erhe::scene_renderer::Overdraw_statistics& statistics,
    const Shader_analytics&                          analytics,
    const Shader_cost_metric                         metric,
    json&                                            result
)
{
    // Weighted counts: the 32-bit total overflows, so only the per-pixel values.
    result["frame_index"]      = statistics.frame_index;
    result["counted_mode"]     = "cost";
    result["width"]            = statistics.width;
    result["height"]           = statistics.height;
    result["covered_pixels"]   = statistics.covered_pixel_count;
    result["max_weight"]       = statistics.max_count;
    result["metric"]           = c_str(metric);
    result["max_value"]        = static_cast<double>(statistics.max_count) * Shader_analytics::get_weight_scale(metric);
    result["missing_variants"] = analytics.get_missing_variant_count();
}

void add_overdraw_count_statistics(const erhe::scene_renderer::Overdraw_statistics& statistics, json& result)
{
    const uint64_t pixel_count = static_cast<uint64_t>(statistics.width) * static_cast<uint64_t>(statistics.height);
    json histogram = json::array();
    for (const uint32_t bin : statistics.histogram) {
        histogram.push_back(bin);
    }
    result["frame_index"]         = statistics.frame_index;
    result["counted_mode"]        = get_mode_name(static_cast<Overdraw_mode>(static_cast<unsigned int>(statistics.overdraw)));
    result["width"]               = statistics.width;
    result["height"]              = statistics.height;
    result["invocations_total"]   = statistics.invocation_total;
    result["covered_pixels"]      = statistics.covered_pixel_count;
    result["mean_per_covered_pixel"] = (statistics.covered_pixel_count > 0)
        ? static_cast<double>(statistics.invocation_total) / static_cast<double>(statistics.covered_pixel_count)
        : 0.0;
    result["mean_per_pixel"]      = (pixel_count > 0)
        ? static_cast<double>(statistics.invocation_total) / static_cast<double>(pixel_count)
        : 0.0;
    result["max_count"]           = statistics.max_count;
    result["histogram"]           = histogram;
    result["histogram_last_bin"]  = erhe::scene_renderer::Overdraw_statistics::histogram_last_bin;
}

} // namespace mcp_server_detail

} // namespace editor
