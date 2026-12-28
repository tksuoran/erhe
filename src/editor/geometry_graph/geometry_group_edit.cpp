#include "geometry_graph/geometry_group_edit.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "assets/asset_paths.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph_level.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "graph_editor/graph_serialization.hpp"
#include "graph_editor/json_number.hpp"
#include "level/kit_shape_edits.hpp"
#include "level/level_kits.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"
#include "windows/editor_windows.hpp"

#include "erhe_asset_store/key.hpp"
#include "erhe_file/file.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <sstream>

namespace editor {

namespace {

[[nodiscard]] auto as_group(const std::shared_ptr<Geometry_graph_node>& node) -> std::shared_ptr<Group_node>
{
    return std::dynamic_pointer_cast<Group_node>(node);
}

[[nodiscard]] auto get_shared(Group_node& group) -> std::shared_ptr<Group_node>
{
    return std::dynamic_pointer_cast<Group_node>(group.node_from_this());
}

[[nodiscard]] auto get_group_title(const Group_node& group) -> std::string
{
    return !group.get_label().empty() ? group.get_label() : group.is_entry_instance() ? group.get_factory_type_name() : group.get_path();
}

template <typename Visit>
void for_each_window(App_context& context, const Visit& visit)
{
    if (context.geometry_graph_window != nullptr) {
        visit(*context.geometry_graph_window);
    }
    if (context.editor_windows != nullptr) {
        for (const std::shared_ptr<Geometry_graph_window>& window : context.editor_windows->get_extra_geometry_graph_windows()) {
            visit(*window);
        }
    }
}

template <typename Visit>
void for_each_graph_mesh(Scene_root& scene_root, const Visit& visit)
{
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    if (library) {
        for (const std::shared_ptr<Graph_mesh>& graph_mesh : library->get_all<Graph_mesh>()) {
            visit(graph_mesh);
        }
    }
}

// The graphs of the open scenes, and those without a scene that a window shows.
template <typename Visit>
void for_each_live_graph_mesh(App_context& context, const Visit& visit)
{
    std::vector<const Graph_mesh*> shown;
    for_each_window(context, [&visit, &shown](Geometry_graph_window& window) {
        const std::shared_ptr<Graph_mesh> graph_mesh = window.get_target();
        if (graph_mesh && (graph_mesh->get_item_host() == nullptr) && (std::ranges::find(shown, graph_mesh.get()) == shown.end())) {
            shown.push_back(graph_mesh.get());
            visit(graph_mesh);
        }
    });
    if (context.level_kits != nullptr) { // one no window shows may hold edits a save refused
        context.level_kits->get_shape_edits().for_each_graph([&visit, &shown](const std::shared_ptr<Graph_mesh>& graph_mesh) {
            if (std::ranges::find(shown, graph_mesh.get()) == shown.end()) {
                visit(graph_mesh);
            }
        });
    }
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        for_each_graph_mesh(*scene_root, [&visit](const std::shared_ptr<Graph_mesh>& graph_mesh) {
            if (graph_mesh->get_item_host() != nullptr) { // another reloads when an undo brings it back
                visit(graph_mesh);
            }
        });
    }
}

[[nodiscard]] auto read_bytes(const std::string& path) -> std::optional<std::string>
{
    std::ifstream stream{find_asset_file(path), std::ios::binary};
    if (!stream) {
        return {};
    }
    std::stringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}

[[nodiscard]] auto hash_bytes(const std::string& bytes) -> erhe::asset_store::Key
{
    return erhe::asset_store::Content_hasher::hash(std::as_bytes(std::span{bytes.data(), bytes.size()}));
}

// Writes the text, whose parsed form is file, and reloads the instances but entered; returns the refusal, else empty.
[[nodiscard]] auto write_group_file(
    App_context&                                context,
    const std::string&                          path,
    const std::string&                          text,
    const std::shared_ptr<Geometry_group_file>& file,
    const Group_node* const                     entered,
    std::vector<Geometry_group_reload_result>&  out_results
) -> std::string
{
    // The key is the resolved path: the write replaces the file a symbolic link names, not the link.
    if (!erhe::file::write_file_via_temp(std::filesystem::path{make_geometry_group_file_key(path)}, text)) {
        return fmt::format("cannot write '{}'", path);
    }
    note_geometry_group_file_save(path);
    file->save_serial = get_geometry_group_save_serial();
    for_each_live_graph_mesh(context, [&](const std::shared_ptr<Graph_mesh>& graph_mesh) {
        const std::size_t first = out_results.size();
        reload_geometry_group_file_users(graph_mesh->nodes(), path, file, entered, out_results);
        for (std::size_t i = first, end = out_results.size(); i < end; ++i) {
            out_results[i].graph_mesh = graph_mesh->get_name();
        }
    });
    const std::ptrdiff_t kept_count = std::ranges::count_if(out_results, [](const Geometry_group_reload_result& result) { return !result.refusal.empty(); });
    log_graph_editor->info(
        "Saved group file '{}': {} instances reloaded, {} kept their definition", path, static_cast<std::ptrdiff_t>(out_results.size()) - kept_count, kept_count
    );
    if (context.level_kits != nullptr) {
        context.level_kits->get_shape_edits().on_group_file_saved(path);
    }
    return {};
}

using json = nlohmann::json;

[[nodiscard]] auto get_open_groups() -> std::vector<std::weak_ptr<Group_node>>&
{
    static std::vector<std::weak_ptr<Group_node>> s_open_groups;
    return s_open_groups;
}

[[nodiscard]] auto get_file_definitions() -> std::map<std::string, std::weak_ptr<Group_definitions>>&
{
    static std::map<std::string, std::weak_ptr<Group_definitions>> s_file_definitions; // by file key
    return s_file_definitions;
}

[[nodiscard]] auto get_open_instance(const Group_definition& definition) -> std::shared_ptr<Group_node>
{
    const std::shared_ptr<Group_node> group = definition.open.lock();
    return (group && group->is_open()) ? group : std::shared_ptr<Group_node>{};
}

[[nodiscard]] auto is_same_node(const Group_content_node& lhs, const Group_content_node& rhs) -> bool
{
    return (lhs.nested == rhs.nested) && ((lhs.json == rhs.json) || (*lhs.json == *rhs.json));
}

// The same, or the node has a position by now where the start had none, which the canvas gave it.
[[nodiscard]] auto is_start_node(const Group_content_node& start, const Group_content_node& node) -> bool
{
    if (is_same_node(start, node)) {
        return true;
    }
    if ((start.nested != node.nested) || start.json->contains("x") || !node.json->contains("x")) {
        return false;
    }
    json without_position = *node.json;
    without_position.erase("x");
    without_position.erase("y");
    return without_position == *start.json;
}

using Node_equality = bool (*)(const Group_content_node& lhs, const Group_content_node& rhs);

[[nodiscard]] auto has_link(const std::vector<json>& links, const json& link) -> bool
{
    return std::ranges::find(links, link) != links.end();
}

[[nodiscard]] auto is_same_link_end(const json& lhs, const json& rhs, const char* const node_name, const char* const slot_name) -> bool
{
    return (lhs[node_name] == rhs[node_name]) && (lhs[slot_name] == rhs[slot_name]);
}

using Sink_links = std::map<std::pair<std::string, std::string>, std::vector<const json*>>;

// The links of each sink pin, in the order the pin has them.
[[nodiscard]] auto get_sink_links(const std::vector<json>& links) -> Sink_links
{
    Sink_links sink_links;
    for (const json& link : links) {
        sink_links[{link["sink_node"].get<std::string>(), link["sink_slot"].dump()}].push_back(&link);
    }
    return sink_links;
}

// Pre: both have the same links. The order across pins means nothing.
[[nodiscard]] auto has_same_link_order(const std::vector<json>& lhs, const std::vector<json>& rhs) -> bool
{
    if (lhs == rhs) {
        return true;
    }
    const Sink_links rhs_sink_links = get_sink_links(rhs);
    return std::ranges::all_of(get_sink_links(lhs), [&rhs_sink_links](const Sink_links::value_type& sink) {
        return std::ranges::equal(sink.second, rhs_sink_links.at(sink.first), [](const json* const a, const json* const b) {
            return is_same_link_end(*a, *b, "source_node", "source_slot");
        });
    });
}

[[nodiscard]] auto is_equal_content(const Group_content& lhs, const Group_content& rhs, const Node_equality is_equal_node) -> bool
{
    return
        (lhs.nodes.size() == rhs.nodes.size()) && (lhs.links.size() == rhs.links.size()) &&
        ((lhs.header == rhs.header) || (*lhs.header == *rhs.header)) &&
        std::ranges::all_of(lhs.nodes, [&rhs, is_equal_node](const std::pair<const std::string, Group_content_node>& node) {
            const std::map<std::string, Group_content_node>::const_iterator other = rhs.nodes.find(node.first);
            return (other != rhs.nodes.end()) && is_equal_node(node.second, other->second);
        }) &&
        std::ranges::all_of(lhs.links, [&rhs](const json& link) { return has_link(rhs.links, link); }) && // each link of a graph is unique
        has_same_link_order(lhs.links, rhs.links);
}

// Content with the change from before to after made to it.
[[nodiscard]] auto apply_change(
    const std::shared_ptr<const Group_content>& content,
    const std::shared_ptr<const Group_content>& before,
    const std::shared_ptr<const Group_content>& after
) -> std::shared_ptr<const Group_content>
{
    if ((content == before) || is_same_content(*content, *before)) {
        return after;
    }
    // The canvas has laid out nodes since: that stays.
    Group_content result = *content;
    for (const auto& [key, node] : before->nodes) {
        if (!after->nodes.contains(key)) {
            result.nodes.erase(key);
        }
    }
    for (const auto& [key, node] : after->nodes) {
        const std::map<std::string, Group_content_node>::const_iterator old = before->nodes.find(key);
        if ((old == before->nodes.end()) || !is_same_node(old->second, node)) {
            result.nodes.insert_or_assign(key, node);
        } else if (const std::map<std::string, Group_content_node>::iterator kept = result.nodes.find(key); kept != result.nodes.end()) {
            kept->second.built = node.built; // the links that come back may need it
        }
    }
    std::erase_if(result.links, [&](const json& link) { return has_link(before->links, link) && !has_link(after->links, link); });
    for (const json& link : after->links) {
        if (!has_link(before->links, link) && !has_link(result.links, link)) {
            result.links.push_back(link);
        }
    }
    // The order of the links on a pin that takes several is part of the change.
    std::vector<json> ordered_links;
    for (const json& link : after->links) {
        if (has_link(result.links, link)) {
            ordered_links.push_back(link);
        }
    }
    for (json& link : result.links) {
        if (!has_link(after->links, link)) {
            ordered_links.push_back(std::move(link));
        }
    }
    result.links = std::move(ordered_links);
    result.order.clear();
    for (const std::vector<std::string>* const order : {&after->order, &content->order}) {
        for (const std::string& key : *order) {
            if (result.nodes.contains(key) && (std::ranges::find(result.order, key) == result.order.end())) {
                result.order.push_back(key);
            }
        }
    }
    return std::make_shared<const Group_content>(std::move(result));
}

[[nodiscard]] auto find_definition(const Group_definitions& definitions, const std::string_view entry_name) -> std::shared_ptr<Group_definition>
{
    for (const std::shared_ptr<Group_definition>& definition : definitions.definitions) {
        if (definition->entry->name == entry_name) {
            return definition;
        }
    }
    return {};
}

void name_link_ends(json& link, const std::function<const Geometry_group_interface*(std::size_t)>& get_pins, const std::vector<std::string>& keys)
{
    const auto name_end = [&](const char* const node_name, const char* const slot_name, const std::vector<Geometry_group_pin> Geometry_group_interface::* const direction) {
        const std::size_t                     index = get_json_number<std::size_t>(link[node_name]);
        const Geometry_group_interface* const pins  = get_pins(index);
        const std::size_t                     slot  = read_json_number(link, slot_name, std::size_t{0});
        if ((pins != nullptr) && (slot < (pins->*direction).size())) {
            link[slot_name] = (pins->*direction)[slot].name; // the slots move with the group's definition, the names do not
        } else {
            link[slot_name] = slot;
        }
        link[node_name] = keys.at(index);
    };
    name_end("source_node", "source_slot", &Geometry_group_interface::outputs);
    name_end("sink_node",   "sink_slot",   &Geometry_group_interface::inputs);
}

[[nodiscard]] auto make_header(json asset) -> std::shared_ptr<const json>
{
    asset.erase("nodes");
    asset.erase("links");
    asset.erase("groups");
    return std::make_shared<const json>(std::move(asset));
}

// The definition of an entry, made with those of the entries it nests when it is new.
[[nodiscard]] auto get_definition(const std::shared_ptr<Group_definitions>& definitions, const std::shared_ptr<const Embedded_group>& entry) -> std::shared_ptr<Group_definition>
{
    if (std::shared_ptr<Group_definition> known = find_definition(*definitions, entry->name); known) {
        return known;
    }
    Group_content                                                content;
    std::vector<std::shared_ptr<const Geometry_group_interface>> pins;
    content.header = make_header(entry->asset);
    for (const json& node_json : entry->asset["nodes"]) {
        const std::string  key       = std::to_string(content.order.size());
        const std::string  type_name = node_json["type"].get<std::string>();
        json               copy      = node_json;
        Group_content_node node;
        const std::vector<std::shared_ptr<const Embedded_group>>::const_iterator nested = std::ranges::find_if(
            entry->groups, [&type_name](const std::shared_ptr<const Embedded_group>& group) { return group->name == type_name; }
        );
        std::shared_ptr<Geometry_group_interface> node_pins;
        if (nested != entry->groups.end()) {
            node.nested = get_definition(definitions, *nested);
            node_pins   = std::make_shared<Geometry_group_interface>();
            static_cast<void>(read_geometry_group_interface((*nested)->asset, *node_pins)); // it loaded before
            copy.erase("type");
        } else if (((type_name == c_group_node_type) || (type_name == c_for_each_part_node_type)) && copy.contains("parameters") && copy["parameters"].contains("interface")) {
            node_pins = std::make_shared<Geometry_group_interface>();
            if (!read_saved_geometry_group_interface(copy["parameters"]["interface"], *node_pins)) {
                node_pins.reset();
            }
            node.file_pins = node_pins;
        }
        if (copy.contains("parameters") && copy["parameters"].is_object() && (node_pins != nullptr)) {
            copy["parameters"].erase("interface");
        }
        pins.push_back(node_pins);
        node.json = std::make_shared<const json>(std::move(copy));
        content.nodes.emplace(key, std::move(node));
        content.order.push_back(key);
    }
    for (json link : entry->asset.value("links", json::array())) {
        name_link_ends(link, [&pins](const std::size_t index) { return pins.at(index).get(); }, content.order);
        content.links.push_back(std::move(link));
    }
    const std::shared_ptr<Group_definition> definition = std::make_shared<Group_definition>();
    definition->owner         = definitions;
    definition->content       = std::make_shared<const Group_content>(std::move(content));
    definition->entry         = entry;
    definition->entry_content = definition->content;
    definition->made.emplace_back(definition->content, entry);
    definitions->definitions.push_back(definition);
    return definition;
}

// Visits the nodes whose groups are of the table: those of nodes and those in the open instances of entries.
template <typename Visit>
void visit_table_nodes(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, const Visit& visit)
{
    const std::vector<std::shared_ptr<Geometry_graph_node>> held_nodes = nodes; // the visit may replace subgraphs
    for (const std::shared_ptr<Geometry_graph_node>& node : held_nodes) {
        const std::shared_ptr<Group_node> group = as_group(node);
        if (!group || !group->is_entry_instance()) {
            continue;
        }
        visit(*group);
        if (group->is_open()) {
            visit_table_nodes(group->get_subgraph_nodes(), visit);
        }
    }
}

// The live nodes that name entries of the table; null when none do.
[[nodiscard]] auto get_table_nodes(const Group_definitions& definitions) -> const std::vector<std::shared_ptr<Geometry_graph_node>>*
{
    if (definitions.file) {
        const std::shared_ptr<Group_node> open = get_open_instance(*definitions.file);
        return open ? &open->get_subgraph_nodes() : nullptr;
    }
    const std::shared_ptr<Graph_mesh> graph_mesh = definitions.graph_mesh.lock();
    return graph_mesh ? &graph_mesh->nodes() : nullptr;
}

// Ties every live instance to its definition, before any definition changes.
void tie_instances(const std::shared_ptr<Group_definitions>& definitions)
{
    if (const std::vector<std::shared_ptr<Geometry_graph_node>>* const nodes = get_table_nodes(*definitions); nodes != nullptr) {
        visit_table_nodes(*nodes, [&definitions](Group_node& group) {
            if (!group.get_group_definition() && group.get_embedded_group()) {
                group.set_group_definition(get_definition(definitions, group.get_embedded_group()));
            }
        });
    }
}

// The table a level's entries are of; null: no group of the graph was entered yet.
[[nodiscard]] auto find_level_definitions(const Geometry_graph_level& level) -> std::shared_ptr<Group_definitions>
{
    const std::shared_ptr<Group_node> file_group = level.get_file_group();
    if (!file_group) {
        return level.get_graph_mesh()->get_group_definitions();
    }
    return file_group->get_group_definition() ? file_group->get_group_definition()->owner.lock() : std::shared_ptr<Group_definitions>{};
}

[[nodiscard]] auto get_definitions_of_file(App_context& context, Group_node& group, std::string& out_refusal) -> std::shared_ptr<Group_definitions>
{
    const std::shared_ptr<const Geometry_group_file> file  = group.get_definition().file;
    std::weak_ptr<Group_definitions>&                known = get_file_definitions()[make_geometry_group_file_key(group.get_path())];
    if (const std::shared_ptr<Group_definitions> definitions = known.lock(); definitions) {
        // A file that changed in between has definitions of its own; the undo entries made before keep the old ones.
        if ((definitions->hash == file->hash) || get_open_instance(*definitions->file)) {
            return definitions;
        }
    }
    const std::shared_ptr<Group_definitions> definitions = std::make_shared<Group_definitions>();
    Embedded_group_table                     table;
    if (file->root.contains("groups")) {
        out_refusal = table.read_json(file->root["groups"], get_geometry_group_lookup());
    }
    json asset = file->root;
    asset.erase("groups");
    std::shared_ptr<const Embedded_group> entry;
    if (out_refusal.empty()) {
        out_refusal = make_embedded_group_entry(table, asset, get_geometry_group_lookup(), entry);
    }
    if (!out_refusal.empty()) {
        return {};
    }
    const std::optional<std::string> bytes = read_bytes(group.get_path());
    definitions->path        = group.get_path();
    definitions->hash        = file->hash;
    definitions->start_text  = bytes.has_value() ? bytes.value() : make_geometry_group_file_text(context, file->root); // a file that is gone comes back with what the instance loaded
    definitions->start_entry = entry;
    definitions->file        = get_definition(definitions, entry);
    known = definitions;
    return definitions;
}

// Makes the entries of changed definitions, and of those that nest them.
class Entry_maker
{
public:
    // Null with the refusal when the content is no valid definition.
    auto make(const Group_definition& definition) -> std::shared_ptr<const Embedded_group>
    {
        const std::map<const Group_definition*, std::shared_ptr<const Embedded_group>>::const_iterator known = m_entries.find(&definition);
        if (known != m_entries.end()) {
            if (!known->second && refusal.empty()) {
                refusal = fmt::format("group '{}' would contain itself", get_definition_title(definition));
            }
            return known->second;
        }
        m_entries[&definition] = {}; // in progress
        std::shared_ptr<const Embedded_group> entry = make_new(definition);
        if (entry && (entry->name == definition.entry->name)) {
            entry = definition.entry; // the name is made of the content, nested names included
        }
        m_entries[&definition] = entry;
        return entry;
    }

    [[nodiscard]] static auto get_definition_title(const Group_definition& definition) -> std::string
    {
        const std::string label = definition.content->header->value("label", std::string{});
        return label.empty() ? definition.entry->name : label;
    }

    std::string refusal;

    enum class Contents : unsigned int {
        published = 0, // of the target, what it is to be published with
        live           // of what is entered, its nodes as they are now
    };
    explicit Entry_maker(const Group_definition& target, const Contents contents = Contents::published) : m_target{&target}, m_contents{contents} {}

private:
    [[nodiscard]] auto make_new(const Group_definition& definition) -> std::shared_ptr<const Embedded_group>
    {
        // One that is held stays so while another definition is published.
        const std::shared_ptr<Group_node>          open         = (m_contents == Contents::live) ? get_open_instance(definition) : std::shared_ptr<Group_node>{};
        const std::shared_ptr<const Group_content> held_content =
            open                       ? capture_geometry_group(*open, open->get_edit_content()) :
            (&definition == m_target) ? definition.content :
                                        definition.entry_content;
        const Group_content&                        content      = *held_content;
        std::vector<std::shared_ptr<const Embedded_group>> nested_entries;
        for (const std::string& key : content.order) {
            if (const std::shared_ptr<Group_definition>& nested = content.nodes.at(key).nested; nested) {
                const std::shared_ptr<const Embedded_group> entry = make(*nested);
                if (!entry) {
                    return {};
                }
                if (std::ranges::find(nested_entries, entry) == nested_entries.end()) {
                    nested_entries.push_back(entry);
                }
            }
        }
        for (const auto& [made_content, made_entry] : definition.made) {
            if (
                ((made_content == held_content) || is_equal_content(*made_content, content, is_start_node)) &&
                (made_entry->groups.size() == nested_entries.size()) &&
                std::ranges::all_of(nested_entries, [&made_entry](const std::shared_ptr<const Embedded_group>& entry) { return std::ranges::any_of(made_entry->groups, [&entry](const std::shared_ptr<const Embedded_group>& i) { return i->name == entry->name; }); })
            ) {
                return made_entry;
            }
        }
        json                                                  asset = *content.header;
        std::map<std::string, std::size_t>                    indices;
        std::map<std::string, const Geometry_group_interface*> pins;
        std::vector<std::unique_ptr<Geometry_group_interface>> nested_pins;
        asset["nodes"] = json::array();
        asset["links"] = json::array();
        for (const std::string& key : content.order) {
            const Group_content_node& node      = content.nodes.at(key);
            json                      node_json = *node.json;
            const Geometry_group_interface* node_pins = node.file_pins.get();
            if (node.nested) {
                const std::shared_ptr<const Embedded_group> entry = make(*node.nested);
                nested_pins.push_back(std::make_unique<Geometry_group_interface>());
                refusal = read_geometry_group_interface(entry->asset, *nested_pins.back());
                if (!refusal.empty()) {
                    return {};
                }
                node_pins         = nested_pins.back().get();
                node_json["type"] = entry->name;
            }
            if (node_pins != nullptr) {
                node_json["parameters"]["interface"] = geometry_group_interface_json(*node_pins);
                pins[key] = node_pins;
            }
            indices[key] = asset["nodes"].size();
            asset["nodes"].push_back(std::move(node_json));
        }
        for (json link : content.links) {
            if (
                !take_end(link, "source_node", "source_slot", &Geometry_group_interface::outputs, indices, pins) ||
                !take_end(link, "sink_node",   "sink_slot",   &Geometry_group_interface::inputs,  indices, pins)
            ) {
                refusal = fmt::format("group '{}' {}", get_definition_title(definition), refusal);
                return {};
            }
            asset["links"].push_back(std::move(link));
        }
        Geometry_group_interface own_pins;
        refusal = read_geometry_group_interface(asset, own_pins);
        Embedded_group_table                  table;
        std::shared_ptr<const Embedded_group> entry;
        for (const std::shared_ptr<const Embedded_group>& nested : nested_entries) {
            if (refusal.empty()) {
                static_cast<void>(table.add(nested, refusal));
            }
        }
        if (refusal.empty()) {
            refusal = make_embedded_group_entry(table, asset, get_geometry_group_lookup(), entry);
        }
        return refusal.empty() ? entry : std::shared_ptr<const Embedded_group>{};
    }

    [[nodiscard]] auto take_end(
        json&                                                               link,
        const char* const                                                   node_name,
        const char* const                                                   slot_name,
        const std::vector<Geometry_group_pin> Geometry_group_interface::* const direction,
        const std::map<std::string, std::size_t>&                           indices,
        const std::map<std::string, const Geometry_group_interface*>&       pins
    ) -> bool
    {
        const std::string key = link[node_name].get<std::string>();
        if (link[slot_name].is_string()) {
            const std::string                      name       = link[slot_name].get<std::string>();
            const std::vector<Geometry_group_pin>& named_pins = pins.at(key)->*direction;
            const std::vector<Geometry_group_pin>::const_iterator pin = std::ranges::find_if(named_pins, [&name](const Geometry_group_pin& i) { return i.name == name; });
            if (pin == named_pins.end()) {
                refusal = fmt::format("links pin '{}' of a group that no longer has it", name);
                return false;
            }
            link[slot_name] = static_cast<std::size_t>(pin - named_pins.begin());
        }
        link[node_name] = indices.at(key);
        return true;
    }

    const Group_definition*                                                  m_target; // the one that is published
    Contents                                                                 m_contents;
    std::map<const Group_definition*, std::shared_ptr<const Embedded_group>> m_entries;
};

// The error a new instance of the entry has, its own or that of a group it nests.
[[nodiscard]] auto probe_entry(App_context& context, const std::shared_ptr<const Embedded_group>& entry) -> std::string
{
    Group_node probe{context}; // in no graph
    const std::string refusal = probe.replace_definition(Geometry_group_definition{.path = {}, .entry = entry, .file = {}}, Lost_link_policy::keep_definition);
    return refusal.empty() ? probe.get_nested_error() : refusal;
}

class Changed_entry
{
public:
    std::shared_ptr<Group_definition>     definition;
    std::shared_ptr<const Embedded_group> before;
    std::shared_ptr<const Embedded_group> after;
};

[[nodiscard]] auto refuse_changed_file(const Group_definitions& definitions) -> std::string
{
    const std::optional<std::string> bytes = read_bytes(definitions.path);
    return (!bytes.has_value() || (hash_bytes(bytes.value()) == definitions.hash)) // one that is gone is written again
        ? std::string{}
        : fmt::format("group asset '{}' changed on disk since; it keeps its content", definitions.path);
}

// Gives the live instances the entries of their definitions; an open one holds the content and keeps its subgraph.
void update_instances(const Group_definitions& definitions)
{
    const std::vector<std::shared_ptr<Geometry_graph_node>>* const nodes = get_table_nodes(definitions);
    if (nodes == nullptr) {
        return;
    }
    visit_table_nodes(*nodes, [](Group_node& group) {
        const std::shared_ptr<Group_definition>& definition = group.get_group_definition();
        // An outdated instance may fit again.
        if (!definition || !group.get_embedded_group() || ((group.get_embedded_group()->name == definition->entry->name) && group.get_outdated_reason().empty())) {
            return;
        }
        Geometry_group_definition new_definition{.path = {}, .entry = definition->entry, .file = {}};
        if (group.is_open()) {
            group.adopt_edited_definition(std::move(new_definition));
        } else {
            static_cast<void>(group.replace_definition(std::move(new_definition), Lost_link_policy::keep_definition)); // refused: the node says so
        }
    });
}

[[nodiscard]] auto publish_table(Graph_mesh& graph_mesh, const Group_definitions& definitions, const std::vector<Changed_entry>& changed, const Embedded_group_table& table) -> std::string
{
    Embedded_group_table new_table;
    std::string          refusal;
    const auto add = [&new_table, &refusal](const std::shared_ptr<const Embedded_group>& entry) {
        if (refusal.empty()) {
            static_cast<void>(new_table.add(entry, refusal));
        }
    };
    for (const std::shared_ptr<const Embedded_group>& entry : table.get_entries()) {
        const std::vector<Changed_entry>::const_iterator change = std::ranges::find_if(changed, [&entry](const Changed_entry& i) { return i.before->name == entry->name; });
        add((change != changed.end()) ? change->after : entry);
        if (change != changed.end()) {
            std::vector<std::shared_ptr<const Embedded_group>> closure;
            collect_embedded_group_closure(change->after, closure);
            std::ranges::for_each(closure, add);
        }
    }
    for (const std::shared_ptr<Group_definition>& definition : definitions.definitions) {
        // Another definition of the same content keeps the entry.
        const bool is_changed = std::ranges::any_of(changed, [&definition](const Changed_entry& i) { return i.definition == definition; });
        if (!is_changed && table.find(definition->entry->name)) {
            add(definition->entry);
        }
    }
    std::vector<std::string> type_names;
    for (const std::shared_ptr<Geometry_graph_node>& node : graph_mesh.nodes()) {
        const std::shared_ptr<Group_node>         group  = as_group(node);
        const std::vector<Changed_entry>::const_iterator change = group
            ? std::ranges::find_if(changed, [&group](const Changed_entry& i) { return i.definition == group->get_group_definition(); })
            : changed.end();
        type_names.push_back((change != changed.end()) ? change->after->name : node->get_factory_type_name());
    }
    if (refusal.empty() && (count_instantiated_nodes(type_names, new_table) > embedded_group_max_instantiated_nodes)) {
        refusal = fmt::format("the graph would instantiate more than {} nodes", embedded_group_max_instantiated_nodes);
    }
    if (refusal.empty()) {
        graph_mesh.set_embedded_groups(std::move(new_table)); // publish() tells the palettes
    }
    return refusal;
}

[[nodiscard]] auto publish_file(App_context& context, Group_definitions& definitions, const std::shared_ptr<const Embedded_group>& file_entry) -> std::string
{
    std::string text = definitions.start_text;
    if (file_entry != definitions.start_entry) {
        json                                               root = file_entry->asset;
        std::vector<std::shared_ptr<const Embedded_group>> groups;
        for (const std::shared_ptr<const Embedded_group>& nested : file_entry->groups) {
            collect_embedded_group_closure(nested, groups);
        }
        for (const std::shared_ptr<const Embedded_group>& group : groups) {
            root["groups"].push_back(embedded_group_json(*group));
        }
        text = make_geometry_group_file_text(context, std::move(root));
    }
    if (std::string refusal = refuse_changed_file(definitions); !refusal.empty()) {
        return refusal;
    }
    const std::shared_ptr<Geometry_group_file> file    = std::make_shared<Geometry_group_file>();
    std::string                                refusal = parse_geometry_group_file(context, definitions.path, text, *file);
    if (refusal.empty()) {
        refusal = refuse_geometry_group_file(context, definitions.path, file);
    }
    const std::shared_ptr<Group_node>         open = get_open_instance(*definitions.file);
    std::vector<Geometry_group_reload_result> results;
    if (refusal.empty()) {
        refusal = write_group_file(context, definitions.path, text, file, open.get(), results);
    }
    if (refusal.empty()) {
        definitions.hash = file->hash;
        if (open) {
            open->adopt_edited_definition(Geometry_group_definition{.path = definitions.path, .entry = {}, .file = file});
        }
    }
    return refusal;
}

// Makes the content of the definition what its instances have, with the definitions that nest it. Returns the refusal,
// else empty; after a refusal the instances, the table and the file are as they were.
[[nodiscard]] auto publish(App_context& context, const std::shared_ptr<Group_definition>& definition) -> std::string
{
    const std::shared_ptr<Group_definitions> definitions = definition->owner.lock();
    const std::shared_ptr<Graph_mesh>        graph_mesh  = definitions->graph_mesh.lock();
    Embedded_group_table                     table;
    if (!definitions->file) {
        if (!graph_mesh) {
            return {}; // the graph is gone, and with it the instances
        }
        if (std::string refusal = make_live_geometry_groups(*graph_mesh, Unused_geometry_groups::keep, table); !refusal.empty()) {
            return refusal;
        }
    }
    tie_instances(definitions);
    Entry_maker                maker{*definition};
    std::vector<Changed_entry> changed;
    const std::vector<std::shared_ptr<Group_definition>> candidates = definitions->definitions;
    for (const std::shared_ptr<Group_definition>& candidate : candidates) {
        const bool is_used = (candidate == definition) || (candidate == definitions->file) || (!definitions->file && table.find(candidate->entry->name));
        if (!is_used) {
            continue;
        }
        const std::shared_ptr<const Embedded_group> entry = maker.make(*candidate);
        if (!entry) {
            return maker.refusal;
        }
        if (entry != candidate->entry) {
            changed.push_back(Changed_entry{.definition = candidate, .before = candidate->entry, .after = entry});
        }
    }
    if (definitions->file) {
        // The groups an open instance uses beside those the saved file has follow too.
        for (const std::shared_ptr<Group_definition>& candidate : candidates) {
            const std::shared_ptr<const Embedded_group> entry = maker.make(*candidate);
            const bool is_known = std::ranges::any_of(changed, [&candidate](const Changed_entry& i) { return i.definition == candidate; });
            if (entry && !is_known && (entry != candidate->entry)) {
                changed.push_back(Changed_entry{.definition = candidate, .before = candidate->entry, .after = entry});
            }
        }
    }
    for (const Changed_entry& change : changed) {
        const std::string error = probe_entry(context, change.after);
        if (!error.empty() && probe_entry(context, change.before).empty()) {
            return (change.definition == definition) ? error : fmt::format("group '{}' uses it and would fail: {}", Entry_maker::get_definition_title(*change.definition), error);
        }
    }
    std::string refusal = definitions->file
        ? publish_file(context, *definitions, maker.make(*definitions->file))
        : publish_table(*graph_mesh, *definitions, changed, table);
    if (!refusal.empty()) {
        return refusal;
    }
    for (const Changed_entry& change : changed) {
        change.definition->entry = change.after;
    }
    definition->entry_content = definition->content;
    definition->held_reason.clear();
    update_instances(*definitions);
    note_geometry_groups_changed(context);
    return {};
}

// Gives the definition the content; one its instances cannot take, such as two inputs of one name, is held.
void set_definition_content(App_context& context, const std::shared_ptr<Group_definition>& definition, const std::shared_ptr<const Group_content>& content)
{
    definition->content     = content;
    definition->held_reason = publish(context, definition);
    if (!definition->held_reason.empty()) {
        log_graph_editor->warn(
            "Group '{}' is at a state its instances cannot take; they follow with the next undo or redo, or once it is entered and repaired: {}",
            Entry_maker::get_definition_title(*definition), definition->held_reason
        );
    }
}

// Takes the live subgraph of an open group from one content to another, node by node.
void apply_to_subgraph(App_context& context, Group_node& group, const Group_content& from, const Group_content& to)
{
    const Geometry_graph_level level{group.get_owning_graph_mesh(), get_shared(group)};
    std::map<std::string, std::shared_ptr<Geometry_graph_node>> nodes;
    for (const std::shared_ptr<Geometry_graph_node>& node : level.nodes()) {
        nodes[node->get_content_key()] = node;
    }
    const auto is_same_end = [](const json& lhs, const json& rhs) {
        return is_same_link_end(lhs, rhs, "source_node", "source_slot") && is_same_link_end(lhs, rhs, "sink_node", "sink_slot");
    };
    const auto find_pin = [&nodes](const json& link, const char* const node_name, const char* const slot_name, const Geometry_group_direction direction) -> erhe::graph::Pin* {
        const std::map<std::string, std::shared_ptr<Geometry_graph_node>>::const_iterator node = nodes.find(link[node_name].get<std::string>());
        if (node == nodes.end()) {
            return nullptr;
        }
        const json& slot  = link[slot_name];
        const auto  match = [&slot](auto& pins) -> erhe::graph::Pin* {
            for (erhe::graph::Pin& pin : pins) {
                if (slot.is_string() ? (pin.get_name() == slot.get<std::string>()) : (pin.get_slot() == slot.get<std::size_t>())) {
                    return &pin;
                }
            }
            return nullptr;
        };
        return (direction == Geometry_group_direction::input) ? match(node->second->get_input_pins()) : match(node->second->get_output_pins());
    };
    const auto find_link = [&level, &find_pin](const json& link_json) -> erhe::graph::Link* {
        const erhe::graph::Pin* const source = find_pin(link_json, "source_node", "source_slot", Geometry_group_direction::output);
        const erhe::graph::Pin* const sink   = find_pin(link_json, "sink_node",   "sink_slot",   Geometry_group_direction::input);
        for (const std::unique_ptr<erhe::graph::Link>& link : level.graph().get_links()) {
            if ((link->get_source() == source) && (link->get_sink() == sink)) {
                return link.get();
            }
        }
        return nullptr;
    };

    for (const json& link_json : from.links) {
        if (std::ranges::any_of(to.links, [&](const json& other) { return is_same_end(link_json, other); })) {
            continue;
        }
        if (erhe::graph::Link* const link = find_link(link_json); link != nullptr) {
            static_cast<Geometry_graph_node&>(*link->get_sink()->get_owner_node()).mark_dirty();
            level.graph().disconnect(link);
        }
    }
    // A link on a pin the group no longer has comes back with the definition the instance worked with then.
    const auto restore_linked_pins = [&to](const std::string& key, const Group_content_node& content_node, Geometry_graph_node& node) {
        Group_node* const nested = dynamic_cast<Group_node*>(&node);
        if ((nested == nullptr) || !content_node.built) {
            return;
        }
        const auto lacks_pin = [&nested, &key](const json& link, const char* const node_name, const char* const slot_name, const std::vector<Geometry_group_pin>& pins) {
            return
                (link[node_name] == key) && link[slot_name].is_string() &&
                std::ranges::none_of(pins, [&link, slot_name](const Geometry_group_pin& pin) { return pin.name == link[slot_name].get_ref<const std::string&>(); });
        };
        if (std::ranges::any_of(to.links, [&](const json& link) {
            return
                lacks_pin(link, "source_node", "source_slot", nested->get_group_pins().outputs) ||
                lacks_pin(link, "sink_node",   "sink_slot",   nested->get_group_pins().inputs);
        })) {
            nested->switch_definition(*content_node.built, content_node.nested);
        }
    };
    for (const auto& [key, content_node] : from.nodes) {
        if (!to.nodes.contains(key) && nodes.contains(key)) {
            level.erase_node(nodes.at(key));
            nodes.erase(key);
        }
    }
    for (const std::string& key : to.order) {
        const Group_content_node& content_node = to.nodes.at(key);
        const std::map<std::string, Group_content_node>::const_iterator old = from.nodes.find(key);
        const std::map<std::string, std::shared_ptr<Geometry_graph_node>>::const_iterator known = nodes.find(key);
        if ((old != from.nodes.end()) && is_same_node(old->second, content_node)) {
            if (known != nodes.end()) {
                restore_linked_pins(key, content_node, *known->second);
            }
            continue;
        }
        const json parameters = content_node.json->value("parameters", json::object());
        if (known == nodes.end()) {
            Embedded_group_table groups;
            std::string          refusal;
            std::string          type_name = content_node.json->value("type", std::string{});
            if (content_node.nested) {
                static_cast<void>(groups.add(content_node.nested->entry, refusal));
                type_name = content_node.nested->entry->name;
            }
            const std::shared_ptr<Geometry_graph_node> node = make_saved_geometry_graph_node(context, groups, type_name, parameters);
            ERHE_VERIFY(node); // a node of that type was in the subgraph
            node->read_parameters(parameters);
            read_graph_node_layout(*node, *content_node.json);
            node->set_content_key(key);
            level.insert_node(node);
            if (const std::shared_ptr<Group_node> nested = as_group(node); nested && content_node.nested) {
                nested->set_group_definition(content_node.nested);
            }
            restore_linked_pins(key, content_node, *node);
            nodes[key] = node;
            continue;
        }
        Geometry_graph_node& node = *known->second;
        if (const std::shared_ptr<Group_node> nested = as_group(known->second); nested) { // the links that change follow below
            if (content_node.nested && (nested->get_group_definition() != content_node.nested)) {
                nested->switch_definition(Geometry_group_definition{.path = {}, .entry = content_node.nested->entry, .file = {}}, content_node.nested);
            } else if (!content_node.nested && content_node.built && nested->is_entry_instance()) {
                nested->switch_definition(*content_node.built, {}); // an instance of a file again
            }
            restore_linked_pins(key, content_node, *nested);
        }
        if (old->second.json->value("parameters", json::object()) != parameters) {
            node.read_parameters(parameters);
            node.set_committed_parameters(node.dump_parameters());
            node.mark_dirty();
        }
        read_graph_node_layout(node, *content_node.json);
    }
    // A pin that takes several links has them in the order of the content: those after the first one out of place are connected again.
    std::vector<erhe::graph::Link*> misplaced;
    for (const auto& [sink_end, wanted] : get_sink_links(to.links)) {
        const erhe::graph::Pin* const sink = find_pin(*wanted.front(), "sink_node", "sink_slot", Geometry_group_direction::input);
        if ((sink == nullptr) || (wanted.size() < 2)) {
            continue;
        }
        const std::vector<erhe::graph::Link*>& live = sink->get_links();
        std::size_t kept_count = 0;
        while (
            (kept_count < live.size()) && (kept_count < wanted.size()) &&
            (live[kept_count]->get_source() == find_pin(*wanted[kept_count], "source_node", "source_slot", Geometry_group_direction::output))
        ) {
            ++kept_count;
        }
        misplaced.insert(misplaced.end(), live.begin() + static_cast<std::ptrdiff_t>(kept_count), live.end());
    }
    for (erhe::graph::Link* const link : misplaced) {
        level.graph().disconnect(link);
    }
    for (const json& link_json : to.links) {
        erhe::graph::Link* link = find_link(link_json);
        if (link == nullptr) {
            erhe::graph::Pin* const source = find_pin(link_json, "source_node", "source_slot", Geometry_group_direction::output);
            erhe::graph::Pin* const sink   = find_pin(link_json, "sink_node",   "sink_slot",   Geometry_group_direction::input);
            link = ((source != nullptr) && (sink != nullptr)) ? level.graph().connect(source, sink) : nullptr;
            if (link == nullptr) {
                log_graph_editor->warn("Group '{}': a link to a pin that is gone is not restored: {}", get_group_title(group), link_json.dump());
                continue;
            }
            static_cast<Geometry_graph_node&>(*link->get_sink()->get_owner_node()).mark_dirty();
        } else if (has_link(from.links, link_json)) {
            continue;
        }
        link->set_mid_points({});
        link->set_curve_params({});
        static_cast<void>(read_graph_link_layout(*link, link_json)); // written by this editor
    }
    for (const std::shared_ptr<Geometry_graph_node>& node : level.nodes()) {
        const std::shared_ptr<Group_node> nested = as_group(node);
        const std::map<std::string, Group_content_node>::const_iterator content_node = to.nodes.find(node->get_content_key());
        if (!nested || (content_node == to.nodes.end())) {
            continue;
        }
        // The links are those of the content now: an outdated instance may follow its group, one that went back is outdated again.
        const std::shared_ptr<Group_definition>& definition = content_node->second.nested;
        const bool is_behind = definition && nested->get_embedded_group() && (nested->get_embedded_group()->name != definition->entry->name);
        if (is_behind) {
            static_cast<void>(nested->replace_definition(Geometry_group_definition{.path = {}, .entry = definition->entry, .file = {}}, Lost_link_policy::keep_definition));
        } else {
            static_cast<void>(nested->retry_definition());
        }
    }
    std::vector<std::shared_ptr<Geometry_graph_node>>& level_nodes = level.nodes();
    std::ranges::stable_sort(level_nodes, {}, [&to](const std::shared_ptr<Geometry_graph_node>& node) {
        return std::ranges::find(to.order, node->get_content_key()) - to.order.begin();
    });
    group.on_inner_nodes_changed();
}

// The kit shape of an open group follows with the entry's follow-up.
void note_graph_edited(App_context& context)
{
    if (context.level_kits != nullptr) {
        context.level_kits->get_shape_edits().note_graph_edited();
    }
}

// The undo entry of one edit in a group: the content of the definition before and after it. While the group is open
// the entry acts on the live subgraph, else on the definition, whichever instance the edit was made in.
class Group_edit_operation : public Operation
{
public:
    class Change
    {
    public:
        std::shared_ptr<Group_definitions>   definitions;
        std::shared_ptr<Group_definition>    definition;
        std::shared_ptr<const Group_content> before;
        std::shared_ptr<const Group_content> after;
    };

    // rest: what the edit did outside open groups, or null.
    Group_edit_operation(std::string&& description, const std::shared_ptr<Operation>& rest, std::vector<Change>&& changes)
        : m_rest   {rest}
        , m_changes{std::move(changes)}
    {
        set_description(std::move(description));
    }

    void execute(App_context& context) override // a redo, or a discard; an edit is made before it is recorded
    {
        if (m_rest) {
            m_rest->execute(context);
            if (m_rest->is_refused()) {
                set_refused(m_rest->get_error());
                return;
            }
        }
        for (const Change& change : m_changes) {
            apply(context, change, change.before, change.after);
        }
    }

    void undo(App_context& context) override
    {
        for (std::vector<Change>::const_reverse_iterator i = m_changes.crbegin(), end = m_changes.crend(); i != end; ++i) {
            apply(context, *i, i->after, i->before);
        }
        if (m_rest) {
            undo_operation(context, *m_rest);
        }
    }

    void clear_refusal() override
    {
        Operation::clear_refusal();
        if (m_rest) {
            m_rest->clear_refusal();
        }
    }

    [[nodiscard]] auto get_undo_refusal(App_context& context) const -> std::string override
    {
        const std::string refusal = refuse_files();
        return (refusal.empty() && m_rest) ? m_rest->get_undo_refusal(context) : refusal;
    }

    [[nodiscard]] auto get_redo_refusal(App_context& context) const -> std::string override
    {
        const std::string refusal = refuse_files();
        return (refusal.empty() && m_rest) ? m_rest->get_redo_refusal(context) : refusal;
    }

    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override
    {
        if (m_rest) {
            m_rest->collect_item_references(out_items);
        }
    }

private:
    [[nodiscard]] auto refuse_files() const -> std::string
    {
        for (const Change& change : m_changes) {
            if (change.definitions->file && !get_open_instance(*change.definition)) { // on an open one the save writes
                if (std::string refusal = refuse_changed_file(*change.definitions); !refusal.empty()) {
                    return refusal;
                }
            }
        }
        return {};
    }

    void apply(App_context& context, const Change& change, const std::shared_ptr<const Group_content>& from, const std::shared_ptr<const Group_content>& to)
    {
        note_graph_edited(context);
        if (const std::shared_ptr<Group_node> open = get_open_instance(*change.definition); open) {
            const std::shared_ptr<const Group_content> content = open->get_edit_content();
            apply_to_subgraph(context, *open, *content, *apply_change(content, from, to));
            open->set_edit_content(capture_geometry_group(*open, to));
            return;
        }
        set_definition_content(context, change.definition, apply_change(change.definition->content, from, to));
    }

    std::shared_ptr<Operation> m_rest;
    std::vector<Change>        m_changes;
};

} // anonymous namespace

void for_each_geometry_graph_window(App_context& context, const std::function<void(Geometry_graph_window&)>& visit)
{
    for_each_window(context, visit);
}

void note_geometry_groups_changed(App_context& context)
{
    for_each_window(context, [](Geometry_graph_window& window) { window.note_groups_changed(); });
}

auto is_superseded_geometry_group(const Geometry_graph_level& level, const std::string_view entry_name) -> bool
{
    const std::shared_ptr<Group_definitions> definitions = find_level_definitions(level);
    if (!definitions || find_definition(*definitions, entry_name)) {
        return false;
    }
    return std::ranges::any_of(definitions->definitions, [entry_name](const std::shared_ptr<Group_definition>& definition) {
        return std::ranges::any_of(definition->made, [entry_name](const std::pair<std::shared_ptr<const Group_content>, std::shared_ptr<const Embedded_group>>& made) {
            return made.second->name == entry_name;
        });
    });
}

auto is_same_content(const Group_content& lhs, const Group_content& rhs) -> bool
{
    return (&lhs == &rhs) || is_equal_content(lhs, rhs, is_same_node);
}

void Group_node::set_edit_content(const std::shared_ptr<const Group_content>& content)
{
    settle_placed_nodes();
    m_edit->content              = content;
    m_edit->is_content_edited    = !is_same_content(*content, *m_edit->saved);
    m_edit->is_outdated          = false;
    m_edit->is_structure_changed = false;
    m_edit->is_touched_edited    = false;
    m_edit->is_checked           = true;
    m_edit->touched.clear();
}

void Group_node::note_edits_saved()
{
    m_edit->saved = get_edit_content();
    set_edit_content(m_edit->saved);
}

auto capture_geometry_group(const Group_node& group, const std::shared_ptr<const Group_content>& previous) -> std::shared_ptr<const Group_content>
{
    Geometry_group_subgraph&                                     subgraph = group.get_subgraph();
    json                                                         asset    = write_graph_asset_json(subgraph.nodes, subgraph.graph);
    std::shared_ptr<Group_content>                               content  = std::make_shared<Group_content>();
    std::vector<const Geometry_group_interface*>                 pins;
    content->header = previous->header;
    for (std::size_t i = 0, end = subgraph.nodes.size(); i < end; ++i) {
        Geometry_graph_node& node = *subgraph.nodes[i];
        const std::string&      key       = node.get_content_key();
        json&                   node_json = asset["nodes"][i];
        Group_content_node      content_node;
        const Group_node* const nested    = dynamic_cast<const Group_node*>(&node);
        if (nested != nullptr) {
            node_json["parameters"].erase("interface");
            if (nested->get_group_definition() && nested->get_embedded_group()) {
                content_node.nested = nested->get_group_definition();
                node_json.erase("type");
            } else {
                content_node.file_pins = std::make_shared<const Geometry_group_interface>(nested->get_group_pins());
            }
        }
        pins.push_back((nested != nullptr) ? &nested->get_group_pins() : nullptr);
        const std::map<std::string, Group_content_node>::const_iterator old = previous->nodes.find(key);
        if (nested != nullptr) {
            const Geometry_group_definition built = nested->get_definition();
            const std::shared_ptr<const Geometry_group_definition> old_built = (old != previous->nodes.end()) ? old->second.built : std::shared_ptr<const Geometry_group_definition>{};
            const bool is_kept = old_built && (old_built->path == built.path) && (old_built->entry == built.entry) && (old_built->file == built.file);
            content_node.built = is_kept ? old_built : std::make_shared<const Geometry_group_definition>(built);
        }
        content_node.json = ((old != previous->nodes.end()) && (*old->second.json == node_json)) ? old->second.json : std::make_shared<const json>(std::move(node_json));
        content->nodes.emplace(key, std::move(content_node));
        content->order.push_back(key);
    }
    for (json& link : asset["links"]) {
        name_link_ends(link, [&pins](const std::size_t index) { return pins.at(index); }, content->order);
        content->links.push_back(std::move(link));
    }
    return content;
}

auto open_geometry_group(App_context& context, Group_node& group) -> std::string
{
    if (group.is_open()) {
        return {};
    }
    if (std::string refusal = group.refuse_edit(); !refusal.empty()) {
        return refusal;
    }
    const std::shared_ptr<Graph_mesh>  graph_mesh = group.get_owning_graph_mesh();
    Geometry_graph_node* const         enclosing  = group.get_enclosing_group();
    const Geometry_graph_level         level{graph_mesh, (enclosing != nullptr) ? as_group(std::static_pointer_cast<Geometry_graph_node>(enclosing->node_from_this())) : std::shared_ptr<Group_node>{}};
    std::shared_ptr<Group_definition>  definition;
    std::shared_ptr<Group_definitions> definitions; // held here until the group holds the definition
    if (group.is_entry_instance()) {
        definitions = find_level_definitions(level);
        if (!definitions) {
            definitions = std::make_shared<Group_definitions>();
            definitions->graph_mesh = graph_mesh;
            graph_mesh->set_group_definitions(definitions);
        }
        if (!definitions->file) {
            for (const std::shared_ptr<const Embedded_group>& entry : graph_mesh->get_embedded_groups().get_entries()) {
                static_cast<void>(get_definition(definitions, entry)); // an undo record may bring back an instance that nests the group
            }
        }
        tie_instances(definitions);
        definition = group.get_group_definition();
    } else {
        std::string refusal;
        definitions = get_definitions_of_file(context, group, refusal);
        if (!definitions) {
            return refusal;
        }
        definition = definitions->file;
        group.set_group_definition(definition);
    }
    if (const std::shared_ptr<Group_node> other = get_open_instance(*definition); other) {
        return fmt::format("the same group is entered through another instance, '{}' (id {}); leave that one first", other->get_name(), other->get_id());
    }
    // The nodes take the keys of the content they were built from, and nested instances their definitions.
    const Group_content&                                     content = *definition->entry_content;
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes   = group.get_subgraph_nodes();
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        if (nodes[i]->get_content_key().empty() && (i < content.order.size())) {
            nodes[i]->set_content_key(content.order[i]);
        }
        const std::map<std::string, Group_content_node>::const_iterator node = content.nodes.find(nodes[i]->get_content_key());
        if (const std::shared_ptr<Group_node> nested = as_group(nodes[i]); nested && (node != content.nodes.end()) && node->second.nested) {
            nested->set_group_definition(node->second.nested);
        }
    }
    const std::shared_ptr<const Group_content> live_content = capture_geometry_group(group, definition->entry_content);
    if (!is_same_content(content, *live_content)) {
        definition->made.emplace_back(live_content, definition->entry); // the same definition with every parameter written
    }
    const std::shared_ptr<const Group_content> held_content = definition->held_reason.empty() ? std::shared_ptr<const Group_content>{} : definition->content;
    definition->content       = live_content;
    definition->entry_content = live_content;
    definition->held_reason.clear();
    definition->open = get_shared(group);
    group.begin_edit(live_content);
    std::erase_if(get_open_groups(), [](const std::weak_ptr<Group_node>& i) { const std::shared_ptr<Group_node> open = i.lock(); return !open || !open->is_open(); });
    get_open_groups().push_back(get_shared(group));
    if (held_content) {
        apply_to_subgraph(context, group, *live_content, *held_content);
        group.set_edit_content(capture_geometry_group(group, held_content));
    }
    return {};
}

auto record_geometry_group_edit(App_context& context, const std::shared_ptr<Operation>& operation) -> std::shared_ptr<Operation>
{
    std::vector<Group_edit_operation::Change> changes;
    bool                                      is_empty = false;
    for (const std::weak_ptr<Group_node>& weak_group : get_open_groups()) {
        const std::shared_ptr<Group_node> group = weak_group.lock();
        if (!group || !group->is_open()) {
            continue;
        }
        // The entry holds no node of the subgraph: another instance may be the one that is entered at the undo.
        const Dropped_edits dropped = operation->drop_edits(make_group_edit_filter(group->get_subgraph().edit_scope));
        if (dropped == Dropped_edits::none) {
            ERHE_VERIFY(!group->is_edit_structure_changed()); // the operation lacks drop_edits(); parameters may be those of a drag in progress
            continue;
        }
        is_empty = is_empty || (dropped == Dropped_edits::all);
        if (!group->is_edit_content_outdated()) {
            continue;
        }
        const std::shared_ptr<const Group_content> before = group->get_edit_content();
        const std::shared_ptr<const Group_content> after  = capture_geometry_group(*group, before);
        group->set_edit_content(after);
        if (!is_same_content(*before, *after)) {
            const std::shared_ptr<Group_definition>& definition = group->get_group_definition();
            changes.push_back(Group_edit_operation::Change{.definitions = definition->owner.lock(), .definition = definition, .before = before, .after = after});
        }
    }
    if (changes.empty()) {
        return is_empty ? std::shared_ptr<Operation>{} : operation; // an edit of what no definition holds is no step
    }
    note_graph_edited(context);
    return std::make_shared<Group_edit_operation>(std::string{operation->describe()}, is_empty ? std::shared_ptr<Operation>{} : operation, std::move(changes));
}

void for_each_open_geometry_group_file(const std::function<void(Group_node&)>& visit)
{
    const std::vector<std::weak_ptr<Group_node>> open_groups = get_open_groups();
    for (const std::weak_ptr<Group_node>& weak_group : open_groups) {
        const std::shared_ptr<Group_node> group = weak_group.lock();
        if (group && group->is_open() && !group->is_entry_instance()) {
            visit(*group);
        }
    }
}

auto make_live_geometry_group_entry(const Group_node& group, std::string& out_refusal) -> std::shared_ptr<const Embedded_group>
{
    Entry_maker                                 maker{*group.get_group_definition(), Entry_maker::Contents::live};
    const std::shared_ptr<const Embedded_group> entry = maker.make(*group.get_group_definition());
    out_refusal = maker.refusal;
    return entry;
}

void note_geometry_group_arrival(const Geometry_graph_level& level, Geometry_graph_node& node)
{
    Group_node* const group = dynamic_cast<Group_node*>(&node);
    if ((group == nullptr) || !group->get_embedded_group()) {
        return;
    }
    const std::shared_ptr<Group_definitions> definitions = find_level_definitions(level);
    if (!definitions) {
        return;
    }
    if (!group->get_group_definition()) {
        group->set_group_definition(get_definition(definitions, group->get_embedded_group()));
    }
    const std::shared_ptr<const Embedded_group> entry = group->get_group_definition()->entry;
    if (group->get_embedded_group()->name != entry->name) {
        static_cast<void>(group->replace_definition(Geometry_group_definition{.path = {}, .entry = entry, .file = {}}, Lost_link_policy::keep_definition));
    }
}

auto save_geometry_group_edits(App_context& context, Group_node& group) -> std::string
{
    if (!group.is_open()) {
        return {};
    }
    const std::shared_ptr<Group_node>                       held_group = get_shared(group);
    const std::vector<std::shared_ptr<Geometry_graph_node>> nodes      = group.get_subgraph_nodes(); // a copy: a save may build others
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        if (const std::shared_ptr<Group_node> inner = as_group(node); inner) {
            if (std::string refusal = save_geometry_group_edits(context, *inner); !refusal.empty()) {
                return refusal;
            }
        }
    }
    if (!group.has_unsaved_edits()) {
        return {};
    }
    const std::shared_ptr<Group_definition>    definition = group.get_group_definition();
    const std::shared_ptr<const Group_content> before     = definition->content;
    group.set_edit_content(capture_geometry_group(group, group.get_edit_content()));
    Geometry_group_interface pins;
    std::string              refusal = read_geometry_group_interface(write_graph_asset_json(group.get_subgraph().nodes, group.get_subgraph().graph), pins);
    if (refusal.empty()) {
        refusal = group.refuse_lost_links(pins);
    }
    if (refusal.empty()) {
        definition->content = group.get_edit_content();
        refusal = publish(context, definition);
        if (!refusal.empty()) {
            definition->content = before;
        }
    }
    if (refusal.empty()) {
        group.note_edits_saved();
    } else {
        log_graph_editor->warn("Edits of group '{}' are not saved: {}", get_group_title(group), refusal);
    }
    return refusal;
}

void close_geometry_group(App_context& context, Group_node& group)
{
    const std::shared_ptr<Group_node>                       held_group = get_shared(group);
    const std::vector<std::shared_ptr<Geometry_graph_node>> nodes      = group.get_subgraph_nodes(); // a copy: publishing may build others
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        if (const std::shared_ptr<Group_node> inner = as_group(node); inner) {
            inner->close_edits();
        }
    }
    const bool is_edited = group.has_unsaved_edits();
    if (is_edited) {
        group.set_edit_content(capture_geometry_group(group, group.get_edit_content()));
    }
    const std::shared_ptr<const Group_content> content    = group.get_edit_content();
    const std::shared_ptr<Group_definition>    definition = group.get_group_definition();
    group.end_edit();
    if (is_edited) {
        // An instance like the others from here: of what is saved, until it follows or is outdated.
        static_cast<void>(group.reload_definition(Lost_link_policy::keep_definition, group.get_definition().file)); // it was built from that before
        set_definition_content(context, definition, content);
    }
}

namespace {

void collect_unsaved_groups(const std::shared_ptr<Group_node>& group, std::vector<std::shared_ptr<Group_node>>& out_groups)
{
    if (!group || !group->is_open()) {
        return;
    }
    for (const std::shared_ptr<Geometry_graph_node>& node : group->get_subgraph_nodes()) {
        collect_unsaved_groups(as_group(node), out_groups);
    }
    if (group->has_unsaved_edits()) {
        out_groups.push_back(group);
    }
}

} // anonymous namespace

auto discard_geometry_group_edits(App_context& context, Group_node& group) -> std::string
{
    std::vector<std::shared_ptr<Group_node>> groups; // inner ones first
    collect_unsaved_groups(get_shared(group), groups);
    if (groups.empty()) {
        return {};
    }
    std::vector<Group_edit_operation::Change> changes;
    for (const std::shared_ptr<Group_node>& unsaved : groups) {
        unsaved->set_edit_content(capture_geometry_group(*unsaved, unsaved->get_edit_content()));
        const std::shared_ptr<Group_definition>& definition = unsaved->get_group_definition();
        changes.push_back(Group_edit_operation::Change{
            .definitions = definition->owner.lock(), .definition = definition, .before = unsaved->get_edit_content(), .after = unsaved->get_saved_content()
        });
    }
    const std::shared_ptr<Operation> operation = std::make_shared<Group_edit_operation>(
        fmt::format("Geometry graph discard edits of group '{}'", get_group_title(group)), std::shared_ptr<Operation>{}, std::move(changes)
    );
    return (context.operation_stack->execute_now(operation) == Operation_outcome::refused) ? operation->get_error() : std::string{};
}

namespace {

void save_nodes(App_context& context, const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, std::string& out_unsaved)
{
    const std::vector<std::shared_ptr<Geometry_graph_node>> held_nodes = nodes; // a save may build others
    for (const std::shared_ptr<Geometry_graph_node>& node : held_nodes) {
        if (const std::shared_ptr<Group_node> group = as_group(node); group) {
            const std::string refusal = save_geometry_group_edits(context, *group); // logged
            if (!refusal.empty()) {
                out_unsaved += fmt::format("{}the edits of group '{}' are not saved: {}", out_unsaved.empty() ? "" : "; ", get_group_title(*group), refusal);
            }
        }
    }
}

[[nodiscard]] auto is_entered(App_context& context, const Group_node& group) -> bool
{
    bool entered = false;
    for_each_window(context, [&group, &entered](const Geometry_graph_window& window) { entered = entered || window.is_in_group(group); });
    return entered;
}

} // anonymous namespace

auto save_scene_geometry_group_edits(App_context& context, Scene_root& scene_root) -> std::string
{
    std::string unsaved;
    for_each_graph_mesh(scene_root, [&context, &unsaved](const std::shared_ptr<Graph_mesh>& graph_mesh) { save_nodes(context, graph_mesh->nodes(), unsaved); });
    return unsaved;
}

void write_geometry_group_file_edits(App_context& context, const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes)
{
    const std::vector<std::shared_ptr<Geometry_graph_node>> held_nodes = nodes;
    for (const std::shared_ptr<Geometry_graph_node>& node : held_nodes) {
        const std::shared_ptr<Group_node> group = as_group(node);
        if (!group || !group->is_open()) {
            continue;
        }
        if (group->is_entry_instance()) {
            write_geometry_group_file_edits(context, group->get_subgraph_nodes());
        } else {
            static_cast<void>(save_geometry_group_edits(context, *group)); // logged
        }
    }
}

void write_geometry_group_file_edits(App_context& context, Scene_root& scene_root)
{
    for_each_graph_mesh(scene_root, [&context](const std::shared_ptr<Graph_mesh>& graph_mesh) { write_geometry_group_file_edits(context, graph_mesh->nodes()); });
}

void close_idle_geometry_group(App_context& context, Group_node& group)
{
    if (!group.is_open()) {
        return;
    }
    bool holds_open_group = false;
    for (const std::shared_ptr<Geometry_graph_node>& node : group.get_subgraph_nodes()) {
        if (const std::shared_ptr<Group_node> inner = as_group(node); inner) {
            close_idle_geometry_group(context, *inner);
            holds_open_group = holds_open_group || inner->is_open();
        }
    }
    if (!holds_open_group && !group.has_unsaved_edits() && !is_entered(context, group)) {
        group.end_edit();
    }
}

auto save_geometry_group_file(
    App_context&                               context,
    const std::string&                         path,
    const nlohmann::json&                      asset,
    std::vector<Geometry_group_reload_result>& out_results
) -> std::string
{
    out_results.clear();
    if (path.empty()) {
        return "the group file has no path";
    }
    const std::string                    text = make_geometry_group_file_text(context, asset);
    std::shared_ptr<Geometry_group_file> file = std::make_shared<Geometry_group_file>();
    std::string                          refusal = parse_geometry_group_file(context, path, text, *file);
    if (refusal.empty()) {
        refusal = refuse_geometry_group_file(context, path, file); // what a load would refuse, this content standing in for the file
    }
    if (refusal.empty()) {
        const std::string file_key = make_geometry_group_file_key(path);
        for_each_live_graph_mesh(context, [&refusal, &file_key](const std::shared_ptr<Graph_mesh>& graph_mesh) {
            visit_geometry_graph_nodes(graph_mesh->nodes(), [&](const Geometry_graph_node& node) {
                const Group_node* const group = dynamic_cast<const Group_node*>(&node);
                if ((group != nullptr) && group->holds_unsaved_edits() && !group->get_path().empty() && (make_geometry_group_file_key(group->get_path()) == file_key)) {
                    refusal = fmt::format("an instance in '{}' holds unsaved edits of the file", graph_mesh->get_name());
                }
            });
        });
    }
    if (refusal.empty() && (context.level_kits != nullptr)) {
        refusal = context.level_kits->get_shape_edits().prepare_new_file(path);
    }
    if (refusal.empty()) {
        refusal = write_group_file(context, path, text, file, nullptr, out_results);
    }
    if (!refusal.empty()) {
        log_graph_editor->warn("Save of group file '{}' refused: {}", path, refusal);
    }
    return refusal;
}

} // namespace editor
