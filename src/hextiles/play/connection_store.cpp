#include "connection_store.hpp"

#include "protocol.hpp"
#include "session_log.hpp"

#include "erhe_file/file.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <system_error>

namespace hextiles {

namespace {

constexpr int max_port = 65535;

[[nodiscard]] auto read_string(const nlohmann::json& json, const char* const key) -> std::optional<std::string>
{
    if (!json.contains(key) || !json[key].is_string() || json[key].get_ref<const std::string&>().empty()) {
        return std::nullopt;
    }
    return json[key].get<std::string>();
}

[[nodiscard]] auto read_port(const nlohmann::json& json, const char* const key) -> std::optional<int>
{
    if (!json.contains(key) || !json[key].is_number_integer()) {
        return std::nullopt;
    }
    const int64_t port = json[key].get<int64_t>();
    return ((port >= 1) && (port <= max_port)) ? std::optional<int>{static_cast<int>(port)} : std::nullopt;
}

}

Connection_store::Connection_store(const std::filesystem::path& path)
    : m_path{path}
{
    load();
}

void Connection_store::load()
{
    m_settings = Connection_settings{};
    std::error_code error;
    if (!std::filesystem::exists(m_path, error)) {
        return;
    }
    const std::optional<std::string> text = erhe::file::read("last connection", m_path);
    const nlohmann::json             json = nlohmann::json::parse(text.value_or(""), nullptr, false);
    if (!json.is_object()) {
        return;
    }
    m_settings.player_name = read_string(json, "name");
    m_settings.address     = read_string(json, "address");
    m_settings.port        = read_port  (json, "port");
    m_settings.host_port   = read_port  (json, "host_port");
    if (json.contains("require_invitation") && json["require_invitation"].is_boolean()) {
        m_settings.host_access = json["require_invitation"].get<bool>() ? Host_access::by_invitation : Host_access::open;
    }
    if (json.contains("open_to_internet") && json["open_to_internet"].is_boolean()) {
        m_settings.host_reach = json["open_to_internet"].get<bool>() ? Host_reach::opened_by_router : Host_reach::local_network;
    }
    if (json.contains("forwarded_by_hand") && json["forwarded_by_hand"].is_boolean() && json["forwarded_by_hand"].get<bool>()) {
        m_settings.host_reach = Host_reach::forwarded_by_hand; // also when both are set: this one opens nothing
    }
    m_settings.public_address = read_string(json, "public_address");
    if (m_settings.public_address.has_value() && !parse_public_address(m_settings.public_address.value()).has_value()) {
        m_settings.public_address.reset();
    }
    if (m_settings.player_name.has_value() && !is_valid_player_name(m_settings.player_name.value())) {
        m_settings.player_name.reset();
    }
}

void Connection_store::save() const
{
    nlohmann::json json = nlohmann::json::object();
    if (m_settings.player_name.has_value()) { json["name"     ] = m_settings.player_name.value(); }
    if (m_settings.address    .has_value()) { json["address"  ] = m_settings.address    .value(); }
    if (m_settings.port       .has_value()) { json["port"     ] = m_settings.port       .value(); }
    if (m_settings.host_port  .has_value()) { json["host_port"] = m_settings.host_port  .value(); }
    if (m_settings.host_access.has_value()) { json["require_invitation"] = (m_settings.host_access.value() == Host_access::by_invitation); }
    if (m_settings.host_reach .has_value()) {
        json["open_to_internet" ] = (m_settings.host_reach.value() == Host_reach::opened_by_router);
        json["forwarded_by_hand"] = (m_settings.host_reach.value() == Host_reach::forwarded_by_hand);
    }
    if (m_settings.public_address.has_value()) { json["public_address"] = m_settings.public_address.value(); }
    std::error_code error;
    std::filesystem::create_directories(m_path.parent_path(), error);
    if (error || !erhe::file::write_file_via_temp(m_path, json.dump(1, ' ', false, nlohmann::json::error_handler_t::replace))) {
        log_session->warn("The name and the address could not be stored for the next time");
    }
}

void Connection_store::remember_host(
    const std::string& player_name,
    const int          port,
    const Host_access  access,
    const Host_reach   reach,
    const std::string& public_address
)
{
    load();
    m_settings.player_name = player_name;
    m_settings.host_port   = port;
    m_settings.host_access = access;
    m_settings.host_reach  = reach;
    m_settings.public_address = parse_public_address(public_address).has_value() ? std::optional<std::string>{public_address} : std::nullopt;
    save();
}

void Connection_store::remember_join(const std::string& player_name, const std::string& address, const int port)
{
    load();
    m_settings.player_name = player_name;
    m_settings.address     = address;
    m_settings.port        = port;
    save();
}

auto Connection_store::get_settings() const -> const Connection_settings&
{
    return m_settings;
}

} // namespace hextiles
