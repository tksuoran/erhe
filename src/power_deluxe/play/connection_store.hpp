#pragma once

#include "invitation.hpp"
#include "settings_reader.hpp"

#include <filesystem>
#include <optional>
#include <string>

namespace power_deluxe {

// What was used last; empty when nothing was, or when the file has something that can not be used
class Connection_settings
{
public:
    std::optional<std::string> player_name;
    std::optional<std::string> address;   // of the host that was joined
    std::optional<int>         port;      // of the host that was joined
    std::optional<int>         host_port; // of the own lobby
    std::optional<Host_access> host_access;
    std::optional<Host_reach>  host_reach;
    std::optional<std::string> public_address; // as the host typed it, also while another reach is chosen

    auto operator==(const Connection_settings& other) const -> bool = default;
};

// Keeps the settings of this user in one file after the program ends; it gets no key
class Connection_store
{
public:
    explicit Connection_store(const std::filesystem::path& path, Settings_repair repair = Settings_repair::write_anew);

    // Each reads the file again first, since other programs write too
    void remember_host(const std::string& player_name, int port, Host_access access, Host_reach reach, const std::string& public_address);
    void remember_join(const std::string& player_name, const std::string& address, int port);

    [[nodiscard]] auto get_settings() const -> const Connection_settings&;

private:
    auto load() -> Settings_repair; // that the file needs
    void save() const;

    std::filesystem::path m_path;
    Connection_settings   m_settings;
};

} // namespace power_deluxe
