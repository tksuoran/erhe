#include "texture_graph/bake_profile.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/gpu_timer.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <thread>
#include <utility>

namespace editor {

namespace {

// The device has 128 timers for everyone.
constexpr std::size_t c_max_gpu_timers = 48;

class Span
{
public:
    const char*  stage{nullptr};
    std::string  name;
    std::size_t  thread  {0};
    std::int64_t begin_us{0};
    std::int64_t end_us  {0};
};

class Frames
{
public:
    Bake_frame_state state{Bake_frame_state::idle};
    std::string      graph;
    std::int64_t     begin_us  {0};
    std::int64_t     end_us    {0}; // the begin of the next entry
    std::int64_t     latest_us {0}; // the begin of its last frame
    std::int64_t     longest_us{0};
    std::size_t      frame_count{0};
    std::size_t      pass_count {0};
};

class Gpu_measurement
{
public:
    std::string   name;
    std::uint64_t nanoseconds{0};
};

class Recording
{
public:
    std::mutex                            mutex;
    bool                                  active{false}; // guarded by mutex, as everything below
    std::chrono::steady_clock::time_point start{};
    std::vector<std::thread::id>          threads;
    std::vector<Span>                     spans;
    std::vector<Frames>                   frames;
    std::vector<Gpu_measurement>          gpu;

    [[nodiscard]] auto get_time_us() const -> std::int64_t
    {
        return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    }
    void end_frame_at(const std::int64_t time_us)
    {
        if (frames.empty()) {
            return;
        }
        Frames& last = frames.back();
        last.longest_us = std::max(last.longest_us, time_us - last.latest_us);
        last.end_us     = time_us;
    }
};

[[nodiscard]] auto get_recording() -> Recording&
{
    static Recording recording;
    return recording;
}

} // anonymous namespace

auto c_str(const Bake_frame_state state) -> const char*
{
    switch (state) {
        case Bake_frame_state::idle:          return "idle";
        case Bake_frame_state::render:        return "render";
        case Bake_frame_state::wait_programs: return "wait_programs";
        case Bake_frame_state::wait_memory:   return "wait_memory";
        case Bake_frame_state::wait_stored:   return "wait_stored";
        case Bake_frame_state::wait_former:   return "wait_former";
        case Bake_frame_state::finish:        return "finish";
    }
    return "?";
}

namespace bake_profile {

void start()
{
    Recording& recording = get_recording();
    const std::lock_guard<std::mutex> lock{recording.mutex};
    recording.threads.clear();
    recording.spans.clear();
    recording.frames.clear();
    recording.gpu.clear();
    recording.start  = std::chrono::steady_clock::now();
    recording.active = true;
}

void stop()
{
    Recording& recording = get_recording();
    const std::lock_guard<std::mutex> lock{recording.mutex};
    if (recording.active) {
        recording.end_frame_at(recording.get_time_us());
    }
    recording.active = false;
}

auto is_recording() -> bool
{
    Recording& recording = get_recording();
    const std::lock_guard<std::mutex> lock{recording.mutex};
    return recording.active;
}

auto now_us() -> std::int64_t
{
    Recording& recording = get_recording();
    const std::lock_guard<std::mutex> lock{recording.mutex};
    return recording.get_time_us();
}

void add_span(const char* const stage, const std::string_view name, const std::int64_t begin_us, const std::int64_t end_us)
{
    Recording& recording = get_recording();
    const std::lock_guard<std::mutex> lock{recording.mutex};
    if (!recording.active) {
        return;
    }
    const std::thread::id id = std::this_thread::get_id();
    std::vector<std::thread::id>::iterator i = std::find(recording.threads.begin(), recording.threads.end(), id);
    if (i == recording.threads.end()) {
        i = recording.threads.insert(recording.threads.end(), id);
    }
    const std::size_t thread = static_cast<std::size_t>(i - recording.threads.begin());
    recording.spans.push_back(Span{.stage = stage, .name = std::string{name}, .thread = thread, .begin_us = begin_us, .end_us = end_us});
}

void add_frame(const Bake_frame_state state, const std::string_view graph, const std::size_t pass_count)
{
    Recording& recording = get_recording();
    const std::lock_guard<std::mutex> lock{recording.mutex};
    if (!recording.active) {
        return;
    }
    const std::int64_t time_us = recording.get_time_us();
    recording.end_frame_at(time_us);
    if (recording.frames.empty() || (recording.frames.back().state != state) || (recording.frames.back().graph != graph)) {
        recording.frames.push_back(Frames{.state = state, .graph = std::string{graph}, .begin_us = time_us, .end_us = time_us});
    }
    Frames& frames = recording.frames.back();
    frames.latest_us   = time_us;
    frames.pass_count += pass_count;
    ++frames.frame_count;
}

void add_gpu(const std::string_view name, const std::uint64_t nanoseconds)
{
    Recording& recording = get_recording();
    const std::lock_guard<std::mutex> lock{recording.mutex};
    if (recording.active) {
        recording.gpu.push_back(Gpu_measurement{.name = std::string{name}, .nanoseconds = nanoseconds});
    }
}

auto to_json() -> nlohmann::json
{
    Recording& recording = get_recording();
    const std::lock_guard<std::mutex> lock{recording.mutex};
    nlohmann::json frames = nlohmann::json::array();
    for (const Frames& entry : recording.frames) {
        frames.push_back({
            {"state",      c_str(entry.state)}, {"graph",       entry.graph},       {"begin_us", entry.begin_us}, {"end_us", entry.end_us},
            {"longest_us", entry.longest_us},   {"frame_count", entry.frame_count}, {"pass_count", entry.pass_count}
        });
    }
    nlohmann::json spans = nlohmann::json::array();
    for (const Span& span : recording.spans) {
        spans.push_back({{"stage", span.stage}, {"name", span.name}, {"thread", span.thread}, {"begin_us", span.begin_us}, {"end_us", span.end_us}});
    }
    nlohmann::json gpu = nlohmann::json::array();
    for (const Gpu_measurement& measurement : recording.gpu) {
        gpu.push_back({{"name", measurement.name}, {"us", measurement.nanoseconds / 1000}});
    }
    return nlohmann::json{{"recording", recording.active}, {"frames", std::move(frames)}, {"spans", std::move(spans)}, {"gpu", std::move(gpu)}};
}

} // namespace bake_profile

Scoped_bake_span::Scoped_bake_span(const char* const stage, const std::string_view name)
    : m_stage{stage}
{
    if (bake_profile::is_recording()) {
        m_name     = name;
        m_begin_us = bake_profile::now_us();
    }
}

Scoped_bake_span::~Scoped_bake_span() noexcept
{
    if (m_begin_us >= 0) {
        bake_profile::add_span(m_stage, m_name, m_begin_us, bake_profile::now_us());
    }
}

Bake_gpu_timers::Bake_gpu_timers(erhe::graphics::Device& device)
    : m_device{device}
{
    m_entries.reserve(c_max_gpu_timers); // m_open points into it
}

Bake_gpu_timers::~Bake_gpu_timers() noexcept = default;

void Bake_gpu_timers::begin(erhe::graphics::Command_buffer& command_buffer, std::string&& name)
{
    std::vector<Entry>::iterator i = std::find_if(m_entries.begin(), m_entries.end(), [](const Entry& entry) -> bool { return entry.frame_id == 0; });
    if (i == m_entries.end()) {
        if (m_entries.size() == c_max_gpu_timers) {
            bake_profile::add_gpu("not measured", 0);
            return;
        }
        i = m_entries.insert(m_entries.end(), Entry{.timer = std::make_unique<erhe::graphics::Gpu_timer>(m_device, "Texture graph bake pass"), .name = {}});
    }
    i->name     = std::move(name);
    i->frame_id = command_buffer.get_frame_id();
    i->timer->begin(command_buffer);
    m_open = &*i;
}

void Bake_gpu_timers::end(erhe::graphics::Command_buffer& command_buffer)
{
    if (m_open != nullptr) {
        m_open->timer->end(command_buffer);
        m_open = nullptr;
    }
}

void Bake_gpu_timers::collect()
{
    for (Entry& entry : m_entries) {
        if (entry.frame_id == 0) {
            continue;
        }
        const erhe::graphics::Gpu_timer_result result = entry.timer->last_result_with_frame_id();
        if (result.frame_id >= entry.frame_id) {
            bake_profile::add_gpu(entry.name, result.nanoseconds);
            entry.frame_id = 0;
        }
    }
}

} // namespace editor
