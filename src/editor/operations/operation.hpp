#pragma once

#include "erhe_item/unique_id.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>

namespace erhe {
    class Item_base;
}

namespace editor {

class App_context;

// What Operation_stack::execute_now() or queue() did with an operation.
enum class Operation_outcome : unsigned int {
    executed = 0, // executed and recorded
    refused,      // not executed or its execute refused: is_refused() and get_error() say why
    deferred      // waits in the queue: of the next update(), or until what holds the stack ends
};

// What Operation::drop_edits() took out of an operation.
enum class Dropped_edits : unsigned int {
    none = 0, // the operation changes none of the items
    some,     // it holds other changes yet
    all       // none is left: the entry can go
};

// Which items another undo entry stands for (Operation::drop_edits()).
using Edit_filter = std::function<bool(const erhe::Item_base& item)>;

class Operation
{
public:
    virtual ~Operation() noexcept;

    virtual void execute(App_context& context) = 0;
    // Cannot refuse: an operation keeps what it replaced and puts it back (doc/editor/operations.md "Refusals and errors").
    virtual void undo   (App_context& context) = 0;

    // Why the undo or redo cannot run now; empty when it can. The stack asks first and keeps a refused entry in place.
    [[nodiscard]] virtual auto get_undo_refusal(App_context& context) const -> std::string;
    [[nodiscard]] virtual auto get_redo_refusal(App_context& context) const -> std::string;

    // Gives up the changes made to the filter's items alone.
    [[nodiscard]] virtual auto drop_edits(const Edit_filter& filter) -> Dropped_edits;

    // R5.4 (asset-manager plan resolution 7, mechanism b): report the items
    // this operation RETAINS that cannot themselves hold an Asset_reference
    // - e.g. a node subtree kept for undo whose mesh primitives pin
    // materials. Asset_manager::request_unload consults the whole
    // Operation_stack through this and refuses container unload with the
    // collective "undo/redo history" label while any recorded operation
    // retains one of the container's assets. Default: retains nothing.
    // Direct asset holders (material change, library attach, animation
    // edits) instead declare usership via an adopted Asset_reference member
    // (mechanism a) and need no override here.
    virtual void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const;

    // Called by Operation_stack::undo() on the top-level entry it just undid,
    // and only when nothing recorded after it survives in the redo stack -
    // i.e. releasing what this operation holds cannot invalidate a later redo.
    // An operation that can rebuild itself from recorded inputs (a glTF import
    // re-reading the file) uses this to drop its payload; everything else
    // ignores it. Default: keep everything.
    //
    // Deliberately NOT forwarded by Compound_operation: a child cannot know
    // whether a sibling recorded after it still holds references to its
    // content, so a nested import keeps its payload.
    // See doc/editor/reloadable_asset_loads.md.
    virtual void on_lossless_undo(App_context& context);

    // True when this operation is holding content it could rebuild from
    // recorded inputs - i.e. free_undone_loads has something to release here.
    [[nodiscard]] virtual auto has_droppable_payload() const -> bool;

    // Releases that content. The caller is responsible for making it safe:
    // every entry recorded after this one must be discarded, because they hold
    // raw references to what is being dropped (doc/editor/reloadable_asset_loads.md).
    virtual void drop_payload();

    [[nodiscard]] auto        describe  () const -> const std::string&;
    [[nodiscard]] inline auto get_serial() const -> std::size_t { return m_id.get_id(); }
    [[nodiscard]] auto        get_error () const -> const std::string&;
    [[nodiscard]] auto        has_error () const -> bool;
    // A refused execute left the state as it found it: the stack does not record a new entry and keeps a redone one
    // where it is (Compound_operation takes its earlier children back).
    [[nodiscard]] auto        is_refused() const -> bool;

    void set_description(std::string&& description);
    void set_error      (std::string error); // of an execute that did nothing: undo_operation() skips the operation
    void set_refused    (std::string reason); // also the error

    // Before a redo runs an entry again: forgets the refusal and the error, also of the operations inside.
    virtual void clear_refusal();

private:
    erhe::Unique_id<Operation> m_id{};
    std::string                m_description;
    std::string                m_error;
    bool                       m_refused{false};
};

// Executes the operations in order; at a refused one, undoes the ones before it in reverse and returns its reason (a copy).
[[nodiscard]] auto execute_unless_refused(App_context& context, std::span<const std::shared_ptr<Operation>> operations) -> std::optional<std::string>;

void clear_refusals(std::span<const std::shared_ptr<Operation>> operations);

// Undoes an executed operation, unless its execute failed and did nothing.
void undo_operation(App_context& context, Operation& operation);

void undo_in_reverse(App_context& context, std::span<const std::shared_ptr<Operation>> operations);

}
