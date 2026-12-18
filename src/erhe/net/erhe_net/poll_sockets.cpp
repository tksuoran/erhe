#include "erhe_net/poll_sockets.hpp"
#include "erhe_verify/verify.hpp"

namespace erhe::net {

namespace {

[[nodiscard]] auto get_event_mask(const Poll_interest interest) -> short
{
    switch (interest) {
        case Poll_interest::read:           return POLLIN;
        case Poll_interest::write:          return POLLOUT;
        case Poll_interest::read_and_write: return POLLIN | POLLOUT;
        default:                            return 0;
    }
}

}

void Poll_sockets::clear()
{
    m_entries.clear();
}

void Poll_sockets::add(const SOCKET socket, const Poll_interest interest)
{
    pollfd entry{};
    entry.fd     = socket;
    entry.events = get_event_mask(interest);
    m_entries.push_back(entry);
}

auto Poll_sockets::poll(const int timeout_ms) -> int
{
    return poll_descriptors(m_entries.data(), m_entries.size(), timeout_ms);
}

auto Poll_sockets::get_events(const std::size_t index) const -> Poll_events
{
    ERHE_VERIFY(index < m_entries.size());
    const short events = m_entries[index].revents;
    const bool  failed = (events & (POLLERR | POLLHUP | POLLNVAL)) != 0;
    return Poll_events{
        .readable = failed || ((events & POLLIN) != 0),
        .writable = (events & POLLOUT) != 0,
        .failed   = failed
    };
}

} // namespace erhe::net
