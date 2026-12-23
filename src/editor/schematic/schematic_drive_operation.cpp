#include "schematic/schematic_drive_operation.hpp"
#include "app_context.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "level/kit_piece_operation.hpp"
#include "level/level_kits.hpp"
#include "operations/compound_operation.hpp"
#include "scene/scene_root.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_driver.hpp"

#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <optional>
#include <utility>

namespace editor {

namespace {

// The connection flow of driven pieces can change a piece that drives others, and so on.
constexpr int c_round_limit = 16;

} // anonymous namespace

Schematic_drive_operation::Schematic_drive_operation(const std::shared_ptr<Scene_schematic>& schematic)
    : m_schematic{schematic}
{
    set_description(fmt::format("[{}] Schematic links", get_serial()));
}

void Schematic_drive_operation::execute(App_context& context)
{
    if (m_recorded) {
        for (const std::shared_ptr<Operation>& operation : m_operations) {
            operation->execute(context);
        }
        return;
    }
    m_recorded = true;
    if (Scene_root* const scene_root = dynamic_cast<Scene_root*>(m_schematic->get_item_host()); scene_root != nullptr) {
        record(context, *scene_root);
    }
}

void Schematic_drive_operation::record(App_context& context, Scene_root& scene_root)
{
    Schematic_driver driver{*m_schematic};
    driver.begin();
    std::vector<Schematic_piece_values> driven;
    driver.evaluate({}, driven);
    std::vector<std::shared_ptr<erhe::scene::Node>> changed;
    std::vector<Schematic_piece_values>             shown;
    for (int round = 0; !driven.empty(); ++round) {
        if (round == c_round_limit) {
            log_scene->warn("Schematic links of '{}' stopped after {} rounds with {} pieces still changing", scene_root.get_name(), round, driven.size());
            break;
        }
        changed.clear();
        if (!take(context, scene_root, driven, changed).empty()) {
            // One of them cannot: each on its own, so that the others take theirs.
            for (const Schematic_piece_values& entry : driven) {
                const std::string refusal = take(context, scene_root, std::span<const Schematic_piece_values>{&entry, 1}, changed);
                if (!refusal.empty()) {
                    log_scene->warn("Kit piece '{}' does not take the values of its links: {}", entry.piece->get_title(), refusal);
                    entry.piece->keep_values(refusal);
                }
            }
        }
        shown.clear();
        for (const std::shared_ptr<erhe::scene::Node>& node : changed) {
            Schematic_piece_values entry{.piece = m_schematic->find_piece_node(*node), .values = {}};
            if (entry.piece && context.level_kits->read_shown_values(*node, entry.values).empty()) {
                shown.push_back(std::move(entry));
            }
        }
        driver.evaluate(shown, driven);
    }
}

auto Schematic_drive_operation::take(
    App_context&                                     context,
    Scene_root&                                      scene_root,
    const std::span<const Schematic_piece_values>    driven,
    std::vector<std::shared_ptr<erhe::scene::Node>>& out_changed
) -> std::string
{
    std::vector<std::shared_ptr<Operation>>         operations;
    std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
    for (const Schematic_piece_values& entry : driven) {
        const std::shared_ptr<erhe::scene::Node> node = entry.piece->get_referenced_scene_node();
        std::string error = context.level_kits->append_parameters_change(scene_root, node, entry.values, operations);
        if (!error.empty()) {
            return error;
        }
        nodes.push_back(node);
    }
    const std::shared_ptr<Operation> follow = context.level_kits->make_attachment_follow_operation(scene_root, {}, nodes);
    if (follow) {
        operations.push_back(follow);
    }
    std::optional<std::string> refusal = execute_unless_refused(context, operations);
    if (refusal.has_value()) {
        return std::move(refusal.value());
    }
    if (const Kit_attachment_follow_operation* const kit_follow = dynamic_cast<const Kit_attachment_follow_operation*>(follow.get()); kit_follow != nullptr) {
        nodes = kit_follow->get_changed_pieces(); // the driven ones among them
    }
    out_changed .insert(out_changed .end(), nodes     .begin(), nodes     .end());
    m_operations.insert(m_operations.end(), operations.begin(), operations.end());
    return {};
}

void Schematic_drive_operation::undo(App_context& context)
{
    for (auto i = m_operations.rbegin(), end = m_operations.rend(); i != end; ++i) {
        (*i)->undo(context);
    }
}

void Schematic_drive_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    for (const std::shared_ptr<Operation>& operation : m_operations) {
        operation->collect_item_references(out_items);
    }
}

auto Schematic_drive_operation::is_empty() const -> bool
{
    return m_operations.empty();
}

auto drive_schematics(App_context& context) -> std::shared_ptr<Operation>
{
    if ((context.app_scenes == nullptr) || (context.level_kits == nullptr)) {
        return {};
    }
    Compound_operation::Parameters parameters;
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        Scene_schematic* const schematic = scene_root->find_schematic();
        if ((schematic == nullptr) || !schematic->has_links()) {
            continue;
        }
        const std::shared_ptr<Schematic_drive_operation> operation =
            std::make_shared<Schematic_drive_operation>(std::dynamic_pointer_cast<Scene_schematic>(schematic->shared_from_this()));
        operation->execute(context);
        if (!operation->is_empty()) {
            parameters.operations.push_back(operation);
        }
    }
    if (parameters.operations.size() < 2) {
        return parameters.operations.empty() ? std::shared_ptr<Operation>{} : parameters.operations.front();
    }
    return std::make_shared<Compound_operation>(std::move(parameters));
}

} // namespace editor
