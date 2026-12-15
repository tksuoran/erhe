#include "erhe_file/file_log.hpp"
#include "erhe_item/item_log.hpp"
#include "erhe_log/log.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_physics/physics_log.hpp"
#include "erhe_property/property_log.hpp"
#include "erhe_scene/scene_log.hpp"

#include <gtest/gtest.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>

int main(int argc, char** argv)
{
    // As src/erhe/physics/test/main.cpp: sinks, then erhe::file's logger by hand, then the categories of the libraries.
    erhe::log::initialize_log_sinks();
    erhe::file::log_file = spdlog::stdout_color_mt("erhe.file.bootstrap");
    erhe::item::initialize_logging();
    erhe::physics::initialize_logging();
    erhe::property::initialize_logging();
    erhe::scene::initialize_logging();
    erhe::physics::initialize_physics_system();

    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
