#include "erhe_net/upnp_router.hpp"
#include "erhe_net/net_log.hpp"
#include "erhe_net/request_limit.hpp"
#include "erhe_net/udp_exchange.hpp"

#include <httplib.h> // after net_os.hpp: it defines INVALID_SOCKET as a macro
#include <miniupnpc/miniupnpc.h>
#include <miniupnpc/upnpreplyparse.h>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <system_error>
#include <utility>

namespace erhe::net {

namespace {

constexpr std::string_view          c_http                 = "http://";
constexpr const char*               c_search_address       = "239.255.255.250";
constexpr std::size_t               max_path_length        = 512;
constexpr std::size_t               max_description_size   = 64 * 1024;
constexpr std::size_t               max_answer_size        = 16 * 1024;
constexpr std::size_t               max_tried_descriptions = 4;
constexpr int                       search_count           = 3;
constexpr std::chrono::milliseconds search_wait   {1000};
constexpr std::chrono::milliseconds connect_time  {1000};
constexpr std::chrono::milliseconds request_time  {3000};

constexpr std::array<const char*, 4> c_search_targets{
    "urn:schemas-upnp-org:device:InternetGatewayDevice:1",
    "urn:schemas-upnp-org:device:InternetGatewayDevice:2",
    "urn:schemas-upnp-org:service:WANIPConnection:1",
    "urn:schemas-upnp-org:service:WANPPPConnection:1"
};

// Errors of UPnP
constexpr int c_bad_array_index     = 713;
constexpr int c_no_such_entry       = 714;
constexpr int c_conflict            = 718;
constexpr int c_same_ports_required = 724;
constexpr int c_permanent_only      = 725;

[[nodiscard]] auto to_lower(const char c) -> char
{
    return ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] auto trim(const std::string_view text) -> std::string_view
{
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    return (first == std::string_view::npos) ? std::string_view{} : text.substr(first, text.find_last_not_of(" \t\r\n") + 1 - first);
}

[[nodiscard]] auto parse_number(const std::string_view text) -> std::optional<int>
{
    int                          value  = 0;
    const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), value);
    return (!text.empty() && (result.ec == std::errc{}) && (result.ptr == (text.data() + text.size()))) ? std::optional<int>{value} : std::nullopt;
}

[[nodiscard]] auto parse_address(const std::string_view text) -> std::optional<in_addr>
{
    in_addr address{};
    return (inet_pton(AF_INET, std::string{text}.c_str(), &address) == 1) ? std::optional<in_addr>{address} : std::nullopt;
}

[[nodiscard]] auto to_text(const in_addr address) -> std::string
{
    std::array<char, INET_ADDRSTRLEN> text{};
    return (inet_ntop(AF_INET, &address, text.data(), static_cast<socklen_t>(text.size())) != nullptr) ? std::string{text.data()} : std::string{};
}

// It goes into a header and into XML
[[nodiscard]] auto is_service_type(const std::string_view text) -> bool
{
    return
        !text.empty() &&
        std::all_of(
            text.begin(), text.end(),
            [](const char c) -> bool { return ((to_lower(c) >= 'a') && (to_lower(c) <= 'z')) || ((c >= '0') && (c <= '9')) || (c == ':') || (c == '-') || (c == '.') || (c == '_'); }
        );
}

}

auto parse_router_url(const std::string_view text, const in_addr router) -> std::optional<Router_url>
{
    if (!text.starts_with(c_http)) {
        return std::nullopt;
    }
    const std::string_view       rest    = text.substr(c_http.size());
    const std::string_view       place   = rest.substr(0, rest.find('/'));
    const std::string_view       path    = rest.substr(place.size());
    const std::size_t            colon   = place.find(':');
    const std::optional<int>     port    = (colon == std::string_view::npos) ? std::optional<int>{80} : parse_number(place.substr(colon + 1));
    const std::optional<in_addr> address = parse_address(place.substr(0, colon));
    const bool is_path = (path.size() <= max_path_length) && std::all_of(path.begin(), path.end(), [](const char c) -> bool { return (c > ' ') && (c <= '~'); });
    if (!is_path || !port.has_value() || (port.value() < 1) || (port.value() > 65535) || !address.has_value() || (address.value().s_addr != router.s_addr)) {
        return std::nullopt;
    }
    return Router_url{.port = port.value(), .path = path.empty() ? std::string{"/"} : std::string{path}};
}

auto resolve_router_url(const std::string_view text, const Router_url& base, const in_addr router) -> std::optional<Router_url>
{
    if (text.empty() || (text.find("://") != std::string_view::npos)) {
        return parse_router_url(text, router);
    }
    return parse_router_url(fmt::format("{}{}:{}{}{}", c_http, to_text(router), base.port, text.starts_with('/') ? "" : "/", text), router);
}

auto parse_search_answer(const std::string_view answer, const in_addr router) -> std::optional<Router_url>
{
    if (!answer.starts_with("HTTP/1.") || (answer.substr(0, answer.find('\n')).find(" 200") == std::string_view::npos)) {
        return std::nullopt;
    }
    std::string_view location;
    std::string_view target;
    for (std::size_t begin = answer.find('\n'); begin != std::string_view::npos; begin = answer.find('\n', begin + 1)) {
        const std::string_view rest  = answer.substr(begin + 1);
        const std::string_view line  = rest.substr(0, rest.find('\n'));
        const std::size_t      colon = line.find(':');
        if (colon == std::string_view::npos) {
            continue;
        }
        const auto is_name = [name = trim(line.substr(0, colon))](const std::string_view wanted) -> bool {
            return std::equal(name.begin(), name.end(), wanted.begin(), wanted.end(), [](const char a, const char b) -> bool { return to_lower(a) == b; });
        };
        if (is_name("location")) {
            location = trim(line.substr(colon + 1));
        } else if (is_name("st")) {
            target = trim(line.substr(colon + 1));
        }
    }
    const bool is_router = std::any_of(c_search_targets.begin(), c_search_targets.end(), [target](const char* const wanted) -> bool { return target == wanted; });
    return is_router ? parse_router_url(location, router) : std::nullopt;
}

Upnp_router::Upnp_router(const Request_limit& limit, const in_addr router, const int search_port, const Router_search search)
    : m_limit      {limit}
    , m_router     {router}
    , m_search_port{search_port}
    , m_search     {search}
{
}

auto Upnp_router::find() -> Port_mapping_failure
{
    const std::optional<in_addr> own_address = get_address_towards(m_router);
    if (!own_address.has_value()) {
        return Port_mapping_failure::no_router;
    }
    m_own_address = own_address.value();

    Udp_exchange               udp{m_limit, m_router};
    std::array<uint8_t, 2048>  buffer{};
    std::vector<Router_url>    tried;
    Port_mapping_failure       failure = Port_mapping_failure::no_answer;
    const std::optional<in_addr> search_address = parse_address(c_search_address);
    for (int i = 0; i < search_count; ++i) {
        for (const char* const target : c_search_targets) {
            const std::string message = fmt::format(
                "M-SEARCH * HTTP/1.1\r\nHOST: {}:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: {}\r\n\r\n", c_search_address, target
            );
            const std::span<const uint8_t> datagram{reinterpret_cast<const uint8_t*>(message.data()), message.size()};
            static_cast<void>(udp.send(m_router, m_search_port, datagram)); // a firewall here lets this answer in, but not that of the multicast
            if ((m_search == Router_search::unicast_and_multicast) && search_address.has_value()) {
                static_cast<void>(udp.send(search_address.value(), m_search_port, datagram));
            }
        }
        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + search_wait;
        for (;;) {
            std::size_t          size   = 0;
            const Receive_result result = udp.receive(deadline, buffer, size);
            if (result == Receive_result::timed_out) {
                break;
            }
            if (result != Receive_result::received) {
                return failure;
            }
            const std::optional<Router_url> url = parse_search_answer(std::string_view{reinterpret_cast<const char*>(buffer.data()), size}, m_router);
            if (!url.has_value()) {
                failure = std::max(failure, Port_mapping_failure::bad_answer);
                continue;
            }
            if ((tried.size() >= max_tried_descriptions) || (std::find(tried.begin(), tried.end(), url.value()) != tried.end())) {
                continue;
            }
            tried.push_back(url.value());
            Port_mapping_failure description_failure = read_description(url.value());
            if (description_failure == Port_mapping_failure::none) {
                description_failure = choose_service();
            }
            if (description_failure == Port_mapping_failure::none) {
                return description_failure;
            }
            failure = std::max(failure, description_failure);
        }
        if (!tried.empty()) {
            break; // it has answered: the same search gives the same
        }
    }
    return failure;
}

auto Upnp_router::read_description(const Router_url& url) -> Port_mapping_failure
{
    Http_answer                answer;
    const Port_mapping_failure failure = request(url, nullptr, {}, max_description_size, answer);
    if (failure != Port_mapping_failure::none) {
        return failure;
    }
    IGDdatas description{};
    parserootdesc(answer.body.data(), static_cast<int>(answer.body.size()), &description);
    const Router_url base = parse_router_url(trim(description.urlbase), m_router).value_or(url);
    m_services.clear();
    for (const IGDdatas_service* const service : {&description.first, &description.second}) {
        const std::string_view          type        = trim(service->servicetype);
        const std::optional<Router_url> control_url = resolve_router_url(trim(service->controlurl), base, m_router);
        if (is_service_type(type) && control_url.has_value()) {
            m_services.push_back(Service{.type = std::string{type}, .url = control_url.value()});
        }
    }
    return ((answer.status != 200) || m_services.empty()) ? Port_mapping_failure::bad_answer : Port_mapping_failure::none;
}

// A router can have one service for each kind of connection to its provider; only the one in use has an address
auto Upnp_router::choose_service() -> Port_mapping_failure
{
    Port_mapping_failure failure = Port_mapping_failure::none;
    std::size_t          chosen  = m_services.size();
    for (std::size_t i = 0; i < m_services.size(); ++i) {
        in_addr                    address{};
        const Port_mapping_failure service_failure = get_external_address(m_services[i], address);
        failure = std::max(failure, service_failure);
        if (service_failure != Port_mapping_failure::none) {
            continue;
        }
        chosen = i; // also without a public address, which the caller finds
        if (is_public_address(address)) {
            break;
        }
    }
    if (chosen == m_services.size()) {
        return failure;
    }
    std::swap(m_services.front(), m_services[chosen]);
    return Port_mapping_failure::none;
}

auto Upnp_router::request(const Router_url& url, const std::string* const body, const std::string& action, const std::size_t max_size, Http_answer& out_answer) const
    -> Port_mapping_failure
{
    const std::chrono::milliseconds time = m_limit.get_time(request_time);
    if (time.count() <= 0) {
        return Port_mapping_failure::no_answer;
    }
    httplib::Client client{to_text(m_router), url.port};
    client.set_address_family    (AF_INET);
    client.set_path_encode       (false); // it is checked, and the router knows its own path
    client.set_connection_timeout(std::min(time, connect_time));
    client.set_read_timeout      (time);
    client.set_write_timeout     (time);
    client.set_max_timeout       (time); // all together
    bool       is_too_long = false;
    const auto receive     = [this, max_size, &is_too_long, &out_answer](const char* const data, const std::size_t size) -> bool {
        is_too_long = (out_answer.body.size() + size) > max_size;
        if (is_too_long || (m_limit.get_time(request_time).count() <= 0)) {
            return false;
        }
        out_answer.body.append(data, size);
        return true;
    };
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + time;
    const httplib::Result result = (body == nullptr)
        ? client.Get (url.path, receive)
        : client.Post(url.path, httplib::Headers{{"SOAPAction", fmt::format("\"{}\"", action)}}, *body, "text/xml; charset=\"utf-8\"", receive);
    if (!result) {
        const bool is_over_time = std::chrono::steady_clock::now() >= deadline;
        return (is_too_long || ((result.error() == httplib::Error::Read) && !is_over_time)) ? Port_mapping_failure::bad_answer : Port_mapping_failure::no_answer;
    }
    out_answer.status = result->status;
    return Port_mapping_failure::none;
}

auto Upnp_router::call(
    const Service&                              service,
    const char* const                           action,
    const std::span<const Argument>             arguments,
    const std::span<const char* const>          names,
    const std::span<std::optional<std::string>> out_values,
    int&                                        out_error
) const -> Port_mapping_failure
{
    std::string body = fmt::format(
        "<?xml version=\"1.0\"?>\r\n"
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body><u:{} xmlns:u=\"{}\">",
        action, service.type
    );
    for (const Argument& argument : arguments) {
        body += fmt::format("<{0}>{1}</{0}>", argument.name, argument.value);
    }
    body += fmt::format("</u:{}></s:Body></s:Envelope>\r\n", action);

    out_error = 0;
    Http_answer                answer;
    const Port_mapping_failure failure = request(service.url, &body, fmt::format("{}#{}", service.type, action), max_answer_size, answer);
    if (failure != Port_mapping_failure::none) {
        return failure;
    }

    NameValueParserData values{};
    ParseNameValue(answer.body.data(), static_cast<int>(answer.body.size()), &values);
    const auto get_value = [&values](const char* const name) -> std::optional<std::string> {
        const char* const value = GetValueFromNameValueList(&values, name);
        return (value != nullptr) ? std::optional<std::string>{trim(value)} : std::nullopt;
    };
    out_error = parse_number(get_value("errorCode").value_or("")).value_or(0);
    for (std::size_t i = 0; i < names.size(); ++i) {
        out_values[i] = get_value(names[i]);
    }
    ClearNameValueList(&values);

    if (out_error != 0) {
        log_net->info("UPnP: the router refuses {} with error {}", action, out_error);
        return Port_mapping_failure::none;
    }
    if (answer.status != 200) {
        return Port_mapping_failure::refused;
    }
    const bool is_answer = answer.body.find(fmt::format("{}Response", action)) != std::string::npos;
    return is_answer ? Port_mapping_failure::none : Port_mapping_failure::bad_answer;
}

auto Upnp_router::get_external_address(in_addr& out_address) const -> Port_mapping_failure
{
    return get_external_address(m_services.front(), out_address);
}

auto Upnp_router::get_external_address(const Service& service, in_addr& out_address) const -> Port_mapping_failure
{
    constexpr std::array<const char*, 1> names{"NewExternalIPAddress"};
    std::array<std::optional<std::string>, 1> values;
    int                                  error   = 0;
    const Port_mapping_failure           failure = call(service, "GetExternalIPAddress", {}, names, values, error);
    if (failure != Port_mapping_failure::none) {
        return failure;
    }
    if (error != 0) {
        return Port_mapping_failure::refused;
    }
    if (!values[0].has_value()) {
        return Port_mapping_failure::bad_answer;
    }
    if (values[0].value().empty()) {
        return Port_mapping_failure::no_public_address; // the router has no connection
    }
    const std::optional<in_addr> address = parse_address(values[0].value());
    if (!address.has_value()) {
        return Port_mapping_failure::bad_answer;
    }
    out_address = address.value();
    return Port_mapping_failure::none;
}

auto Upnp_router::get_owner(const int port, const int external_port, Owner& out_owner) const -> Port_mapping_failure
{
    const std::array<Argument, 3> arguments{{
        {"NewRemoteHost",   {}},
        {"NewExternalPort", fmt::format("{}", external_port)},
        {"NewProtocol",     "TCP"}
    }};
    constexpr std::array<const char*, 2> names{"NewInternalClient", "NewInternalPort"};
    std::array<std::optional<std::string>, 2> values;
    int                                  error   = 0;
    const Port_mapping_failure           failure = call(m_services.front(), "GetSpecificPortMappingEntry", arguments, names, values, error);
    if (failure != Port_mapping_failure::none) {
        return failure;
    }
    if ((error == c_no_such_entry) || (error == c_bad_array_index)) {
        out_owner = Owner::nobody;
        return Port_mapping_failure::none;
    }
    if (error != 0) {
        return Port_mapping_failure::refused;
    }
    const std::optional<in_addr> client      = parse_address(values[0].value_or(""));
    const bool                   is_own_port = client.has_value() && (client.value().s_addr == m_own_address.s_addr) && (parse_number(values[1].value_or("")) == port);
    out_owner = is_own_port ? Owner::this_port : Owner::other;
    return Port_mapping_failure::none;
}

auto Upnp_router::map(const int port, const int external_port, const uint32_t lease_s, const std::string& description) const -> Port_mapping_failure
{
    Owner                owner   = Owner::other;
    Port_mapping_failure failure = get_owner(port, external_port, owner);
    if (failure != Port_mapping_failure::none) {
        return failure;
    }
    if (owner == Owner::other) {
        return Port_mapping_failure::port_taken;
    }
    const std::array<Argument, 8> arguments{{
        {"NewRemoteHost",             {}},
        {"NewExternalPort",           fmt::format("{}", external_port)},
        {"NewProtocol",               "TCP"},
        {"NewInternalPort",           fmt::format("{}", port)},
        {"NewInternalClient",         to_text(m_own_address)},
        {"NewEnabled",                "1"},
        {"NewPortMappingDescription", description},
        {"NewLeaseDuration",          fmt::format("{}", lease_s)}
    }};
    int error = 0;
    failure = call(m_services.front(), "AddPortMapping", arguments, {}, {}, error);
    if (failure != Port_mapping_failure::none) {
        return failure;
    }
    switch (error) {
        case 0:                     return Port_mapping_failure::none;
        case c_conflict:            return Port_mapping_failure::port_taken;
        case c_same_ports_required: return Port_mapping_failure::port_taken;
        case c_permanent_only:      return Port_mapping_failure::permanent_only;
        default:                    return Port_mapping_failure::refused;
    }
}

auto Upnp_router::unmap(const int port, const int external_port) const -> Port_mapping_failure
{
    Owner                owner   = Owner::other;
    Port_mapping_failure failure = get_owner(port, external_port, owner);
    if ((failure != Port_mapping_failure::none) || (owner != Owner::this_port)) {
        return failure; // the lease may have run out, and the port be in use by others
    }
    const std::array<Argument, 3> arguments{{
        {"NewRemoteHost",   {}},
        {"NewExternalPort", fmt::format("{}", external_port)},
        {"NewProtocol",     "TCP"}
    }};
    int error = 0;
    failure = call(m_services.front(), "DeletePortMapping", arguments, {}, {}, error);
    return ((failure == Port_mapping_failure::none) && (error != 0) && (error != c_no_such_entry)) ? Port_mapping_failure::refused : failure;
}

} // namespace erhe::net
