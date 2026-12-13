#include "erhe_file/file_log.hpp"
#include "erhe_renderer/renderer_log.hpp"
#include "erhe_ui/ui_log.hpp"

#include <gtest/gtest.h>

#include <filesystem>

int main(int argc, char** argv)
{
    // Debug_renderer loads its shaders from res/shaders/ relative to the
    // working directory, as the editor does from the repository root.
    std::filesystem::current_path(std::filesystem::path{ERHE_RENDERER_TEST_REPO_ROOT});

    erhe::file::initialize_logging();
    erhe::ui::initialize_logging();
    erhe::renderer::initialize_logging();

    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
