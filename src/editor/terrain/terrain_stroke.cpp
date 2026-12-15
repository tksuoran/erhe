#include "terrain/terrain_stroke.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_stroke_operation.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "operations/operation.hpp"
#include "operations/operation_stack.hpp"

#include "erhe_terrain/terrain_surface.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <optional>
#include <span>

namespace editor {

namespace {

// What the terrain draws at local (x, z): the weights of its palette's set entries, the rule for the rest.
auto get_surface_weights_at(const Terrain& terrain, const glm::vec2 center) -> std::optional<erhe::terrain::Surface_weights>
{
    return erhe::terrain::get_surface_weights_at(
        terrain.get_data(), terrain.get_surface_rule(), terrain.get_snow_height(), terrain.get_set_entries(), center
    );
}

}

auto c_str(const Terrain_stroke_end end) -> const char*
{
    switch (end) {
        case Terrain_stroke_end::recorded:  return "recorded";
        case Terrain_stroke_end::unchanged: return "unchanged";
    }
    return "";
}

Terrain_stroke::Terrain_stroke(App_context& context)
    : m_context{context}
{
}

Terrain_stroke::~Terrain_stroke() noexcept
{
    if (is_open()) {
        log_terrain->warn("Terrain stroke left open at its end: cancelled");
        cancel();
    }
}

void Terrain_stroke::set_abandon_callback(std::function<void()> callback)
{
    m_abandon_callback = std::move(callback);
}

auto Terrain_stroke::begin(
    const std::shared_ptr<Terrain>& terrain,
    const Terrain_brush_settings&   settings,
    const glm::vec3                 world_position,
    const Terrain_chunk_rebuild     chunk_rebuild
) -> std::string
{
    ERHE_VERIFY(!is_open() && terrain);
    ERHE_VERIFY(!terrain_brush_refusal(*terrain, settings).has_value());
    if (find_terrain_system(*terrain) == nullptr) {
        return "the terrain is not in a scene";
    }
    if (m_context.operation_stack == nullptr) {
        return "there is no undo stack";
    }
    const glm::vec2                                     center  = terrain->get_local_position(world_position);
    const std::optional<float>                          height  = terrain->get_data().get_height(center);
    const std::optional<erhe::terrain::Surface_weights> weights = get_surface_weights_at(*terrain, center);
    const bool needs_height = (settings.operation == Terrain_operation::flatten) || (settings.operation == Terrain_operation::smudge);
    if (!height.has_value() && needs_height) {
        return fmt::format("a {} stroke begins on the terrain: no quad is under its first point", c_str(settings.operation));
    }
    if (!weights.has_value() && (settings.operation == Terrain_operation::material_smudge)) {
        return "a material_smudge stroke begins on the terrain: no quad is under its first point";
    }
    if (m_context.operation_stack->refuse_gesture_during_play("Terrain stroke")) {
        return m_context.operation_stack->get_play_refusal("Terrain stroke");
    }
    std::string refusal;
    m_token = m_context.operation_stack->begin_live_edit(
        "a terrain stroke is in progress (finish or cancel it first)",
        [this]() { on_abandoned(); },
        refusal
    );
    if (!refusal.empty()) {
        return "a stroke cannot begin while " + refusal;
    }
    m_terrain          = terrain;
    m_settings         = settings;
    m_layer            = get_layer(settings.operation);
    m_reference_height = height.value_or(0.0f);
    // Cleared, capacity kept: the first smudge dab picks the patch up.
    m_smudge_patch.clear();
    m_surface_smudge_patch.clear();
    m_chunk_rebuild      = chunk_rebuild;
    m_dab_count          = 0;
    m_max_rebuild_chunks = 0;
    m_rebuilt_body_count = 0;
    m_record.clear();
    m_surface_record.clear();
    m_walkability_record.clear();
    m_color_record.clear();
    m_pending.clear();
    // Every height change site builds the collision, so the bodies are those of the stroke's start.
    ERHE_VERIFY(terrain->get_collision_dirty_count() == 0);
    return {};
}

void Terrain_stroke::set_settings(const Terrain_brush_settings& settings)
{
    ERHE_VERIFY(is_open());
    ERHE_VERIFY(!terrain_brush_refusal(*m_terrain, settings).has_value());
    ERHE_VERIFY(get_layer(settings.operation) == m_layer);
    m_settings = settings;
}

auto Terrain_stroke::dab(const glm::vec3 world_position, const float time_step) -> std::string
{
    ERHE_VERIFY(is_open());
    erhe::terrain::Terrain_data& data   = m_terrain->get_data();
    const glm::vec2              center = m_terrain->get_local_position(world_position);
    erhe::terrain::Sample_rectangle changed{};
    // The sphere's centre is on the terrain under the dab, else at the given position's local height.
    const std::optional<float> center_height = data.get_height(center);
    const float dab_center_height = center_height.has_value() ? center_height.value() : m_terrain->transform_point_from_world_to_local(world_position).y;
    if (m_layer == Terrain_layer::heights) {
        const erhe::terrain::Brush_dab brush_dab{
            .operation        = to_brush_operation(m_settings.operation),
            .center           = center,
            .radius           = m_settings.radius,
            .strength         = m_settings.strength,
            .falloff          = m_settings.falloff,
            .time_step        = time_step,
            .reference_height = m_reference_height,
            .shape            = m_settings.shape,
            .center_height    = dab_center_height,
            .patch_anchor     = m_settings.patch_anchor
        };
        if (!erhe::terrain::is_valid_brush_dab(data, brush_dab)) {
            return "the dab is outside the brush limits";
        }
        changed = (brush_dab.operation == erhe::terrain::Brush_operation::smudge)
            ? erhe::terrain::apply_smudge_dab(data, brush_dab, m_smudge_patch, m_scratch, &m_record)
            : erhe::terrain::apply_dab(data, brush_dab, m_scratch, &m_record);
    } else if (m_layer == Terrain_layer::walkability) {
        const erhe::terrain::Walkability_dab walkability_dab{
            .center        = center,
            .radius        = m_settings.radius,
            .shape         = m_settings.shape,
            .center_height = dab_center_height,
            .value         = to_walkability_value(m_settings.operation)
        };
        if (!erhe::terrain::is_valid_walkability_dab(data, walkability_dab)) {
            return "the dab is outside the brush limits";
        }
        changed = erhe::terrain::apply_walkability_dab(data, walkability_dab, m_walkability_scratch, &m_walkability_record);
    } else if (m_layer == Terrain_layer::color) {
        const erhe::terrain::Color_dab color_dab{
            .operation     = to_color_operation(m_settings.operation),
            .center        = center,
            .radius        = m_settings.radius,
            .strength      = m_settings.strength,
            .falloff       = m_settings.falloff,
            .time_step     = time_step,
            .color         = m_settings.tint_color,
            .sequence      = static_cast<std::uint32_t>(m_dab_count), // seeds the dither, as spray's
            .shape         = m_settings.shape,
            .center_height = dab_center_height
        };
        if (!erhe::terrain::is_valid_color_dab(data, color_dab)) {
            return "the dab is outside the brush limits";
        }
        changed = erhe::terrain::apply_color_dab(data, color_dab, m_color_scratch, &m_color_record);
    } else {
        const erhe::terrain::Surface_dab surface_dab{
            .operation      = to_surface_operation(m_settings.operation),
            .center         = center,
            .radius         = m_settings.radius,
            .strength       = m_settings.strength,
            .falloff        = m_settings.falloff,
            .time_step      = time_step,
            .entry          = m_settings.entry,
            .rule           = m_terrain->get_surface_rule(),
            .snow_height    = m_terrain->get_snow_height(),
            .sequence       = static_cast<std::uint32_t>(m_dab_count), // seeds the spray and encoding dither
            .set_entries    = m_terrain->get_set_entries(),
            .shape          = m_settings.shape,
            .center_height  = dab_center_height,
            .patch_anchor   = m_settings.patch_anchor
        };
        if (!erhe::terrain::is_valid_surface_dab(data, surface_dab)) {
            return "the dab is outside the brush limits";
        }
        changed = (surface_dab.operation == erhe::terrain::Surface_operation::smudge)
            ? erhe::terrain::apply_surface_smudge_dab(data, surface_dab, m_surface_smudge_patch, m_surface_scratch, &m_surface_record)
            : erhe::terrain::apply_surface_dab(data, surface_dab, m_surface_scratch, &m_surface_record);
    }
    ++m_dab_count;
    if (changed.is_empty()) {
        return {};
    }
    m_pending.push_back(changed);
    if (m_chunk_rebuild == Terrain_chunk_rebuild::per_dab) {
        // T4.4: the drawn terrain follows on the frame of the dab.
        rebuild_pending();
    }
    return {};
}

void Terrain_stroke::rebuild_pending()
{
    if (m_pending.empty()) {
        return;
    }
    // Each dirty chunk is rebuilt once, however many of the rectangles dirty it.
    const std::size_t built = m_terrain->update_layer_chunks(m_context, m_layer, std::span<const erhe::terrain::Sample_rectangle>{m_pending});
    m_max_rebuild_chunks = std::max(m_max_rebuild_chunks, built);
    m_pending.clear();
}

auto Terrain_stroke::end(const Terrain_content_follow content_follow) -> Terrain_stroke_end
{
    ERHE_VERIFY(is_open());
    rebuild_pending();
    m_rebuilt_body_count  = 0;
    m_moved_content_count = 0;
    m_content_moves.clear();
    if (m_layer == Terrain_layer::heights) {
        // The bodies follow the heights once, at the stroke's end (doc/editor/terrain.md "Collision").
        m_rebuilt_body_count = m_terrain->update_collision(m_context);
    }
    finish_record();
    if (is_record_empty()) {
        static_cast<void>(m_context.operation_stack->cancel_live_edit(m_token));
        close();
        return Terrain_stroke_end::unchanged;
    }
    // The walk reads the record's before heights, so it runs before the record moves into the operation.
    std::chrono::steady_clock::duration   walk_duration{};
    Terrain_content_walk                  walk{};
    const bool follows = (m_layer == Terrain_layer::heights) && (content_follow == Terrain_content_follow::move);
    if (follows) {
        const std::chrono::steady_clock::time_point walk_start = std::chrono::steady_clock::now();
        find_terrain_content_moves(*m_terrain, m_record, m_content_moves, m_walk_stack, walk);
        walk_duration = std::chrono::steady_clock::now() - walk_start;
    }
    // Live edit (doc/editor/operations.md "Live edits"): the samples are already the after side.
    std::shared_ptr<Terrain_stroke_operation> operation;
    switch (m_layer) {
        case Terrain_layer::heights:
            operation = std::make_shared<Terrain_stroke_operation>(m_terrain, std::move(m_record), m_settings.operation, Terrain_stroke_application::applied_live);
            break;
        case Terrain_layer::surface:
            operation = std::make_shared<Terrain_stroke_operation>(m_terrain, std::move(m_surface_record), m_settings.operation, Terrain_stroke_application::applied_live);
            break;
        case Terrain_layer::walkability:
            operation = std::make_shared<Terrain_stroke_operation>(m_terrain, std::move(m_walkability_record), m_settings.operation, Terrain_stroke_application::applied_live);
            break;
        case Terrain_layer::color:
            operation = std::make_shared<Terrain_stroke_operation>(m_terrain, std::move(m_color_record), m_settings.operation, Terrain_stroke_application::applied_live);
            break;
    }
    m_record.clear();
    m_surface_record.clear();
    m_walkability_record.clear();
    m_color_record.clear();
    // The token names the open edit (an abandon closes the stroke) and the first execute changes nothing, so the
    // stack neither refuses the operation nor records anything but this one entry.
    const bool executed = m_context.operation_stack->execute_in_live_edit(m_token, operation);
    ERHE_VERIFY(executed && !operation->is_refused());
    if (follows) {
        // After the heights: undo puts the poses back first, then the heights and their bodies.
        const std::chrono::steady_clock::time_point move_start = std::chrono::steady_clock::now();
        const std::shared_ptr<Operation> content_operation = make_terrain_content_operation(m_context, m_content_moves);
        if (content_operation) {
            const bool content_executed = m_context.operation_stack->execute_in_live_edit(m_token, content_operation);
            ERHE_VERIFY(content_executed);
            m_moved_content_count = content_operation->is_refused() ? 0 : m_content_moves.size();
        }
        const std::chrono::steady_clock::duration move_duration = std::chrono::steady_clock::now() - move_start;
        log_terrain->info(
            "Terrain stroke content follow on '{}': {} nodes walked, {} candidates, {} moved; walk {:.3f} ms, moves {:.3f} ms",
            m_terrain->get_name(), walk.visited, walk.candidates, m_moved_content_count,
            std::chrono::duration<double, std::milli>(walk_duration).count(),
            std::chrono::duration<double, std::milli>(move_duration).count()
        );
        // The operations hold the nodes; the stroke keeps no reference.
        m_content_moves.clear();
    }
    const Live_edit_end live_edit_end = m_context.operation_stack->end_live_edit(m_token);
    ERHE_VERIFY(live_edit_end == Live_edit_end::recorded);
    close();
    return Terrain_stroke_end::recorded;
}

void Terrain_stroke::cancel()
{
    ERHE_VERIFY(is_open());
    restore_before();
    static_cast<void>(m_context.operation_stack->cancel_live_edit(m_token));
    close();
}

void Terrain_stroke::finish_record()
{
    switch (m_layer) {
        case Terrain_layer::heights:     m_record.finish(m_terrain->get_data()); break;
        case Terrain_layer::surface:     m_surface_record.finish(m_terrain->get_data()); break;
        case Terrain_layer::walkability: m_walkability_record.finish(m_terrain->get_data()); break;
        case Terrain_layer::color:       m_color_record.finish(m_terrain->get_data()); break;
    }
}

auto Terrain_stroke::is_record_empty() const -> bool
{
    switch (m_layer) {
        case Terrain_layer::heights:     return m_record.is_empty();
        case Terrain_layer::surface:     return m_surface_record.is_empty();
        case Terrain_layer::walkability: return m_walkability_record.is_empty();
        case Terrain_layer::color:       return m_color_record.is_empty();
    }
    ERHE_FATAL("unknown terrain layer");
}

void Terrain_stroke::restore_before()
{
    m_pending.clear();
    finish_record();
    if (!is_record_empty()) {
        switch (m_layer) {
            case Terrain_layer::heights:     m_record.apply_before(m_terrain->get_data(), m_rectangles); break;
            case Terrain_layer::surface:     m_surface_record.apply_before(m_terrain->get_data(), m_rectangles); break;
            case Terrain_layer::walkability: m_walkability_record.apply_before(m_terrain->get_data(), m_rectangles); break;
            case Terrain_layer::color:       m_color_record.apply_before(m_terrain->get_data(), m_rectangles); break;
        }
        static_cast<void>(m_terrain->update_layer_chunks(m_context, m_layer, std::span<const erhe::terrain::Sample_rectangle>{m_rectangles}));
    }
    if (m_layer == Terrain_layer::heights) {
        // The heights are back to those the bodies were built from at the stroke's start.
        m_terrain->discard_collision_changes();
    }
}

void Terrain_stroke::close()
{
    m_record.clear();
    m_surface_record.clear();
    m_walkability_record.clear();
    m_color_record.clear();
    m_rectangles.clear();
    m_pending.clear();
    m_terrain.reset();
}

void Terrain_stroke::on_abandoned()
{
    // The stack ended the live edit; the samples go back as a cancel's do.
    restore_before();
    close();
    if (m_abandon_callback) {
        m_abandon_callback();
    }
}

auto Terrain_stroke::is_open() const -> bool
{
    return static_cast<bool>(m_terrain);
}

auto Terrain_stroke::get_terrain() const -> Terrain*
{
    return m_terrain.get();
}

auto Terrain_stroke::get_settings() const -> const Terrain_brush_settings&
{
    return m_settings;
}

auto Terrain_stroke::get_dab_count() const -> std::size_t
{
    return m_dab_count;
}

auto Terrain_stroke::get_max_rebuild_chunks() const -> std::size_t
{
    return m_max_rebuild_chunks;
}

auto Terrain_stroke::get_rebuilt_body_count() const -> std::size_t
{
    return m_rebuilt_body_count;
}

auto Terrain_stroke::get_moved_content_count() const -> std::size_t
{
    return m_moved_content_count;
}

} // namespace editor
