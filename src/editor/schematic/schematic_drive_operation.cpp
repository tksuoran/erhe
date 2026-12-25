#include "schematic/schematic_drive_operation.hpp"
#include "app_context.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "level/kit_connection_flow.hpp"
#include "level/kit_piece_operation.hpp"
#include "level/level_kits.hpp"
#include "operations/compound_operation.hpp"
#include "scene/scene_root.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_driver.hpp"

#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <chrono>
#include <optional>
#include <utility>

namespace editor {

namespace {

[[nodiscard]] auto milliseconds_since(const std::chrono::steady_clock::time_point begin) -> double
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
}

} // anonymous namespace

Schematic_drive_operation::Schematic_drive_operation(const std::shared_ptr<Scene_schematic>& schematic, Schematic_accepted_values* const accepted)
    : m_schematic{schematic}
    , m_accepted {accepted}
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
    const spdlog::level::level_enum log_level   = context.level_kits->is_flow_previewing() ? spdlog::level::trace : spdlog::level::warn;
    const std::size_t               round_limit = context.level_kits->get_connection_step_limit();
    Schematic_driver                driver{*m_schematic};
    std::vector<Schematic_piece_values> driven;
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    driver.begin();
    driver.evaluate({}, driven);
    m_evaluate_ms += milliseconds_since(begin);
    std::vector<std::shared_ptr<erhe::scene::Node>> changed;
    std::vector<Schematic_piece_values>             shown;
    // The connection flow of driven pieces can change a piece that drives others, and so on.
    for (std::size_t round = 0; !driven.empty(); ++round) {
        if (round == round_limit) {
            log_scene->log(
                log_level, "Schematic links of '{}' stopped at the Connection Step Limit ({} rounds): links and connections drive each other, {} pieces still change, '{}' first",
                scene_root.get_name(), round, driven.size(), driven.front().piece->get_title()
            );
            if (Kit_flow_report* const report = context.level_kits->get_flow_report(); report != nullptr) {
                report->limit_reached = true;
                for (const Schematic_piece_values& entry : driven) {
                    const std::shared_ptr<erhe::scene::Node> node = entry.piece->get_referenced_scene_node();
                    report->pending.push_back(Kit_flow_piece{.id = node->get_id(), .name = node->get_name()});
                }
            }
            break;
        }
        changed.clear();
        if (!take(context, scene_root, driven, changed).empty()) {
            // One of them cannot: each on its own, so that the others take theirs.
            for (const Schematic_piece_values& entry : driven) {
                const std::string refusal = take(context, scene_root, std::span<const Schematic_piece_values>{&entry, 1}, changed);
                if (!refusal.empty()) {
                    log_scene->log(log_level, "Kit piece '{}' does not take the values of its links: {}", entry.piece->get_title(), refusal);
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
        const std::chrono::steady_clock::time_point evaluate_begin = std::chrono::steady_clock::now();
        driver.evaluate(shown, driven);
        m_evaluate_ms += milliseconds_since(evaluate_begin);
    }
    if (m_accepted != nullptr) {
        driver.accept_linked_values(*m_accepted);
        m_accepted = nullptr;
    }
    log_scene->trace(
        "Schematic links of '{}': evaluate {:.3f} ms, meshes {:.3f} ms, follow {:.3f} ms", scene_root.get_name(), m_evaluate_ms, m_meshes_ms, m_follow_ms
    );
}

auto Schematic_drive_operation::take(
    App_context&                                     context,
    Scene_root&                                      scene_root,
    const std::span<const Schematic_piece_values>    driven,
    std::vector<std::shared_ptr<erhe::scene::Node>>& out_changed
) -> std::string
{
    const std::chrono::steady_clock::time_point     meshes_begin = std::chrono::steady_clock::now();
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
    std::optional<std::string> refusal = execute_unless_refused(context, operations);
    m_meshes_ms += milliseconds_since(meshes_begin);
    if (refusal.has_value()) {
        return std::move(refusal.value());
    }
    const std::chrono::steady_clock::time_point follow_begin = std::chrono::steady_clock::now();
    const std::shared_ptr<Operation> follow = context.level_kits->make_attachment_follow_operation(scene_root, {}, nodes);
    if (follow) {
        follow->execute(context);
        m_follow_ms += milliseconds_since(follow_begin);
        if (follow->is_refused()) {
            for (auto i = operations.rbegin(), end = operations.rend(); i != end; ++i) {
                (*i)->undo(context);
            }
            return follow->get_error();
        }
        operations.push_back(follow);
    }
    if (const Kit_attachment_follow_operation* const kit_follow = dynamic_cast<const Kit_attachment_follow_operation*>(follow.get()); kit_follow != nullptr) {
        nodes = kit_follow->get_changed_pieces(); // the driven ones among them
    }
    out_changed .insert(out_changed .end(), nodes     .begin(), nodes     .end());
    m_operations.insert(m_operations.end(), operations.begin(), operations.end());
    return {};
}

void Schematic_drive_operation::clear_refusal()
{
    Operation::clear_refusal();
    clear_refusals(m_operations);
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

auto drive_schematic(App_context& context, Scene_root& scene_root, Schematic_accepted_values* const accepted) -> std::shared_ptr<Operation>
{
    Scene_schematic* const schematic = scene_root.find_schematic();
    if (schematic == nullptr) {
        return {};
    }
    if (!schematic->has_links()) {
        settle_schematic(scene_root);
        return {};
    }
    std::shared_ptr<Schematic_drive_operation> operation =
        std::make_shared<Schematic_drive_operation>(std::dynamic_pointer_cast<Scene_schematic>(schematic->shared_from_this()), accepted);
    operation->execute(context);
    return operation->is_empty() ? std::shared_ptr<Operation>{} : std::move(operation);
}

void settle_schematic(Scene_root& scene_root)
{
    if (Scene_schematic* const schematic = scene_root.find_schematic(); (schematic != nullptr) && (schematic->has_links() || !schematic->get_handles().empty())) {
        schematic->update();
    }
}

void settle_schematics(App_context& context)
{
    if (context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
            settle_schematic(*scene_root);
        }
    }
}

auto drive_schematics(App_context& context) -> std::shared_ptr<Operation>
{
    if ((context.app_scenes == nullptr) || (context.level_kits == nullptr)) {
        return {};
    }
    Compound_operation::Parameters parameters;
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        if (std::shared_ptr<Operation> operation = drive_schematic(context, *scene_root, nullptr); operation) {
            parameters.operations.push_back(std::move(operation));
        }
    }
    if (parameters.operations.size() < 2) {
        return parameters.operations.empty() ? std::shared_ptr<Operation>{} : parameters.operations.front();
    }
    return std::make_shared<Compound_operation>(std::move(parameters));
}

} // namespace editor
