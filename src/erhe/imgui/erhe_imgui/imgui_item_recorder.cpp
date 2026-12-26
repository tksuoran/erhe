#include "erhe_imgui/imgui_item_recorder.hpp"

#include "erhe_verify/verify.hpp"

#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cstring>
#include <string>

namespace erhe::imgui {

namespace {

// Every ImGui context erhe creates is driven from the main thread (see the
// threading note in the header), so a plain vector is the whole registry. It
// holds one entry per live Imgui_host, so it stays a handful of entries and a
// linear scan is cheaper than a map lookup.
std::vector<Imgui_item_recorder*>& get_registry()
{
    static std::vector<Imgui_item_recorder*> registry;
    return registry;
}

} // anonymous namespace

Imgui_item_recorder::Imgui_item_recorder() = default;

Imgui_item_recorder::~Imgui_item_recorder() noexcept
{
    set_context(nullptr);
}

void Imgui_item_recorder::set_context(ImGuiContext* context)
{
    std::vector<Imgui_item_recorder*>& registry = get_registry();
    if (m_context != nullptr) {
        const auto i = std::find(registry.begin(), registry.end(), this);
        if (i != registry.end()) {
            registry.erase(i);
        }
    }
    m_context = context;
    if (m_context != nullptr) {
        registry.push_back(this);
    }
}

auto Imgui_item_recorder::get_context() const -> ImGuiContext*
{
    return m_context;
}

auto Imgui_item_recorder::find_for_context(ImGuiContext* context) -> Imgui_item_recorder*
{
    if (context == nullptr) {
        return nullptr;
    }
    for (Imgui_item_recorder* recorder : get_registry()) {
        if (recorder->m_context == context) {
            return recorder;
        }
    }
    return nullptr;
}

void Imgui_item_recorder::begin_frame()
{
    m_records.clear(); // capacity kept
    m_labels .clear(); // capacity kept
    m_has_records  = false;
    m_is_recording = true;
}

void Imgui_item_recorder::end_frame()
{
    m_has_records  = true;
    m_is_recording = false;
}

void Imgui_item_recorder::watch_hovered_item()
{
    ERHE_VERIFY(m_context != nullptr);
    m_is_watching               = true;
    m_is_hovered_item_inputable = false;
    m_is_hovered_item_dragging  = false;
    m_is_hovered_item_long_pressing = false;
    m_context->TestEngineHookItems = true;
}

void Imgui_item_recorder::end_hovered_item_watch()
{
    if (!m_is_watching) {
        return;
    }
    m_is_watching = false;
    if (!m_is_recording) {
        m_context->TestEngineHookItems = false;
    }
}

auto Imgui_item_recorder::is_hovered_item_inputable() const -> bool
{
    return m_is_hovered_item_inputable;
}

auto Imgui_item_recorder::is_hovered_item_dragging() const -> bool
{
    return m_is_hovered_item_dragging;
}

void Imgui_item_recorder::take_drag(const ImGuiID id)
{
    if (m_is_watching && (id != 0) && (id == m_context->HoveredId)) {
        m_is_hovered_item_dragging = true;
    }
}

auto Imgui_item_recorder::is_hovered_item_long_pressing() const -> bool
{
    return m_is_hovered_item_long_pressing;
}

void Imgui_item_recorder::take_long_press(const ImGuiID id)
{
    if (m_is_watching && (id != 0) && (id == m_context->HoveredId)) {
        m_is_hovered_item_long_pressing = true;
    }
}

auto Imgui_item_recorder::is_recording() const -> bool
{
    return m_is_recording;
}

auto Imgui_item_recorder::get_records() const -> const std::vector<Item_record>&
{
    return m_records;
}

auto Imgui_item_recorder::get_label(const Item_record& record) const -> std::string_view
{
    if ((record.label_offset == Item_record::c_no_label) || (record.label_offset >= m_labels.size())) {
        return std::string_view{};
    }
    return std::string_view{m_labels.data() + record.label_offset};
}

auto Imgui_item_recorder::get_value(const Item_record& record) const -> std::string_view
{
    return (record.value_offset != Item_record::c_no_label) ? std::string_view{m_labels.data() + record.value_offset} : std::string_view{};
}

auto Imgui_item_recorder::has_records() const -> bool
{
    return m_has_records;
}

auto Imgui_item_recorder::get_hook_call_count() const -> uint64_t
{
    return m_hook_call_count;
}

void Imgui_item_recorder::on_item_add(
    const ImGuiID            id,
    const ImGuiID            window_id,
    const ImRect&            bb,
    const ImGuiLastItemData* item_data,
    const int                clip_status_flags
)
{
    ++m_hook_call_count;
    if (!m_is_recording) {
        return;
    }
    Item_record record;
    record.id            = id;
    record.window_id     = window_id;
    record.x0            = bb.Min.x;
    record.y0            = bb.Min.y;
    record.x1            = bb.Max.x;
    record.y1            = bb.Max.y;
    record.has_item_data = (item_data != nullptr);
    if (item_data != nullptr) {
        record.status_flags = static_cast<int>(item_data->StatusFlags) | clip_status_flags;
        record.item_flags   = static_cast<int>(item_data->ItemFlags);
    }
    m_records.push_back(record);
}

void Imgui_item_recorder::on_text_add(const ImGuiID id, const ImGuiID window_id, const ImRect& bb, const int clip_status_flags)
{
    ++m_hook_call_count;
    Item_record record;
    record.id            = id;
    record.window_id     = window_id;
    record.x0            = bb.Min.x;
    record.y0            = bb.Min.y;
    record.x1            = bb.Max.x;
    record.y1            = bb.Max.y;
    record.status_flags  = clip_status_flags;
    record.item_flags    = static_cast<int>(m_context->CurrentItemFlags);
    record.has_clip_test = true;
    m_records.push_back(record);
}

void Imgui_item_recorder::on_item_info(const ImGuiID id, const char* label, const int status_flags)
{
    ++m_hook_call_count;
    if (m_is_watching && (id != 0) && (id == m_context->HoveredId)) {
        m_is_hovered_item_inputable = (status_flags & ImGuiItemStatusFlags_Inputable) != 0;
    }
    if (!m_is_recording) {
        return;
    }
    // ItemInfo follows the ItemAdd of the same item, so the record to fill is
    // the last one carrying that id.
    for (std::size_t i = m_records.size(); i > 0; --i) {
        Item_record& record = m_records[i - 1];
        if (record.id != id) {
            continue;
        }
        record.status_flags = status_flags;
        record.has_status   = true;
        // The first non-empty label wins. A widget built out of another one
        // reports twice: a menu is a Selectable("") that reports an empty
        // label, and BeginMenu() then reports the menu's name for the same id
        // - so an already recorded empty label must give way, and a name that
        // is there must not.
        if ((label != nullptr) && (label[0] != '\0') && get_label(record).empty()) {
            const std::size_t length = std::strlen(label);
            record.label_offset = static_cast<uint32_t>(m_labels.size());
            m_labels.insert(m_labels.end(), label, label + length);
            m_labels.push_back('\0');
        }
        return;
    }
}

void Imgui_item_recorder::on_log()
{
    ++m_hook_call_count;
}

void Imgui_item_recorder::set_item_label(const ImGuiID id, const std::string_view label)
{
    for (std::size_t i = m_records.size(); i > 0; --i) {
        Item_record& record = m_records[i - 1];
        if (record.id != id) {
            continue;
        }
        record.label_offset = static_cast<uint32_t>(m_labels.size());
        m_labels.insert(m_labels.end(), label.begin(), label.end());
        m_labels.push_back('\0');
        return;
    }
}

void Imgui_item_recorder::set_item_role(const ImGuiID id, const std::string_view role)
{
    for (std::size_t i = m_records.size(); i > 0; --i) {
        Item_record& record = m_records[i - 1];
        if (record.id != id) {
            continue;
        }
        record.role_offset = static_cast<uint32_t>(m_labels.size());
        m_labels.insert(m_labels.end(), role.begin(), role.end());
        m_labels.push_back('\0');
        return;
    }
}

auto Imgui_item_recorder::get_record_count() const -> std::size_t
{
    return m_records.size();
}

void Imgui_item_recorder::set_labels_from(const std::size_t first_index, const ImGuiID window_id, const std::string_view label)
{
    static constexpr std::string_view c_component_suffixes[4] = {".x", ".y", ".z", ".w"};

    // Items with a role are named by it; the rest share the positional suffixes.
    std::size_t positional_count = 0;
    for (std::size_t i = first_index; i < m_records.size(); ++i) {
        const Item_record& record = m_records[i];
        if ((record.id != 0) && (record.window_id == window_id) && (record.role_offset == Item_record::c_no_label)) {
            ++positional_count;
        }
    }

    std::size_t component = 0;
    for (std::size_t i = first_index; i < m_records.size(); ++i) {
        Item_record& record = m_records[i];
        if ((record.id == 0) || (record.window_id != window_id)) {
            continue;
        }
        // The role text lives in the arena this loop appends to, so it is
        // read by index: an append may reallocate the arena.
        const std::size_t role_length = (record.role_offset != Item_record::c_no_label)
            ? std::strlen(m_labels.data() + record.role_offset)
            : 0;
        record.label_offset = static_cast<uint32_t>(m_labels.size());
        m_labels.insert(m_labels.end(), label.begin(), label.end());
        if (record.role_offset != Item_record::c_no_label) {
            m_labels.push_back('.');
            for (std::size_t k = 0; k < role_length; ++k) {
                m_labels.push_back(m_labels[record.role_offset + k]);
            }
            m_labels.push_back('\0');
            continue;
        }
        if (positional_count > 1) {
            if (component < 4) {
                const std::string_view suffix = c_component_suffixes[component];
                m_labels.insert(m_labels.end(), suffix.begin(), suffix.end());
            } else {
                const std::string suffix = "." + std::to_string(component);
                m_labels.insert(m_labels.end(), suffix.begin(), suffix.end());
            }
        }
        m_labels.push_back('\0');
        ++component;
    }
}

void Imgui_item_recorder::set_value_from(const std::size_t first_index, const ImGuiID window_id, const std::string_view value)
{
    const uint32_t offset = static_cast<uint32_t>(m_labels.size());
    m_labels.insert(m_labels.end(), value.begin(), value.end());
    m_labels.push_back('\0');
    for (std::size_t i = first_index; i < m_records.size(); ++i) {
        Item_record& record = m_records[i];
        if ((record.id != 0) && (record.window_id == window_id)) {
            record.value_offset = offset;
        }
    }
}

namespace {

// The recorder of the context currently being recorded, or nullptr when the
// current frame records nothing. This is the one branch every naming call
// costs in an ordinary frame.
[[nodiscard]] auto get_recording_recorder() -> Imgui_item_recorder*
{
    ImGuiContext* const context = ImGui::GetCurrentContext();
    if ((context == nullptr) || !context->TestEngineHookItems) {
        return nullptr;
    }
    Imgui_item_recorder* const recorder = Imgui_item_recorder::find_for_context(context);
    return ((recorder != nullptr) && recorder->is_recording()) ? recorder : nullptr;
}

} // anonymous namespace

void set_item_debug_label(const std::string_view label)
{
    Imgui_item_recorder* const recorder = get_recording_recorder();
    if (recorder == nullptr) {
        return;
    }
    recorder->set_item_label(ImGui::GetCurrentContext()->LastItemData.ID, label);
}

void set_item_debug_role(const std::string_view role)
{
    Imgui_item_recorder* const recorder = get_recording_recorder();
    if (recorder == nullptr) {
        return;
    }
    recorder->set_item_role(ImGui::GetCurrentContext()->LastItemData.ID, role);
}

namespace {

// nullptr in a frame that neither records nor watches a finger
[[nodiscard]] auto get_hooked_recorder() -> Imgui_item_recorder*
{
    ImGuiContext* const context = ImGui::GetCurrentContext();
    return ((context != nullptr) && context->TestEngineHookItems) ? Imgui_item_recorder::find_for_context(context) : nullptr;
}

}

void set_item_takes_drag()
{
    Imgui_item_recorder* const recorder = get_hooked_recorder();
    if (recorder != nullptr) {
        recorder->take_drag(ImGui::GetCurrentContext()->LastItemData.ID);
    }
}

void set_item_takes_long_press()
{
    Imgui_item_recorder* const recorder = get_hooked_recorder();
    if (recorder != nullptr) {
        recorder->take_long_press(ImGui::GetCurrentContext()->LastItemData.ID);
    }
}

auto is_item_recording() -> bool
{
    return get_recording_recorder() != nullptr;
}

auto get_recorded_item_count() -> std::size_t
{
    const Imgui_item_recorder* const recorder = get_recording_recorder();
    return (recorder != nullptr) ? recorder->get_record_count() : 0;
}

void set_recorded_item_labels(const std::size_t first_index, const std::string_view label)
{
    Imgui_item_recorder* const recorder = get_recording_recorder();
    if (recorder == nullptr) {
        return;
    }
    // Called after the widget returned, so the current window is the one the
    // widget itself was submitted to.
    const ImGuiWindow* const window = ImGui::GetCurrentWindow();
    recorder->set_labels_from(first_index, (window != nullptr) ? window->ID : 0, label);
}

void set_recorded_item_value(const std::size_t first_index, const std::string_view value)
{
    Imgui_item_recorder* const recorder = get_recording_recorder();
    if (recorder == nullptr) {
        return;
    }
    const ImGuiWindow* const window = ImGui::GetCurrentWindow();
    recorder->set_value_from(first_index, (window != nullptr) ? window->ID : 0, value);
}

void Imgui_item_recorder::request_scroll_to_item(const ImGuiID id, const int scroll_flags)
{
    m_scroll_to_item_id    = id;
    m_scroll_to_item_flags = scroll_flags;
    m_scroll_to_item_done  = false;
}

auto Imgui_item_recorder::take_scroll_to_item_result() -> bool
{
    const bool done = m_scroll_to_item_done;
    m_scroll_to_item_id   = 0;
    m_scroll_to_item_done = false;
    return done;
}

void Imgui_item_recorder::scroll_to_item_if_requested(const ImGuiID id)
{
    if ((m_scroll_to_item_id == 0) || (id != m_scroll_to_item_id) || m_scroll_to_item_done) {
        return;
    }
    ImGui::ScrollToItem(static_cast<ImGuiScrollFlags>(m_scroll_to_item_flags));
    m_scroll_to_item_done = true;
}

auto Imgui_item_recorder::find_label(const ImGuiID id) const -> const char*
{
    for (std::size_t i = m_records.size(); i > 0; --i) {
        const Item_record& record = m_records[i - 1];
        if ((record.id == id) && (record.label_offset != Item_record::c_no_label)) {
            return m_labels.data() + record.label_offset;
        }
    }
    return nullptr;
}

void recorded_text(const std::string_view text, const Recorded_text_name name)
{
    const char* const begin = text.data();
    const char* const end   = begin + text.size();
    ImGui::TextUnformatted(begin, end);
    Imgui_item_recorder* const recorder = get_recording_recorder();
    if (recorder == nullptr) {
        return;
    }
    const ImGuiID       id     = ImGui::GetID(begin, end);
    const ImGuiWindow*  window = ImGui::GetCurrentWindow();
    const ImRect        rect{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
    const int           clip_status_flags = rect.Overlaps(window->ClipRect) ? static_cast<int>(ImGuiItemStatusFlags_Visible) : 0;
    recorder->on_text_add(id, window->ID, rect, clip_status_flags);
    recorder->set_item_label(id, text);
    if (name == Recorded_text_name::widget_and_text) {
        recorder->set_item_role(id, text);
    }
}

} // namespace erhe::imgui

// The four functions Dear ImGui declares extern in imgui_internal.h
// ("Test Engine specific hooks"). Dear ImGui only calls the first three while
// ImGuiContext::TestEngineHookItems is true; the fourth is called from the ID
// Stack Tool and the item-path debug tools whenever they need a label.

void ImGuiTestEngineHook_ItemAdd(ImGuiContext* ctx, ImGuiID id, const ImRect& bb, const ImGuiLastItemData* item_data)
{
    erhe::imgui::Imgui_item_recorder* const recorder = erhe::imgui::Imgui_item_recorder::find_for_context(ctx);
    if (recorder == nullptr) {
        return;
    }
    const ImGuiID window_id = (ctx->CurrentWindow != nullptr) ? ctx->CurrentWindow->ID : 0;
    // Dear ImGui calls this hook before ItemAdd() sets ImGuiItemStatusFlags_Visible,
    // and a widget that never reports ItemInfo (a combo box) would stay recorded
    // as clipped. Apply ItemAdd()'s own clipping test to the item rectangle.
    const int clip_status_flags =
        ((item_data != nullptr) && (ctx->CurrentWindow != nullptr) && item_data->Rect.Overlaps(ctx->CurrentWindow->ClipRect))
            ? ImGuiItemStatusFlags_Visible
            : 0;
    recorder->on_item_add(id, window_id, bb, item_data, clip_status_flags);
    if (recorder->is_recording()) {
        recorder->scroll_to_item_if_requested(id);
    }
}

void ImGuiTestEngineHook_ItemInfo(ImGuiContext* ctx, ImGuiID id, const char* label, ImGuiItemStatusFlags flags)
{
    erhe::imgui::Imgui_item_recorder* const recorder = erhe::imgui::Imgui_item_recorder::find_for_context(ctx);
    if (recorder == nullptr) {
        return;
    }
    recorder->on_item_info(id, label, static_cast<int>(flags));
}

void ImGuiTestEngineHook_Log(ImGuiContext* ctx, const char* fmt, ...)
{
    // erhe keeps no test-engine log: Dear ImGui's own debug log already holds
    // these lines (this hook is fed from AddDebugLog) and erhe logging goes
    // through the erhe::imgui log categories.
    static_cast<void>(fmt);
    erhe::imgui::Imgui_item_recorder* const recorder = erhe::imgui::Imgui_item_recorder::find_for_context(ctx);
    if (recorder != nullptr) {
        recorder->on_log();
    }
}

const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext* ctx, ImGuiID id)
{
    const erhe::imgui::Imgui_item_recorder* const recorder = erhe::imgui::Imgui_item_recorder::find_for_context(ctx);
    if (recorder == nullptr) {
        return nullptr;
    }
    return recorder->find_label(id);
}
