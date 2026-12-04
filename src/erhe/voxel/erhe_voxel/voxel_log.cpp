#include "erhe_voxel/voxel_log.hpp"
#include "erhe_voxel/grid_impl.hpp"
#include "erhe_log/log.hpp"
#include "erhe_verify/verify.hpp"

#include <openvdb/util/logging.h>

#include <string>

namespace erhe::voxel {

std::shared_ptr<spdlog::logger> log_openvdb;

namespace {

class Openvdb_log_sink : public openvdb::logging::Sink
{
public:
    Openvdb_log_sink() : Sink{"erhe"} {}

    // Runs on the thread that logged; must not throw.
    void append(const openvdb::logging::Level level, const std::string& message, const char*, const int) noexcept override
    {
        spdlog::level::level_enum spdlog_level = spdlog::level::info;
        switch (level) {
            case openvdb::logging::Level::Debug: spdlog_level = spdlog::level::debug;    break;
            case openvdb::logging::Level::Info:  spdlog_level = spdlog::level::info;     break;
            case openvdb::logging::Level::Warn:  spdlog_level = spdlog::level::warn;     break;
            case openvdb::logging::Level::Error: spdlog_level = spdlog::level::err;      break;
            case openvdb::logging::Level::Fatal: spdlog_level = spdlog::level::critical; break;
        }
        try {
            log_openvdb->log(spdlog_level, "{}", message);
        } catch (...) {
            // Dropped: append() is noexcept, and an exception would cross into OpenVDB's logging.
        }
    }
};

} // anonymous namespace

void initialize_logging()
{
    log_openvdb = erhe::log::make_logger("erhe.voxel.openvdb");
}

void register_openvdb_log_sink()
{
    ERHE_VERIFY(log_openvdb);
    openvdb::logging::addSink(std::make_shared<Openvdb_log_sink>());
    openvdb::logging::removeSink(openvdb::logging::ConsoleSink::defaultName());
}

} // namespace erhe::voxel
