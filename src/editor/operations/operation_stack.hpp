#pragma once

#include "operations/follow_up.hpp"
#include "operations/live_edit.hpp"
#include "operations/operation.hpp"
#include "operations/operation_group.hpp"
#include "operations/operation_record.hpp"
#include "operations/operation_stack_selection.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_message_bus/message_bus.hpp"
#include "erhe_profile/profile.hpp"

#include <functional>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace erhe            { class Item_base; }
namespace erhe::commands  { class Commands; }
namespace erhe::imgui     { class Imgui_windows; }

namespace editor {

class App_context;
class App_message_bus;
class Scene_root;
class Operation;
class Mcp_server;
class Operation_stack;
class Scene_play_message;
class Scene_root;
class Selection_tool;

class Undo_command : public erhe::commands::Command
{
public:
    Undo_command(erhe::commands::Commands& commands, App_context& context);
    auto try_call() -> bool override;

private:
    App_context& m_context;
};

// Edit > Free undone loads: gives back the memory of undone loads that the
// automatic (lossless-only) drop declined, at the cost of the redo entries
// recorded after them (doc/editor/reloadable_asset_loads.md).
class Free_undone_loads_command : public erhe::commands::Command
{
public:
    Free_undone_loads_command(erhe::commands::Commands& commands, App_context& context);
    auto try_call() -> bool override;

private:
    App_context& m_context;
};

class Redo_command : public erhe::commands::Command
{
public:
    Redo_command(erhe::commands::Commands& commands, App_context& context);
    auto try_call() -> bool override;

private:
    App_context& m_context;
};

// Main-thread-only: every entry point verifies the caller is on the main
// thread (App_context::main_thread_id) instead of locking. All operation
// sources (ImGui windows/tools, commands, MCP handlers dispatched via
// Mcp_server::process_queued_requests(), startup script, message-bus
// callbacks) run on the main thread; the single exception for worker
// threads is queue_from_thread(), a mutex-protected inbox drained by
// update() - used by the async mesh-operation completions.
//
// Re-entrancy contract: while an operation is executing (or being undone),
// the only legal Operation_stack call is queue(). Operations queued during
// execution run later in the same update() pass, in append order.
class Operation_stack
    : public erhe::imgui::Imgui_window
    , public erhe::commands::Command_host
{
public:
    Operation_stack(
        erhe::commands::Commands&    commands,
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 context,
        App_message_bus&             app_message_bus
    );
    ~Operation_stack() noexcept override;

    // can_undo() / can_redo() are false and undo() / redo() decline while
    // get_undo_block_reason() names a reason: a live mesh component edit
    // (doc/editor/transform.md "Scalar edits"). nullptr when undo is free.
    [[nodiscard]] auto can_undo      () const -> bool;
    [[nodiscard]] auto can_redo      () const -> bool;
    [[nodiscard]] auto get_undo_block_reason() const -> const char*;
    // The one statement of the play gate (doc/editor/operations.md "While a scene plays"); empty when no scene plays.
    [[nodiscard]] auto get_play_refusal(std::string_view action) const -> std::string;
    [[nodiscard]] auto is_any_scene_playing() const -> bool;
    // For a caller that would change a scene before it has an operation: logs the refusal and returns true while a scene plays.
    // It also sets the notice the status bar shows (get_refusal_notice()).
    [[nodiscard]] auto refuse_during_play(std::string_view action) -> bool;
    // Empty when no scene save or other job of Scene_save_service runs. Every scene: scenes share their mesh data.
    [[nodiscard]] auto get_save_refusal(std::string_view action) const -> std::string;
    // Why a gesture that changes a scene cannot begin: a play or a running save (doc/editor/operations.md "Gestures"); else empty.
    [[nodiscard]] auto get_gesture_refusal(std::string_view action) const -> std::string;
    // Each such gesture asks this before it begins, also every frame: logs and notes once, until the next press clears the notice.
    [[nodiscard]] auto refuse_gesture(std::string_view action) -> bool;
    [[nodiscard]] auto get_play_hold() const -> Play_hold;
    // A refusal of an action that made no operation: logged, and shown as the notice.
    void               note_refusal(const std::string& refusal);
    // A job of the user that failed: logged as an error, and shown as the notice.
    void               note_failure(const std::string& error);
    // Shown as the notice, without a log line: what a load found (Scene_exclusivity).
    void               set_notice(std::string notice);
    // The last refusal that followed an action, for the status bar; the next press of any device and the end of the last play clear it.
    [[nodiscard]] auto get_refusal_notice() const -> const std::string&;
    void               clear_refusal_notice();
    // True while a scene save runs: queued operations, undo and redo wait.
    [[nodiscard]] auto is_held() const -> bool;
    // Refused, and dropped, while a scene plays.
    auto queue(const std::shared_ptr<Operation>& operation) -> Operation_outcome;
    // queue() for an operation whose change the caller has made already: update() undoes a refused one.
    auto queue_applied(const std::shared_ptr<Operation>& operation) -> Operation_outcome;

    // Thread-safe variant of queue() for async worker completions (the
    // async_for_nodes_with_mesh callbacks run on tf::Executor workers):
    // appends to a mutex-protected inbox that update() drains on the main
    // thread before executing. This is the ONLY Operation_stack entry point
    // legal off the main thread. The main thread uses it for the result of
    // background work, which waits while a scene plays instead of being dropped.
    void queue_from_thread(const std::shared_ptr<Operation>& operation);

    // Executes the operation immediately (caller must be on the main
    // thread) and records it for undo. Used where the caller needs the
    // operation's effects to be observable right away, e.g. the MCP
    // server responding to a tool call, or geometry graph edits whose
    // evaluation runs in the same frame. While a save holds the stack the
    // operation waits in the queue (deferred); while a live edit is open or a
    // scene plays it is refused with the reason (is_refused() reads true).
    auto execute_now(const std::shared_ptr<Operation>& operation) -> Operation_outcome;
    // Why execute_now() refuses every operation now, for a caller that would change something before it has one; else empty.
    [[nodiscard]] auto get_execute_now_refusal() const -> std::string;

    // The kept result of a play that has ended (stop_scene()): recorded while another scene still plays.
    void record_play(const std::shared_ptr<Operation>& operation);

    // True during the first execute of a new entry (not undo, redo or an operation a tool runs outside the stack).
    [[nodiscard]] auto is_recording() const -> bool;
    // Counts the first executes of new entries (refused ones included).
    [[nodiscard]] auto get_recording_serial() const -> std::size_t;

    // Cancels a live kit parameter preview, handle drag included. Every new entry, undo and redo does it; code that reads
    // the scene to build an operation or a copy calls it first, since the operation keeps what it read for its undo.
    void end_parameter_preview();

    void undo();
    void redo();

    // ImGui-time requests (the Operations window's buttons): served by
    // update() on the main thread, before the queued operations.
    void queue_undo();
    void queue_redo();

    // Undo-group scope (MCP batch tool). While a group is open, operations
    // handed to queue() / execute_now() outside of operation execution are
    // executed immediately and collected instead of recorded; end_group()
    // records the collected operations as ONE undo entry (a
    // Compound_operation when there is more than one; Compound undo runs
    // them in reverse). Operations queue()d while another operation is
    // executing keep the normal deferred semantics and land OUTSIDE the
    // group (they run in the next update() pass). Groups do not nest.
    void begin_group();
    // Returns the number of operations that were grouped.
    auto end_group() -> std::size_t;

    // Live edits (doc/editor/operations.md "Live edits"): opens one unless a block reason is reported (out_refusal);
    // the calls below refuse (false) a token whose edit ended.
    [[nodiscard]] auto begin_live_edit(std::string reason, std::function<void()> on_abandoned, std::string& out_refusal) -> Live_edit_token;
    [[nodiscard]] auto is_live_edit_open   () const -> bool;
    [[nodiscard]] auto get_live_edit_reason() const -> const char*; // null when none is open
    // The owner's operation: its first execute now, with the recording state of execute_now(); held in the edit unless refused.
    [[nodiscard]] auto execute_in_live_edit(const Live_edit_token& token, const std::shared_ptr<Operation>& operation) -> bool;
    // Records the edit's operations as one entry (inside an open batch group, as its member), none when it holds none.
    // Ends the edit.
    [[nodiscard]] auto end_live_edit(Live_edit_token& token) -> Live_edit_end;
    // Undoes the edit's operations in reverse order; nothing is recorded. Ends the edit.
    [[nodiscard]] auto cancel_live_edit(Live_edit_token& token) -> bool;
    // Cancels an open edit on the stack's own account (a scene close, the shutdown), then calls the owner's on_abandoned.
    void abandon_live_edit();

    // Not-yet-executed operations that run at the next update(): the main-
    // thread queue plus the cross-thread inbox, without the held ones below. Stale-data guards use this alongside the async-op
    // counters (App_context::pending/running_async_ops): an async worker
    // decrements those the moment it has QUEUED its operation here, but the
    // scene only changes when update() executes it on the main thread -
    // acting on the scene in that window consumes stale data (e.g. packing
    // the lightmap atlas from the old channel-2 UVs). Main thread only.
    [[nodiscard]] auto get_queued_count() -> std::size_t;

    // Operations a play holds: none of them runs, and so changes a scene, before every play has ended. Main thread only.
    [[nodiscard]] auto get_held_count() -> std::size_t;

    // Drops the undo and redo histories (queued operations are kept). Used
    // when a scene is closed: recorded operations hold shared_ptrs to scene
    // content and viewport resources, which would keep a closed scene's
    // objects alive -- and its viewport rendergraph nodes registered and
    // executing -- indefinitely.
    void clear_history();

    // The serial of the newest undo entry: the same position is the same state of the scenes (Saved_point).
    [[nodiscard]] auto get_position() const -> std::size_t;
    // Counts the changes of every open scene, since an entry does not say which scenes it changes
    // (doc/editor/operations.md "Unsaved changes").
    [[nodiscard]] auto has_unsaved_changes(const Scene_root& scene_root) const -> bool;
    // A scene that opened or was created is unchanged once the operations queued with it have run.
    void mark_opened_scene(const std::shared_ptr<Scene_root>& scene_root);

    // Exchanges an operation that has executed for the entry to record; null: nothing is recorded (doc/editor/graph_editor.md).
    using Record_hook = std::function<std::shared_ptr<Operation>(const std::shared_ptr<Operation>& operation)>;
    void set_record_hook(Record_hook hook);

    // What a new entry causes and its undo has to take back: called after each entry's first execute, it executes the change
    // and returns it, or null for none. It becomes the last part of the entry. For an entry made while the ImGui windows are
    // drawn it runs before the next one, undo or redo, at the latest in update(); a second entry in the same draw joins the
    // first, and it is the last part of both (doc/editor/operations.md).
    using Follow_up_hook = std::function<std::shared_ptr<Operation>()>;
    void set_follow_up_hook(Follow_up_hook hook);

    // Brings up to date what decides about edits and follows the scenes lazily: called before each entry executes, and
    // after what changes the scenes without a follow-up (undo, redo, a cancelled live edit). Changes no scene.
    using Settle_hook = std::function<void()>;
    void set_settle_hook(Settle_hook hook);

    // Drops every operation queued but not yet executed (both the main-thread
    // queue and the cross-thread inbox) without running it. Returns the
    // number dropped. Used by the editor state reset: a queued operation
    // would otherwise execute into a scene that is being closed.
    auto discard_queued() -> std::size_t;

    // Releases the payload of the deepest reloadable entry in the redo stack -
    // the one that would be redone FIRST - and discards every entry recorded
    // after it, which frees theirs too.
    //
    // Discarding is required, not incidental: those entries hold raw
    // shared_ptrs to content the drop releases, and a rebuild produces fresh
    // objects, so redoing them would act on dead orphans. Entries recorded
    // BEFORE the released one are untouched and stay redoable, because they
    // cannot reference content that did not exist yet.
    //
    // This is the explicit counterpart to the automatic drop, which only fires
    // when nothing would have to be discarded (doc/editor/reloadable_asset_loads.md).
    class Free_undone_loads_result
    {
    public:
        std::size_t released_count {0}; // payloads dropped
        std::size_t discarded_count{0}; // redo entries thrown away
    };
    auto free_undone_loads() -> Free_undone_loads_result;

    // R5.4: union of Operation::collect_item_references over every recorded
    // operation (undo + redo histories plus not-yet-executed queued ones).
    // Asset_manager::request_unload consults this so a container whose asset
    // is retained by the history refuses with the collective undo/redo-
    // history label instead of unloading under a live pin.
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const;

    void update();

    // Implements Window
    void imgui() override;

private:
    friend class Mcp_server;

    [[nodiscard]] auto get_undo_stack() const -> const std::vector<std::shared_ptr<Operation>>&;
    [[nodiscard]] auto get_redo_stack() const -> const std::vector<std::shared_ptr<Operation>>&;

    void imgui(const char* stack_label, const std::vector<std::shared_ptr<Operation>>& operations);

    void verify_main_thread() const;
    [[nodiscard]] auto get_waiting_count() -> std::size_t; // the queue and the cross-thread inbox
    [[nodiscard]] auto get_admission(Operation_request request) const -> Operation_admission;
    [[nodiscard]] auto get_refusal_reason() const -> std::string;
    auto execute_and_record(const std::shared_ptr<Operation>& operation) -> Operation_outcome;
    void undo_refused_applied();
    [[nodiscard]] auto is_live_edit_owner(const Live_edit_token& token, const char* call) const -> bool;
    void end_live_previews();
    void begin_recording();
    void end_recording(const Operation& operation);
    void mark_prepared_status_stale();
    void record(std::shared_ptr<Operation> entry); // on the undo stack; the redo history ends
    void request_follow_up(Follow_up follow_up, const Operation& cause);
    void run_follow_up();
    void renew_follow_up(); // of an entry whose follow-up went with a cancelled live edit
    void settle();
    void mark_opened_scenes();
    [[nodiscard]] auto make_entry(const std::shared_ptr<Operation>& operation) const -> std::shared_ptr<Operation>;

    App_context&  m_context;
    Undo_command  m_undo_command;
    Free_undone_loads_command m_free_undone_loads_command;
    Redo_command  m_redo_command;

    bool                                    m_executing{false};
    bool                                    m_recording{false};
    std::size_t                             m_recording_serial{0};
    Operation_record                        m_executed;
    std::vector<std::shared_ptr<Operation>> m_undone;
    std::vector<std::shared_ptr<Operation>> m_queued;
    std::string                             m_refusal_notice;
    erhe::message_bus::Subscription<Scene_play_message> m_scene_play_subscription; // the end of the last play clears the notice
    std::vector<std::shared_ptr<Operation>> m_refused_applied; // refused by queue_applied(), undone by update()
    Record_hook                             m_record_hook;
    Follow_up_hook                          m_follow_up_hook;
    Settle_hook                             m_settle_hook;
    Follow_up                               m_follow_up{Follow_up::none}; // waits for run_follow_up()
    std::string                             m_follow_up_cause;           // describes the entry it waits for
    bool                                    m_undo_requested{false};
    bool                                    m_redo_requested{false};

    std::vector<std::weak_ptr<Scene_root>>  m_opened_scenes; // wait for mark_opened_scenes()

    Operation_group                         m_group;
    Live_edit                               m_live_edit;

    // Cross-thread inbox for queue_from_thread(); drained by update().
    ERHE_PROFILE_MUTEX(std::mutex,          m_thread_queue_mutex);
    std::vector<std::shared_ptr<Operation>> m_queued_from_threads;
};

}
