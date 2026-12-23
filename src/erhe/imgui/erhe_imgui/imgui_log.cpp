#include "erhe_imgui/imgui_log.hpp"
#include "erhe_log/log.hpp"

namespace erhe::imgui {

std::shared_ptr<spdlog::logger> log_imgui;
std::shared_ptr<spdlog::logger> log_performance;
std::shared_ptr<spdlog::logger> log_windows;
std::shared_ptr<spdlog::logger> log_frame;
std::shared_ptr<spdlog::logger> log_input_events;
std::shared_ptr<spdlog::logger> log_input_script;
std::shared_ptr<spdlog::logger> log_node_editor;

void initialize_logging()
{
    using namespace erhe::log;
    log_imgui        = make_logger      ("erhe.imgui.imgui"       );
    log_performance  = make_logger      ("erhe.imgui.performance" );
    log_windows      = make_logger      ("erhe.imgui.windows"     );
    log_frame        = make_frame_logger("erhe.imgui.frame"       );
    log_input_events = make_logger      ("erhe.imgui.input_events");
    log_input_script = make_logger      ("erhe.imgui.input_script");
    log_node_editor  = make_logger      ("erhe.imgui.node_editor" );
}

} // namespace erhe::imgui
