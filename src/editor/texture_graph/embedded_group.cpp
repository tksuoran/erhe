#include "texture_graph/embedded_group.hpp"

#include "erhe_hash/content_hash.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <span>

namespace editor {

namespace {

using json = nlohmann::json;

[[nodiscard]] auto is_identifier(const std::string& name) -> bool
{
    if (name.empty() || (name.size() > embedded_descriptor_max_name_bytes)) {
        return false;
    }
    const auto is_alpha = [](const char c) { return ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) || (c == '_'); };
    const auto is_digit = [](const char c) { return (c >= '0') && (c <= '9'); };
    if (!is_alpha(name.front())) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [&](const char c) { return is_alpha(c) || is_digit(c); });
}

// The node type names of an asset its own descriptors do not hold, each once; the reason when the asset is no graph.
[[nodiscard]] auto asset_type_names(const json& asset, std::vector<std::string>& out_type_names) -> std::string
{
    if (!asset.is_object()) {
        return "the asset is not a JSON object";
    }
    if (!asset.contains("version") || (asset["version"] != 1)) {
        return "the asset is not a version 1 texture graph";
    }
    if (asset.contains("groups")) {
        return "the asset holds 'groups'; the groups it nests are entries of the graph's table";
    }
    std::vector<std::string> own_descriptors;
    if (asset.contains("descriptors")) {
        if (!asset["descriptors"].is_array()) {
            return "the asset's 'descriptors' is not an array";
        }
        for (const json& entry : asset["descriptors"]) {
            if (entry.is_object() && entry.contains("name") && entry["name"].is_string()) {
                own_descriptors.push_back(entry["name"].get<std::string>());
            }
        }
    }
    if (!asset.contains("nodes") || !asset["nodes"].is_array()) {
        return "the asset has no 'nodes' array";
    }
    if (asset.contains("links") && !asset["links"].is_array()) {
        return "the asset's 'links' is not an array";
    }
    for (const json& node : asset["nodes"]) {
        if (!node.is_object() || !node.contains("type") || !node["type"].is_string()) {
            return "a node of the asset has no type";
        }
        std::string type_name = node["type"].get<std::string>();
        if (
            (std::find(own_descriptors.begin(), own_descriptors.end(), type_name) == own_descriptors.end()) &&
            (std::find(out_type_names.begin(), out_type_names.end(), type_name) == out_type_names.end())
        ) {
            out_type_names.push_back(std::move(type_name));
        }
    }
    return {};
}

[[nodiscard]] auto entry_depth(const Embedded_group& group, std::map<const Embedded_group*, std::size_t>& depths) -> std::size_t
{
    const std::map<const Embedded_group*, std::size_t>::const_iterator i = depths.find(&group);
    if (i != depths.end()) {
        return i->second;
    }
    std::size_t depth = 1;
    for (const std::shared_ptr<const Embedded_group>& nested : group.groups) {
        depth = std::max(depth, 1 + entry_depth(*nested, depths));
    }
    depths[&group] = depth;
    return depth;
}

enum class Visit_state : unsigned int
{
    unvisited   = 0,
    in_progress = 1,
    done        = 2
};

class Pending_entry
{
public:
    std::string                           name;
    const json*                           asset{nullptr};
    std::vector<std::string>              type_names;
    Visit_state                           state{Visit_state::unvisited};
    std::shared_ptr<const Embedded_group> built;
};

class Entry_builder
{
public:
    Entry_builder(
        std::vector<Pending_entry>&       pending,
        const Embedded_group_table&       table,
        const Embedded_descriptor_table&  descriptors
    )
        : m_pending    {pending}
        , m_table      {table}
        , m_descriptors{descriptors}
    {
        for (std::size_t i = 0, end = m_pending.size(); i < end; ++i) {
            m_index[m_pending[i].name] = i;
        }
    }

    [[nodiscard]] auto build(const std::size_t index) -> std::string
    {
        Pending_entry& entry = m_pending[index];
        if (entry.state == Visit_state::done) {
            return {};
        }
        if (entry.state == Visit_state::in_progress) {
            std::string chain;
            for (const std::string& name : m_chain) {
                chain += name;
                chain += " -> ";
            }
            chain += entry.name;
            return fmt::format("embedded group '{}' contains itself ({})", entry.name, chain);
        }
        // Refused before descending, so the recursion stays within the nesting limit.
        if (m_chain.size() >= texture_group_max_depth) {
            return fmt::format("embedded group '{}' nests groups deeper than {}", m_chain.front(), texture_group_max_depth);
        }
        entry.state = Visit_state::in_progress;
        m_chain.push_back(entry.name);
        Embedded_group group{.name = entry.name, .asset = *entry.asset, .groups = {}, .descriptors = {}};
        std::size_t depth = 1;
        for (const std::string& type_name : entry.type_names) {
            if (const std::map<std::string, std::size_t>::const_iterator i = m_index.find(type_name); i != m_index.end()) {
                std::string refusal = build(i->second);
                if (!refusal.empty()) {
                    return refusal;
                }
                const std::shared_ptr<const Embedded_group>& nested = m_pending[i->second].built;
                group.groups.push_back(nested);
                depth = std::max(depth, 1 + entry_depth(*nested, m_depths));
            } else if (const std::shared_ptr<const Embedded_group> held = m_table.find(type_name); held) {
                group.groups.push_back(held);
                depth = std::max(depth, 1 + entry_depth(*held, m_depths));
            } else if (const std::shared_ptr<const Embedded_descriptor> descriptor = m_descriptors.find(type_name); descriptor) {
                group.descriptors.push_back(descriptor);
            }
        }
        if (depth > texture_group_max_depth) {
            return fmt::format("embedded group '{}' nests groups deeper than {}", entry.name, texture_group_max_depth);
        }
        m_chain.pop_back();
        entry.built = std::make_shared<const Embedded_group>(std::move(group));
        entry.state = Visit_state::done;
        return {};
    }

private:
    std::vector<Pending_entry>&                    m_pending;
    const Embedded_group_table&                    m_table;
    const Embedded_descriptor_table&               m_descriptors;
    std::map<std::string, std::size_t>             m_index;
    std::map<const Embedded_group*, std::size_t>   m_depths;
    std::vector<std::string>                       m_chain;
};

} // namespace

auto make_embedded_group_name(const json& asset) -> std::string
{
    const std::string text = asset.dump();
    const std::string hash = erhe::hash::Xxh3_128_hasher::hash(std::as_bytes(std::span{text.data(), text.size()})).to_hex();
    return "mm_group_" + hash.substr(0, 16);
}

auto embedded_group_json(const Embedded_group& group) -> json
{
    return json{{"name", group.name}, {"asset", group.asset}};
}

void collect_embedded_group_closure(const std::shared_ptr<const Embedded_group>& group, std::vector<std::shared_ptr<const Embedded_group>>& out)
{
    if (std::find(out.begin(), out.end(), group) != out.end()) {
        return;
    }
    out.push_back(group);
    for (const std::shared_ptr<const Embedded_group>& nested : group->groups) {
        collect_embedded_group_closure(nested, out);
    }
}

auto Embedded_group_table::find(const std::string_view name) const -> std::shared_ptr<const Embedded_group>
{
    for (const std::shared_ptr<const Embedded_group>& entry : m_entries) {
        if (entry->name == name) {
            return entry;
        }
    }
    return {};
}

auto Embedded_group_table::add(const std::shared_ptr<const Embedded_group>& group, std::string& out_refusal) -> std::shared_ptr<const Embedded_group>
{
    const std::shared_ptr<const Embedded_group> held = find(group->name);
    if (!held) {
        m_entries.push_back(group);
        return group;
    }
    if (held->asset == group->asset) {
        return held;
    }
    out_refusal = fmt::format("embedded group '{}' differs from the one of that name the graph holds", group->name);
    return {};
}

auto Embedded_group_table::read_json(const json& groups, const Embedded_descriptor_table& descriptors) -> std::string
{
    if (!groups.is_array()) {
        return "'groups' is not an array";
    }
    if (groups.size() > embedded_group_max_count) {
        return fmt::format("'groups' holds {} entries, over the limit of {}", groups.size(), embedded_group_max_count);
    }
    // The array's order is kept, so a graph writes back the entries it read.
    std::vector<Pending_entry>          pending;
    std::vector<std::string>            order;
    for (const json& entry : groups) {
        if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string()) {
            return "a 'groups' entry has no name";
        }
        const std::string name = entry["name"].get<std::string>();
        if (!is_identifier(name)) {
            return fmt::format("embedded group name '{}' is no identifier of at most {} bytes", name, embedded_descriptor_max_name_bytes);
        }
        if (descriptors.find(name)) {
            return fmt::format("embedded group '{}' takes the name of a descriptor of the graph", name);
        }
        if (!entry.contains("asset")) {
            return fmt::format("embedded group '{}' has no asset", name);
        }
        const json& asset = entry["asset"];
        std::vector<std::string> type_names;
        if (std::string reason = asset_type_names(asset, type_names); !reason.empty()) {
            return fmt::format("embedded group '{}': {}", name, reason);
        }
        if (std::find(order.begin(), order.end(), name) != order.end()) {
            const std::vector<Pending_entry>::const_iterator same = std::find_if(
                pending.begin(), pending.end(), [&name](const Pending_entry& other) { return other.name == name; }
            );
            if ((same != pending.end()) && (*same->asset != asset)) {
                return fmt::format("embedded group '{}' appears twice with different assets", name);
            }
            if (const std::shared_ptr<const Embedded_group> held = find(name); held && (held->asset != asset)) {
                return fmt::format("embedded group '{}' differs from the one of that name the graph holds", name);
            }
            continue;
        }
        order.push_back(name);
        if (const std::shared_ptr<const Embedded_group> held = find(name); held) {
            if (held->asset != asset) {
                return fmt::format("embedded group '{}' differs from the one of that name the graph holds", name);
            }
            continue; // the held entry serves
        }
        pending.push_back(Pending_entry{.name = name, .asset = &asset, .type_names = std::move(type_names), .state = Visit_state::unvisited, .built = {}});
    }

    Entry_builder builder{pending, *this, descriptors};
    for (std::size_t i = 0, end = pending.size(); i < end; ++i) {
        if (std::string refusal = builder.build(i); !refusal.empty()) {
            return refusal;
        }
    }
    for (const std::string& name : order) {
        const std::vector<Pending_entry>::const_iterator built = std::find_if(
            pending.begin(), pending.end(), [&name](const Pending_entry& entry) { return entry.name == name; }
        );
        if (built != pending.end()) {
            m_entries.push_back(built->built);
        }
    }
    return {};
}

namespace {

constexpr std::size_t c_count_cap = texture_graph_max_instantiated_nodes + 1;

[[nodiscard]] auto saturating_add(const std::size_t lhs, const std::size_t rhs) -> std::size_t
{
    return std::min(c_count_cap, lhs + std::min(rhs, c_count_cap));
}

// The nodes one instance of an entry builds, its nested instances included.
[[nodiscard]] auto entry_node_count(const Embedded_group& group, std::map<const Embedded_group*, std::size_t>& counts) -> std::size_t
{
    const std::map<const Embedded_group*, std::size_t>::const_iterator known = counts.find(&group);
    if (known != counts.end()) {
        return known->second;
    }
    std::size_t count = 0;
    for (const json& node : group.asset.value("nodes", json::array())) {
        count = saturating_add(count, 1);
        const std::string type_name = (node.is_object() && node.contains("type") && node["type"].is_string()) ? node["type"].get<std::string>() : std::string{};
        for (const std::shared_ptr<const Embedded_group>& nested : group.groups) {
            if (nested->name == type_name) {
                count = saturating_add(count, entry_node_count(*nested, counts)); // depth is bounded by texture_group_max_depth
                break;
            }
        }
    }
    counts[&group] = count;
    return count;
}

} // namespace

auto count_instantiated_nodes(const std::vector<std::string>& type_names, const Embedded_group_table& groups) -> std::size_t
{
    std::map<const Embedded_group*, std::size_t> counts;
    std::size_t count = 0;
    for (const std::string& type_name : type_names) {
        count = saturating_add(count, 1);
        if (const std::shared_ptr<const Embedded_group> group = groups.find(type_name); group) {
            count = saturating_add(count, entry_node_count(*group, counts));
        }
    }
    return count;
}

auto node_type_names(const json& graph) -> std::vector<std::string>
{
    std::vector<std::string> names;
    if (!graph.is_object() || !graph.contains("nodes") || !graph["nodes"].is_array()) {
        return names;
    }
    for (const json& node : graph["nodes"]) {
        names.push_back((node.is_object() && node.contains("type") && node["type"].is_string()) ? node["type"].get<std::string>() : std::string{});
    }
    return names;
}

auto Embedded_group_table::get_entries() const -> const std::vector<std::shared_ptr<const Embedded_group>>&
{
    return m_entries;
}

auto make_embedded_group_entry(
    const Embedded_group_table&            table,
    const json&                            asset,
    const Embedded_descriptor_table&       descriptors,
    std::shared_ptr<const Embedded_group>& out_entry
) -> std::string
{
    out_entry.reset();
    const std::string name = make_embedded_group_name(asset);
    Embedded_group_table scratch = table;
    if (std::string refusal = scratch.read_json(json::array({json{{"name", name}, {"asset", asset}}}), descriptors); !refusal.empty()) {
        return refusal;
    }
    out_entry = scratch.find(name);
    return {};
}

namespace {

class Entry_replacer
{
public:
    Entry_replacer(const std::shared_ptr<const Embedded_group>& before, const std::shared_ptr<const Embedded_group>& after)
    {
        m_rebuilt[before.get()] = after;
    }

    // The entry itself when nothing it nests was replaced; depth is bounded by texture_group_max_depth.
    [[nodiscard]] auto rebuild(const std::shared_ptr<const Embedded_group>& entry) -> std::shared_ptr<const Embedded_group>
    {
        const std::map<const Embedded_group*, std::shared_ptr<const Embedded_group>>::const_iterator known = m_rebuilt.find(entry.get());
        if (known != m_rebuilt.end()) {
            return known->second;
        }
        std::vector<std::shared_ptr<const Embedded_group>> groups;
        json asset   = entry->asset;
        bool changed = false;
        for (const std::shared_ptr<const Embedded_group>& nested : entry->groups) {
            std::shared_ptr<const Embedded_group> rebuilt = rebuild(nested);
            if (rebuilt != nested) {
                changed = true;
                for (json& node : asset["nodes"]) {
                    if (node.is_object() && node.contains("type") && (node["type"] == nested->name)) {
                        node["type"] = rebuilt->name;
                    }
                }
            }
            groups.push_back(std::move(rebuilt));
        }
        std::shared_ptr<const Embedded_group> result = entry;
        if (changed) {
            std::string name = make_embedded_group_name(asset);
            result = std::make_shared<const Embedded_group>(
                Embedded_group{.name = std::move(name), .asset = std::move(asset), .groups = std::move(groups), .descriptors = entry->descriptors}
            );
        }
        m_rebuilt[entry.get()] = result;
        return result;
    }

    void collect(const Embedded_group_table& table, std::vector<Embedded_group_replacement>& out) const
    {
        for (const std::shared_ptr<const Embedded_group>& entry : table.get_entries()) {
            const std::map<const Embedded_group*, std::shared_ptr<const Embedded_group>>::const_iterator i = m_rebuilt.find(entry.get());
            if ((i != m_rebuilt.end()) && (i->second != entry)) {
                out.push_back(Embedded_group_replacement{.before = entry, .after = i->second});
            }
        }
    }

private:
    std::map<const Embedded_group*, std::shared_ptr<const Embedded_group>> m_rebuilt;
};

} // namespace

auto replace_embedded_group(
    const Embedded_group_table&                  table,
    const std::shared_ptr<const Embedded_group>& before,
    const std::shared_ptr<const Embedded_group>& after,
    const Embedded_descriptor_table&             descriptors,
    Embedded_group_table&                        out_table,
    std::vector<Embedded_group_replacement>&     out_replacements
) -> std::string
{
    out_table = Embedded_group_table{};
    out_replacements.clear();
    Entry_replacer replacer{before, after};
    std::string refusal;
    for (const std::shared_ptr<const Embedded_group>& entry : table.get_entries()) {
        const std::shared_ptr<const Embedded_group> rebuilt = replacer.rebuild(entry);
        if ((rebuilt != entry) && descriptors.find(rebuilt->name)) {
            return fmt::format("embedded group '{}' would take the name of a descriptor of the graph", rebuilt->name);
        }
        if (!out_table.add(rebuilt, refusal)) {
            return refusal;
        }
    }
    // An entry no longer in the table (no live node used it at a paste) still gets its replacement.
    if (!out_table.find(after->name) && !out_table.add(after, refusal)) {
        return refusal;
    }
    replacer.collect(table, out_replacements);
    const std::vector<std::shared_ptr<const Embedded_group>>& entries = table.get_entries();
    if (std::find(entries.begin(), entries.end(), before) == entries.end()) {
        out_replacements.push_back(Embedded_group_replacement{.before = before, .after = after});
    }
    return {};
}

auto read_embedded_tables(
    const json&                root,
    const Embedded_group*      embedded_asset,
    Embedded_descriptor_table& out_descriptors,
    Embedded_group_table&      out_groups
) -> std::string
{
    out_descriptors = Embedded_descriptor_table{};
    out_groups      = Embedded_group_table{};
    if (!root.is_object()) {
        return {}; // the graph load names the error
    }
    if (root.contains("descriptors")) {
        if (std::string refusal = out_descriptors.read_json(root["descriptors"]); !refusal.empty()) {
            return refusal;
        }
    }
    if (embedded_asset != nullptr) {
        if (root.contains("groups")) {
            return fmt::format("embedded group '{}' holds 'groups'; the groups it nests are entries of the graph's table", embedded_asset->name);
        }
        // The asset's own descriptors win over the graph's of the same name, which its nodes then do not name.
        std::string refusal;
        for (const std::shared_ptr<const Embedded_descriptor>& descriptor : embedded_asset->descriptors) {
            if (!out_descriptors.find(descriptor->name) && !out_descriptors.add(descriptor, refusal)) {
                return refusal;
            }
        }
        for (const std::shared_ptr<const Embedded_group>& nested : embedded_asset->groups) {
            if (!out_groups.add(nested, refusal)) {
                return refusal;
            }
        }
        return {};
    }
    if (root.contains("groups")) {
        return out_groups.read_json(root["groups"], out_descriptors);
    }
    return {};
}

} // namespace editor
