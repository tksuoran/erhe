#include "schematic/schematic_connections.hpp"
#include "schematic/schematic_piece_node.hpp"

#include "erhe_item/item_host.hpp"
#include "erhe_scene/node.hpp"

#include <algorithm>
#include <iterator>
#include <tuple>
#include <utility>

namespace editor {

namespace {

void erase_entry(std::unordered_multimap<std::string, std::size_t>& map, const std::string& key, const std::size_t value)
{
    const auto [first, last] = map.equal_range(key);
    const auto i = std::find_if(first, last, [value](const auto& entry) { return entry.second == value; });
    if (i != last) {
        map.erase(i);
    }
}

// id: scene node | 32 bit hash of the connector | side | 1
constexpr unsigned int c_node_shift = 34;
static_assert(sizeof(std::uintptr_t) >= 8);

[[nodiscard]] auto hash_name(const std::string_view name) -> std::uint32_t // FNV-1a
{
    std::uint32_t hash = 2166136261u;
    for (const char c : name) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
    }
    return hash;
}

[[nodiscard]] auto make_id(const std::size_t scene_node_id, const std::string_view connector, const std::uintptr_t side) -> std::uintptr_t
{
    return (static_cast<std::uintptr_t>(scene_node_id) << c_node_shift) | (static_cast<std::uintptr_t>(hash_name(connector)) << 2u) | (side << 1u) | 1u;
}

template <typename T>
void sort_unique(std::vector<T>& values)
{
    std::ranges::sort(values);
    values.erase(std::ranges::unique(values).begin(), values.end());
}

} // anonymous namespace

auto make_connector_pin_id(const std::size_t scene_node_id, const std::string_view connector, const Schematic_side side) -> std::uintptr_t
{
    return make_id(scene_node_id, connector, static_cast<std::uintptr_t>(side));
}

auto make_connector_link_id(const std::size_t owner_id, const std::string_view connector) -> std::uintptr_t
{
    return make_id(owner_id, connector, 0);
}

auto is_connector_id(const std::uintptr_t id) -> bool
{
    return (id & 1u) != 0;
}

auto get_connector_scene_node_id(const std::uintptr_t id) -> std::size_t
{
    return static_cast<std::size_t>(id >> c_node_shift);
}

auto get_surface_pin_name(const Schematic_connection_role role) -> std::string_view
{
    return (role == Schematic_connection_role::owner) ? "\x01rests on" : "\x01" "carries"; // no connector name has a control character
}

auto get_pin_name(const Schematic_connection_end& end) -> std::string_view
{
    return (end.kind == Schematic_connection_kind::surface) ? get_surface_pin_name(end.role) : std::string_view{end.connector};
}

auto operator==(const Schematic_connection_end& lhs, const Schematic_connection_end& rhs) -> bool
{
    const auto tie = [](const Schematic_connection_end& end) {
        return std::tie(end.kind, end.state, end.role, end.connector, end.other_connector, end.other_id, end.reason);
    };
    return tie(lhs) == tie(rhs);
}

auto Schematic_connections::get_owners() const -> const std::unordered_map<std::size_t, Owner>&
{
    return m_owners;
}

auto Schematic_connections::find_owner(const std::size_t node_id) const -> const Owner*
{
    const auto i = m_owners.find(node_id);
    return (i != m_owners.end()) ? &i->second : nullptr;
}

auto Schematic_connections::find_uid(const std::string_view uid) const -> Kit_uid_lookup
{
    const auto [first, last] = m_ids_by_uid.equal_range(std::string{uid});
    Kit_uid_lookup lookup;
    if (first != last) {
        lookup.node  = m_nodes.at(first->second).node.lock();
        lookup.count = static_cast<std::size_t>(std::distance(first, last));
    }
    return lookup;
}

void Schematic_connections::drop_records(const std::size_t owner_id, std::vector<std::size_t>& out_node_ids)
{
    const auto i = m_owners.find(owner_id);
    if (i == m_owners.end()) {
        return;
    }
    for (const Schematic_connection& record : i->second.records) {
        erase_entry(m_owners_by_target, record.target_uid, owner_id);
        out_node_ids.push_back(record.target_id);
    }
    m_owners.erase(i);
}

void Schematic_connections::apply(
    const ISchematic_piece_services&                   services,
    const erhe::Item_host&                             host,
    const std::span<const Schematic_connection_change> changes,
    std::vector<std::size_t>&                          out_node_ids
)
{
    out_node_ids.clear();
    m_changed_uids.clear();
    m_read_ids.clear();
    for (const Schematic_connection_change& change : changes) {
        const std::shared_ptr<erhe::scene::Node> node        = change.node.lock();
        const bool                               is_in_scene = node && (node->get_item_host() == &host);
        const auto                               known       = m_nodes.find(change.node_id);
        out_node_ids.push_back(change.node_id);
        if (known != m_nodes.end()) {
            m_changed_uids.push_back(known->second.uid);
            if (!is_in_scene || (known->second.uid != node->get_gltf_uid())) {
                erase_entry(m_ids_by_uid, known->second.uid, change.node_id);
                m_nodes.erase(known);
                drop_records(change.node_id, out_node_ids);
            }
        }
        if (is_in_scene) {
            if (m_nodes.try_emplace(change.node_id, Scene_node{.node = node, .uid = node->get_gltf_uid()}).second) {
                m_ids_by_uid.emplace(node->get_gltf_uid(), change.node_id);
                m_changed_uids.push_back(node->get_gltf_uid());
            }
            m_read_ids.push_back(change.node_id);
        }
    }
    // A record depends on both of its nodes, and on their uids naming no other node.
    sort_unique(m_changed_uids);
    for (const std::string& uid : m_changed_uids) {
        for (const auto* const ids : {&m_ids_by_uid, &m_owners_by_target}) {
            const auto [first, last] = ids->equal_range(uid);
            std::transform(first, last, std::back_inserter(m_read_ids), [](const auto& entry) { return entry.second; });
        }
    }
    sort_unique(m_read_ids);
    const Kit_uid_finder find = [this](const std::string_view uid) { return find_uid(uid); };
    for (const std::size_t owner_id : m_read_ids) {
        drop_records(owner_id, out_node_ids);
        const Scene_node&                        scene_node = m_nodes.at(owner_id);
        const std::shared_ptr<erhe::scene::Node> node       = scene_node.node.lock();
        if (!node) {
            continue; // its removal is in a later change
        }
        std::vector<Schematic_connection> records;
        services.read_connections(*node, find, records);
        if (records.empty()) {
            continue;
        }
        out_node_ids.push_back(owner_id);
        for (Schematic_connection& record : records) {
            const bool             is_surface = record.kind == Schematic_connection_kind::surface;
            const std::string_view owner_pin  = is_surface ? get_surface_pin_name(Schematic_connection_role::owner)  : std::string_view{record.connector};
            const std::string_view target_pin = is_surface ? get_surface_pin_name(Schematic_connection_role::target) : std::string_view{record.target_connector};
            record.link_id = make_connector_link_id(owner_id, owner_pin);
            for (const Schematic_side side : {Schematic_side::left, Schematic_side::right}) {
                record.owner_pin_ids [static_cast<std::size_t>(side)] = make_connector_pin_id(owner_id,         owner_pin,  side);
                record.target_pin_ids[static_cast<std::size_t>(side)] = make_connector_pin_id(record.target_id, target_pin, side);
            }
            m_owners_by_target.emplace(record.target_uid, owner_id);
            out_node_ids.push_back(record.target_id);
        }
        m_owners.emplace(owner_id, Owner{.node = node, .uid = scene_node.uid, .records = std::move(records)});
    }
    sort_unique(out_node_ids);
}

void Schematic_connections::get_ends(const std::size_t node_id, std::vector<Schematic_connection_end>& out) const
{
    out.clear();
    if (const Owner* const owner = find_owner(node_id); owner != nullptr) {
        for (const Schematic_connection& record : owner->records) {
            out.push_back(
                Schematic_connection_end{
                    .kind            = record.kind,
                    .state           = record.state,
                    .role            = Schematic_connection_role::owner,
                    .connector       = record.connector,
                    .other_connector = record.target_connector,
                    .other           = record.target,
                    .other_id        = record.target_id,
                    .reason          = record.reason
                }
            );
        }
    }
    if (const auto node = m_nodes.find(node_id); node != m_nodes.end()) {
        const auto [first, last] = m_owners_by_target.equal_range(node->second.uid);
        std::vector<std::size_t> owner_ids; // an owner is there once per record
        std::transform(first, last, std::back_inserter(owner_ids), [](const auto& entry) { return entry.second; });
        sort_unique(owner_ids);
        for (const std::size_t owner_id : owner_ids) {
            const Owner& owner = m_owners.at(owner_id);
            for (const Schematic_connection& record : owner.records) {
                if (record.target_id != node_id) {
                    continue;
                }
                out.push_back(
                    Schematic_connection_end{
                        .kind            = record.kind,
                        .state           = record.state,
                        .role            = Schematic_connection_role::target,
                        .connector       = record.target_connector,
                        .other_connector = record.connector,
                        .other           = owner.node,
                        .other_id        = owner_id,
                        .reason          = record.reason
                    }
                );
            }
        }
    }
    std::ranges::stable_sort(out, [](const Schematic_connection_end& lhs, const Schematic_connection_end& rhs) {
        const auto key = [](const Schematic_connection_end& end) {
            return std::tuple{end.kind, (end.kind == Schematic_connection_kind::surface) ? end.role : Schematic_connection_role::owner, std::string_view{end.connector}};
        };
        return key(lhs) < key(rhs);
    });
}

} // namespace editor
