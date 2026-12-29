#include "power_deluxe_log.hpp"
#include "erhe_log/log.hpp"

namespace power_deluxe {

std::shared_ptr<spdlog::logger> log_startup;
std::shared_ptr<spdlog::logger> log_frame;
std::shared_ptr<spdlog::logger> log_map_window;
std::shared_ptr<spdlog::logger> log_memory;
std::shared_ptr<spdlog::logger> log_map_generator;
std::shared_ptr<spdlog::logger> log_map_editor;
std::shared_ptr<spdlog::logger> log_new_game;
std::shared_ptr<spdlog::logger> log_image;
std::shared_ptr<spdlog::logger> log_tile_renderer;
std::shared_ptr<spdlog::logger> log_sound;

void initialize_logging()
{
    using namespace erhe::log;
    log_startup       = make_logger      ("power_deluxe.startup"      );
    log_frame         = make_frame_logger("power_deluxe.frame"        );
    log_map_window    = make_logger      ("power_deluxe.map_window"   );
    log_memory        = make_logger      ("power_deluxe.memory"       );
    log_map_generator = make_logger      ("power_deluxe.map_generator");
    log_map_editor    = make_logger      ("power_deluxe.map_editor"   );
    log_new_game      = make_logger      ("power_deluxe.new_game"     );
    log_image         = make_logger      ("power_deluxe.image"        );
    log_tile_renderer = make_logger      ("power_deluxe.tile_renderer");
    log_sound         = make_logger      ("power_deluxe.sound"        );
}

}
