#include "items.hpp"
#include "app_context.hpp"
#include "editor_log.hpp"
#include "operations/mesh_operation.hpp"
#include "operations/operation_stack.hpp"
#include "renderers/lightmap_report.hpp"
#include "scene/scene_root.hpp"
#include "tools/mesh_component_selection.hpp"
#include "transform/transform_tool.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/scoped_worker_context.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_task/task.hpp"

#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <deque>
#include <exception>
#include <unordered_map>

namespace editor {

// Maps item ID -> pending async task handle. Main thread only.
// Item IDs are monotonically increasing (never reused), so stale
// entries for destroyed items are harmless and get purged here.
//
// Completed entries MUST be purged deterministically (once per frame via
// update_item_async_tasks), not just opportunistically on the next
// submission: a retained tf::AsyncTask handle keeps the underlying task node
// alive, and taskflow destroys the task lambda - and so its captures (scene
// root, mesh node items) - only when the last handle is released, not at
// completion. A handle left here past its task's completion would pin a
// closed scene's content indefinitely (the load/import raytrace kickoff
// captures the Scene_root).
namespace {

class Item_task
{
public:
    tf::AsyncTask                  task;
    std::weak_ptr<erhe::Item_base> item;
    // The task, or one it is chained after, makes an operation.
    bool                           makes_operation{false};
};

std::unordered_map<std::size_t, Item_task> s_item_tasks;

// A mesh operation that waits until the earlier ones of its items have applied:
// started sooner, it would read the mesh without their results and replace them.
class Waiting_request
{
public:
    std::shared_ptr<Scene_root>                                 scene_root;
    std::vector<std::shared_ptr<erhe::Item_base>>               items;
    std::function<void(Mesh_operation_parameters&& parameters)> op;
};

std::deque<Waiting_request> s_waiting_requests; // main thread only, in request order

void purge_completed_tasks()
{
    std::erase_if(s_item_tasks, [](const auto& entry) {
        return entry.second.task.empty() || entry.second.task.is_done();
    });
}

[[nodiscard]] auto uses_geometry(const erhe::Item_base* const item, const erhe::geometry::Geometry& geometry) -> bool
{
    const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(item);
    return (mesh != nullptr) && std::any_of(
        mesh->get_primitives().begin(), mesh->get_primitives().end(),
        [&geometry](const erhe::scene::Mesh_primitive& entry) {
            return entry.primitive && entry.primitive->render_shape && (entry.primitive->render_shape->get_geometry_const().get() == &geometry);
        }
    );
}

// The worker reads the committed state: a held edit of what it reads ends here, before the scene lock, which a cancel takes.
void cancel_component_edit_on(App_context& context, const std::vector<std::shared_ptr<erhe::Item_base>>& items)
{
    if (context.transform_tool == nullptr) {
        return;
    }
    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(item);
        if (!mesh) {
            continue;
        }
        // By index: a cancel gives the mesh its start primitives back.
        for (std::size_t i = 0; i < mesh->get_primitives().size(); ++i) {
            const std::shared_ptr<erhe::primitive::Primitive>& primitive = mesh->get_primitives()[i].primitive;
            const std::shared_ptr<erhe::geometry::Geometry>    geometry  = (primitive && primitive->render_shape) ? primitive->render_shape->get_geometry_const() : nullptr;
            if (geometry) {
                context.transform_tool->cancel_component_edit_on(*mesh, *geometry);
            }
        }
    }
}

[[nodiscard]] auto has_common_item(
    const std::vector<std::shared_ptr<erhe::Item_base>>& lhs,
    const std::vector<std::shared_ptr<erhe::Item_base>>& rhs
) -> bool
{
    return std::any_of(
        lhs.begin(), lhs.end(),
        [&rhs](const std::shared_ptr<erhe::Item_base>& item) {
            return std::find(rhs.begin(), rhs.end(), item) != rhs.end();
        }
    );
}

// Whether an operation made earlier for one of the items has not applied yet, requests
// before s_waiting_requests[request_index] included.
[[nodiscard]] auto has_earlier_operation(
    App_context&                                         context,
    const std::vector<std::shared_ptr<erhe::Item_base>>& items,
    const std::size_t                                    request_index
) -> bool
{
    for (std::size_t i = 0; i < request_index; ++i) {
        if (has_common_item(s_waiting_requests[i].items, items)) {
            return true;
        }
    }
    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        const auto it = s_item_tasks.find(item->get_id());
        if ((it != s_item_tasks.end()) && it->second.makes_operation && !it->second.task.empty() && !it->second.task.is_done()) {
            return true;
        }
    }
    // After the tasks: a task queues its operation before it is done.
    return (context.operation_stack != nullptr) && ((context.operation_stack->get_queued_count() + context.operation_stack->get_held_count()) > 0);
}

void start_item_task(
    App_context&                                                context,
    const std::shared_ptr<Scene_root>&                          scene_root,
    const std::vector<std::shared_ptr<erhe::Item_base>>&        input_items,
    std::function<void(Mesh_operation_parameters&& parameters)> op,
    bool                                                        op_builds_gpu_meshes
);

} // anonymous namespace

auto has_pending_mesh_operation(const erhe::geometry::Geometry& geometry) -> bool
{
    for (const Waiting_request& request : s_waiting_requests) {
        if (std::any_of(request.items.begin(), request.items.end(), [&geometry](const std::shared_ptr<erhe::Item_base>& item) { return uses_geometry(item.get(), geometry); })) {
            return true;
        }
    }
    return std::any_of(s_item_tasks.begin(), s_item_tasks.end(), [&geometry](const auto& entry) {
        const Item_task& item_task = entry.second;
        return item_task.makes_operation && !item_task.task.empty() && !item_task.task.is_done() && uses_geometry(item_task.item.lock().get(), geometry);
    });
}

void update_item_async_tasks(App_context& context)
{
    purge_completed_tasks();

    for (std::size_t i = 0; i < s_waiting_requests.size();) {
        if (has_earlier_operation(context, s_waiting_requests[i].items, i)) {
            ++i;
            continue;
        }
        const Waiting_request request = std::move(s_waiting_requests[i]);
        s_waiting_requests.erase(s_waiting_requests.begin() + static_cast<std::ptrdiff_t>(i));
        --context.pending_async_ops;
        if (!request.scene_root->is_closed()) {
            start_item_task(context, request.scene_root, request.items, request.op, true);
        }
    }
}

void snapshot_component_selection(
    const App_context&                                                                                             context,
    std::unordered_map<const erhe::geometry::Geometry*, std::set<GEO::index_t>>&                                  selected_facets,
    std::unordered_map<const erhe::geometry::Geometry*, erhe::geometry::operation::Geometry_component_selection>& component_selection
)
{
    selected_facets.clear();
    component_selection.clear();
    if (context.mesh_component_selection != nullptr) {
        const Mesh_component_mode mode = context.mesh_component_selection->get_mode();
        if (is_topology_edit_mode(mode)) {
            for (const Mesh_component_entry& entry : context.mesh_component_selection->get_entries()) {
                if (!context.mesh_component_selection->is_live(entry)) {
                    continue;
                }
                const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
                if (!geometry) {
                    continue;
                }
                switch (mode) {
                    case Mesh_component_mode::face: {
                        if (entry.facets.empty()) {
                            continue;
                        }
                        selected_facets[geometry.get()]            = entry.facets;
                        component_selection[geometry.get()].facets = entry.facets;
                        break;
                    }
                    case Mesh_component_mode::vertex: {
                        if (entry.vertices.empty()) {
                            continue;
                        }
                        component_selection[geometry.get()].vertices = entry.vertices;
                        break;
                    }
                    case Mesh_component_mode::edge: {
                        if (entry.edges.empty()) {
                            continue;
                        }
                        component_selection[geometry.get()].edges = entry.edges;
                        break;
                    }
                    default: {
                        break;
                    }
                }
            }
        }
    }
}

void async_for_nodes_with_mesh(
    App_context&                                                context,
    const std::vector<std::shared_ptr<erhe::Item_base>>&        input_items,
    std::function<void(Mesh_operation_parameters&& parameters)> op,
    const bool                                                  op_builds_gpu_meshes
)
{
    // A result computed now would land after the play's end (an op that makes no mesh finalizes derived data).
    if (op_builds_gpu_meshes && context.operation_stack->refuse_during_play("Mesh operation")) {
        return;
    }
    purge_completed_tasks();

    // Locate the item host from the first mesh-carrying content node. A
    // leading non-scene item (e.g. a selected material, whose host is null)
    // must not abort the whole operation. Callers pass a single scene's
    // items (the active scene's selection bucket), so one host covers all
    // qualifying nodes; the VERIFY below documents that invariant.
    erhe::Item_host* item_host = nullptr;
    for (const std::shared_ptr<erhe::Item_base>& item : input_items) {
        if (!erhe::utility::test_bit_set(item->get_flag_bits(), erhe::Item_flags::content)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!node || !erhe::scene::get_mesh(node.get())) {
            continue;
        }
        item_host = item->get_item_host();
        break;
    }
    if (item_host == nullptr) {
        return;
    }
    // Held by the task, so the scene and the host pointers its op reads outlive it; the op's own
    // locked sections check that the scene is still open (Scene_task_lock).
    const std::shared_ptr<Scene_root> scene_root = std::dynamic_pointer_cast<Scene_root>(static_cast<Scene_root*>(item_host)->shared_from_this());
    ERHE_VERIFY(scene_root);

    std::vector<std::shared_ptr<erhe::Item_base>> items;
    for (const std::shared_ptr<erhe::Item_base>& item : input_items) {
        if (!erhe::utility::test_bit_set(item->get_flag_bits(), erhe::Item_flags::content)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!node || !erhe::scene::get_mesh(node.get())) {
            continue;
        }
        // Callers pass a single scene's items (the active scene's selection bucket).
        ERHE_VERIFY(item->get_item_host() == item_host);
        items.push_back(item);
    }

    if (op_builds_gpu_meshes && has_earlier_operation(context, items, s_waiting_requests.size())) {
        ++context.pending_async_ops;
        s_waiting_requests.push_back(Waiting_request{.scene_root = scene_root, .items = std::move(items), .op = std::move(op)});
        return;
    }
    start_item_task(context, scene_root, items, std::move(op), op_builds_gpu_meshes);
}

namespace {

void start_item_task(
    App_context&                                                context,
    const std::shared_ptr<Scene_root>&                          scene_root,
    const std::vector<std::shared_ptr<erhe::Item_base>>&        input_items,
    std::function<void(Mesh_operation_parameters&& parameters)> op,
    const bool                                                  op_builds_gpu_meshes
)
{
    if (op_builds_gpu_meshes) {
        cancel_component_edit_on(context, input_items);
    }
    std::unique_lock<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{scene_root->item_host_mutex};

    // Gather the items with their pending tasks as dependencies. An item that
    // left the scene while the request waited is dropped.
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    std::vector<tf::AsyncTask>                    item_tasks;
    bool                                          makes_operation = op_builds_gpu_meshes;
    for (const std::shared_ptr<erhe::Item_base>& item : input_items) {
        if (item->get_item_host() != static_cast<erhe::Item_host*>(scene_root.get())) {
            continue;
        }
        items.push_back(item);
        const auto it = s_item_tasks.find(item->get_id());
        if ((it != s_item_tasks.end()) && !it->second.task.empty()) {
            item_tasks.push_back(it->second.task);
            makes_operation = makes_operation || it->second.makes_operation;
        }
    }

    if (items.empty()) {
        return;
    }

    // Snapshot the per-Geometry component selection while the scene lock is held on
    // the main thread. The Mesh_component_selection store is mutated on the main
    // thread, so it must not be read from the async worker; the snapshots are
    // captured by value into the worker lambda below. Both are keyed by Geometry
    // identity, matching the lookups in Mesh_operation::make_entries, and only live
    // entries contribute. selected_facets (face mode only) drives a selection-aware
    // operation's topology restriction; component_selection carries the selected
    // components of the active mode so the operation can remap them onto its result.
    std::unordered_map<const erhe::geometry::Geometry*, std::set<GEO::index_t>> selected_facets;
    std::unordered_map<const erhe::geometry::Geometry*, erhe::geometry::operation::Geometry_component_selection> component_selection;
    snapshot_component_selection(context, selected_facets, component_selection);

    ++context.pending_async_ops;
    auto run_operation =
        [&context, op, op_builds_gpu_meshes, scene_root, items, selected_facets = std::move(selected_facets), component_selection = std::move(component_selection)]()
        {
            ++context.running_async_ops;
            // Geometry operations call into Geogram, whose assertion mechanism
            // throws by default (GEO::ASSERT_THROW). An exception escaping this
            // worker task would call std::terminate (process abort + a modal
            // "abort() has been called" dialog that hangs headless runs) and
            // leak the async counters. Catch at the task boundary: log the
            // failure (Geogram puts the assertion text in what()) and let the
            // counters settle so the operation simply does not happen.
            try {
                Mesh_operation_parameters parameters{
                    .context = context,
                    .build_info{
                        .primitive_types = {
                            .fill_triangles  = true,
                            .fill_triangles_expanded = true,
                            .edge_lines      = true,
                            .corner_points   = true,
                            .centroid_points = true
                        },
                        .buffer_info     = context.mesh_memory->make_primitive_buffer_info()
                    }
                };

                parameters.items               = items;
                parameters.selected_facets     = selected_facets;
                parameters.component_selection = component_selection;
                if (op_builds_gpu_meshes) {
                    // The op builds renderable meshes: on GL a worker needs
                    // a share context for the GPU buffer allocations. No-op
                    // on the main thread (the inline fallback below) and on
                    // other backends.
                    const erhe::graphics::Scoped_worker_context worker_context{*context.graphics_device};
                    op(std::move(parameters));
                } else {
                    op(std::move(parameters));
                }
            } catch (const std::exception& e) {
                log_operations->error("Async mesh operation failed: {}", e.what());
                // Last-ditch surface for the Lightmap window: UV unwrap is
                // the dominant user of this path and its per-mesh handling
                // (Make_atlas_operation) already reported and rethrew.
                if (context.lightmap_report != nullptr) {
                    context.lightmap_report->add_error(Lightmap_report::Stage::uv_unwrap, "async mesh operation", e.what());
                }
            } catch (...) {
                log_operations->error("Async mesh operation failed: unknown exception");
                if (context.lightmap_report != nullptr) {
                    context.lightmap_report->add_error(Lightmap_report::Stage::uv_unwrap, "async mesh operation", "unknown exception");
                }
            }
            --context.running_async_ops;
            --context.pending_async_ops;
        };

    const bool run_inline =
        op_builds_gpu_meshes &&
        (context.graphics_device != nullptr) &&
        !context.graphics_device->supports_worker_contexts();
    if (run_inline) {
        // No worker contexts (GL, headless / null window): a worker may not
        // build GPU meshes, so run the op synchronously on the calling
        // (main) thread - the pre-async behavior for a user-triggered edit.
        // Release the scene lock first: the operation locks item_host_mutex
        // itself. No task is registered, so this path does not chain
        // against in-flight async tasks for the same items.
        scene_lock.unlock();
        run_operation();
        return;
    }

    tf::AsyncTask task = erhe::task::spawn_dependent(*context.foreground_executor, std::move(run_operation), item_tasks.begin(), item_tasks.end());

    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        s_item_tasks.insert_or_assign(item->get_id(), Item_task{.task = task, .item = item, .makes_operation = makes_operation});
    }
}

} // anonymous namespace

Item_async_task_guard::Item_async_task_guard() = default;

void Item_async_task_guard::clear() noexcept
{
    s_waiting_requests.clear();
    s_item_tasks.clear();
}

Item_async_task_guard::~Item_async_task_guard() noexcept
{
    s_waiting_requests.clear();
    s_item_tasks.clear();
}

}
