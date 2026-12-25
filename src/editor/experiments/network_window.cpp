#include "experiments/network_window.hpp"

#include "app_context.hpp"

#include "config/generated/network_config.hpp"
#include "erhe_file/file.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_net/client.hpp"
#include "erhe_net/server.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <fmt/format.h>

#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>

namespace editor {

namespace {

constexpr std::size_t max_shown_message_count = 200;  // of each list
constexpr std::size_t max_shown_message_size  = 1000; // bytes

// The newest ones; what a peer sends can be 4 MiB each
void add_message(std::deque<std::string>& messages, std::string message)
{
    if (message.size() > max_shown_message_size) {
        const std::size_t size = message.size();
        message.resize(max_shown_message_size);
        message += fmt::format("... ({} bytes)", size);
    }
    messages.push_back(std::move(message));
    if (messages.size() > max_shown_message_count) {
        messages.pop_front();
    }
}

}

Network_window::Network_window(
    const Network_config&        network_config,
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context
)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, "Network", "network", true}
    , m_context                {app_context}
{
    m_upstream_address   = network_config.upstream_address;
    m_upstream_port      = network_config.upstream_port;
    m_downstream_address = network_config.downstream_address;
    m_downstream_port    = network_config.downstream_port;
    m_upstream_trusted_certificates_file = network_config.upstream_trusted_certificates_file;
    m_downstream_certificate_file        = network_config.downstream_certificate_file;
    m_downstream_private_key_file        = network_config.downstream_private_key_file;

    m_client.set_receive_handler(
        [this](const std::span<const std::byte> message) {
            add_message(m_upstream_messages, fmt::format("received {}", erhe::net::to_string_view(message)));
        }
    );
    m_client.set_connected_handler(
        [this]() {
            add_message(m_upstream_messages, "connected");
        }
    );
    m_client.set_disconnected_handler(
        [this](const erhe::net::Disconnect_reason reason) {
            add_message(m_upstream_messages, fmt::format("disconnected: {}", c_str(reason)));
        }
    );

    m_server.set_receive_handler(
        [this](const erhe::net::Connection_id client, const std::span<const std::byte> message) {
            add_message(m_downstream_messages,
                fmt::format("client {} sent {}", static_cast<uint64_t>(client), erhe::net::to_string_view(message))
            );
        }
    );
    m_server.set_connected_handler(
        [this](const erhe::net::Connection_id client, const std::string& address) {
            add_message(m_downstream_messages, fmt::format("client {} connected from {}", static_cast<uint64_t>(client), address));
        }
    );
    m_server.set_disconnected_handler(
        [this](const erhe::net::Connection_id client, const erhe::net::Disconnect_reason reason) {
            add_message(m_downstream_messages, fmt::format("client {} disconnected: {}", static_cast<uint64_t>(client), c_str(reason)));
        }
    );

    set_developer();
}

// A file that cannot be read ends the attempt: it never falls back to an unencrypted connection
void Network_window::connect()
{
    if (m_upstream_trusted_certificates_file.empty()) {
        m_client.connect(m_upstream_address.c_str(), m_upstream_port);
        return;
    }
    const std::optional<std::string> certificates = erhe::file::read(
        "trusted certificates", erhe::file::from_string(m_upstream_trusted_certificates_file)
    );
    if (!certificates.has_value()) {
        add_message(m_upstream_messages, fmt::format("cannot read {}", m_upstream_trusted_certificates_file));
        return;
    }
    const erhe::net::Tls_client_config config{.trusted_certificates = certificates.value(), .server_name = {}};
    if (!m_client.connect(m_upstream_address.c_str(), m_upstream_port, config)) {
        add_message(m_upstream_messages, "could not start connecting, see the log");
    }
}

void Network_window::listen()
{
    bool is_ok = false;
    if (m_downstream_certificate_file.empty() && m_downstream_private_key_file.empty()) {
        is_ok = m_server.listen(m_downstream_address.c_str(), m_downstream_port);
    } else {
        const std::optional<std::string> certificate = erhe::file::read("certificate", erhe::file::from_string(m_downstream_certificate_file));
        const std::optional<std::string> private_key = erhe::file::read("private key", erhe::file::from_string(m_downstream_private_key_file));
        if (!certificate.has_value() || !private_key.has_value()) {
            add_message(m_downstream_messages, "cannot read the certificate or its private key");
            return;
        }
        is_ok = m_server.listen(
            m_downstream_address.c_str(),
            m_downstream_port,
            erhe::net::Tls_certificate{.certificate = certificate.value(), .private_key = private_key.value()}
        );
    }
    if (!is_ok) {
        add_message(m_downstream_messages, "could not start the server, see the log");
    }
}

void Network_window::create_certificate()
{
    const std::filesystem::path certificate_path = erhe::file::from_string(m_downstream_certificate_file);
    const std::filesystem::path private_key_path = erhe::file::from_string(m_downstream_private_key_file);
    std::error_code error_code;
    if (std::filesystem::exists(certificate_path, error_code) || std::filesystem::exists(private_key_path, error_code)) {
        add_message(m_downstream_messages, "a certificate or private key file exists, not replaced");
        return;
    }

    std::vector<std::string> names;
    std::string              name;
    for (const char c : m_certificate_names + ",") {
        if (c == ',') {
            if (!name.empty()) {
                names.push_back(name);
            }
            name.clear();
        } else if (c != ' ') {
            name += c;
        }
    }
    constexpr int valid_days = 365;
    const std::optional<erhe::net::Tls_certificate> certificate = erhe::net::make_self_signed_certificate(names, valid_days);

    const bool is_ok =
        certificate.has_value() &&
        erhe::file::write_file_via_temp(certificate_path, certificate->certificate) &&
        erhe::file::write_private_file(private_key_path, certificate->private_key);
    add_message(m_downstream_messages,
        is_ok
            ? fmt::format("created {}: clients need it as their trusted certificate", m_downstream_certificate_file)
            : "could not create the certificate, see the log"
    );
}

void Network_window::update_network()
{
    m_server.poll(0);
    m_client.poll(0);
}

void Network_window::imgui()
{
    using namespace erhe::net;

    ImGui::PushID("Network");
    {
        ImGui::PushID("Client");
        ImGui::Text     ("Client");
        ImGui::InputText("Upstream Address", &m_upstream_address);
        ImGui::DragInt  ("Upstream Port",    &m_upstream_port, 0.1f, 1, 65535);
        ImGui::InputText("Trusted Certificates File", &m_upstream_trusted_certificates_file);
        ImGui::Text     ("State: %s", c_str(m_client.get_state()));
        const bool is_closed    = m_client.get_state() == Connection_state::closed;
        const bool is_connected = m_client.get_state() == Connection_state::connected;
        if (is_closed) {
            if (ImGui::Button("Connect")) {
                connect();
            }
            ImGui::SameLine();
            ImGui::TextUnformatted(m_upstream_trusted_certificates_file.empty() ? "not encrypted" : "encrypted");
        } else {
            if (is_connected) {
                std::string message;
                if (ImGui::InputText("Say", &message, ImGuiInputTextFlags_EnterReturnsTrue)) {
                    const Send_result result = m_client.send(message);
                    add_message(m_upstream_messages,
                        (result == Send_result::queued)
                            ? fmt::format("sent {}", message)
                            : fmt::format("not sent ({}): {}", c_str(result), message)
                    );
                }
            }
            if (ImGui::Button("Disconnect")) {
                m_client.disconnect();
            }
        }
        for (const std::string& message : m_upstream_messages) {
            ImGui::TextUnformatted(message.c_str());
        }
        ImGui::PopID();
    }

    {
        ImGui::PushID("Server");
        ImGui::Text     ("Server");
        ImGui::InputText("Downstream Address", &m_downstream_address);
        ImGui::DragInt  ("Downstream Port",    &m_downstream_port, 0.1f, 1, 65535);
        ImGui::InputText("Certificate File", &m_downstream_certificate_file);
        ImGui::InputText("Private Key File", &m_downstream_private_key_file);
        ImGui::Text     ("State: %s",         c_str(m_server.get_state()));
        ImGui::Text     ("Clients: %d",       static_cast<int>(m_server.get_client_count()));
        const bool is_stopped  = m_server.get_state() == Connection_state::closed;
        const bool has_clients = m_server.get_client_count() > 0;
        if (is_stopped) {
            if (ImGui::Button("Start")) {
                listen();
            }
            const bool is_encrypted = !m_downstream_certificate_file.empty() || !m_downstream_private_key_file.empty();
            ImGui::SameLine();
            ImGui::TextUnformatted(is_encrypted ? "encrypted" : "not encrypted");
            if (!m_downstream_certificate_file.empty() && !m_downstream_private_key_file.empty()) {
                ImGui::InputText("Certificate Names", &m_certificate_names);
                if (ImGui::Button("Create Certificate")) {
                    create_certificate();
                }
            }
        } else {
            if (has_clients) {
                std::string message;
                if (ImGui::InputText("Say", &message, ImGuiInputTextFlags_EnterReturnsTrue)) {
                    const std::size_t client_count = m_server.broadcast(message);
                    add_message(m_downstream_messages, fmt::format("sent to {} clients: {}", client_count, message));
                }
            }
            if (ImGui::Button("Stop")) {
                m_server.disconnect();
            }
        }
        for (const std::string& message : m_downstream_messages) {
            ImGui::TextUnformatted(message.c_str());
        }
        ImGui::PopID();
    }
    ImGui::PopID();
}

}

