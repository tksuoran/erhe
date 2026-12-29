#include "core_log.hpp"

#include "erhe_log/log.hpp"

namespace power_deluxe {

std::shared_ptr<spdlog::logger> log_tiles;
std::shared_ptr<spdlog::logger> log_file;
std::shared_ptr<spdlog::logger> log_stream;
std::shared_ptr<spdlog::logger> log_game;
std::shared_ptr<spdlog::logger> log_pixel_lookup;

void initialize_core_logging()
{
    using namespace erhe::log;
    log_tiles        = make_logger("power_deluxe.tiles"       );
    log_file         = make_logger("power_deluxe.file"        );
    log_stream       = make_logger("power_deluxe.stream"      );
    log_game         = make_logger("power_deluxe.game"        );
    log_pixel_lookup = make_logger("power_deluxe.pixel_lookup");
}

} // namespace power_deluxe
