#include "read_message_store.hpp"

#include "definition_hash.hpp"
#include "protocol.hpp"
#include "session_log.hpp"

#include "erhe_file/file.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <system_error>

namespace power_deluxe {

auto get_read_mark(const std::span<const std::string> player_names, const int player, const Player_message& message) -> uint64_t
{
    Content_hash hash;
    for (const std::string& name : player_names) {
        hash.add(name);
    }
    hash.add(player);
    hash.add(message.number);
    hash.add(message.sender);
    hash.add(message.receiver);
    hash.add(message.text);
    return hash.get();
}

Read_message_store::Read_message_store(const std::filesystem::path& path)
    : m_path{path}
{
    load();
}

void Read_message_store::load()
{
    m_marks.clear();
    std::error_code error;
    if (!std::filesystem::exists(m_path, error)) {
        return;
    }
    const std::optional<std::string> text = erhe::file::read("read messages", m_path);
    const nlohmann::json             json = text.has_value() ? nlohmann::json::parse(text.value(), nullptr, false) : nlohmann::json{};
    if (!json.is_object() || !json.contains("marks") || !json["marks"].is_array()) {
        return; // then the messages count as new once more
    }
    for (const nlohmann::json& mark : json["marks"]) {
        if (mark.is_number_unsigned()) {
            m_marks.push_back(mark.get<uint64_t>());
        }
    }
}

void Read_message_store::replace(const uint64_t old_mark, const uint64_t mark)
{
    load();
    if (has(mark)) {
        return;
    }
    std::erase(m_marks, old_mark);
    m_marks.push_back(mark);
    if (m_marks.size() > max_mark_count) {
        m_marks.erase(m_marks.begin(), m_marks.end() - static_cast<std::ptrdiff_t>(max_mark_count));
    }
    const nlohmann::json json{{"version", 1}, {"marks", m_marks}};
    std::error_code      error;
    std::filesystem::create_directories(m_path.parent_path(), error);
    if (error || !erhe::file::write_file_via_temp(m_path, json.dump(1))) {
        log_session->warn("Which messages are read could not be stored, so a restarted program shows them as new");
    }
}

auto Read_message_store::has(const uint64_t mark) const -> bool
{
    return std::find(m_marks.begin(), m_marks.end(), mark) != m_marks.end();
}

} // namespace power_deluxe
