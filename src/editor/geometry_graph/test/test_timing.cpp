#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "graph_editor/embedded_group.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_log/log.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>

namespace {

using editor::test::Group_instance;
using editor::test::Values;

[[nodiscard]] auto get_log() -> spdlog::logger&
{
    static const std::shared_ptr<spdlog::logger> s_log = erhe::log::make_logger("editor.geometry_graph.test");
    return *s_log;
}

// Logs only: a time is no pass condition.
void log_step_time(const char* const label, const std::shared_ptr<const editor::Embedded_group>& definition, const std::string& input)
{
    constexpr std::size_t warmup_count = 5;
    constexpr std::size_t step_count   = 50;
    const std::chrono::steady_clock::time_point build_begin = std::chrono::steady_clock::now();
    Group_instance                              instance{definition};
    const std::chrono::duration<double, std::micro> build_time = std::chrono::steady_clock::now() - build_begin;
    std::vector<double> set_times;
    std::vector<double> evaluate_times;
    for (std::size_t i = 0; i < (warmup_count + step_count); ++i) {
        const Values                                values{{input, 1.0f + (0.001f * static_cast<float>(i))}};
        const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
        instance.set_values(values);
        const std::chrono::steady_clock::time_point set = std::chrono::steady_clock::now();
        instance.evaluate();
        const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now();
        if (i >= warmup_count) {
            set_times     .push_back(std::chrono::duration<double, std::micro>{set - begin}.count());
            evaluate_times.push_back(std::chrono::duration<double, std::micro>{end - set}.count());
        }
    }
    std::sort(set_times.begin(), set_times.end());
    std::sort(evaluate_times.begin(), evaluate_times.end());
#if defined(NDEBUG)
    constexpr const char* build_type = "NDEBUG";
#else
    constexpr const char* build_type = "Debug";
#endif
    get_log().info(
        "{} ({}): {} nodes, input '{}' reaches {}: build {:.0f} us, set value median {:.1f} us, evaluate median {:.1f} us, max {:.1f} us",
        label, build_type, instance.get_inner_nodes().size(), input, editor::test::find_dependents(*definition, input).size(),
        build_time.count(), set_times[step_count / 2], evaluate_times[step_count / 2], evaluate_times.back()
    );
    std::string node_times; // of the last step
    for (const std::size_t i : editor::test::find_dependents(*definition, input)) {
        const editor::Geometry_graph_node&              node     = *instance.get_inner_nodes()[i];
        const std::shared_ptr<erhe::geometry::Geometry> geometry = node.get_output_pins().empty() ? nullptr : node.get_output(0).get_geometry();
        node_times += fmt::format(" {}={:.1f}", node.get_factory_type_name(), node.get_evaluate_ms().value_or(0.0) * 1000.0);
        if (geometry) {
            node_times += fmt::format(" ({} facets)", geometry->get_mesh().facets.nb());
        }
    }
    get_log().info("    per node, us:{}", node_times);
}

} // anonymous namespace

// Run by hand: --gtest_also_run_disabled_tests --gtest_filter=Detached_group_timing.*
TEST(Detached_group_timing, DISABLED_log_step_times)
{
    log_step_time("value and math nodes", editor::test::make_math_definition(),     "a");
    log_step_time("with geometry nodes",  editor::test::make_geometry_definition(), "depth");
    log_step_time("with geometry nodes",  editor::test::make_geometry_definition(), "width");
    log_step_time("operators",            editor::test::make_operator_definition(), "offset");
    log_step_time("parts",                editor::test::make_part_definition(),     "width");
    log_step_time("parts",                editor::test::make_part_definition(),     "lean");
}
