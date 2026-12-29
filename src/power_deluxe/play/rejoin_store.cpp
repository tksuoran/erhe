#include "rejoin_store.hpp"

#include "definition_hash.hpp"
#include "invitation.hpp"
#include "session_log.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <system_error>
#include <utility>

namespace power_deluxe {

namespace {

constexpr const char* c_extension = ".json";

class Ticket_file
{
public:
    std::filesystem::path           path;
    std::filesystem::file_time_type time;
    Rejoin_ticket                   ticket;
};

[[nodiscard]] auto read_ticket(const std::filesystem::path& path) -> std::optional<Rejoin_ticket>
{
    const std::optional<std::string> text = erhe::file::read("rejoin ticket", path);
    if (!text.has_value()) {
        return std::nullopt;
    }
    const nlohmann::json json = nlohmann::json::parse(text.value(), nullptr, false);
    const bool is_valid =
        json.is_object() &&
        json.contains("address") && json["address"].is_string() &&
        json.contains("port"   ) && json["port"   ].is_number_integer() &&
        json.contains("name"   ) && json["name"   ].is_string() &&
        json.contains("token"  ) && json["token"  ].is_string();
    if (!is_valid) {
        return std::nullopt;
    }
    std::optional<erhe::net::Shared_key> key;
    if (json.contains("key")) {
        key = json["key"].is_string() ? parse_key_text(json["key"].get_ref<const std::string&>()) : std::nullopt;
        if (!key.has_value()) {
            return std::nullopt; // without its key the token would go over an open connection
        }
    }
    return Rejoin_ticket{
        .address     = json["address"].get<std::string>(),
        .port        = json["port"   ].get<int>(),
        .player_name = json["name"   ].get<std::string>(),
        .token       = json["token"  ].get<std::string>(),
        .key         = key,
        .host_name   = (json.contains("host") && json["host"].is_string()) ? json["host"].get<std::string>() : std::string{}
    };
}

}

Rejoin_store::Rejoin_store(const std::filesystem::path& directory)
    : m_directory{directory}
{
    load();
}

void Rejoin_store::load()
{
    m_tickets.clear();
    std::vector<Ticket_file> files;
    std::error_code          error;
    std::filesystem::directory_iterator entry{m_directory, error}; // the end when there is no such directory
    for (; !error && (entry != std::filesystem::directory_iterator{}); entry.increment(error)) {
        if (entry->path().extension() != c_extension) {
            continue;
        }
        std::error_code                       time_error;
        const std::filesystem::file_time_type time   = entry->last_write_time(time_error);
        std::optional<Rejoin_ticket>          ticket = read_ticket(entry->path());
        if (!time_error && ticket.has_value()) {
            files.push_back(Ticket_file{.path = entry->path(), .time = time, .ticket = std::move(ticket.value())});
        }
    }
    std::sort(files.begin(), files.end(), [](const Ticket_file& lhs, const Ticket_file& rhs) -> bool { return lhs.time > rhs.time; });
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (i < max_ticket_count) {
            m_tickets.push_back(std::move(files[i].ticket));
        } else {
            std::error_code remove_error;
            std::filesystem::remove(files[i].path, remove_error);
        }
    }
}

void Rejoin_store::save(const Rejoin_ticket& ticket)
{
    nlohmann::json json{{"address", ticket.address}, {"port", ticket.port}, {"name", ticket.player_name}, {"token", ticket.token}};
    if (ticket.key.has_value()) {
        json["key"] = make_key_text(ticket.key.value());
    }
    if (!ticket.host_name.empty()) {
        json["host"] = ticket.host_name;
    }
    // Closed to others before the first token is in it; does not restrict access on Windows (doc/power_deluxe.md)
    std::error_code error;
    std::filesystem::create_directories(m_directory, error);
    if (!error) {
        std::filesystem::permissions(m_directory, std::filesystem::perms::owner_all, error);
    }
    const std::string text = json.dump(1, ' ', false, nlohmann::json::error_handler_t::replace);
    if (error || !erhe::file::write_file_via_temp(get_path(ticket), text)) {
        log_session->warn("The place in the game could not be stored, so a restarted program cannot come back to it");
    }
    load();
}

void Rejoin_store::remove(const Rejoin_ticket& ticket)
{
    const std::filesystem::path        path   = get_path(ticket);
    std::error_code                    error;
    const std::optional<Rejoin_ticket> stored = std::filesystem::exists(path, error) ? read_ticket(path) : std::nullopt;
    if (stored.has_value() && (stored.value() == ticket)) {
        std::filesystem::remove(path, error);
    }
    load();
}

auto Rejoin_store::get_tickets() const -> std::span<const Rejoin_ticket>
{
    return m_tickets;
}

// The name can have characters that no file name has
auto Rejoin_store::get_path(const Rejoin_ticket& ticket) const -> std::filesystem::path
{
    Content_hash hash;
    hash.add(ticket.address);
    hash.add(ticket.port);
    hash.add(ticket.player_name);
    return m_directory / fmt::format("{:016x}{}", hash.get(), c_extension);
}

} // namespace power_deluxe
