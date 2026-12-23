#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_handle_nodes.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "graph_editor/graph_serialization.hpp"
#include "level/kit_piece.hpp"
#include "level/kit_replace.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_host.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>
#include <optional>
#include <utility>

namespace editor {

namespace {

constexpr float c_canvas_units_per_meter = 120.0f; // a 2 m piece beside another leaves room for a node
constexpr float c_height_shift           = 0.25f;  // to the right and up per height, so that pieces above each other show

[[nodiscard]] auto milliseconds_since(const std::chrono::steady_clock::time_point begin) -> double
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
}

} // anonymous namespace

auto get_schematic_kind() -> const Geometry_graph_kind&
{
    static constexpr Geometry_graph_kind s_kind{
        .name   = "schematic",
        .offers = [](const std::string_view type_name) {
            constexpr std::array types{
                std::string_view{"float"},   std::string_view{"integer"},      std::string_view{"vector"}, std::string_view{"components"},    std::string_view{"bool"},
                std::string_view{"math"},    std::string_view{"expression"},   std::string_view{"compare"},      std::string_view{"random"},     std::string_view{"frame"}, c_handle_distance_type_name, c_handle_angle_type_name, c_handle_point_type_name,
                std::string_view{"switch_float"}, std::string_view{"switch_int"}, std::string_view{"switch_vec3"}
            };
            return std::ranges::find(types, type_name) != types.end();
        }
    };
    return s_kind;
}

Scene_schematic::Scene_schematic(App_context& context, std::unique_ptr<ISchematic_piece_services> services, Schematic_shown_system& shown_system)
    : Graph_asset   {"Schematic"}
    , m_context     {context}
    , m_services    {std::move(services)}
    , m_shown_system{&shown_system}
{
    if (context.app_message_bus != nullptr) {
        // Each step of a parameter preview shows values the record does not have, and its end takes them back.
        m_mesh_geometry_changed_subscription = context.app_message_bus->mesh_geometry_changed.subscribe(
            [this](Mesh_geometry_changed_message& message) {
                if ((m_shown_system != nullptr) && message.mesh && m_pieces.contains(message.mesh->get_id())) {
                    m_shown_system->note_values_changed(*message.mesh);
                }
            }
        );
    }
}

Scene_schematic::~Scene_schematic() noexcept
{
    for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
        m_graph.unregister_node(node.get());
    }
}

auto Scene_schematic::make_parameter_operation(
    const std::shared_ptr<Geometry_graph_node>& node,
    std::string&&                               before_parameters,
    std::string&&                               after_parameters
) -> std::shared_ptr<Operation>
{
    return std::make_shared<Schematic_parameter_operation>(node, std::move(before_parameters), std::move(after_parameters));
}

void Scene_schematic::detach()
{
    m_shown_system = nullptr;
    set_item_host(nullptr);
}

auto Scene_schematic::update() -> bool
{
    if (m_shown_system == nullptr) {
        return false;
    }
    m_shown_system->take_changes(m_changes);
    const bool has_loaded  = std::exchange(m_has_loaded, false);
    const bool has_changes = !m_changes.empty() || has_loaded;
    if (has_changes) {
        const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
        erhe::scene::Scene_host* const host = dynamic_cast<erhe::scene::Scene_host*>(get_item_host());
        ERHE_VERIFY(host != nullptr);
        erhe::scene::Scene* const scene = host->get_hosted_scene();
        ERHE_VERIFY(scene != nullptr);
        // A new piece node takes its place from the world transform, which a node just placed has not got yet.
        if (has_loaded || std::ranges::any_of(m_changes, [this](const Schematic_node_change& change) { return !m_pieces.contains(change.node_id); })) {
            scene->update_node_transforms();
        }
        {
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{host->item_host_mutex};
            for (const Schematic_node_change& change : m_changes) {
                apply_change(change);
            }
            if (has_loaded && !m_loaded_pieces.empty()) {
                find_loaded_pieces(*scene);
            }
        }
        drop_gone_pieces();
        restore_parked_links();
        for (const Schematic_node_change& change : m_changes) {
            if (const auto i = m_pieces.find(change.node_id); i != m_pieces.end()) {
                leave_if_unused(*i->second);
            }
        }
        m_statistics.change_count = m_changes.size();
        m_statistics.apply_ms     = milliseconds_since(begin);
    }
    find_anchors();
    if (!m_dirty_nodes.empty()) {
        const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
        evaluate();
        m_statistics.evaluate_ms = milliseconds_since(begin);
    }
    return has_changes;
}

void Scene_schematic::update_connections()
{
    if (m_shown_system == nullptr) {
        return;
    }
    m_shown_system->take_connection_changes(m_connection_changes);
    const bool reads_scene = !std::exchange(m_has_read_connections, true);
    if (m_connection_changes.empty() && m_new_pieces.empty() && !reads_scene) {
        return;
    }
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    erhe::scene::Scene_host* const host = dynamic_cast<erhe::scene::Scene_host*>(get_item_host());
    ERHE_VERIFY(host != nullptr);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{host->item_host_mutex};
    if (reads_scene) {
        m_connection_changes.clear();
        host->get_hosted_scene()->for_each_node([this](const Scene_node& node) -> bool {
            m_connection_changes.push_back(Schematic_connection_change{.node_id = node->get_id(), .node = node});
            return true;
        });
    }
    m_connections.apply(*m_services, *host, m_connection_changes, m_connection_node_ids);
    m_connection_node_ids.insert(m_connection_node_ids.end(), m_new_pieces.begin(), m_new_pieces.end());
    m_new_pieces.clear();
    for (const std::size_t node_id : m_connection_node_ids) {
        if (const auto i = m_pieces.find(node_id); i != m_pieces.end()) {
            m_connections.get_ends(node_id, m_connection_ends);
            i->second->set_connection_ends(m_connection_ends);
        }
    }
    m_statistics.connection_change_count = m_connection_changes.size();
    m_statistics.connections_ms          = milliseconds_since(begin);
}

auto Scene_schematic::get_connections() const -> const Schematic_connections&
{
    return m_connections;
}

auto Scene_schematic::find_canvas_piece(const std::size_t scene_node_id) const -> const Schematic_piece_node*
{
    const auto i = m_pieces.find(scene_node_id);
    return ((i != m_pieces.end()) && !i->second->is_dormant() && !i->second->is_hidden()) ? i->second.get() : nullptr; // show_piece() put it in the graph
}

void Scene_schematic::evaluate()
{
    // Depth first from the dirty nodes along the links: a node is in m_order after everything that depends on it.
    m_order  .clear();
    m_visits .clear();
    m_visited.clear();
    for (Geometry_graph_node* const node : m_dirty_nodes) {
        m_visits.emplace_back(node, false);
    }
    m_dirty_nodes.clear();
    while (!m_visits.empty()) {
        const auto [node, is_done] = m_visits.back();
        m_visits.pop_back();
        if (is_done) {
            m_order.push_back(node);
            continue;
        }
        if (!m_visited.insert(node).second) {
            continue;
        }
        m_visits.emplace_back(node, true);
        for (const erhe::graph::Pin& pin : node->get_output_pins()) {
            for (const erhe::graph::Link* const link : pin.get_links()) {
                m_visits.emplace_back(static_cast<Geometry_graph_node*>(link->get_sink()->get_owner_node()), false);
            }
        }
    }
    for (auto i = m_order.rbegin(), end = m_order.rend(); i != end; ++i) {
        Geometry_graph_node& node = **i;
        const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
        node.evaluate(m_graph);
        node.set_evaluate_ms(milliseconds_since(begin));
        node.mark_evaluated();
        node.clear_dirty();
        const Piece piece = std::dynamic_pointer_cast<Schematic_piece_node>(node.node_from_this());
        if (piece && piece->has_input_link()) {
            m_drive_state.evaluated.push_back(piece);
        }
    }
}

auto Scene_schematic::get_drive_state() -> Drive_state&
{
    return m_drive_state;
}

auto Scene_schematic::has_links() -> bool
{
    return !m_graph.get_links().empty() || !m_parked_links.empty();
}

auto Scene_schematic::get_handles() const -> const std::vector<std::shared_ptr<Schematic_handle_node>>&
{
    return m_handles;
}

void Scene_schematic::find_anchors()
{
    if (m_handles.empty()) {
        m_shown_system->set_awaits_nodes(false); // the last handle may have gone while it waited
        return;
    }
    m_shown_system->take_awaited_nodes(m_new_nodes, m_gone_uids);
    if (m_dirty_nodes.empty() && m_new_nodes.empty() && m_gone_uids.empty()) {
        return; // a node with another anchor uid is dirty
    }
    bool reads_scene = false;
    m_anchorless.clear();
    for (const std::shared_ptr<Schematic_handle_node>& handle : m_handles) {
        if (handle->is_anchor_missing()) {
            m_anchorless.push_back(handle);
            for (const std::string& uid : m_gone_uids) {
                handle->note_gone_uid(uid);
            }
            reads_scene = handle->take_search_request() || reads_scene;
        }
    }
    if (m_anchorless.empty()) {
        m_shown_system->set_awaits_nodes(false);
        return;
    }
    const auto offer = [this](const Scene_node& node) -> bool {
        if (node->get_item_host() == get_item_host()) { // a new one may be gone already
            for (const std::shared_ptr<Schematic_handle_node>& handle : m_anchorless) {
                handle->offer_anchor(node);
            }
        }
        return true;
    };
    if (reads_scene) {
        dynamic_cast<erhe::scene::Scene_host*>(get_item_host())->get_hosted_scene()->for_each_node(offer);
    } else {
        std::ranges::for_each(m_new_nodes, offer);
    }
    m_new_nodes.clear();
    m_shown_system->set_awaits_nodes(std::ranges::any_of(m_anchorless, [](const auto& handle) { return handle->is_anchor_missing(); }));
    m_anchorless.clear();
}

auto Scene_schematic::get_update_statistics() const -> const Update_statistics&
{
    return m_statistics;
}

void Scene_schematic::apply_change(const Schematic_node_change& change)
{
    const Scene_node         node     = change.node.lock();
    const Schematic_presence presence = node ? change.presence : Schematic_presence::absent;
    const auto               i        = m_pieces.find(change.node_id);
    if ((presence == Schematic_presence::shown) || ((presence == Schematic_presence::hidden) && (i != m_pieces.end()))) {
        Piece piece = (i != m_pieces.end()) ? i->second : take_loaded_piece(node->get_gltf_uid());
        if (!piece) {
            piece = make_piece();
        }
        if (i == m_pieces.end()) {
            m_pieces.emplace(change.node_id, piece);
        }
        piece->set_visibility((presence == Schematic_presence::shown) ? Schematic_visibility::shown : Schematic_visibility::hidden);
        show_piece(piece, node);
        return;
    }
    if (i == m_pieces.end()) {
        return;
    }
    remove_from_index(*i->second);
    i->second->set_state(Schematic_piece_state::absent);
    m_absent.push_back(change.node_id);
    m_shown_system->follow(change.node_id); // it may return hidden
}

void Scene_schematic::show_piece(const Piece& piece, const Scene_node& node)
{
    const bool was_in_scene = piece->get_state() != Schematic_piece_state::absent;
    piece->set_scene_node(node);
    if (!piece->has_canvas_position()) {
        // The canvas starts as a plan of the level.
        const glm::vec4 position = node->position_in_world();
        piece->set_canvas_position(
            (position.x + (c_height_shift * position.y)) * c_canvas_units_per_meter,
            (position.z - (c_height_shift * position.y)) * c_canvas_units_per_meter
        );
        piece->note_layout_built();
    }
    if (!piece->is_hidden() && !is_in_graph(*piece)) {
        insert_node(*this, piece);
    }
    if (!was_in_scene) {
        piece->set_state(Schematic_piece_state::active);
        add_to_index(*piece);
        m_new_pieces.push_back(node->get_id());
    }
    refresh_piece(piece, *node);
}

void Scene_schematic::refresh_piece(const Piece& piece, const erhe::scene::Node& node)
{
    const std::optional<Kit_piece_data> record  = read_kit_piece(node);
    const std::string                   problem = record.has_value() ? m_services->read_shown_values(node, m_values) : std::string{};
    const Kit_shape_definition* const   shape   = (record.has_value() && problem.empty()) ? m_values.get_shape() : nullptr;
    if (!piece->has_pins_of(shape)) {
        park_links(*piece); // those to a parameter of the same name and type come back
        disconnect_links(*piece);
        piece->make_pins(shape);
        piece->mark_dirty();
    }
    const std::string shape_id = record.has_value() ? record.value().shape : std::string{};
    piece->set_record(shape_id, (shape != nullptr) ? shape->display_name : shape_id, problem);
    if (shape != nullptr) {
        piece->set_values(m_values);
    }
    piece->mark_rows_dirty();
}

auto Scene_schematic::make_piece() -> Piece
{
    Piece piece = std::make_shared<Schematic_piece_node>(*m_services);
    piece->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    return piece;
}

auto Scene_schematic::follow_piece(const Scene_node& node) -> Piece
{
    if (const auto i = m_pieces.find(node->get_id()); i != m_pieces.end()) {
        return i->second;
    }
    if (!carries_kit_piece(*node) || (node->get_item_host() != get_item_host())) {
        return {};
    }
    const Piece piece = make_piece();
    m_pieces.emplace(node->get_id(), piece);
    m_shown_system->follow(node->get_id());
    piece->set_visibility(Schematic_visibility::hidden);
    show_piece(piece, node);
    return piece;
}

auto Scene_schematic::describe_waiting_links() const -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const Graph_link_record<Geometry_graph_node>& record : m_parked_links) {
        texts.push_back(fmt::format("{}.{} -> {}.{}", record.source_node->get_title(), record.source_pin.name, record.sink_node->get_title(), record.sink_pin.name));
    }
    return texts;
}

auto Scene_schematic::take_loaded_piece(const std::string& uid) -> Piece
{
    const auto i = m_loaded_pieces.find(uid);
    if (i == m_loaded_pieces.end()) {
        return {};
    }
    Piece piece = std::move(i->second);
    m_loaded_pieces.erase(i);
    return piece;
}

void Scene_schematic::find_loaded_pieces(erhe::scene::Scene& scene)
{
    scene.for_each_node(
        [this](const Scene_node& node) -> bool {
            if (const Piece piece = take_loaded_piece(node->get_gltf_uid()); piece) {
                m_pieces.emplace(node->get_id(), piece);
                m_shown_system->follow(node->get_id());
                piece->set_visibility(Schematic_visibility::hidden);
                show_piece(piece, node);
            }
            return !m_loaded_pieces.empty();
        }
    );
}

auto Scene_schematic::enter_graph(Geometry_graph_node& node) -> bool
{
    if (is_in_graph(node)) {
        return true;
    }
    const Schematic_piece_node* const        piece      = dynamic_cast<const Schematic_piece_node*>(&node);
    const std::shared_ptr<erhe::scene::Node> scene_node = (piece != nullptr) ? piece->get_referenced_scene_node() : Scene_node{};
    const auto                               i          = scene_node ? m_pieces.find(scene_node->get_id()) : m_pieces.end();
    if ((i == m_pieces.end()) || (i->second.get() != piece)) {
        return false;
    }
    insert_node(*this, i->second);
    return true;
}

void Scene_schematic::leave_if_unused(erhe::graph::Node& node)
{
    const Piece piece = std::dynamic_pointer_cast<Schematic_piece_node>(node.node_from_this());
    if (piece && piece->is_hidden() && is_in_graph(*piece) && !piece->has_link()) {
        erase_node(*this, piece);
    }
}

void Scene_schematic::add_to_index(Schematic_piece_node& piece)
{
    m_index.emplace(piece.get_uid(), &piece);
    const auto [first, last] = m_index.equal_range(piece.get_uid());
    if (std::next(first) == last) {
        return;
    }
    for (auto i = first; i != last; ++i) {
        i->second->set_state(Schematic_piece_state::ambiguous);
    }
}

void Scene_schematic::remove_from_index(Schematic_piece_node& piece)
{
    const auto [first, last] = m_index.equal_range(piece.get_uid());
    const auto i = std::find_if(first, last, [&piece](const auto& entry) { return entry.second == &piece; });
    if (i == last) {
        return;
    }
    m_index.erase(i);
    const auto [rest, rest_end] = m_index.equal_range(piece.get_uid());
    if ((rest != rest_end) && (std::next(rest) == rest_end)) {
        rest->second->set_state(Schematic_piece_state::active);
    }
}

void Scene_schematic::drop_gone_pieces()
{
    std::erase_if(
        m_absent,
        [this](const std::size_t node_id) -> bool {
            const auto i = m_pieces.find(node_id);
            if (i == m_pieces.end()) {
                return true;
            }
            const Piece piece = i->second;
            if (!piece->is_scene_node_gone()) {
                return piece->get_state() != Schematic_piece_state::absent;
            }
            if (is_in_graph(*piece)) {
                erase_node(*this, piece);
            }
            std::erase_if(
                m_parked_links,
                [&piece](const Graph_link_record<Geometry_graph_node>& record) { return (record.source_node == piece) || (record.sink_node == piece); }
            );
            m_pieces.erase(i);
            m_shown_system->unfollow(node_id);
            return true;
        }
    );
}

void Scene_schematic::park_links(Geometry_graph_node& node)
{
    for (const auto* const pins : {&node.get_input_pins(), &node.get_output_pins()}) {
        for (const erhe::graph::Pin& pin : *pins) {
            for (const erhe::graph::Link* const link : pin.get_links()) {
                m_parked_links.push_back(make_graph_link_record<Geometry_graph_node>(link->get_source(), link->get_sink()));
            }
        }
    }
}

void Scene_schematic::disconnect_links(Geometry_graph_node& node)
{
    std::vector<erhe::graph::Link*> links;
    for (const auto* const pins : {&node.get_input_pins(), &node.get_output_pins()}) {
        for (const erhe::graph::Pin& pin : *pins) {
            links.insert(links.end(), pin.get_links().begin(), pin.get_links().end());
        }
    }
    for (erhe::graph::Link* const link : links) {
        static_cast<Geometry_graph_node&>(*link->get_sink()->get_owner_node()).mark_dirty();
        m_graph.disconnect(link);
    }
}

void Scene_schematic::note_shape_changed(const std::string_view shape_id)
{
    for (const auto& [node_id, piece] : m_pieces) {
        if (piece->get_shape_id() != shape_id) {
            continue;
        }
        if (const std::shared_ptr<erhe::scene::Node> node = piece->get_referenced_scene_node(); node) {
            m_shown_system->note_values_changed(*node);
        }
    }
}

void Scene_schematic::rename_parameters(const std::string_view shape_id, const std::span<const Kit_rename> renames)
{
    const auto is_of_shape = [shape_id](const Geometry_graph_node& node) {
        const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(&node);
        return (piece != nullptr) && (piece->get_shape_id() == shape_id);
    };
    for (const auto& [node_id, piece] : m_pieces) {
        if (is_of_shape(*piece)) {
            park_links(*piece); // update() makes the pins of the new names, which these then find
            disconnect_links(*piece);
        }
    }
    for (Graph_link_record<Geometry_graph_node>& record : m_parked_links) {
        if (is_of_shape(*record.source_node)) {
            record.source_pin.name = find_name_after(renames, record.source_pin.name);
        }
        if (is_of_shape(*record.sink_node)) {
            record.sink_pin.name = find_name_after(renames, record.sink_pin.name);
        }
    }
}

void Scene_schematic::restore_parked_links()
{
    // The link parked last first: of links that close a cycle together the one made last stays.
    const auto parked = std::ranges::remove_if(
        m_parked_links.rbegin(), m_parked_links.rend(),
        [this](const Graph_link_record<Geometry_graph_node>& record) -> bool {
            erhe::graph::Pin* const source_pin = resolve_graph_pin_record(record.source_node->get_output_pins(), record.source_pin);
            erhe::graph::Pin* const sink_pin   = resolve_graph_pin_record(record.sink_node  ->get_input_pins (), record.sink_pin);
            if ((source_pin == nullptr) || (sink_pin == nullptr)) {
                return false;
            }
            // A link made meanwhile keeps the input.
            if (!sink_pin->get_links().empty()) {
                return true;
            }
            if (!enter_graph(*record.source_node) || !enter_graph(*record.sink_node)) {
                return false;
            }
            if (m_graph.would_create_cycle(source_pin, sink_pin)) {
                return false; // until the link made meanwhile goes: the undo of what parked this one finds it
            }
            if (connect_pins(*this, source_pin, sink_pin)) {
                set_graph_link_routing(source_pin, sink_pin, record.routing);
            }
            return true;
        }
    );
    m_parked_links.erase(m_parked_links.begin(), parked.begin().base());
}

auto Scene_schematic::find_driver(const erhe::scene::Node& node, const Kit_parameter& parameter) const -> const erhe::graph::Pin*
{
    const Piece piece = find_piece_node(node);
    if (!piece || piece->is_dormant()) {
        return nullptr;
    }
    if (const std::optional<std::size_t> index = piece->find_input(parameter); index.has_value()) {
        return piece->get_driver(index.value());
    }
    for (const Graph_link_record<Geometry_graph_node>& record : m_parked_links) {
        if ((record.sink_node == piece) && (record.sink_pin.name == parameter.name) && (record.sink_pin.key == get_schematic_pin_key(parameter))) {
            const erhe::graph::Pin* const source_pin = resolve_graph_pin_record(record.source_node->get_output_pins(), record.source_pin);
            return ((source_pin != nullptr) && is_schematic_source_active(*source_pin)) ? source_pin : nullptr;
        }
    }
    return nullptr;
}

auto Scene_schematic::find_piece_node(const erhe::scene::Node& node) const -> std::shared_ptr<Schematic_piece_node>
{
    const auto i = m_pieces.find(node.get_id());
    return ((i != m_pieces.end()) && is_in_graph(*i->second)) ? i->second : Piece{};
}

auto Scene_schematic::is_in_graph(const Geometry_graph_node& node) const -> bool
{
    return node.get_owner().get() == static_cast<const IGeometry_graph_owner*>(this); // erase_node() clears it
}

void Scene_schematic::insert_node(Scene_schematic&, const std::shared_ptr<Geometry_graph_node>& node)
{
    node->set_owner(std::dynamic_pointer_cast<Scene_schematic>(shared_from_this()));
    m_nodes.push_back(node);
    if (const std::shared_ptr<Schematic_handle_node> handle = std::dynamic_pointer_cast<Schematic_handle_node>(node); handle) {
        m_handles.push_back(handle);
    }
    m_graph.register_node(node.get());
    if (node->is_dirty()) { // a new node is, and told no owner
        note_dirty(*node);
    }
    node->mark_dirty();
}

void Scene_schematic::erase_node(Scene_schematic&, const std::shared_ptr<Geometry_graph_node>& node)
{
    std::vector<erhe::graph::Node*> neighbors;
    for (const erhe::graph::Pin& pin : node->get_input_pins()) {
        for (erhe::graph::Link* const link : pin.get_links()) {
            neighbors.push_back(link->get_source()->get_owner_node());
        }
    }
    for (erhe::graph::Pin& pin : node->get_output_pins()) {
        for (erhe::graph::Link* const link : pin.get_links()) {
            static_cast<Geometry_graph_node&>(*link->get_sink()->get_owner_node()).mark_dirty();
            neighbors.push_back(link->get_sink()->get_owner_node());
        }
    }
    m_graph.unregister_node(node.get());
    std::erase(m_nodes, node);
    std::erase_if(m_handles, [&node](const std::shared_ptr<Schematic_handle_node>& handle) { return handle == node; });
    node->on_removed_from_graph();
    node->set_owner({}); // an undo entry may keep the node beyond the scene
    std::erase(m_dirty_nodes, node.get());
    if (const Piece piece = std::dynamic_pointer_cast<Schematic_piece_node>(node); piece) {
        std::erase(m_drive_state.evaluated, piece);
        m_drive_state.accepted.erase(piece);
    }
    for (erhe::graph::Node* const neighbor : neighbors) {
        leave_if_unused(*neighbor);
    }
}

auto Scene_schematic::refuse_link(const erhe::graph::Pin& source_pin, const erhe::graph::Pin& sink_pin) const -> std::string
{
    const auto name = [](const erhe::graph::Pin& pin) -> std::string {
        const Graph_editor_node& node = static_cast<const Graph_editor_node&>(*pin.get_owner_node());
        return fmt::format("{}.{}", node.get_title(), pin.get_name());
    };
    if (!are_geometry_pin_keys_compatible(source_pin.get_key(), sink_pin.get_key())) {
        return fmt::format("'{}' and '{}' have other types", name(source_pin), name(sink_pin));
    }
    // From the sink's node along the links to the source's; came_by has the link that reached each node.
    std::unordered_map<const erhe::graph::Node*, const erhe::graph::Link*> came_by{{sink_pin.get_owner_node(), nullptr}};
    std::vector<const erhe::graph::Node*>                                  open{sink_pin.get_owner_node()};
    for (std::size_t i = 0; (i < open.size()) && !came_by.contains(source_pin.get_owner_node()); ++i) {
        for (const erhe::graph::Pin& pin : open[i]->get_output_pins()) {
            for (const erhe::graph::Link* const link : pin.get_links()) {
                if (came_by.emplace(link->get_sink()->get_owner_node(), link).second) {
                    open.push_back(link->get_sink()->get_owner_node());
                }
            }
        }
    }
    const auto found = came_by.find(source_pin.get_owner_node());
    if (found == came_by.end()) {
        return {};
    }
    std::string path = name(source_pin);
    for (const erhe::graph::Link* link = found->second; link != nullptr; link = came_by.at(link->get_source()->get_owner_node())) {
        path = fmt::format("{} -> {}, {}", name(*link->get_source()), name(*link->get_sink()), path);
    }
    return fmt::format("the link would close a cycle, and a node cannot depend on itself: {} -> {}", path, name(sink_pin));
}

auto Scene_schematic::connect_pins(Scene_schematic&, erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin) -> bool
{
    Geometry_graph_node& sink_node = static_cast<Geometry_graph_node&>(*sink_pin->get_owner_node());
    if (!enter_graph(static_cast<Geometry_graph_node&>(*source_pin->get_owner_node())) || !enter_graph(sink_node)) {
        log_graph_editor->warn("Schematic: no link into '{}': one of its nodes is not in the graph", sink_node.get_name());
        return false;
    }
    if (m_graph.would_create_cycle(source_pin, sink_pin)) {
        // An undo or redo brings a link back that a returned one closes a cycle with: it waits until that one goes.
        m_parked_links.push_back(make_graph_link_record<Geometry_graph_node>(source_pin, sink_pin));
        return false;
    }
    if (m_graph.connect(source_pin, sink_pin) == nullptr) {
        return false;
    }
    sink_node.mark_dirty();
    return true;
}

auto Scene_schematic::disconnect_pins(Scene_schematic&, erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin) -> bool
{
    erhe::graph::Link* const link = find_graph_link(source_pin, sink_pin);
    if (link == nullptr) {
        std::erase_if(m_parked_links, [source_pin, sink_pin](const Graph_link_record<Geometry_graph_node>& record) {
            return (resolve_graph_pin_record(record.source_node->get_output_pins(), record.source_pin) == source_pin) &&
                   (resolve_graph_pin_record(record.sink_node  ->get_input_pins (), record.sink_pin  ) == sink_pin);
        });
        return false;
    }
    m_graph.disconnect(link);
    static_cast<Geometry_graph_node&>(*sink_pin->get_owner_node()).mark_dirty();
    leave_if_unused(*source_pin->get_owner_node());
    leave_if_unused(*sink_pin  ->get_owner_node());
    return true;
}

auto Scene_schematic::get_node_position(const Geometry_graph_node& node) const -> ImVec2
{
    return ImVec2{node.get_canvas_x(), node.get_canvas_y()};
}

void Scene_schematic::set_node_position(Geometry_graph_node& node, const ImVec2& position)
{
    node.set_canvas_position(position.x, position.y);
}

auto Scene_schematic::get_nodes() const -> const std::vector<std::shared_ptr<Geometry_graph_node>>&
{
    return m_nodes;
}

void Scene_schematic::collect_saved_nodes(std::vector<std::shared_ptr<Geometry_graph_node>>& out)
{
    update();
    out.clear();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
        const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(node.get());
        if ((piece == nullptr) || (!piece->is_dormant() && (piece->has_layout_edit() || piece->has_link()))) {
            out.push_back(node);
        }
    }
}

auto Scene_schematic::write_graph() -> nlohmann::json
{
    std::vector<std::shared_ptr<Geometry_graph_node>> nodes;
    collect_saved_nodes(nodes);
    return nodes.empty() ? nlohmann::json{} : write_graph_asset_json(nodes, m_graph, Graph_json_scope::authored_with_pin_names);
}

auto Scene_schematic::make_loaded_node(const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>
{
    if (type_name == c_schematic_piece_type_name) {
        return std::make_shared<Schematic_piece_node>(*m_services);
    }
    std::string refusal;
    const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(m_context, get_schematic_kind(), type_name, refusal);
    if (!node) {
        log_graph_editor->warn("Schematic load: {}", refusal);
    }
    return node;
}

auto Scene_schematic::read_graph(const nlohmann::json& graph) -> bool
{
    ERHE_VERIFY(m_pieces.empty());
    const bool is_read = read_graph_asset_json<Scene_schematic, Geometry_graph, Geometry_graph_node>(
        *this, graph, m_context, "Schematic",
        [this](App_context&, const std::string& type_name, const nlohmann::json&) { return make_loaded_node(type_name); },
        [](Geometry_graph_node& node, const std::shared_ptr<Scene_schematic>& owner) { node.set_owner(owner); },
        Graph_unreadable_part::is_dropped
    );
    finish_load();
    return is_read;
}

void Scene_schematic::finish_load()
{
    const std::vector<std::shared_ptr<Geometry_graph_node>> nodes = m_nodes; // a copy: erase_node() changes it
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        note_dirty(*node); // it was before it had this owner
        if (const std::shared_ptr<Schematic_handle_node> handle = std::dynamic_pointer_cast<Schematic_handle_node>(node); handle) {
            m_handles.push_back(handle); // read into the graph without insert_node()
        }
        const Piece piece = std::dynamic_pointer_cast<Schematic_piece_node>(node);
        if (piece && !m_loaded_pieces.emplace(piece->get_uid(), piece).second) {
            erase_node(*this, piece);
        }
    }
    m_has_loaded = !m_loaded_pieces.empty();
}

} // namespace editor
