#include "terrain/terrain_stroke.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_stroke_operation.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "operations/operation_stack.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <span>

namespace editor {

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
    const std::optional<float> height = terrain->get_data().get_height(terrain->get_local_position(world_position));
    if (!height.has_value() && (settings.operation == Terrain_operation::flatten)) {
        return "a flatten stroke begins on the terrain: no quad is under its first point";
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
    m_chunk_rebuild      = chunk_rebuild;
    m_dab_count          = 0;
    m_max_rebuild_chunks = 0;
    m_rebuilt_body_count = 0;
    m_record.clear();
    m_surface_record.clear();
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
    if (m_layer == Terrain_layer::heights) {
        const erhe::terrain::Brush_dab brush_dab{
            .operation        = to_brush_operation(m_settings.operation),
            .center           = center,
            .radius           = m_settings.radius,
            .strength         = m_settings.strength,
            .falloff          = m_settings.falloff,
            .time_step        = time_step,
            .reference_height = m_reference_height
        };
        if (!erhe::terrain::is_valid_brush_dab(data, brush_dab)) {
            return "the dab is outside the brush limits";
        }
        changed = erhe::terrain::apply_dab(data, brush_dab, m_scratch, &m_record);
    } else {
        const erhe::terrain::Surface_dab surface_dab{
            .operation   = to_surface_operation(m_settings.operation),
            .center      = center,
            .radius      = m_settings.radius,
            .strength    = m_settings.strength,
            .falloff     = m_settings.falloff,
            .time_step   = time_step,
            .entry       = m_settings.entry,
            .rule        = m_terrain->get_surface_rule(),
            .snow_height = m_terrain->get_snow_height(),
            .sequence    = static_cast<std::uint32_t>(m_dab_count) // seeds the spray dither
        };
        if (!erhe::terrain::is_valid_surface_dab(data, surface_dab)) {
            return "the dab is outside the brush limits";
        }
        changed = erhe::terrain::apply_surface_dab(data, surface_dab, m_surface_scratch, &m_surface_record);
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

auto Terrain_stroke::end() -> Terrain_stroke_end
{
    ERHE_VERIFY(is_open());
    rebuild_pending();
    m_rebuilt_body_count = 0;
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
    // Live edit (doc/editor/operations.md "Live edits"): the samples are already the after side.
    const std::shared_ptr<Terrain_stroke_operation> operation = (m_layer == Terrain_layer::heights)
        ? std::make_shared<Terrain_stroke_operation>(m_terrain, std::move(m_record),         m_settings.operation, Terrain_stroke_application::applied_live)
        : std::make_shared<Terrain_stroke_operation>(m_terrain, std::move(m_surface_record), m_settings.operation, Terrain_stroke_application::applied_live);
    m_record.clear();
    m_surface_record.clear();
    // The token names the open edit (an abandon closes the stroke) and the first execute changes nothing, so the
    // stack neither refuses the operation nor records anything but this one entry.
    const bool executed = m_context.operation_stack->execute_in_live_edit(m_token, operation);
    ERHE_VERIFY(executed && !operation->is_refused());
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
    if (m_layer == Terrain_layer::heights) {
        m_record.finish(m_terrain->get_data());
    } else {
        m_surface_record.finish(m_terrain->get_data());
    }
}

auto Terrain_stroke::is_record_empty() const -> bool
{
    return (m_layer == Terrain_layer::heights) ? m_record.is_empty() : m_surface_record.is_empty();
}

void Terrain_stroke::restore_before()
{
    m_pending.clear();
    finish_record();
    if (!is_record_empty()) {
        if (m_layer == Terrain_layer::heights) {
            m_record.apply_before(m_terrain->get_data(), m_rectangles);
        } else {
            m_surface_record.apply_before(m_terrain->get_data(), m_rectangles);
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

} // namespace editor
