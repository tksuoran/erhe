#include "connection_store.hpp"

#include "protocol.hpp"
#include "session_log.hpp"

#include "erhe_file/file.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <system_error>
#include <utility>

namespace power_deluxe {

namespace {

constexpr int max_port = 65535;

[[nodiscard]] auto read_string(Settings_reader& reader, const char* const key) -> std::optional<std::string>
{
    std::optional<std::string> text = reader.get_string(key);
    return (text.has_value() && !text.value().empty()) ? std::move(text) : std::nullopt;
}

[[nodiscard]] auto read_port(Settings_reader& reader, const char* const key) -> std::optional<int>
{
    const std::optional<int64_t> port = reader.get_integer(key);
    if (!port.has_value()) {
        return std::nullopt;
    }
    if ((port.value() < 1) || (port.value() > max_port)) {
        reader.add_wrong_value(key);
        return std::nullopt;
    }
    return static_cast<int>(port.value());
}

}

Connection_store::Connection_store(const std::filesystem::path& path, const Settings_repair repair)
    : m_path{path}
{
    if ((load() == Settings_repair::write_anew) && (repair == Settings_repair::write_anew)) {
        save();
    }
}

auto Connection_store::load() -> Settings_repair
{
    m_settings = Connection_settings{};
    Settings_reader reader{m_path};
    m_settings.player_name = read_string(reader, "name");
    m_settings.address     = read_string(reader, "address");
    m_settings.port        = read_port  (reader, "port");
    m_settings.host_port   = read_port  (reader, "host_port");
    if (const std::optional<bool> is_required = reader.get_bool("require_invitation"); is_required.has_value()) {
        m_settings.host_access = is_required.value() ? Host_access::by_invitation : Host_access::open;
    }
    if (const std::optional<bool> is_open = reader.get_bool("open_to_internet"); is_open.has_value()) {
        m_settings.host_reach = is_open.value() ? Host_reach::opened_by_router : Host_reach::local_network;
    }
    if (reader.get_bool("forwarded_by_hand").value_or(false)) {
        m_settings.host_reach = Host_reach::forwarded_by_hand; // also when both are set: this one opens nothing
    }
    m_settings.public_address = read_string(reader, "public_address");
    if (m_settings.public_address.has_value() && !parse_public_address(m_settings.public_address.value()).has_value()) {
        m_settings.public_address.reset();
    }
    if (m_settings.player_name.has_value() && !is_valid_player_name(m_settings.player_name.value())) {
        m_settings.player_name.reset();
    }
    return reader.finish();
}

void Connection_store::save() const
{
    nlohmann::json json = nlohmann::json::object();
    json["version"] = settings_file_version;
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
    const Settings_repair repair = load();
    m_settings.player_name = player_name;
    m_settings.host_port   = port;
    m_settings.host_access = access;
    m_settings.host_reach  = reach;
    m_settings.public_address = parse_public_address(public_address).has_value() ? std::optional<std::string>{public_address} : std::nullopt;
    if (repair != Settings_repair::never_write) {
        save();
    }
}

void Connection_store::remember_join(const std::string& player_name, const std::string& address, const int port)
{
    const Settings_repair repair = load();
    m_settings.player_name = player_name;
    m_settings.address     = address;
    m_settings.port        = port;
    if (repair != Settings_repair::never_write) {
        save();
    }
}

auto Connection_store::get_settings() const -> const Connection_settings&
{
    return m_settings;
}

} // namespace power_deluxe
