#include "core_log.hpp"

#include "erhe_log/log.hpp"

namespace hextiles {

std::shared_ptr<spdlog::logger> log_tiles;
std::shared_ptr<spdlog::logger> log_file;
std::shared_ptr<spdlog::logger> log_stream;
std::shared_ptr<spdlog::logger> log_game;
std::shared_ptr<spdlog::logger> log_pixel_lookup;

void initialize_core_logging()
{
    using namespace erhe::log;
    log_tiles        = make_logger("hextiles.tiles"       );
    log_file         = make_logger("hextiles.file"        );
    log_stream       = make_logger("hextiles.stream"      );
    log_game         = make_logger("hextiles.game"        );
    log_pixel_lookup = make_logger("hextiles.pixel_lookup");
}

} // namespace hextiles
