#include "gpu_test_environment.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/generated/graphics_config.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/surface.hpp"
#include "erhe_dataformat/dataformat_log.hpp"
#include "erhe_log/log.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_window/window.hpp"
#include "erhe_window/window_configuration.hpp"
#include "erhe_window/window_log.hpp"

#include <glm/glm.hpp>
#include <spdlog/spdlog.h>

#include <cstdlib>
#include <memory>
#include <string_view>

namespace erhe::graphics::test {

namespace {

Gpu_test_environment* g_environment{nullptr};

// Self-register with GoogleTest in a static initializer so main.cpp stays
// identical to the deviceless erhe_graphics_tests target. GoogleTest takes
// ownership of the pointer and deletes it after the run.
const bool g_registered = []() -> bool {
    g_environment = new Gpu_test_environment{};
    ::testing::AddGlobalTestEnvironment(g_environment);
    return true;
}();

} // namespace

Gpu_test_environment::~Gpu_test_environment() noexcept = default;

auto Gpu_test_environment::get() -> Gpu_test_environment&
{
    return *g_environment;
}

void Gpu_test_environment::SetUp()
{
    {
        const char* const update_goldens = std::getenv("ERHE_GPU_TEST_UPDATE_GOLDENS");
        m_update_goldens = (update_goldens != nullptr) && (std::string_view{update_goldens} == "1");
    }

    // Loggers first: the Device backends log through these spdlog loggers.
    erhe::log::initialize_log_sinks();
    erhe::graphics::initialize_logging();
    erhe::window::initialize_logging();
    erhe::dataformat::initialize_logging();

    // The tests never present: Vulkan runs them without a window, so they need no display.
    const erhe::window::Window_configuration window_configuration{
#if defined(ERHE_GRAPHICS_API_VULKAN)
        .mode  = erhe::window::Window_mode::headless,
#endif
        .show  = false,
        .size  = glm::ivec2{64, 64},
        .title = std::string{"erhe_graphics_gpu_tests"}
    };
    m_window = std::make_unique<erhe::window::Context_window>(window_configuration);

    const erhe::graphics::Surface_create_info surface_create_info{
        .context_window            = m_window.get(),
        .prefer_low_bandwidth      = false,
        .prefer_high_dynamic_range = false
    };

    // Default-constructed Graphics_config: vulkan.vulkan_validation_layers
    // defaults to true, so the device is created under validation when the
    // layer is loadable. No JSON load and therefore no working-directory
    // dependency.
    // Graphics_config is generated into the global namespace (see
    // erhe_graphics/generated/graphics_config.hpp); device.hpp references it
    // unqualified for the same reason.
    Graphics_config graphics_config{};
    // No frame pacing: the tests never present on a schedule, and the
    // present calibration a pacing tier runs at device creation (probes
    // streamed at one per two vsyncs on the hidden window) would cost every
    // test process about 2 s on Metal and 6 s on MoltenVK before its first
    // test, which was most of the suite's wall time under ctest.
    graphics_config.frame_pacing_tier = "off";

    erhe::graphics::Device_message_callback message_callback =
        [this](erhe::graphics::Message_severity severity, const std::string& message, const std::string&) {
            if (severity == erhe::graphics::Message_severity::error) {
                add_message(true, message);
            } else if (severity == erhe::graphics::Message_severity::warning) {
                add_message(false, message);
            }
        };

    m_device = std::make_unique<erhe::graphics::Device>(surface_create_info, graphics_config, message_callback);
    m_available = true;

    // The depth convention every GPU test of this process runs with: reverse-Z
    // where the API's native clip depth range is [0, 1] (Vulkan, Metal, OpenGL
    // with glClipControl), forward-Z otherwise. Logged at info on a logger of
    // its own, so logs/log.txt of every GPU test run states it without the
    // editor's logging configuration.
    {
        const std::shared_ptr<spdlog::logger> log_gpu_test = erhe::log::make_logger("erhe.graphics.gpu_test");
        log_gpu_test->set_level(spdlog::level::info);
        const bool zero_to_one = (m_device->get_info().coordinate_conventions.native_depth_range == erhe::math::Depth_range::zero_to_one);
        log_gpu_test->info(
            "GPU test device depth convention: {} (native clip depth range {})",
            m_device->get_reverse_depth() ? "reverse-Z" : "forward-Z",
            zero_to_one ? "[0, 1]" : "[-1, 1]"
        );
    }

    // Snapshot any messages emitted during device creation, then clear the
    // runtime list so per-test message attribution starts from empty.
    {
        std::lock_guard<std::mutex> lock{m_messages_mutex};
        m_setup_messages = m_messages;
        m_messages.clear();
    }
}

void Gpu_test_environment::TearDown()
{
    if (m_device) {
        m_device->wait_idle();
    }
    m_device.reset();
    m_window.reset();
    m_available = false;
}

auto Gpu_test_environment::device() -> erhe::graphics::Device&
{
    return *m_device;
}

auto Gpu_test_environment::is_available() const -> bool
{
    return m_available;
}

auto Gpu_test_environment::is_update_goldens_mode() const -> bool
{
    return m_update_goldens;
}

auto Gpu_test_environment::setup_messages() const -> const std::vector<Message>&
{
    return m_setup_messages;
}

void Gpu_test_environment::add_message(const bool is_error, const std::string& message)
{
    std::lock_guard<std::mutex> lock{m_messages_mutex};
    m_messages.emplace_back(is_error, message);
    if (is_error) {
        m_messages.emplace_back(true, erhe_get_callstack());
    }
}

void Gpu_test_environment::clear_messages()
{
    std::lock_guard<std::mutex> lock{m_messages_mutex};
    m_messages.clear();
}

auto Gpu_test_environment::take_messages() -> std::vector<Message>
{
    std::lock_guard<std::mutex> lock{m_messages_mutex};
    std::vector<Message> out;
    out.swap(m_messages);
    return out;
}

} // namespace erhe::graphics::test
