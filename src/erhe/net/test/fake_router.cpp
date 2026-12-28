#include "fake_router.hpp"
#include "erhe_net/net_os.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>
#include <httplib.h> // after net_os.hpp: it defines INVALID_SOCKET as a macro

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>

namespace erhe::net::test {

namespace {

constexpr const char*          c_service = "urn:schemas-upnp-org:service:WANIPConnection:1";
constexpr std::chrono::minutes c_timeout{5}; // against a hang

[[nodiscard]] auto make_udp_socket(int& out_port) -> SOCKET
{
    const SOCKET udp = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in  address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    EXPECT_EQ(::bind(udp, reinterpret_cast<const sockaddr*>(&address), sizeof(address)), 0);
    socklen_t length = sizeof(address);
    EXPECT_EQ(::getsockname(udp, reinterpret_cast<sockaddr*>(&address), &length), 0);
    out_port = ntohs(address.sin_port);
    return udp;
}

[[nodiscard]] auto get_element(const std::string& text, const std::string& name) -> std::string
{
    const std::string begin_tag = fmt::format("<{}>", name);
    const std::size_t begin     = text.find(begin_tag);
    const std::size_t end       = text.find(fmt::format("</{}>", name));
    return ((begin == std::string::npos) || (end == std::string::npos)) ? std::string{} : text.substr(begin + begin_tag.size(), end - begin - begin_tag.size());
}

void append_number(std::string& text, const uint32_t value, const int byte_count)
{
    for (int i = byte_count - 1; i >= 0; --i) {
        text += static_cast<char>((value >> (static_cast<uint32_t>(i) * 8u)) & 0xffu);
    }
}

[[nodiscard]] auto get_number(const std::string& text, const std::size_t offset, const std::size_t byte_count) -> uint32_t
{
    uint32_t value = 0;
    for (std::size_t i = 0; i < byte_count; ++i) {
        value = (value << 8u) | static_cast<uint8_t>(text.at(offset + i));
    }
    return value;
}

}

Fake_router::Fake_router()
    : m_server{std::make_unique<httplib::Server>()}
{
    m_nat_pmp_socket = static_cast<int>(make_udp_socket(m_nat_pmp_port));
    m_ssdp_socket    = static_cast<int>(make_udp_socket(m_ssdp_port));

    m_server->Get("/description.xml", [this](const httplib::Request&, httplib::Response& response) -> void {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_state.requests.push_back("description");
        m_changed.notify_all();
        response.set_content(make_description(), "text/xml");
        if (m_state.behavior.last_request == "description") {
            pass_time_of_answer();
        }
    });
    m_server->Post("/control", [this](const httplib::Request& request, httplib::Response& response) -> void {
        const std::string header = request.get_header_value("SOAPAction"); // "<service>#<action>"
        const std::size_t hash   = header.find('#');
        const std::string action = ((hash != std::string::npos) && header.ends_with('"')) ? header.substr(hash + 1, header.size() - hash - 2) : std::string{};
        int         status = 200;
        std::string answer;
        answer_upnp(action, request.body, status, answer);
        response.status = status;
        response.set_content(answer, "text/xml");
    });
    m_server->set_read_timeout(c_timeout);
    m_http_port = m_server->bind_to_any_port("127.0.0.1");
    EXPECT_GT(m_http_port, 0);
    m_http_thread = std::thread{[this]() -> void { m_server->listen_after_bind(); }};
    m_udp_thread  = std::thread{[this]() -> void { run_udp(); }};
    m_server->wait_until_ready();
}

Fake_router::~Fake_router()
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_is_ending = true;
    }
    m_changed.notify_all();
    sockaddr_in address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port        = htons(static_cast<uint16_t>(m_ssdp_port));
    ::sendto(m_ssdp_socket, "", 0, 0, reinterpret_cast<const sockaddr*>(&address), sizeof(address)); // wakes the thread
    m_udp_thread.join();
    m_server->stop();
    m_http_thread.join();
    closesocket(m_nat_pmp_socket);
    closesocket(m_ssdp_socket);
}

auto Fake_router::get_test_router() const -> Test_router
{
    return Test_router{.ssdp_port = m_ssdp_port, .nat_pmp_port = m_nat_pmp_port};
}

auto Fake_router::get_http_port() const -> int
{
    return m_http_port;
}

auto Fake_router::get_clock() -> erhe::time::Manual_clock&
{
    return m_clock;
}

// The client reads the clock before each look at its socket. The reads from here on: at most one for the deadline, one before
// the look that finds what was sent, and the one at which the time is over.
void Fake_router::pass_time_of_answer()
{
    constexpr std::chrono::seconds longest_wait{1};
    m_clock.advance_at_read(3, longest_wait);
}

void Fake_router::change(const std::function<void(State&)>& change)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    change(m_state);
    m_changed.notify_all();
}

auto Fake_router::get_state() const -> State
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_state;
}

auto Fake_router::wait_until(const std::function<bool(const State&)>& condition) const -> bool
{
    std::unique_lock<std::mutex> lock{m_mutex};
    return m_changed.wait_for(lock, c_timeout, [this, &condition]() -> bool { return condition(m_state); });
}

void Fake_router::run_udp()
{
    for (;;) {
        std::array<pollfd, 2> entries{};
        entries[0].fd     = static_cast<SOCKET>(m_nat_pmp_socket);
        entries[0].events = POLLIN;
        entries[1].fd     = static_cast<SOCKET>(m_ssdp_socket);
        entries[1].events = POLLIN;
        static_cast<void>(poll_descriptors(entries.data(), entries.size(), -1));
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].revents == 0) {
                continue;
            }
            std::array<char, 2048> buffer{};
            sockaddr_in            from{};
            socklen_t              from_length = sizeof(from);
            const Socket_io_result size = ::recvfrom(
                entries[i].fd, buffer.data(), static_cast<int>(buffer.size()), 0, reinterpret_cast<sockaddr*>(&from), &from_length
            );
            std::string answer;
            bool        is_waiting = false;
            {
                const std::lock_guard<std::mutex> lock{m_mutex};
                if (m_is_ending) {
                    return;
                }
                if (size <= 0) {
                    continue;
                }
                const std::string request{buffer.data(), static_cast<std::size_t>(size)};
                if (i == 0) {
                    is_waiting = answer_nat_pmp(request, answer);
                } else {
                    is_waiting = answer_search(request, answer);
                }
            }
            m_changed.notify_all();
            if (!answer.empty()) {
                ::sendto(entries[i].fd, answer.data(), static_cast<int>(answer.size()), 0, reinterpret_cast<const sockaddr*>(&from), from_length);
            }
            if (is_waiting) {
                pass_time_of_answer();
            }
        }
    }
}

auto Fake_router::answer_nat_pmp(const std::string& request, std::string& out_answer) -> bool
{
    const Router_behavior& behavior   = m_state.behavior;
    const bool             is_address = request.size() == 2;
    const uint32_t         lease_s    = is_address ? 0 : get_number(request, 8, 4);
    m_state.requests.push_back(is_address ? "nat-pmp address" : ((lease_s == 0) ? "nat-pmp unmap" : "nat-pmp map"));
    switch (behavior.nat_pmp) {
        case Router_behavior::Protocol::silent:    return true;
        case Router_behavior::Protocol::hangs:     return false;
        case Router_behavior::Protocol::garbage:   out_answer = "no such protocol here, go away"; return false;
        case Router_behavior::Protocol::too_short: break;
        case Router_behavior::Protocol::answers:   break;
    }
    out_answer += '\0';
    out_answer += static_cast<char>(128 + request.at(1));
    if (is_address) {
        append_number(out_answer, 0, 2);
        append_number(out_answer, 1000, 4);
        in_addr address{};
        EXPECT_EQ(inet_pton(AF_INET, behavior.external_address.c_str(), &address), 1);
        append_number(out_answer, ntohl(address.s_addr), 4);
    } else {
        const int port          = static_cast<int>(get_number(request, 4, 2));
        int       external_port = static_cast<int>(get_number(request, 6, 2));
        const int result        = (lease_s == 0) ? 0 : behavior.nat_pmp_result;
        append_number(out_answer, static_cast<uint32_t>(result), 2);
        append_number(out_answer, 1000, 4);
        const uint32_t given_lease_s = ((behavior.nat_pmp_lease_s != 0) && (lease_s != 0)) ? behavior.nat_pmp_lease_s : lease_s;
        if (lease_s == 0) {
            std::erase_if(m_state.entries, [port](const auto& entry) -> bool { return (entry.second.client == "127.0.0.1") && (entry.second.port == port); });
        } else if (result == 0) {
            while (m_state.entries.contains(external_port) && (m_state.entries[external_port].client != "127.0.0.1")) {
                ++external_port;
            }
            m_state.entries[external_port] = Entry{.client = "127.0.0.1", .port = port, .lease_s = given_lease_s, .description = {}};
        }
        append_number(out_answer, static_cast<uint32_t>(port), 2);
        append_number(out_answer, static_cast<uint32_t>(external_port), 2);
        append_number(out_answer, given_lease_s, 4);
    }
    if (behavior.nat_pmp == Router_behavior::Protocol::too_short) {
        out_answer.resize(9);
        return true;
    }
    return false;
}

auto Fake_router::answer_search(const std::string& request, std::string& out_answer) -> bool
{
    const Router_behavior& behavior = m_state.behavior;
    m_state.requests.push_back("search");
    const std::string target = "urn:schemas-upnp-org:device:InternetGatewayDevice:1";
    if (request.find(target) == std::string::npos) {
        return false;
    }
    switch (behavior.upnp) {
        case Router_behavior::Protocol::silent:    return true;
        case Router_behavior::Protocol::hangs:     return false;
        case Router_behavior::Protocol::garbage:   out_answer = std::string(1500, '\xff'); return true;
        case Router_behavior::Protocol::too_short: out_answer = "HTTP/1.1 200 OK\r\nST: "; return true;
        case Router_behavior::Protocol::answers:   break;
    }
    const std::string location = behavior.location.empty() ? fmt::format("http://127.0.0.1:{}/description.xml", m_http_port) : behavior.location;
    out_answer = fmt::format("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: {}\r\nUSN: uuid:1::{}\r\nLOCATION: {}\r\n\r\n", target, target, location);
    return !behavior.location.empty(); // it leads nowhere
}

auto Fake_router::make_description() const -> std::string
{
    const Router_behavior& behavior = m_state.behavior;
    std::string description = !behavior.description.empty() ? behavior.description : fmt::format(
        "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device><deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:1</deviceType>"
        "<serviceList><service><serviceType>urn:schemas-upnp-org:service:WANCommonInterfaceConfig:1</serviceType><controlURL>/common</controlURL></service>"
        "<service><serviceType>{}</serviceType><controlURL>/control</controlURL><SCPDURL>/scpd.xml</SCPDURL></service></serviceList></device></root>",
        c_service
    );
    description.resize(std::max(description.size(), behavior.description_size), ' ');
    return description;
}

void Fake_router::answer_upnp(const std::string& action, const std::string& body, int& out_status, std::string& out_answer)
{
    std::unique_lock<std::mutex> lock{m_mutex};
    const Router_behavior& behavior = m_state.behavior;
    m_state.requests.push_back(action);
    m_changed.notify_all();
    if (behavior.soap == Router_behavior::Protocol::hangs) {
        m_changed.wait(lock, [this]() -> bool { return m_is_ending || (m_state.behavior.soap != Router_behavior::Protocol::hangs); });
        return;
    }
    if (action == behavior.last_request) {
        pass_time_of_answer();
    }
    if (behavior.soap == Router_behavior::Protocol::garbage) {
        out_answer = "<a><b></c>\xff<errorCode>x</errorCode><<<<NewExternalIPAddress>1.2.3.4";
        return;
    }
    const int external_port = std::atoi(get_element(body, "NewExternalPort").c_str());
    int         error = 0;
    std::string values;
    if (action == "GetExternalIPAddress") {
        values = fmt::format("<NewExternalIPAddress>{}</NewExternalIPAddress>", behavior.external_address);
    } else if (action == "GetSpecificPortMappingEntry") {
        if (m_state.entries.contains(external_port)) {
            const Entry& entry = m_state.entries.at(external_port);
            values = fmt::format("<NewInternalPort>{}</NewInternalPort><NewInternalClient>{}</NewInternalClient>", entry.port, entry.client);
        } else {
            error = 714;
        }
    } else if (action == "AddPortMapping") {
        error = behavior.upnp_error;
        if (error == 0) {
            m_state.entries[external_port] = Entry{
                .client      = get_element(body, "NewInternalClient"),
                .port        = std::atoi(get_element(body, "NewInternalPort").c_str()),
                .lease_s     = static_cast<uint32_t>(std::atoi(get_element(body, "NewLeaseDuration").c_str())),
                .description = get_element(body, "NewPortMappingDescription")
            };
        }
    } else if (action == "DeletePortMapping") {
        error = (m_state.entries.erase(external_port) == 0) ? 714 : 0;
    } else {
        error = 401;
    }
    m_changed.notify_all();
    if (error != 0) {
        out_status = 500;
        out_answer = fmt::format(
            "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>{}</errorCode><errorDescription>x</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>",
            error
        );
        return;
    }
    out_answer = fmt::format("<s:Envelope><s:Body><u:{0}Response xmlns:u=\"{1}\">{2}</u:{0}Response></s:Body></s:Envelope>", action, c_service, values);
    if (behavior.soap == Router_behavior::Protocol::too_short) {
        out_answer.resize(out_answer.size() / 3);
    }
}

} // namespace erhe::net::test
