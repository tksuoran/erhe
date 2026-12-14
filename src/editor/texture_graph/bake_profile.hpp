#pragma once

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::graphics {
    class Command_buffer;
    class Device;
    class Gpu_timer;
}

namespace editor {

// What the baker did in a frame, or waited for (doc/editor/graph_texture.md "Bake profile").
enum class Bake_frame_state : unsigned int
{
    idle          = 0,
    render        = 1, // at least one pass
    wait_programs = 2, // of the next pass
    wait_memory   = 3, // textures of frames in flight
    wait_stored   = 4, // whether the bakes are stored is not known yet
    wait_former   = 5, // the former graphs' compression and store, before the next graph
    finish        = 6  // no bake is left: compression and store alone
};

[[nodiscard]] auto c_str(Bake_frame_state state) -> const char*;

// Recording of a bake session, off until MCP texture_graph_bake_profile starts it. Any thread.
namespace bake_profile {

void start();
void stop();
[[nodiscard]] auto is_recording() -> bool;
[[nodiscard]] auto now_us      () -> std::int64_t; // since start()

void add_span (const char* stage, std::string_view name, std::int64_t begin_us, std::int64_t end_us);
// Once per update of the baker; consecutive frames that did the same are one entry.
void add_frame(Bake_frame_state state, std::string_view graph, std::size_t pass_count);
void add_gpu  (std::string_view name, std::uint64_t nanoseconds);

[[nodiscard]] auto to_json() -> nlohmann::json;

} // namespace bake_profile

class Scoped_bake_span
{
public:
    Scoped_bake_span(const char* stage, std::string_view name);
    ~Scoped_bake_span() noexcept;
    Scoped_bake_span(const Scoped_bake_span&) = delete;
    void operator=  (const Scoped_bake_span&) = delete;

private:
    const char*  m_stage;
    std::string  m_name;
    std::int64_t m_begin_us{-1};
};

// GPU time of the passes a frame records. Main thread.
class Bake_gpu_timers
{
public:
    explicit Bake_gpu_timers(erhe::graphics::Device& device);
    ~Bake_gpu_timers() noexcept;
    Bake_gpu_timers(const Bake_gpu_timers&) = delete;
    void operator= (const Bake_gpu_timers&) = delete;

    void begin  (erhe::graphics::Command_buffer& command_buffer, std::string&& name);
    void end    (erhe::graphics::Command_buffer& command_buffer);
    void collect(); // once per frame: hands the completed measurements to the recording

private:
    class Entry
    {
    public:
        std::unique_ptr<erhe::graphics::Gpu_timer> timer;
        std::string                                name;
        std::uint64_t                              frame_id{0}; // 0: free
    };
    erhe::graphics::Device& m_device;
    std::vector<Entry>      m_entries;
    Entry*                  m_open{nullptr};
};

} // namespace editor
