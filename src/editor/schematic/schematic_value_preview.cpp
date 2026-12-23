#include "schematic/schematic_value_preview.hpp"
#include "app_context.hpp"
#include "app_scenes.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_services.hpp"
#include "level/level_kits.hpp"
#include "scene/scene_root.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_drive_operation.hpp"
#include "schematic/schematic_driver.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <functional>
#include <utility>

namespace editor {

namespace {

// The schematic of a node in a registered scene; null when either has gone.
[[nodiscard]] auto get_schematic(App_context& context, const Geometry_graph_node& node) -> std::shared_ptr<Scene_schematic>
{
    const std::shared_ptr<Scene_schematic> schematic = std::dynamic_pointer_cast<Scene_schematic>(node.get_owner());
    return (schematic && context.app_scenes->is_host_registered(schematic->get_item_host())) ? schematic : std::shared_ptr<Scene_schematic>{};
}

// A step changes meshes and makes brushes, which waits for the next frame's prepare phase while windows are drawn.
void run_outside_windows(App_context& context, std::function<void()>&& function)
{
    if (context.imgui_windows->is_iterating()) {
        context.imgui_windows->queue(std::move(function));
    } else {
        function();
    }
}

} // anonymous namespace

Schematic_value_preview::Schematic_value_preview(App_context& context)
    : m_context{context}
{
}

void Schematic_value_preview::step(const std::shared_ptr<Geometry_graph_node>& node)
{
    run_outside_windows(
        m_context,
        [&context = m_context, node]() {
            const std::shared_ptr<Scene_schematic> schematic = get_schematic(context, *node);
            if (!schematic || !node->is_parameter_gesture_live() || !schematic->has_links()) {
                return;
            }
            context.level_kits->show_value_step(
                Kit_value_drag{
                    .scene_root = static_cast<Scene_root*>(schematic->get_item_host()), // Scene items are hosted by their Scene_root.
                    .source     = node,
                    .is_lost    = [node]() { return node->take_lost_widget(); },
                    .on_cancel  = [node, schematic]() {
                        node->take_back_parameters();
                        Schematic_driver{*schematic}.forget_accepted_values();
                    }
                },
                std::make_shared<Schematic_drive_operation>(schematic, Schematic_drive_part::value_step)
            );
        }
    );
}

void Schematic_value_preview::end(const std::shared_ptr<Geometry_graph_node>& node)
{
    run_outside_windows(
        m_context,
        [&context = m_context, node, parameters = node->get_committed_parameters()]() {
            context.level_kits->take_back_value_drag(*node);
            const std::shared_ptr<Scene_schematic> schematic = get_schematic(context, *node);
            if (schematic && (node->dump_parameters() == parameters)) { // else an entry follows, which takes the accepted values
                Schematic_driver{*schematic}.forget_accepted_values();
            }
        }
    );
}

void Schematic_value_preview::commit(const std::shared_ptr<Geometry_graph_node>& node, std::string&& before_parameters, std::string&& after_parameters)
{
    run_outside_windows(
        m_context,
        [&context = m_context, node, before = std::move(before_parameters), after = std::move(after_parameters)]() mutable {
            context.level_kits->take_back_value_drag(*node);
            const std::shared_ptr<Scene_schematic> schematic = get_schematic(context, *node);
            if (!schematic) {
                return;
            }
            static_cast<void>(context.geometry_graph_services->record_applied(node->make_parameter_operation(std::move(before), std::move(after))));
            Schematic_driver{*schematic}.forget_accepted_values(); // the entry has taken them
        }
    );
}

} // namespace editor
