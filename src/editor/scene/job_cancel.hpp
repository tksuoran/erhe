#pragma once

#include <mutex>

namespace editor {

// The cancel request of one save service job: set on the main thread, read by its workers between items.
class Job_cancel
{
public:
    void request()
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        m_requested = true;
    }
    [[nodiscard]] auto is_requested() const -> bool
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        return m_requested;
    }

private:
    mutable std::mutex m_mutex;
    bool               m_requested{false};
};

}
