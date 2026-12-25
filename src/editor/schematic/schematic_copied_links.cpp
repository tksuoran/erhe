#include "schematic/schematic_copied_links.hpp"
#include "app_context.hpp"
#include "scene/scene_root.hpp"
#include "schematic/scene_schematic.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_item/hierarchy.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <unordered_map>
#include <utility>

namespace editor {

namespace {

using Copy_map = std::unordered_map<const erhe::scene::Node*, std::shared_ptr<erhe::scene::Node>>;

template <typename Visit>
void for_each_copied_node(const std::shared_ptr<erhe::Hierarchy>& source, const std::shared_ptr<erhe::Hierarchy>& copy, const Visit& visit)
{
    const std::shared_ptr<erhe::scene::Node> source_node = std::dynamic_pointer_cast<erhe::scene::Node>(source);
    const std::shared_ptr<erhe::scene::Node> copy_node   = std::dynamic_pointer_cast<erhe::scene::Node>(copy);
    if (source_node && copy_node) {
        visit(source_node, copy_node);
    }
    const std::vector<std::shared_ptr<erhe::Hierarchy>>& source_children = source->get_children();
    const std::vector<std::shared_ptr<erhe::Hierarchy>>& copy_children   = copy  ->get_children();
    for (std::size_t i = 0, end = std::min(source_children.size(), copy_children.size()); i < end; ++i) {
        for_each_copied_node(source_children[i], copy_children[i], visit);
    }
}

[[nodiscard]] auto make_copy_map(const std::span<const Hierarchy_copy> copies) -> Copy_map
{
    Copy_map map;
    for (const Hierarchy_copy& entry : copies) {
        for_each_copied_node(
            entry.source, entry.copy,
            [&map](const std::shared_ptr<erhe::scene::Node>& source, const std::shared_ptr<erhe::scene::Node>& copy) { map.emplace(source.get(), copy); }
        );
    }
    return map;
}

class Copied_links_operation : public Operation
{
public:
    explicit Copied_links_operation(std::vector<Schematic_copied_link>&& links)
        : m_links{std::move(links)}
    {
        set_description(fmt::format("[{}] Schematic links of copies", get_serial()));
    }

    // Implements Operation
    void execute(App_context& context) override
    {
        if (!m_links.empty()) {
            record(context);
            m_links.clear();
        }
        if (std::optional<std::string> refusal = execute_unless_refused(context, m_operations); refusal.has_value()) {
            set_refused(std::move(refusal.value()));
        }
    }
    void undo(App_context& context) override
    {
        undo_in_reverse(context, m_operations);
    }
    void clear_refusal() override
    {
        Operation::clear_refusal();
        clear_refusals(m_operations);
    }

private:
    void record(App_context& context)
    {
        // Scene items are hosted by their Scene_root.
        Scene_root* const scene_root = static_cast<Scene_root*>(m_links.front().sink->get_item_host());
        if (scene_root == nullptr) {
            return;
        }
        Scene_schematic& schematic = scene_root->get_schematic(context);
        schematic.update();
        const std::shared_ptr<Scene_schematic> shared = std::dynamic_pointer_cast<Scene_schematic>(schematic.shared_from_this());
        for (const Schematic_copied_link& link : m_links) {
            const std::shared_ptr<Geometry_graph_node> sink   = schematic.follow_piece(link.sink);
            const std::shared_ptr<Geometry_graph_node> source = link.source_piece ? schematic.follow_piece(link.source_piece) : link.source_node.lock();
            if (!sink || !source || (!link.source_piece && (source->get_owner() != shared))) {
                continue;
            }
            erhe::graph::Pin* const source_pin = resolve_graph_pin_record(source->get_output_pins(), link.source_pin);
            erhe::graph::Pin* const sink_pin   = resolve_graph_pin_record(sink  ->get_input_pins (), link.sink_pin);
            if ((source_pin != nullptr) && (sink_pin != nullptr)) {
                m_operations.push_back(
                    std::make_shared<Schematic_link_insert_remove_operation>(schematic, shared, source_pin, sink_pin, Schematic_link_insert_remove_operation::Mode::insert)
                );
            }
        }
    }

    std::vector<Schematic_copied_link>      m_links; // until the first execute
    std::vector<std::shared_ptr<Operation>> m_operations;
};

} // anonymous namespace

auto find_copied_links(const std::span<const Hierarchy_copy> copies) -> std::vector<Schematic_copied_link>
{
    const Copy_map                     map = make_copy_map(copies);
    std::vector<Schematic_copied_link> links;
    const auto add_links = [&map, &links](const std::shared_ptr<erhe::scene::Node>& source, const std::shared_ptr<erhe::scene::Node>& copy) {
        // Scene items are hosted by their Scene_root.
        const Scene_root* const                     scene_root = static_cast<const Scene_root*>(source->get_item_host());
        Scene_schematic* const                      schematic  = (scene_root != nullptr) ? scene_root->find_schematic() : nullptr;
        const std::shared_ptr<Schematic_piece_node> piece      = (schematic != nullptr) ? schematic->find_piece_node(*source) : std::shared_ptr<Schematic_piece_node>{};
        if (!piece) {
            return;
        }
        for (const erhe::graph::Pin& pin : piece->get_input_pins()) {
            for (const erhe::graph::Link* const link : pin.get_links()) {
                const std::shared_ptr<Geometry_graph_node>  source_node  = std::static_pointer_cast<Geometry_graph_node>(link->get_source()->get_owner_node()->node_from_this());
                const std::shared_ptr<Schematic_piece_node> source_piece = std::dynamic_pointer_cast<Schematic_piece_node>(source_node);
                const std::shared_ptr<erhe::scene::Node>    driver       = source_piece ? source_piece->get_referenced_scene_node() : std::shared_ptr<erhe::scene::Node>{};
                const auto                                  copied       = map.find(driver.get());
                links.push_back(
                    Schematic_copied_link{
                        .sink         = copy,
                        .source_piece = (copied != map.end()) ? copied->second : std::shared_ptr<erhe::scene::Node>{},
                        .source_node  = source_node,
                        .source_pin   = make_graph_pin_record(*link->get_source()),
                        .sink_pin     = make_graph_pin_record(pin)
                    }
                );
            }
        }
    };
    for (const Hierarchy_copy& entry : copies) {
        for_each_copied_node(entry.source, entry.copy, add_links);
    }
    return links;
}

auto remap_copied_links(const std::span<const Schematic_copied_link> links, const std::span<const Hierarchy_copy> copies) -> std::vector<Schematic_copied_link>
{
    const Copy_map                     map = make_copy_map(copies);
    std::vector<Schematic_copied_link> remapped;
    for (const Schematic_copied_link& link : links) {
        const auto sink   = map.find(link.sink.get());
        const auto source = map.find(link.source_piece.get());
        if (sink != map.end()) {
            Schematic_copied_link& entry = remapped.emplace_back(link);
            entry.sink         = sink->second;
            entry.source_piece = (source != map.end()) ? source->second : std::shared_ptr<erhe::scene::Node>{};
        }
    }
    return remapped;
}

auto make_copied_links_operation(std::vector<Schematic_copied_link>&& links) -> std::shared_ptr<Operation>
{
    return links.empty() ? std::shared_ptr<Operation>{} : std::make_shared<Copied_links_operation>(std::move(links));
}

} // namespace editor
