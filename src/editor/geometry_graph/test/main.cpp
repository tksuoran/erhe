#include "editor_log.hpp"

#include "erhe_file/file_log.hpp"
#include "erhe_geometry/geometry_log.hpp"
#include "erhe_geometry/geometry_progress.hpp"
#include "erhe_geometry/geometry_serialization.hpp"
#include "erhe_graph/graph_log.hpp"
#include "erhe_item/item_log.hpp"
#include "erhe_log/log.hpp"
#include "erhe_property/property_log.hpp"
#include "erhe_scene/scene_log.hpp"

#include <geogram/basic/assert.h>
#include <geogram/basic/command_line.h>
#include <geogram/basic/command_line_args.h>
#include <geogram/basic/common.h>
#include <gtest/gtest.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>

int main(int argc, char** argv)
{
    // As src/editor/game/test/main.cpp: sinks, erhe::file's logger by hand, then the categories the nodes reach.
    erhe::log::initialize_log_sinks();
    erhe::log::configure_log_levels({{"editor.geometry_graph.test", "info"}});
    erhe::file::log_file = spdlog::stdout_color_mt("erhe.file.bootstrap");
    erhe::geometry::initialize_logging();
    // As the editor starts geogram (editor.cpp), its log and progress clients included: the threads reach both.
    GEO::initialize(GEO::GEOGRAM_INSTALL_NONE);
    GEO::set_assert_mode(GEO::ASSERT_THROW);
    GEO::CmdLine::import_arg_group("algo");
    GEO::CmdLine::set_arg("sys:multithread", "true");
    erhe::geometry::register_geogram_attribute_types();
    erhe::geometry::register_geogram_logger();
    erhe::geometry::register_geogram_progress();
    erhe::graph::initialize_logging();
    erhe::item::initialize_logging();
    erhe::property::initialize_logging();
    erhe::scene::initialize_logging();
    editor::initialize_logging();

    testing::InitGoogleTest(&argc, argv);
    const int result = RUN_ALL_TESTS();
    erhe::geometry::unregister_geogram_logger();
    erhe::geometry::unregister_geogram_progress();
    return result;
}
