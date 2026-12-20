#pragma once

#include "erhe_net/net_os.hpp"
#include "erhe_net/port_mapping.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::net {

class Request_limit;

// A place on the router itself: no answer can lead to another computer
class Router_url
{
public:
    int         port{80};
    std::string path{"/"};

    auto operator==(const Router_url& other) const -> bool = default;
};

// "http://<address of the router>[:<port>][/<path>]"; anything else is refused
[[nodiscard]] auto parse_router_url(std::string_view text, in_addr router) -> std::optional<Router_url>;

// The text is a whole URL, or a path at the port of the base
[[nodiscard]] auto resolve_router_url(std::string_view text, const Router_url& base, in_addr router) -> std::optional<Router_url>;

// The description of the router in the answer to a search, when it is one of a router
[[nodiscard]] auto parse_search_answer(std::string_view answer, in_addr router) -> std::optional<Router_url>;

enum class Router_search : unsigned int {
    unicast = 0,       // asks the router only
    unicast_and_multicast
};

// The client side of UPnP IGD, for a router with the given address. Each call waits for the answer. What the router
// sends is bounded in size, and miniupnpc reads the XML of it.
class Upnp_router
{
public:
    Upnp_router(const Request_limit& limit, in_addr router, int search_port, Router_search search);

    [[nodiscard]] auto find                () -> Port_mapping_failure; // before the others
    [[nodiscard]] auto get_external_address(in_addr& out_address) const -> Port_mapping_failure;

    // Opens the external port for the port of this computer, or renews it. One that belongs to somebody else is left alone.
    [[nodiscard]] auto map  (int port, int external_port, uint32_t lease_s, const std::string& description) const -> Port_mapping_failure;
    [[nodiscard]] auto unmap(int port, int external_port) const -> Port_mapping_failure;

private:
    class Service
    {
    public:
        std::string type;
        Router_url  url;
    };

    class Argument
    {
    public:
        const char* name;
        std::string value;
    };

    enum class Owner : unsigned int {
        nobody = 0,
        this_port, // of this computer
        other
    };

    class Http_answer
    {
    public:
        int         status{0};
        std::string body;
    };

    [[nodiscard]] auto read_description(const Router_url& url) -> Port_mapping_failure;
    [[nodiscard]] auto choose_service  () -> Port_mapping_failure;
    [[nodiscard]] auto get_external_address(const Service& service, in_addr& out_address) const -> Port_mapping_failure;
    [[nodiscard]] auto get_owner       (int port, int external_port, Owner& out_owner) const -> Port_mapping_failure;

    // out_values gets the values of the elements with these names, or none; out_error the error of UPnP, 0 when there is none
    [[nodiscard]] auto call(
        const Service&                        service,
        const char*                           action,
        std::span<const Argument>             arguments,
        std::span<const char* const>          names,
        std::span<std::optional<std::string>> out_values,
        int&                                  out_error
    ) const -> Port_mapping_failure;
    [[nodiscard]] auto request(const Router_url& url, const std::string* body, const std::string& action, std::size_t max_size, Http_answer& out_answer) const -> Port_mapping_failure;

    const Request_limit& m_limit;
    in_addr              m_router;
    int                  m_search_port;
    Router_search        m_search;
    in_addr              m_own_address{};
    std::vector<Service> m_services; // the one that is used is the first
};

} // namespace erhe::net
