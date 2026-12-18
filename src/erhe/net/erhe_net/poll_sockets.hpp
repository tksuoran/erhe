#pragma once

#include "erhe_net/net_os.hpp"

#include <cstddef>
#include <vector>

namespace erhe::net {

enum class Poll_interest : unsigned int {
    read           = 0,
    write          = 1,
    read_and_write = 2
};

class Poll_events
{
public:
    bool readable{false}; // data, end of stream or an error: recv() tells which
    bool writable{false};
    bool failed  {false}; // error, hang-up or invalid descriptor
};

// Kept by its owner from poll to poll, so that the array keeps its capacity
class Poll_sockets
{
public:
    void clear();
    void add  (SOCKET socket, Poll_interest interest);

    [[nodiscard]] auto size      () const -> std::size_t { return m_entries.size(); }

    // Returns the number of sockets with events, or SOCKET_ERROR
    [[nodiscard]] auto poll      (int timeout_ms) -> int;

    // Sockets are indexed in the order of add()
    [[nodiscard]] auto get_events(std::size_t index) const -> Poll_events;

private:
    std::vector<pollfd> m_entries;
};

} // namespace erhe::net
