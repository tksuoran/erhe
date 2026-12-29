#include "line_reader.hpp"

#include <array>
#include <thread>
#include <utility>

#if defined(_WIN32)
#   include <io.h>
#else
#   include <unistd.h>
#endif

namespace power_deluxe {

namespace {

[[nodiscard]] auto read_bytes(const int descriptor, char* const buffer, const std::size_t size) -> long long
{
#if defined(_WIN32)
    return _read(descriptor, buffer, static_cast<unsigned int>(size));
#else
    return read(descriptor, buffer, size);
#endif
}

} // namespace

Line_reader::Line_reader(const int descriptor)
    : m_descriptor{descriptor}
    , m_shared    {std::make_shared<Shared>()}
{
}

Line_reader::~Line_reader() noexcept = default;

void Line_reader::start()
{
    if (m_has_started) {
        return;
    }
    m_has_started = true;
    std::thread{[shared = m_shared, descriptor = m_descriptor]() -> void { run(shared, descriptor); }}.detach();
}

void Line_reader::run(const std::shared_ptr<Shared>& shared, const int descriptor)
{
    const auto push = [&shared](Input_line line) -> void {
        std::unique_lock<std::mutex> lock{shared->mutex};
        shared->lines.push_back(std::move(line));
        shared->changed.notify_all();
    };
    const auto wait_for_room = [&shared]() -> void {
        std::unique_lock<std::mutex> lock{shared->mutex};
        shared->changed.wait(lock, [&shared]() -> bool { return shared->lines.size() < queue_limit; });
    };

    std::array<char, 4096> buffer{};
    std::string            line;
    bool                   is_too_long = false;
    for (;;) {
        const long long count = read_bytes(descriptor, buffer.data(), buffer.size());
        if (count <= 0) {
            break;
        }
        for (long long i = 0; i < count; ++i) {
            const char c = buffer[static_cast<std::size_t>(i)];
            if (c != '\n') {
                if (is_too_long) {
                    continue;
                }
                if (line.size() >= max_line_bytes) {
                    is_too_long = true;
                    line.clear();
                    line.shrink_to_fit();
                } else {
                    line += c;
                }
                continue;
            }
            wait_for_room();
            push(Input_line{.text = std::move(line), .is_too_long = is_too_long});
            line.clear();
            is_too_long = false;
        }
    }
    if (is_too_long || !line.empty()) {
        push(Input_line{.text = std::move(line), .is_too_long = is_too_long});
    }
    std::lock_guard<std::mutex> lock{shared->mutex};
    shared->has_ended = true;
    shared->changed.notify_all();
}

void Line_reader::take_lines(std::vector<Input_line>& result, const std::chrono::milliseconds wait)
{
    std::unique_lock<std::mutex> lock{m_shared->mutex};
    m_shared->changed.wait_for(lock, wait, [this]() -> bool { return !m_shared->lines.empty() || m_shared->has_ended; });
    for (Input_line& line : m_shared->lines) {
        result.push_back(std::move(line));
    }
    m_shared->lines.clear();
    m_shared->changed.notify_all(); // room for the thread
}

auto Line_reader::is_at_end() const -> bool
{
    std::lock_guard<std::mutex> lock{m_shared->mutex};
    return m_shared->has_ended && m_shared->lines.empty();
}

} // namespace power_deluxe
