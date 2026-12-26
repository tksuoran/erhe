#include "operations/operation_stack.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "assets/prepared_keys.hpp"
#include "editor_log.hpp"
#include "level/level_kits.hpp"
#include "operations/operation.hpp"
#include "operations/saved_point.hpp"
#include "scene/scene_play.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <thread>
#include <utility>

namespace editor {

#pragma region Commands
Undo_command::Undo_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "undo"}
    , m_context{context}
{
}

auto Undo_command::try_call() -> bool
{
    if (m_context.operation_stack->refuse_during_play("Undo")) {
        return false;
    }
    if (m_context.operation_stack->can_undo()) {
        m_context.operation_stack->undo();
        return true;
    } else {
        return false;
    }
}

Redo_command::Redo_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "redo"}
    , m_context{context}
{
}

auto Redo_command::try_call() -> bool
{
    if (m_context.operation_stack->refuse_during_play("Redo")) {
        return false;
    }
    if (m_context.operation_stack->can_redo()) {
        m_context.operation_stack->redo();
        return true;
    } else {
        return false;
    }
}
Free_undone_loads_command::Free_undone_loads_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "free_undone_loads"}
    , m_context{context}
{
}

auto Free_undone_loads_command::try_call() -> bool
{
    const Operation_stack::Free_undone_loads_result result = m_context.operation_stack->free_undone_loads();
    return result.released_count > 0;
}

#pragma endregion Commands

Operation_stack::Operation_stack(
    erhe::commands::Commands&    commands,
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 context,
    App_message_bus&             app_message_bus
)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, "Operation Stack", "operation_stack", true}
    , m_context     {context}
    , m_undo_command{commands, context}
    , m_free_undone_loads_command{commands, context}
    , m_redo_command{commands, context}
{
    commands.register_command(&m_undo_command);
    commands.register_command(&m_redo_command);
    commands.bind_command_to_key(&m_undo_command, erhe::window::Key_z, erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_key(&m_redo_command, erhe::window::Key_y, erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_menu(&m_undo_command, "Edit.Undo");
    commands.bind_command_to_menu(&m_redo_command, "Edit.Redo");
    commands.register_command     (&m_free_undone_loads_command);
    commands.bind_command_to_menu (&m_free_undone_loads_command, "Edit.Free undone loads");

    m_undo_command.set_host(this);
    m_redo_command.set_host(this);

    m_scene_play_subscription = app_message_bus.scene_play.subscribe(
        [this](Scene_play_message&) {
            if (!is_any_scene_playing()) {
                clear_refusal_notice();
            }
        }
    );
}

Operation_stack::~Operation_stack() noexcept = default;

void Operation_stack::verify_main_thread() const
{
    ERHE_VERIFY(std::this_thread::get_id() == m_context.main_thread_id);
}

auto Operation_stack::is_held() const -> bool
{
    // A scene save reads the scenes on a worker: operations wait until it ends.
    return (m_context.scene_save_service != nullptr) && m_context.scene_save_service->is_active();
}

auto Operation_stack::queue(const std::shared_ptr<Operation>& operation) -> Operation_outcome
{
    verify_main_thread();
    const Operation_admission admission = get_admission(Operation_request::queue);
    if (admission == Operation_admission::refuse) {
        operation->set_refused(get_refusal_reason());
        log_operations->warn("Operation {} refused: {}", operation->describe(), operation->get_error());
        m_refusal_notice = operation->get_error();
        return Operation_outcome::refused;
    }

    // Undo-group scope: execute immediately and collect, so the operation
    // joins the group instead of running after end_group() in update().
    // Not while an operation is executing - re-entrant execution is
    // illegal, so a follow-up queued BY an executing operation keeps the
    // deferred semantics (and lands outside the group).
    if (m_group.is_open() && !m_executing && (admission == Operation_admission::execute)) {
        begin_recording();
        operation->execute(m_context);
        end_recording(*operation);
        if (operation->is_refused()) {
            log_operations->warn("Operation {} refused, not recorded: {}", operation->describe(), operation->get_error());
            m_refusal_notice = operation->get_error();
            return Operation_outcome::refused;
        }
        const std::shared_ptr<Operation> entry = make_entry(operation);
        if (entry) {
            m_group.add(entry);
        }
        request_follow_up(entry ? Follow_up::joins_last : Follow_up::is_entry, *operation);
        return Operation_outcome::executed;
    }

    // Legal also while an operation is executing (m_executing); the queued
    // operation runs later in the same update() pass.
    m_queued.push_back(operation);
    return Operation_outcome::deferred;
}

auto Operation_stack::queue_applied(const std::shared_ptr<Operation>& operation) -> Operation_outcome
{
    const Operation_outcome outcome = queue(operation);
    if (outcome == Operation_outcome::refused) {
        m_refused_applied.push_back(operation); // the caller may be inside the ImGui iteration
    }
    return outcome;
}

void Operation_stack::undo_refused_applied()
{
    m_executing = true;
    for (auto i = m_refused_applied.rbegin(), end = m_refused_applied.rend(); i != end; ++i) {
        (*i)->undo(m_context);
    }
    m_executing = false;
    m_refused_applied.clear();
    settle();
}

void Operation_stack::end_parameter_preview()
{
    verify_main_thread();
    if (m_context.level_kits != nullptr) {
        m_context.level_kits->cancel_parameter_preview();
    }
}

void Operation_stack::begin_recording()
{
    end_parameter_preview(); // the entry executes, and is undone, on the committed state
    settle();
    m_executing = true;
    m_recording = true;
    ++m_recording_serial;
    // The Level Kit window's flow summary describes the last change; this entry's flow (if it runs one) makes it again.
    if (m_context.level_kits != nullptr) {
        m_context.level_kits->clear_flow_summary();
    }
}

void Operation_stack::end_recording(const Operation& operation)
{
    m_executing = false;
    m_recording = false;
    if (!operation.is_refused()) {
        mark_prepared_status_stale();
    }
}

// An operation names no scene, so every open scene's prepared status is
// marked stale (doc/editor/prepared_assets.md "Status").
void Operation_stack::mark_prepared_status_stale()
{
    if (m_context.app_scenes == nullptr) {
        return;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        scene_root->get_prepared_keys().on_change(Prepared_key_change::operation);
    }
}

auto Operation_stack::is_recording() const -> bool
{
    return m_recording;
}

auto Operation_stack::get_recording_serial() const -> std::size_t
{
    return m_recording_serial;
}

void Operation_stack::queue_from_thread(const std::shared_ptr<Operation>& operation)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_thread_queue_mutex};
    m_queued_from_threads.push_back(operation);
}

auto Operation_stack::get_waiting_count() -> std::size_t
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_thread_queue_mutex};
    return m_queued.size() + m_queued_from_threads.size();
}

auto Operation_stack::get_queued_count() -> std::size_t
{
    verify_main_thread();
    // update() undoes the refused ones during a play too.
    return m_refused_applied.size() + ((m_follow_up != Follow_up::none) ? 1 : 0) + (is_any_scene_playing() ? 0 : get_waiting_count());
}

auto Operation_stack::get_held_count() -> std::size_t
{
    verify_main_thread();
    return is_any_scene_playing() ? get_waiting_count() : 0;
}

auto Operation_stack::execute_now(const std::shared_ptr<Operation>& operation) -> Operation_outcome
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);
    switch (get_admission(Operation_request::execute_now)) {
        case Operation_admission::refuse: {
            operation->set_refused(get_refusal_reason());
            log_operations->warn("Operation {} refused: {}", operation->describe(), operation->get_error());
            m_refusal_notice = operation->get_error();
            return Operation_outcome::refused;
        }
        case Operation_admission::hold: {
            log_operations->info("Operation {} deferred: {}", operation->describe(), get_undo_block_reason());
            m_queued.push_back(operation);
            return Operation_outcome::deferred;
        }
        case Operation_admission::execute: {
            break;
        }
    }
    return execute_and_record(operation);
}

auto Operation_stack::get_execute_now_refusal() const -> std::string
{
    return (get_admission(Operation_request::execute_now) == Operation_admission::refuse) ? get_refusal_reason() : std::string{};
}

void Operation_stack::record_play(const std::shared_ptr<Operation>& operation)
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);
    ERHE_VERIFY(get_undo_block_reason() == nullptr); // get_stop_refusal()
    static_cast<void>(execute_and_record(operation));
}

auto Operation_stack::execute_and_record(const std::shared_ptr<Operation>& operation) -> Operation_outcome
{
    run_follow_up();
    begin_recording();
    operation->execute(m_context);
    end_recording(*operation);
    if (operation->is_refused()) {
        log_operations->warn("Operation {} refused, not recorded: {}", operation->describe(), operation->get_error());
        m_refusal_notice = operation->get_error();
        return Operation_outcome::refused;
    }
    const std::shared_ptr<Operation> entry = make_entry(operation);
    if (!entry) {
        request_follow_up(Follow_up::is_entry, *operation);
        return Operation_outcome::executed;
    }
    if (m_group.is_open()) {
        m_group.add(entry);
    } else {
        record(entry);
    }
    request_follow_up(Follow_up::joins_last, *operation);
    return Operation_outcome::executed;
}

void Operation_stack::begin_group()
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);
    run_follow_up();
    m_group.open();
}

auto Operation_stack::end_group() -> std::size_t
{
    verify_main_thread();
    const std::size_t count = m_group.get_size();
    std::shared_ptr<Operation> entry = m_group.close();
    // An empty group records nothing and keeps the redo history.
    if (entry) {
        record(std::move(entry));
    }
    return count;
}

auto Operation_stack::get_admission(const Operation_request request) const -> Operation_admission
{
    return get_operation_admission(
        request,
        is_held()              ? Save_hold::held    : Save_hold::none,
        is_any_scene_playing() ? Play_hold::playing : Play_hold::none,
        m_live_edit
    );
}

auto Operation_stack::get_refusal_reason() const -> std::string
{
    std::string refusal = get_play_refusal("Edit");
    if (!refusal.empty()) {
        return refusal;
    }
    const char* const reason = get_undo_block_reason();
    ERHE_VERIFY(reason != nullptr);
    return reason;
}

auto Operation_stack::begin_live_edit(std::string reason, std::function<void()> on_abandoned, std::string& out_refusal) -> Live_edit_token
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);
    if (const char* const block = get_undo_block_reason(); block != nullptr) {
        out_refusal = block;
        return {};
    }
    out_refusal = get_play_refusal("Edit");
    if (!out_refusal.empty()) {
        return {};
    }
    run_follow_up();
    return m_live_edit.begin(std::move(reason), std::move(on_abandoned));
}

auto Operation_stack::is_live_edit_open() const -> bool
{
    return m_live_edit.is_open();
}

auto Operation_stack::get_live_edit_reason() const -> const char*
{
    return m_live_edit.get_reason();
}

auto Operation_stack::is_live_edit_owner(const Live_edit_token& token, const char* call) const -> bool
{
    if (m_live_edit.is_owner(token)) {
        return true;
    }
    log_operations->warn("{} refused: the token names no open live edit", call);
    return false;
}

auto Operation_stack::execute_in_live_edit(const Live_edit_token& token, const std::shared_ptr<Operation>& operation) -> bool
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);
    if (!is_live_edit_owner(token, "execute_in_live_edit")) {
        return false;
    }
    begin_recording();
    operation->execute(m_context);
    end_recording(*operation);
    if (operation->is_refused()) {
        log_operations->warn("Operation {} refused, not recorded: {}", operation->describe(), operation->get_error());
        m_refusal_notice = operation->get_error();
        return true;
    }
    m_live_edit.add(operation);
    request_follow_up(Follow_up::joins_last, *operation);
    return true;
}

auto Operation_stack::end_live_edit(Live_edit_token& token) -> Live_edit_end
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);
    if (!is_live_edit_owner(token, "end_live_edit")) {
        return Live_edit_end::refused;
    }
    token = Live_edit_token{};
    std::shared_ptr<Operation> entry = m_live_edit.end();
    if (entry) {
        entry = make_entry(entry);
    }
    if (!entry) {
        return Live_edit_end::unchanged; // no entry, the redo history stays
    }
    if (m_group.is_open()) {
        m_group.add(entry); // inside a batch the edit is a member of the batch's entry
    } else {
        record(std::move(entry));
    }
    return Live_edit_end::recorded;
}

void Operation_stack::end_live_previews()
{
    // Live kit drags end first, so the operations find the committed state (D3.6).
    end_parameter_preview();
    if (m_context.level_kits != nullptr) {
        m_context.level_kits->end_layout_preview();
        m_context.level_kits->clear_flow_summary();
    }
}

auto Operation_stack::cancel_live_edit(Live_edit_token& token) -> bool
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);
    if (!is_live_edit_owner(token, "cancel_live_edit")) {
        return false;
    }
    token = Live_edit_token{};
    end_live_previews();
    m_executing = true;
    m_live_edit.cancel(m_context);
    m_executing = false;
    settle();
    mark_prepared_status_stale();
    renew_follow_up();
    return true;
}

void Operation_stack::abandon_live_edit()
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);
    if (!m_live_edit.is_open()) {
        return;
    }
    log_operations->info("Live edit abandoned: {}", m_live_edit.get_reason());
    end_live_previews();
    m_executing = true;
    const std::function<void()> on_abandoned = m_live_edit.abandon(m_context);
    m_executing = false;
    settle();
    mark_prepared_status_stale();
    renew_follow_up();
    if (on_abandoned) {
        on_abandoned();
    }
}

void Operation_stack::update()
{
    ERHE_PROFILE_FUNCTION();

    verify_main_thread();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    ERHE_VERIFY(!m_executing);

    // Drain the cross-thread inbox (async worker completions) into the
    // main-thread queue, preserving arrival order.
    {
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_thread_queue_mutex};
        if (!m_queued_from_threads.empty()) {
            m_queued.insert(
                m_queued.end(),
                std::make_move_iterator(m_queued_from_threads.begin()),
                std::make_move_iterator(m_queued_from_threads.end())
            );
            m_queued_from_threads.clear();
        }
    }

    if (!m_refused_applied.empty()) {
        undo_refused_applied();
    }
    if (m_queued.empty() && !m_undo_requested && !m_redo_requested && (m_follow_up == Follow_up::none)) {
        mark_opened_scenes();
        return;
    }

    // An entry made in the draw that began a live edit gets its follow-up before the edit has parts.
    if (m_live_edit.is_open() && !is_held() && !is_any_scene_playing()) {
        run_follow_up();
    }

    // A save, a live edit or a play holds the queued operations (queue() adds none during a play); undo and redo are declined.
    if (get_admission(Operation_request::queue_from_thread) == Operation_admission::hold) {
        if (m_undo_requested || m_redo_requested) {
            m_undo_requested = false;
            m_redo_requested = false;
            m_refusal_notice = get_refusal_reason();
            log_operations->info("Undo / redo declined: {}", m_refusal_notice);
        }
        return;
    }

    run_follow_up();

    // The Operations window's undo / redo requests, before this frame's
    // queued operations (the order the immediate calls had).
    if (m_undo_requested) {
        m_undo_requested = false;
        undo();
    }
    if (m_redo_requested) {
        m_redo_requested = false;
        redo();
    }

    if (m_queued.empty()) {
        return;
    }

    // Index loop with a per-iteration copy: an executing operation may
    // queue() follow-up operations, growing (and reallocating) m_queued.
    for (std::size_t i = 0; i < m_queued.size(); ++i) {
        std::shared_ptr<Operation> operation = m_queued[i];
        begin_recording();
        operation->execute(m_context);
        end_recording(*operation);
        if (operation->is_refused()) {
            log_operations->warn("Operation {} refused, not recorded: {}", operation->describe(), operation->get_error());
            m_refusal_notice = operation->get_error();
            continue;
        }
        std::shared_ptr<Operation> entry = make_entry(operation);
        const Follow_up            follow_up = entry ? Follow_up::joins_last : Follow_up::is_entry;
        if (entry) {
            record(std::move(entry));
        }
        request_follow_up(follow_up, *operation);
    }
    m_queued.clear();
}

auto Operation_stack::get_position() const -> std::size_t
{
    return m_executed.is_empty() ? Saved_point::empty_history : m_executed.get_newest()->get_serial();
}

auto Operation_stack::has_unsaved_changes(const Scene_root& scene_root) const -> bool
{
    verify_main_thread();
    return scene_root.get_saved_point().is_changed(get_position());
}

void Operation_stack::mark_opened_scene(const std::shared_ptr<Scene_root>& scene_root)
{
    verify_main_thread();
    // A redone open brings back a scene with its point: a save may have followed the first open.
    if (!scene_root->get_saved_point().is_marked()) {
        m_opened_scenes.push_back(scene_root);
    }
}

void Operation_stack::mark_opened_scenes()
{
    for (const std::weak_ptr<Scene_root>& entry : m_opened_scenes) {
        const std::shared_ptr<Scene_root> scene_root = entry.lock();
        if (scene_root && !scene_root->get_saved_point().is_marked()) {
            scene_root->get_saved_point().mark(get_position());
        }
    }
    m_opened_scenes.clear();
}

auto Operation_stack::get_undo_block_reason() const -> const char*
{
    if (is_held()) {
        return "a scene save is in progress";
    }
    if (m_live_edit.is_open()) {
        return m_live_edit.get_reason();
    }
    // Undo / redo must not run underneath a live mesh component edit (the G
    // slide, a gizmo component drag, a numeric component edit): it snapshots
    // positions and primitives the undone operation would change beneath it
    // (doc/editor/transform.md "Scalar edits").
    if ((m_context.transform_tool != nullptr) && m_context.transform_tool->is_component_edit_active()) {
        return m_context.transform_tool->is_scalar_drag_active()
            ? "a mesh component slide is in progress (confirm or cancel it first)"
            : "a mesh component edit is in progress (finish or cancel it first)";
    }
    // The knife's Ctrl+Z removes its last cut point; the scratch is its own
    // record, and an undo beneath it would swap the geometry it cuts
    // (doc/editor/mesh_modeling.md "Knife").
    if ((m_context.mesh_component_selection_tool != nullptr) && m_context.mesh_component_selection_tool->is_knife_active()) {
        return "a knife cut is in progress (confirm or cancel it first)";
    }
    return nullptr;
}

void Operation_stack::queue_undo()
{
    verify_main_thread();
    m_undo_requested = true;
}

void Operation_stack::queue_redo()
{
    verify_main_thread();
    m_redo_requested = true;
}

void Operation_stack::undo()
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);

    if (m_executed.is_empty()) {
        return;
    }
    if (const char* const reason = get_undo_block_reason(); reason != nullptr) {
        log_operations->info("Undo declined: {}", reason);
        return;
    }
    if (const std::string refusal = get_play_refusal("Undo"); !refusal.empty()) {
        log_operations->info("{}", refusal);
        m_refusal_notice = refusal;
        return;
    }
    run_follow_up(); // it is part of the entry to undo
    if (const std::string refusal = m_executed.get_newest()->get_undo_refusal(m_context); !refusal.empty()) {
        note_refusal(fmt::format("Undo of '{}' refused: {}", m_executed.get_newest()->describe(), refusal));
        return;
    }
    end_live_previews();
    const std::shared_ptr<Operation> operation = m_executed.take_newest();
    m_executing = true;
    undo_operation(m_context, *operation);
    m_executing = false;
    settle();
    mark_prepared_status_stale();
    m_undone.push_back(operation);

    // Every recording path clears m_undone (execute_now, end_group, update),
    // and undo is strict LIFO, so a redo stack holding only this entry means
    // nothing recorded after it survived. An operation that can rebuild itself
    // may therefore release its payload without invalidating a later redo.
    // Driven here rather than queried by the operation, because a child of a
    // Compound_operation would see the stack instead of its siblings
    // (doc/editor/reloadable_asset_loads.md).
    if (m_undone.size() == 1) {
        operation->on_lossless_undo(m_context);
    }
}

auto Operation_stack::free_undone_loads() -> Operation_stack::Free_undone_loads_result
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);

    Free_undone_loads_result result;
    if (m_undone.empty() || refuse_during_play("Free undone loads")) { // the history under a play does not move
        return result;
    }

    // m_undone index 0 is the most recently recorded entry and back() is the
    // one that would be redone first, so the HIGHEST index with a payload is
    // the earliest-recorded load - releasing that one frees the most, and
    // everything before it (lower indices, recorded later) has to go.
    std::vector<bool> has_payload;
    has_payload.reserve(m_undone.size());
    for (const std::shared_ptr<Operation>& operation : m_undone) {
        has_payload.push_back(operation && operation->has_droppable_payload());
    }
    const std::optional<std::size_t> selected = select_free_undone_loads_target(has_payload);
    if (!selected.has_value()) {
        return result; // nothing holds a droppable payload
    }
    const std::size_t target = selected.value();

    m_undone[target]->drop_payload();
    result.released_count = 1;

    // Destroying these releases their payloads as well.
    result.discarded_count = target;
    m_undone.erase(m_undone.begin(), m_undone.begin() + static_cast<std::ptrdiff_t>(target));

    log_operations->info(
        "free_undone_loads: released 1 payload, discarded {} redo entr{}",
        result.discarded_count,
        (result.discarded_count == 1) ? "y" : "ies"
    );
    return result;
}

void Operation_stack::set_record_hook(Record_hook hook)
{
    m_record_hook = std::move(hook);
}

void Operation_stack::set_follow_up_hook(Follow_up_hook hook)
{
    m_follow_up_hook = std::move(hook);
}

void Operation_stack::set_settle_hook(Settle_hook hook)
{
    m_settle_hook = std::move(hook);
}

void Operation_stack::settle()
{
    if (m_settle_hook) {
        m_settle_hook();
    }
}

void Operation_stack::request_follow_up(const Follow_up follow_up, const Operation& cause)
{
    if (!m_follow_up_hook) {
        return;
    }
    // In a live edit or a group both are one entry anyway.
    const bool is_on_stack = !m_live_edit.is_open() && !m_group.is_open();
    if ((m_follow_up != Follow_up::none) && (is_on_stack || m_executed.is_waiting())) {
        log_operations->error("Two entries in one draw of the windows, '{}' and '{}': one undo takes both back", m_follow_up_cause, cause.describe());
    }
    if ((follow_up == Follow_up::joins_last) && is_on_stack) {
        m_executed.await_follow_up();
    }
    m_follow_up       = merge_follow_ups(m_follow_up, follow_up);
    m_follow_up_cause = cause.describe();
    // A window that is being drawn may iterate over what the follow-up changes, and records no uploads.
    if ((m_context.imgui_windows == nullptr) || !m_context.imgui_windows->is_iterating()) {
        run_follow_up();
    }
}

void Operation_stack::run_follow_up()
{
    if ((m_follow_up == Follow_up::none) || ((m_context.imgui_windows != nullptr) && m_context.imgui_windows->is_iterating())) {
        return;
    }
    const Follow_up follow_up = std::exchange(m_follow_up, Follow_up::none);
    m_executing = true;
    m_recording = true;
    std::shared_ptr<Operation> operation = m_follow_up_hook();
    m_executing = false;
    m_recording = false;
    if (!operation) {
        m_executed.end_wait();
        return;
    }
    mark_prepared_status_stale();
    const std::size_t part_count = m_live_edit.is_open() ? m_live_edit.get_size() : (m_group.is_open() ? m_group.get_size() : 0);
    if (m_executed.is_waiting() && (part_count == 0)) {
        m_executed.add_follow_up(std::move(operation));
    } else if (m_live_edit.is_open()) {
        m_live_edit.add(operation); // an entry that waits waits on: the edit joins it at its end
    } else if (m_group.is_open()) {
        m_group.add(operation);
    } else if ((follow_up == Follow_up::is_entry) || m_executed.is_empty()) {
        record(std::move(operation));
    } else {
        m_executed.add_follow_up(std::move(operation));
    }
}

void Operation_stack::record(std::shared_ptr<Operation> entry)
{
    m_executed.add(std::move(entry));
    m_undone.clear();
    if (m_follow_up == Follow_up::joins_last) {
        m_executed.await_follow_up(); // that of a part of a group or a live edit
    } else {
        m_executed.end_wait();
    }
}

void Operation_stack::renew_follow_up()
{
    if (m_executed.is_waiting()) {
        m_follow_up = Follow_up::joins_last;
        run_follow_up();
    }
}

auto Operation_stack::make_entry(const std::shared_ptr<Operation>& operation) const -> std::shared_ptr<Operation>
{
    return m_record_hook ? m_record_hook(operation) : operation;
}

void Operation_stack::clear_history()
{
    // A scene close abandons an open live edit first (abandon_live_edit()); nothing drops one unseen.
    ERHE_VERIFY(!m_live_edit.is_open());
    verify_main_thread();
    ERHE_VERIFY(!m_executing);

    if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
            scene_root->get_saved_point().on_history_cleared(get_position());
        }
    }
    m_executed.clear();
    m_undone.clear();
}

auto Operation_stack::discard_queued() -> std::size_t
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_thread_queue_mutex};
    const std::size_t count = m_queued.size() + m_queued_from_threads.size() + m_refused_applied.size();
    m_queued.clear();
    m_refused_applied.clear();
    m_queued_from_threads.clear();
    return count;
}

void Operation_stack::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    verify_main_thread();
    for (const std::shared_ptr<Operation>& operation : m_executed.get_entries()) {
        operation->collect_item_references(out_items);
    }
    for (const std::shared_ptr<Operation>& operation : m_undone) {
        operation->collect_item_references(out_items);
    }
    for (const std::shared_ptr<Operation>& operation : m_queued) {
        operation->collect_item_references(out_items);
    }
    for (const std::shared_ptr<Operation>& operation : m_refused_applied) {
        operation->collect_item_references(out_items);
    }
    m_live_edit.collect_item_references(out_items);
}

void Operation_stack::redo()
{
    verify_main_thread();
    ERHE_VERIFY(!m_executing);

    if (m_undone.empty()) {
        return;
    }
    if (const char* const reason = get_undo_block_reason(); reason != nullptr) {
        log_operations->info("Redo declined: {}", reason);
        return;
    }
    if (const std::string refusal = get_play_refusal("Redo"); !refusal.empty()) {
        log_operations->info("{}", refusal);
        m_refusal_notice = refusal;
        return;
    }
    run_follow_up();
    if (m_undone.empty()) { // the follow-up became an entry
        return;
    }
    if (const std::string refusal = m_undone.back()->get_redo_refusal(m_context); !refusal.empty()) {
        note_refusal(fmt::format("Redo of '{}' refused: {}", m_undone.back()->describe(), refusal));
        return;
    }
    end_live_previews();
    auto operation = m_undone.back(); // intentionally not a reference, otherwise pop_back() below will invalidate
    m_undone.pop_back();
    operation->clear_refusal();
    m_executing = true;
    operation->execute(m_context);
    m_executing = false;
    settle();
    if (operation->is_refused()) { // it left the state as it found it
        note_refusal(fmt::format("Redo of '{}' refused: {}", operation->describe(), operation->get_error()));
        m_undone.push_back(operation);
        return;
    }
    mark_prepared_status_stale();
    m_executed.add(operation);
}

auto Operation_stack::get_play_refusal(const std::string_view action) const -> std::string
{
    if (m_context.app_scenes == nullptr) {
        return {};
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        if (scene_root->get_scene_play().is_playing()) {
            return get_scene_play_refusal(*scene_root.get(), action);
        }
    }
    return {};
}

auto Operation_stack::refuse_during_play(const std::string_view action) -> bool
{
    const std::string refusal = get_play_refusal(action);
    if (refusal.empty()) {
        return false;
    }
    note_refusal(refusal);
    return true;
}

void Operation_stack::note_refusal(const std::string& refusal)
{
    log_operations->warn("{}", refusal);
    m_refusal_notice = refusal;
}

void Operation_stack::note_failure(const std::string& error)
{
    log_operations->error("{}", error);
    m_refusal_notice = error;
}

void Operation_stack::set_notice(std::string notice)
{
    m_refusal_notice = std::move(notice);
}

auto Operation_stack::get_save_refusal(const std::string_view action) const -> std::string
{
    return is_held() ? fmt::format("{} refused: a scene save is in progress", action) : std::string{};
}

auto Operation_stack::get_gesture_refusal(const std::string_view action) const -> std::string
{
    std::string refusal = get_save_refusal(action);
    return refusal.empty() ? get_play_refusal(action) : refusal;
}

auto Operation_stack::refuse_gesture(const std::string_view action) -> bool
{
    if (!is_held() && !is_any_scene_playing()) {
        return false;
    }
    if (m_refusal_notice.empty()) { // once per gesture: the next press clears the notice
        note_refusal(get_gesture_refusal(action));
    }
    return true;
}

auto Operation_stack::get_play_hold() const -> Play_hold
{
    return is_any_scene_playing() ? Play_hold::playing : Play_hold::none;
}

auto Operation_stack::get_refusal_notice() const -> const std::string&
{
    return m_refusal_notice;
}

void Operation_stack::clear_refusal_notice()
{
    m_refusal_notice.clear();
}

auto Operation_stack::can_undo() const -> bool
{
    verify_main_thread();

    return !m_executed.is_empty() && (get_undo_block_reason() == nullptr) && !is_any_scene_playing();
}

auto Operation_stack::can_redo() const -> bool
{
    verify_main_thread();

    return !m_undone.empty() && (get_undo_block_reason() == nullptr) && !is_any_scene_playing();
}

auto Operation_stack::is_any_scene_playing() const -> bool
{
    if (m_context.app_scenes == nullptr) {
        return false;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        if (scene_root->get_scene_play().is_playing()) {
            return true;
        }
    }
    return false;
}

auto Operation_stack::get_undo_stack() const -> const std::vector<std::shared_ptr<Operation>>&
{
    return m_executed.get_entries();
}

auto Operation_stack::get_redo_stack() const -> const std::vector<std::shared_ptr<Operation>>&
{
    return m_undone;
}

void Operation_stack::imgui(const char* stack_label, const std::vector<std::shared_ptr<Operation>>& operations)
{
    const ImGuiTreeNodeFlags parent_flags{
        ImGuiTreeNodeFlags_OpenOnArrow       |
        ImGuiTreeNodeFlags_OpenOnDoubleClick |
        ImGuiTreeNodeFlags_SpanFullWidth
    };
    const ImGuiTreeNodeFlags leaf_flags{
        ImGuiTreeNodeFlags_SpanFullWidth    |
        ImGuiTreeNodeFlags_NoTreePushOnOpen |
        ImGuiTreeNodeFlags_Leaf
    };

    if (ImGui::TreeNodeEx(stack_label, parent_flags)) {
        for (const auto& op : operations) {
            ImGui::TreeNodeEx(op->describe().c_str(), leaf_flags);
        }
        ImGui::TreePop();
    }
}

void Operation_stack::imgui()
{
    ERHE_PROFILE_FUNCTION();

    imgui("Executed", m_executed.get_entries());
    imgui("Undone",   m_undone);
}

}
