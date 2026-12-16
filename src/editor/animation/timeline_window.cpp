#include "animation/timeline_window.hpp"

#include "animation/animation_window.hpp"
#include "animation/scene_animation.hpp"
#include "animation/transport_controls.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "operations/exclusivity_resolution.hpp"
#include "operations/operation_stack.hpp"
#include "operations/play_gate_scope.hpp"
#include "operations/property_set_operation.hpp"
#include "operations/sequence_edits.hpp"
#include "scene/scene_root.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_item/item.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace editor {

using erhe::scene::Animation_arrangement;
using erhe::scene::Animation_clip;
using erhe::scene::Animation_sequence;
using erhe::scene::Animation_track;

namespace {

constexpr float c_empty_sequence_s   = 10.0f; // what an empty sequence shows, the range of an empty preview
constexpr float c_min_clip_width_px  = 5.0f; // a clip of a single key has no length
constexpr float c_clip_hit_margin_px = 3.0f;
constexpr float c_box_threshold_px   = 3.0f;
constexpr float c_hatch_spacing_px   = 7.0f;
constexpr float c_min_tick_px        = 4.0f;
constexpr float c_arrow_size_px      = 4.0f;
constexpr float c_arrow_spacing_px   = 18.0f;

constexpr ImU32 c_playhead_color    = IM_COL32( 90, 200, 220, 255);
constexpr ImU32 c_clip_color        = IM_COL32( 52,  92, 138, 255);
constexpr ImU32 c_clip_border_color = IM_COL32(104, 150, 204, 255);
constexpr ImU32 c_muted_color       = IM_COL32( 70,  70,  74, 200);
constexpr ImU32 c_muted_border_color= IM_COL32(110, 110, 114, 200);
constexpr ImU32 c_muted_text_color  = IM_COL32(168, 168, 172, 255);
constexpr ImU32 c_missing_color     = IM_COL32( 96,  34,  34, 200);
constexpr ImU32 c_missing_border    = IM_COL32(224,  88,  80, 255);
constexpr ImU32 c_selected_color    = IM_COL32(255, 255, 255, 255);
constexpr ImU32 c_edit_clip_color   = IM_COL32(255, 176,  64, 255);
constexpr ImU32 c_clip_mark_color   = IM_COL32(255, 255, 255, 120); // repeat ticks, and the arrows of a reversed clip
constexpr ImU32 c_hatch_color       = IM_COL32(130, 170, 220, 110);
constexpr ImU32 c_outside_color     = IM_COL32(  0,   0,   0,  90);
constexpr ImVec4 c_muted_button     {0.62f, 0.42f, 0.10f, 1.0f};

// The way the hatching of a held gap leans: a pose held on from before the gap, or held back from behind it.
enum class Hatch : unsigned int {
    after = 0,
    before
};

void draw_hatch(ImDrawList& draw_list, const ImVec2 min, const ImVec2 max, const ImVec2 clip_min, const ImVec2 clip_max, const Hatch hatch)
{
    const float x0 = std::max(min.x, clip_min.x);
    const float x1 = std::min(max.x, clip_max.x);
    if (!(x1 > x0)) {
        return;
    }
    const float height = max.y - min.y;
    draw_list.PushClipRect(ImVec2{x0, min.y}, ImVec2{x1, max.y}, true);
    const float first = min.x + (std::floor((x0 - height - min.x) / c_hatch_spacing_px) * c_hatch_spacing_px); // stays with the clip while panning
    for (float x = first; x < x1; x += c_hatch_spacing_px) {
        if (hatch == Hatch::after) {
            draw_list.AddLine(ImVec2{x, min.y}, ImVec2{x + height, max.y}, c_hatch_color);
        } else {
            draw_list.AddLine(ImVec2{x, max.y}, ImVec2{x + height, min.y}, c_hatch_color);
        }
    }
    draw_list.PopClipRect();
}

// An arrow to the left, when there is room for it; returns the width it takes before a label.
auto draw_reverse_arrow(ImDrawList& draw_list, const float x, const float y, const float max_x) -> float
{
    const float tail_x = x + (1.5f * c_arrow_size_px);
    if (tail_x < (max_x - 2.0f)) {
        draw_list.AddTriangleFilled(ImVec2{x, y}, ImVec2{tail_x, y - c_arrow_size_px}, ImVec2{tail_x, y + c_arrow_size_px}, c_clip_mark_color);
    }
    return (1.5f * c_arrow_size_px) + 4.0f;
}

[[nodiscard]] auto is_selected(const Sequence_view& view, const std::size_t clip) -> bool
{
    return std::find(view.selection.begin(), view.selection.end(), clip) != view.selection.end();
}

// The next toolbar item of the width goes beside the one before it, or on the next line when the window ends first.
void next_toolbar_item(const float width)
{
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < width) {
        ImGui::NewLine();
    }
}

} // anonymous namespace

Timeline_window::Timeline_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context,
    App_message_bus&             app_message_bus
)
    : Imgui_window   {imgui_renderer, imgui_windows, "Timeline", "timeline"}
    , m_context      {app_context}
    , m_property_rows{app_context}
{
    set_default_visibility(erhe::imgui::Window_visibility::hidden);
    set_min_size(320.0f, 160.0f);

    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) { drop_views(static_cast<const erhe::Item_host*>(message.scene_root.get())); }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) { drop_views(*message.removed); }
    );
    m_sequence_edited_subscription = app_message_bus.animation_sequence_edited.subscribe(
        [this](Animation_sequence_edited_message&) { m_cache_stale = true; }
    );
}

void Timeline_window::drop_views(const erhe::Item_host* const closing_host)
{
    m_property_rows.release_edit_items([closing_host](const erhe::Item_base& item) { return item.get_item_host() == closing_host; });
    std::erase_if(
        m_views,
        [closing_host](const Sequence_view& view) -> bool {
            const std::shared_ptr<Animation_sequence> sequence = view.sequence.lock();
            return !sequence || (sequence->get_item_host() == closing_host);
        }
    );
}

void Timeline_window::drop_views(const Removed_items& removed)
{
    m_property_rows.release_edit_items([&removed](const erhe::Item_base& item) { return removed.lookup.contains(&item); });
    std::erase_if(
        m_views,
        [&removed](const Sequence_view& view) -> bool {
            const std::shared_ptr<Animation_sequence> sequence = view.sequence.lock();
            return !sequence || removed.lookup.contains(sequence.get());
        }
    );
}

void Timeline_window::on_animation_edited()
{
    m_cache_stale = true;
}

void Timeline_window::on_clips_changed(const Animation_sequence& sequence, const std::span<const std::size_t> removed, const std::span<const std::size_t> added)
{
    if (m_cached_sequence.lock().get() == &sequence) {
        m_renamed_track.reset(); // the tracks may have moved
    }
    for (Sequence_view& view : m_views) {
        if (view.sequence.lock().get() != &sequence) {
            continue;
        }
        std::size_t kept = 0;
        for (const std::size_t clip : view.selection) {
            const std::optional<std::size_t> moved = find_clip_after_edit(clip, removed, added);
            if (moved.has_value()) {
                view.selection[kept++] = moved.value();
            }
        }
        view.selection.resize(kept);
    }
}

auto Timeline_window::find_view(const Animation_sequence& sequence) const -> const Sequence_view*
{
    for (const Sequence_view& view : m_views) {
        if (view.sequence.lock().get() == &sequence) {
            return &view;
        }
    }
    return nullptr;
}

auto Timeline_window::get_view(const std::shared_ptr<Animation_sequence>& sequence) -> Sequence_view&
{
    const Sequence_view* const view = find_view(*sequence);
    if (view != nullptr) {
        return m_views[static_cast<std::size_t>(view - m_views.data())];
    }
    return m_views.emplace_back(Sequence_view{.sequence = sequence, .selection = {}, .axis = {}});
}

void Timeline_window::refresh_cache(const Shown& shown)
{
    // No rename notification reaches this window; the item mutation serial is the change signal (as in Animation_window).
    const uint64_t item_serial = erhe::get_item_mutation_serial();
    if (!m_cache_stale && (m_cached_item_serial == item_serial) && (m_cached_sequence.lock() == shown.sequence)) {
        return;
    }
    m_cache_stale        = false;
    m_cached_item_serial = item_serial;
    m_cached_sequence    = shown.sequence;

    const Animation_arrangement& arrangement = shown.sequence->get_arrangement();
    const std::size_t            clip_count  = arrangement.clips.size();
    m_end_time = shown.sequence->get_end_time();

    m_clip_labels.resize(clip_count);
    for (std::size_t i = 0; i < clip_count; ++i) {
        m_clip_labels[i] = shown.sequence->get_property_sub_object_label(i);
        if (arrangement.clips[i].animation.expired()) {
            m_clip_labels[i] += " (missing)";
        }
    }

    m_track_clips.resize(clip_count);
    for (std::size_t i = 0; i < clip_count; ++i) {
        m_track_clips[i] = i;
    }
    std::sort(
        m_track_clips.begin(), m_track_clips.end(),
        [&arrangement](const std::size_t lhs, const std::size_t rhs) -> bool {
            const Animation_clip& a = arrangement.clips[lhs];
            const Animation_clip& b = arrangement.clips[rhs];
            return std::tie(a.track, a.start, lhs) < std::tie(b.track, b.start, rhs);
        }
    );
    m_track_first.assign(arrangement.tracks.size() + 1, 0);
    for (const Animation_clip& clip : arrangement.clips) {
        ++m_track_first[clip.track + 1];
    }
    for (std::size_t track = 0, end = arrangement.tracks.size(); track < end; ++track) {
        m_track_first[track + 1] += m_track_first[track];
    }
    refresh_hold_spans(shown);
}

void Timeline_window::refresh_hold_spans(const Shown& shown)
{
    const Animation_arrangement& arrangement = shown.sequence->get_arrangement();
    m_hold_spans.resize(arrangement.clips.size());
    for (std::size_t i = 0, end = arrangement.clips.size(); i < end; ++i) {
        m_hold_spans[i] = Hold_span{.before_start = arrangement.clips[i].start, .after_end = arrangement.clips[i].get_end_time()};
    }

    // The player has the lanes while it plays the sequence. Not kept: lanes hold their targets.
    erhe::scene::Animation_lanes built;
    const bool                   is_source = (shown.playback.get_source() == Playback_source::sequence);
    if (!is_source) {
        erhe::scene::build_animation_lanes(arrangement, built);
    }
    const erhe::scene::Animation_lanes& lanes = is_source ? shown.playback.get_lanes() : built;
    for (const erhe::scene::Animation_lane& lane : lanes.lanes) {
        const std::span<const erhe::scene::Animation_lane_clip> lane_clips = lanes.get_clips(lane);
        for (std::size_t i = 0, end = lane_clips.size(); i < end; ++i) {
            const Animation_clip&       clip     = arrangement.clips[lane_clips[i].clip_index];
            const Animation_clip* const previous = (i > 0)         ? &arrangement.clips[lane_clips[i - 1].clip_index] : nullptr;
            const Animation_clip* const next     = ((i + 1) < end) ? &arrangement.clips[lane_clips[i + 1].clip_index] : nullptr;
            Hold_span&                  span     = m_hold_spans[lane_clips[i].clip_index];
            if (clip.after == erhe::scene::Clip_hold::hold) {
                span.after_end = std::max(span.after_end, (next != nullptr) ? next->start : m_end_time);
            }
            if ((clip.before == erhe::scene::Clip_hold::hold) && ((previous == nullptr) || (previous->after == erhe::scene::Clip_hold::release))) {
                span.before_start = std::min(span.before_start, (previous != nullptr) ? previous->get_end_time() : 0.0f);
            }
        }
    }

    // A row shows a hold up to its neighbours, whatever those drive.
    for (std::size_t i = 1, end = m_track_clips.size(); i < end; ++i) {
        const Animation_clip& left  = arrangement.clips[m_track_clips[i - 1]];
        const Animation_clip& right = arrangement.clips[m_track_clips[i]];
        if (left.track == right.track) {
            Hold_span& left_span  = m_hold_spans[m_track_clips[i - 1]];
            Hold_span& right_span = m_hold_spans[m_track_clips[i]];
            left_span.after_end     = std::min(left_span.after_end, right.start);
            right_span.before_start = std::max(right_span.before_start, left.get_end_time());
        }
    }
}

auto Timeline_window::get_track_clips(const std::size_t track) const -> std::span<const std::size_t>
{
    return std::span<const std::size_t>{m_track_clips}.subspan(m_track_first[track], m_track_first[track + 1] - m_track_first[track]);
}

void Timeline_window::play_sequence(const Shown& shown)
{
    if (shown.playback.get_source() == Playback_source::sequence) {
        return;
    }
    static_cast<void>(shown.playback.set_source(Playback_source::sequence)); // the scene has one
    if (!shown.view.selection.empty()) { // else the clip chosen before goes on taking the keys
        on_selection_changed(shown);
    }
}

void Timeline_window::on_selection_changed(const Shown& shown)
{
    if (shown.playback.get_source() != Playback_source::sequence) {
        return; // play_sequence() asks again
    }
    const std::vector<std::size_t>&  selection = shown.view.selection;
    const std::optional<std::size_t> edit_clip = shown.playback.get_edit_clip();
    std::optional<std::size_t>       chosen;
    if (selection.size() == 1) {
        chosen = selection.front();
    } else if (edit_clip.has_value() && is_selected(shown.view, edit_clip.value())) {
        chosen = edit_clip;
    }
    if (chosen != edit_clip) {
        static_cast<void>(shown.playback.set_edit_clip(chosen)); // a clip of the source
    }
    if (chosen.has_value()) { // before the target: the animation of the edit clip leaves the sequence the source
        const std::shared_ptr<erhe::scene::Animation> animation = shown.sequence->get_arrangement().clips[chosen.value()].animation.lock();
        if (animation) {
            m_context.animation_window->set_animation(animation);
        }
    }
}

void Timeline_window::open_clip(const Shown& shown, const std::size_t clip)
{
    if (shown.sequence->get_arrangement().clips[clip].animation.expired()) {
        return;
    }
    shown.view.selection.assign(1, clip);
    play_sequence(shown);
    on_selection_changed(shown);
    m_context.animation_window->show_window();
    m_context.animation_window->request_window_focus();
}

void Timeline_window::queue_edit(const Shown& shown, const std::string_view label, Sequence_edit_function edit)
{
    static_cast<void>(m_context.operation_stack->queue(std::make_shared<Sequence_edit_operation>(label, shown.sequence, std::move(edit))));
}

template <typename Control>
void Timeline_window::edit_control(const Animation_sequence& sequence, const std::string_view action, Control&& control)
{
    const bool is_locked = sequence.is_sealed() && (m_play_hold != Play_hold::playing); // the play has its own reason
    {
        const Play_gate_scope play_gate{*m_context.operation_stack, m_play_hold, action};
        ImGui::BeginDisabled(is_locked);
        control();
        ImGui::EndDisabled();
    }
    if (is_locked && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::BeginTooltip();
        erhe::imgui::recorded_text(get_item_edit_refusal(sequence));
        ImGui::EndTooltip();
    }
}

auto Timeline_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
}

void Timeline_window::hidden()
{
    m_property_rows.abandon_edit();
    m_renamed_track.reset();
    m_is_box_selecting = false;
}

void Timeline_window::imgui()
{
    ERHE_PROFILE_FUNCTION();

    contents();
    m_property_rows.end_lost_edit();
}

void Timeline_window::contents()
{
    m_play_hold = m_context.operation_stack->get_play_hold(); // asked once per frame
    const std::shared_ptr<Scene_root> scene_root = pick_playback_scene(m_context);
    if (!scene_root) {
        ImGui::TextDisabled("No scene is open");
        return;
    }
    Scene_animation&                          playback = scene_root->get_scene_animation();
    const std::shared_ptr<Animation_sequence> sequence = playback.get_sequence();
    if (!sequence) {
        empty_state(*scene_root);
        return;
    }
    if (m_cached_sequence.lock() != sequence) { // what is in progress belongs to the other sequence
        m_renamed_track.reset();
        m_is_box_selecting = false;
    }
    const Shown shown{.scene_root = *scene_root, .playback = playback, .sequence = sequence, .view = get_view(sequence)};
    refresh_cache(shown);
    toolbar_row(shown);

    // The properties are beside the tracks, or below them in a narrow window.
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float  font_size = ImGui::GetFontSize();
    const bool   is_wide   = available.x >= (40.0f * font_size);
    const ImVec2 inspector_size{
        is_wide ? std::clamp(available.x * 0.3f, 15.0f * font_size, 24.0f * font_size) : available.x,
        is_wide ? available.y : (available.y * 0.4f)
    };
    const ImVec2 spacing = ImGui::GetStyle().ItemSpacing;
    const ImVec2 tracks_size{
        is_wide ? (available.x - inspector_size.x - spacing.x) : available.x,
        is_wide ? available.y : (available.y - inspector_size.y - spacing.y)
    };
    if (ImGui::BeginChild("timeline_tracks", tracks_size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        tracks_pane(shown);
    }
    ImGui::EndChild();
    if (is_wide) {
        ImGui::SameLine();
    }
    if (ImGui::BeginChild("timeline_inspector", inspector_size)) {
        inspector(shown);
    }
    ImGui::EndChild();
}

void Timeline_window::empty_state(Scene_root& scene_root)
{
    ImGui::TextUnformatted(scene_root.get_name().c_str());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("This scene has no sequence. A sequence places the animations of the scene as clips on tracks.");
    ImGui::PopStyleColor();
    if (!scene_root.get_content_library()) {
        return;
    }
    if (gated_button("Create Sequence", *m_context.operation_stack, m_play_hold, "Create Sequence")) {
        std::shared_ptr<Animation_sequence> sequence;
        static_cast<void>(
            m_context.operation_stack->queue(
                make_sequence_entry(m_context, scene_root, sequence, "Sequence", "Add Track", [](Sequence_edit& edit) -> std::string { return add_track(edit, {}); })
            )
        );
    }
}

void Timeline_window::toolbar_row(const Shown& shown)
{
    Scene_animation& playback  = shown.playback;
    const bool       is_source = (playback.get_source() == Playback_source::sequence);
    const float      button    = ImGui::GetFrameHeight() * 1.5f;

    if (transport_button(m_imgui_renderer, c_icon_skip_previous, "To start")) {
        play_sequence(shown);
        playback.seek(playback.get_start_time());
    }
    next_toolbar_item(button);
    if (is_source && playback.is_playing()) {
        if (transport_button(m_imgui_renderer, c_icon_pause, "Pause")) {
            playback.pause();
        }
    } else if (transport_button(m_imgui_renderer, c_icon_play, "Play the sequence")) {
        play_sequence(shown);
        playback.play();
    }
    next_toolbar_item(button);
    ImGui::BeginDisabled(!is_source); // the preview is the Animation window's to stop
    if (transport_button(m_imgui_renderer, c_icon_stop, "Stop (the scene shows its authored values)")) {
        playback.stop();
    }
    ImGui::EndDisabled();
    next_toolbar_item(button);
    if (transport_button(m_imgui_renderer, c_icon_skip_next, "To end")) {
        play_sequence(shown);
        playback.seek(playback.get_end_time());
    }

    next_toolbar_item(button);
    edit_control(
        *shown.sequence, "Set Loop",
        [this, &shown]() {
            using erhe::scene::Sequence_loop;
            const erhe::property::Dependency_property& property = Animation_sequence::loop_property.get();
            const bool                                 repeats  = (shown.sequence->get_value(Animation_sequence::loop_property) == Sequence_loop::repeat);
            const std::optional<Playback_loop>         loop     = loop_button(m_imgui_renderer, repeats ? Playback_loop::repeat : Playback_loop::once);
            if (loop.has_value()) {
                const Sequence_loop value = (loop.value() == Playback_loop::repeat) ? Sequence_loop::repeat : Sequence_loop::once;
                static_cast<void>(
                    m_context.operation_stack->queue(
                        std::make_shared<Property_set_operation>(
                            shown.sequence, property, shown.sequence->read_local_state(property), erhe::property::Local_state{erhe::property::make_value(value)}
                        )
                    )
                );
            }
        }
    );

    next_toolbar_item(c_time_field_width);
    const std::optional<float> time = time_field(is_source ? playback.get_time() : 0.0f, 0.0f, m_end_time);
    if (time.has_value()) {
        play_sequence(shown);
        playback.seek(time.value());
    }
    next_toolbar_item(c_speed_field_width);
    speed_field(playback);
    next_toolbar_item(button);
    if (transport_button(m_imgui_renderer, c_icon_fit_to_page, "Frame the sequence (Home)")) {
        shown.view.frame_all = true;
    }

    const char* const autokey_label = "Autokey";
    next_toolbar_item(ImGui::CalcTextSize(autokey_label).x + ImGui::GetStyle().ItemSpacing.x + c_autokey_combo_width);
    ImGui::TextUnformatted(autokey_label);
    ImGui::SameLine();
    autokey_combo(*m_context.animation_window);

    const char* const scene_name    = shown.scene_root.get_name().c_str();
    const char* const sequence_name = shown.sequence->get_name().c_str();
    next_toolbar_item(ImGui::CalcTextSize(scene_name).x + ImGui::CalcTextSize(sequence_name).x + (4.0f * ImGui::GetStyle().ItemSpacing.x));
    ImGui::TextUnformatted(scene_name);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The scene the transport plays");
    }
    ImGui::SameLine();
    ImGui::TextDisabled("/");
    ImGui::SameLine();
    ImGui::TextUnformatted(sequence_name);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The sequence of the scene");
    }

    if (!is_source) {
        const char* const preview_label = playback.has_source() ? "(not playing: the scene previews an animation)" : "(not playing)";
        next_toolbar_item(ImGui::CalcTextSize(preview_label).x);
        ImGui::TextDisabled("%s", preview_label);
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            erhe::imgui::recorded_text(playback.get_edit_clip_refusal());
            ImGui::EndTooltip();
        }
    }
}

void Timeline_window::tracks_pane(const Shown& shown)
{
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const ImVec2 origin    = ImGui::GetCursorScreenPos();
    m_row_height   = std::floor(ImGui::GetFrameHeight() * 1.4f);
    m_header_width = std::floor(std::min(ImGui::GetFontSize() * 10.0f, available.x * 0.35f));

    const float ruler_height = std::floor(ImGui::GetTextLineHeight() + 8.0f);
    const float rows_height  = m_row_height * static_cast<float>(shown.sequence->get_arrangement().tracks.size());
    const float scrollbar    = (rows_height > (available.y - ruler_height)) ? ImGui::GetStyle().ScrollbarSize : 0.0f;
    const float canvas_width = std::max(available.x - m_header_width - scrollbar, 20.0f);

    shown.view.axis.set_screen_x(origin.x + m_header_width, canvas_width);
    if (shown.view.frame_all) {
        shown.view.frame_all = false;
        shown.view.axis.frame_range(0.0f, (m_end_time > 0.0f) ? m_end_time : c_empty_sequence_s);
    }

    edit_control(
        *shown.sequence, "Add Track",
        [this, &shown]() {
            if (ImGui::SmallButton("+ Track")) {
                queue_edit(shown, "Add Track", [](Sequence_edit& edit) -> std::string { return add_track(edit, {}); });
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Add a track");
            }
        }
    );
    ImGui::SetCursorScreenPos(ImVec2{origin.x + m_header_width, origin.y});
    ruler(shown, ImVec2{canvas_width, ruler_height});

    ImGui::SetCursorScreenPos(ImVec2{origin.x, origin.y + ruler_height});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    const bool is_open = ImGui::BeginChild("timeline_rows", ImVec2{available.x, std::max(available.y - ruler_height, m_row_height)});
    ImGui::PopStyleVar();
    if (is_open) {
        track_rows(shown, canvas_width);
    }
    ImGui::EndChild();
}

void Timeline_window::ruler(const Shown& shown, const ImVec2 size)
{
    const ImGuiIO&    io        = ImGui::GetIO();
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    Time_axis&        axis      = shown.view.axis;
    const ImVec2      min       = ImGui::GetCursorScreenPos();
    const ImVec2      max       {min.x + size.x, min.y + size.y};

    ImGui::InvisibleButton("timeline_ruler", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    const bool is_active = ImGui::IsItemActive();
    m_ruler_hovered = ImGui::IsItemHovered();
    if (is_active && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
        axis.pan_pixels(io.MouseDelta.x);
    }
    if (m_ruler_hovered && (io.MouseWheel != 0.0f)) {
        axis.zoom_around_x(io.MousePos.x, std::pow(1.15f, -io.MouseWheel));
    }
    const std::optional<float> scrub_time = axis.scrub((is_active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) ? Button_state::down : Button_state::up, io.MousePos.x);
    if (scrub_time.has_value()) {
        play_sequence(shown);
        shown.playback.seek(scrub_time.value());
    }
    if (m_ruler_hovered || axis.is_scrubbing()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    }

    draw_list->PushClipRect(min, max, true);
    draw_list->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_FrameBg));
    axis.draw_ticks(*draw_list, max.y - 5.0f, max.y, min.y + 3.0f, ImGui::GetColorU32(ImGuiCol_Separator), ImGui::GetColorU32(ImGuiCol_TextDisabled));
    if (shown.playback.get_source() == Playback_source::sequence) {
        axis.draw_playhead_marker(*draw_list, shown.playback.get_time(), min.y, max.y, c_playhead_color);
    }
    draw_list->PopClipRect();
}

void Timeline_window::track_rows(const Shown& shown, const float canvas_width)
{
    const std::size_t track_count = shown.sequence->get_arrangement().tracks.size();
    const ImVec2      origin      = ImGui::GetCursorScreenPos();
    const float       height      = std::max(m_row_height * static_cast<float>(track_count), ImGui::GetContentRegionAvail().y);
    ImDrawList* const draw_list   = ImGui::GetWindowDrawList();
    const Time_axis&  axis        = shown.view.axis;
    m_canvas_min = ImVec2{origin.x + m_header_width, origin.y};
    m_canvas_max = ImVec2{m_canvas_min.x + canvas_width, origin.y + height};

    ImGui::SetCursorScreenPos(m_canvas_min);
    ImGui::InvisibleButton(
        "timeline_canvas", ImVec2{canvas_width, height},
        ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight
    );
    canvas_input(shown);

    draw_list->PushClipRect(m_canvas_min, m_canvas_max, true);
    draw_list->AddRectFilled(m_canvas_min, m_canvas_max, ImGui::GetColorU32(ImGuiCol_FrameBg, 0.6f));
    const float start_x = axis.time_to_x(0.0f);
    const float end_x   = axis.time_to_x(m_end_time);
    if (start_x > m_canvas_min.x) {
        draw_list->AddRectFilled(m_canvas_min, ImVec2{start_x, m_canvas_max.y}, c_outside_color);
    }
    if (end_x < m_canvas_max.x) {
        draw_list->AddRectFilled(ImVec2{std::max(end_x, m_canvas_min.x), m_canvas_min.y}, m_canvas_max, c_outside_color);
    }
    draw_list->PopClipRect();

    ImGui::SetCursorScreenPos(origin);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(track_count), m_row_height);
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const std::size_t track = static_cast<std::size_t>(i);
            const float       y     = origin.y + (m_row_height * static_cast<float>(i));
            ImGui::PushID(i);
            track_header(shown, track, ImVec2{origin.x, y});
            ImGui::PopID();
            draw_track(shown, track, y);
        }
    }
    clipper.End();
    ImGui::SetCursorScreenPos(m_canvas_min);

    draw_list->PushClipRect(m_canvas_min, m_canvas_max, true);
    if (m_is_box_selecting) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const ImVec2 start{axis.time_to_x(m_box_time), m_canvas_min.y + m_box_y};
        const ImVec2 box_min{std::min(start.x, mouse.x), std::min(start.y, mouse.y)};
        const ImVec2 box_max{std::max(start.x, mouse.x), std::max(start.y, mouse.y)};
        draw_list->AddRectFilled(box_min, box_max, IM_COL32(120, 160, 240, 40));
        draw_list->AddRect      (box_min, box_max, IM_COL32(120, 160, 240, 180));
    }
    if (shown.playback.get_source() == Playback_source::sequence) {
        const float x = axis.time_to_x(shown.playback.get_time());
        draw_list->AddLine(ImVec2{x, m_canvas_min.y}, ImVec2{x, m_canvas_max.y}, c_playhead_color, 1.5f);
    }
    draw_list->PopClipRect();
    if (track_count == 0) {
        draw_list->AddText(ImVec2{m_canvas_min.x + 8.0f, m_canvas_min.y + 6.0f}, ImGui::GetColorU32(ImGuiCol_TextDisabled), "No tracks");
    }
}

auto Timeline_window::is_track_shown_muted(const Shown& shown, const std::size_t track) const -> bool
{
    return shown.sequence->get_arrangement().tracks[track].muted;
}

void Timeline_window::track_header(const Shown& shown, const std::size_t track, const ImVec2 position)
{
    const bool  is_muted = is_track_shown_muted(shown, track);
    const float button_y = position.y + std::floor((m_row_height - ImGui::GetFrameHeight()) * 0.5f);
    ImGui::SetCursorScreenPos(ImVec2{position.x, button_y});
    edit_control(
        *shown.sequence, "Mute Track",
        [this, &shown, track, is_muted]() {
            if (is_muted) {
                ImGui::PushStyleColor(ImGuiCol_Button, c_muted_button);
            }
            const bool is_pressed = ImGui::Button("M", ImVec2{ImGui::GetFrameHeight(), ImGui::GetFrameHeight()});
            if (is_muted) {
                ImGui::PopStyleColor();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(is_muted ? "Muted: the clips of the track drive nothing. Press to unmute" : "Mute the track: its clips drive nothing and keep their place");
            }
            if (is_pressed) {
                queue_edit(
                    shown, is_muted ? "Unmute Track" : "Mute Track",
                    [track, is_muted](Sequence_edit& edit) -> std::string { return edit_track(edit, track, Track_values{.name = {}, .muted = !is_muted}); }
                );
            }
        }
    );
    const float name_x = position.x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
    track_name(shown, track, ImVec2{name_x, button_y}, (position.x + m_header_width) - name_x - ImGui::GetStyle().ItemInnerSpacing.x);
}

void Timeline_window::track_name(const Shown& shown, const std::size_t track, const ImVec2 position, const float width)
{
    const std::string& name = shown.sequence->get_arrangement().tracks[track].name;
    ImGui::SetCursorScreenPos(position);
    if (m_renamed_track == std::optional<std::size_t>{track}) {
        if (m_rename_starts) {
            ImGui::SetKeyboardFocusHere();
            m_rename_starts = false;
        }
        ImGui::SetNextItemWidth(width);
        ImGui::InputText("##track_rename", &m_rename_text, ImGuiInputTextFlags_AutoSelectAll);
        if (ImGui::IsItemDeactivated()) {
            m_renamed_track.reset();
            if (ImGui::IsItemDeactivatedAfterEdit() && !m_rename_text.empty() && (m_rename_text != name)) { // Escape gives the old text back
                queue_edit(
                    shown, "Rename Track",
                    [track, text = m_rename_text](Sequence_edit& edit) -> std::string { return edit_track(edit, track, Track_values{.name = text, .muted = {}}); }
                );
            }
        }
        return;
    }
    edit_control(
        *shown.sequence, "Rename Track",
        [this, &name, track, width]() {
            ImGui::InvisibleButton("track_name", ImVec2{std::max(width, 1.0f), ImGui::GetFrameHeight()});
            erhe::imgui::set_item_debug_label(name);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s\nDouble-click to rename", name.c_str());
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    m_renamed_track = track;
                    m_rename_text   = name;
                    m_rename_starts = true;
                }
            }
        }
    );
    const ImVec4 clip_rect{position.x, position.y, position.x + width, position.y + ImGui::GetFrameHeight()};
    ImGui::GetWindowDrawList()->AddText(
        nullptr, 0.0f, ImVec2{position.x, position.y + ImGui::GetStyle().FramePadding.y},
        ImGui::GetColorU32(is_track_shown_muted(shown, track) ? ImGuiCol_TextDisabled : ImGuiCol_Text),
        name.data(), name.data() + name.size(), 0.0f, &clip_rect
    );
}

auto Timeline_window::get_clip_x0(const Shown& shown, const Animation_clip& clip) const -> float
{
    return shown.view.axis.time_to_x(clip.start);
}

auto Timeline_window::get_clip_x1(const Shown& shown, const Animation_clip& clip) const -> float
{
    return std::max(shown.view.axis.time_to_x(clip.get_end_time()), get_clip_x0(shown, clip) + c_min_clip_width_px);
}

auto Timeline_window::find_clip_at(const Shown& shown, const ImVec2 position) const -> std::optional<std::size_t>
{
    const Animation_arrangement& arrangement = shown.sequence->get_arrangement();
    const float                  row         = std::floor((position.y - m_canvas_min.y) / m_row_height);
    if ((row < 0.0f) || (row >= static_cast<float>(arrangement.tracks.size()))) {
        return {};
    }
    std::optional<std::size_t> found;
    float                      best = c_clip_hit_margin_px;
    for (const std::size_t i : get_track_clips(static_cast<std::size_t>(row))) {
        const Animation_clip& clip     = arrangement.clips[i];
        const float           x0       = get_clip_x0(shown, clip);
        const float           x1       = get_clip_x1(shown, clip);
        const float           distance = std::max({x0 - position.x, position.x - x1, 0.0f});
        if (distance <= best) { // the later of two that touch, as it is drawn over the other
            best  = distance;
            found = i;
        }
    }
    return found;
}

void Timeline_window::canvas_input(const Shown& shown)
{
    const ImGuiIO&            io          = ImGui::GetIO();
    const bool                is_hovered  = ImGui::IsItemHovered();
    const bool                is_active   = ImGui::IsItemActive();
    Time_axis&                axis        = shown.view.axis;
    std::vector<std::size_t>& selection   = shown.view.selection;
    const Animation_arrangement& arrangement = shown.sequence->get_arrangement();

    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY); // the wheel zooms here and scrolls the rows over the headers
    if (is_active && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) || ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
        axis.pan_pixels(io.MouseDelta.x);
        ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);
    }
    if (is_hovered && (io.MouseWheel != 0.0f)) {
        axis.zoom_around_x(io.MousePos.x, std::pow(1.15f, -io.MouseWheel));
    }
    if ((is_hovered || m_ruler_hovered || ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Home)) {
        shown.view.frame_all = true;
    }

    const std::optional<std::size_t> hovered_clip = (is_hovered && !m_is_box_selecting) ? find_clip_at(shown, io.MousePos) : std::optional<std::size_t>{};
    if (is_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (!hovered_clip.has_value()) {
            m_is_box_selecting = true;
            m_box_time         = axis.x_to_time(io.MousePos.x);
            m_box_y            = io.MousePos.y - m_canvas_min.y;
        } else if (io.KeyCtrl) {
            if (is_selected(shown.view, hovered_clip.value())) {
                std::erase(selection, hovered_clip.value());
            } else {
                selection.push_back(hovered_clip.value());
            }
            on_selection_changed(shown);
        } else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            open_clip(shown, hovered_clip.value());
        } else {
            selection.assign(1, hovered_clip.value());
            on_selection_changed(shown);
        }
    }

    if (m_is_box_selecting && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        m_is_box_selecting = false;
        if (!io.KeyCtrl) {
            selection.clear();
        }
        const ImVec2 start{axis.time_to_x(m_box_time), m_canvas_min.y + m_box_y};
        const ImVec2 box_min{std::min(start.x, io.MousePos.x), std::min(start.y, io.MousePos.y)};
        const ImVec2 box_max{std::max(start.x, io.MousePos.x), std::max(start.y, io.MousePos.y)};
        const bool   is_box = ((box_max.x - box_min.x) > c_box_threshold_px) || ((box_max.y - box_min.y) > c_box_threshold_px);
        for (std::size_t i = 0, end = arrangement.clips.size(); is_box && (i < end); ++i) {
            const Animation_clip& clip = arrangement.clips[i];
            const float           y    = m_canvas_min.y + (m_row_height * static_cast<float>(clip.track));
            const bool            is_inside =
                (get_clip_x1(shown, clip) >= box_min.x) && (get_clip_x0(shown, clip) <= box_max.x) &&
                ((y + m_row_height)       >= box_min.y) && (y                        <= box_max.y);
            if (is_inside && !is_selected(shown.view, i)) {
                selection.push_back(i);
            }
        }
        on_selection_changed(shown);
    }

    if (hovered_clip.has_value() && !is_active) {
        clip_tooltip(shown, hovered_clip.value());
    }
}

void Timeline_window::clip_tooltip(const Shown& shown, const std::size_t clip_index) const
{
    const Animation_clip&                         clip      = shown.sequence->get_arrangement().clips[clip_index];
    const std::shared_ptr<erhe::scene::Animation> animation = clip.animation.lock();
    const bool                                    is_muted  = clip.muted || is_track_shown_muted(shown, clip.track);
    const bool                                    takes_keys =
        (shown.playback.get_source() == Playback_source::sequence) && (shown.playback.get_edit_clip() == std::optional<std::size_t>{clip_index});
    ImGui::SetTooltip(
        "%s\nAnimation: %s\nClip: %.3f s to %.3f s\nSource: %.3f s to %.3f s%s\nSpeed: %g, repeat: %g\nBefore: %s, after: %s%s%s%s",
        m_clip_labels[clip_index].c_str(),
        animation ? animation->get_name().c_str() : "(none)",
        static_cast<double>(clip.start), static_cast<double>(clip.get_end_time()),
        static_cast<double>(clip.source_in), static_cast<double>(clip.source_out),
        (clip.direction == erhe::scene::Clip_direction::reverse) ? ", reversed" : "",
        static_cast<double>(clip.speed), static_cast<double>(clip.repeat_count),
        (clip.before == erhe::scene::Clip_hold::hold) ? "hold" : "release",
        (clip.after  == erhe::scene::Clip_hold::hold) ? "hold" : "release",
        is_muted   ? "\nMuted"                       : "",
        takes_keys ? "\nNew keys go into this clip" : "",
        animation  ? "\nDouble-click to edit the animation" : ""
    );
}

void Timeline_window::draw_track(const Shown& shown, const std::size_t track, const float y)
{
    const Animation_arrangement& arrangement = shown.sequence->get_arrangement();
    ImDrawList* const            draw_list   = ImGui::GetWindowDrawList();
    draw_list->AddLine(
        ImVec2{m_canvas_min.x - m_header_width, y + m_row_height - 1.0f}, ImVec2{m_canvas_max.x, y + m_row_height - 1.0f}, ImGui::GetColorU32(ImGuiCol_Separator, 0.6f)
    );

    draw_list->PushClipRect(ImVec2{m_canvas_min.x, y}, ImVec2{m_canvas_max.x, y + m_row_height}, true);
    const float top    = y + 5.0f;
    const float bottom = y + m_row_height - 6.0f;
    for (const std::size_t i : get_track_clips(track)) {
        const Animation_clip& clip = arrangement.clips[i];
        const Hold_span&      span = m_hold_spans[i];
        draw_hatch(*draw_list, ImVec2{shown.view.axis.time_to_x(span.before_start), top}, ImVec2{get_clip_x0(shown, clip), bottom}, m_canvas_min, m_canvas_max, Hatch::before);
        draw_hatch(*draw_list, ImVec2{get_clip_x1(shown, clip), top}, ImVec2{shown.view.axis.time_to_x(span.after_end), bottom}, m_canvas_min, m_canvas_max, Hatch::after);
    }
    for (const std::size_t i : get_track_clips(track)) {
        draw_clip(shown, i, y);
    }
    draw_list->PopClipRect();
}

void Timeline_window::draw_clip(const Shown& shown, const std::size_t clip_index, const float y)
{
    const Animation_clip& clip = shown.sequence->get_arrangement().clips[clip_index];
    const Time_axis&      axis = shown.view.axis;
    const ImVec2          min{get_clip_x0(shown, clip), y + 2.0f};
    const ImVec2          max{get_clip_x1(shown, clip), y + m_row_height - 3.0f};
    if ((max.x < m_canvas_min.x) || (min.x > m_canvas_max.x)) {
        return;
    }
    ImDrawList* const draw_list  = ImGui::GetWindowDrawList();
    const bool        is_missing = clip.animation.expired();
    const bool        is_muted   = clip.muted || is_track_shown_muted(shown, clip.track);
    const bool        takes_keys =
        (shown.playback.get_source() == Playback_source::sequence) && (shown.playback.get_edit_clip() == std::optional<std::size_t>{clip_index});
    constexpr float rounding = 3.0f;
    draw_list->AddRectFilled(min, max, is_missing ? c_missing_color  : (is_muted ? c_muted_color        : c_clip_color),        rounding);
    draw_list->AddRect      (min, max, is_missing ? c_missing_border : (is_muted ? c_muted_border_color : c_clip_border_color), rounding);

    const float visible_x0 = std::max(min.x, m_canvas_min.x);
    const float visible_x1 = std::min(max.x, m_canvas_max.x);

    // Where a repeat ends and the next starts
    const float repeat_px = (clip.source_out - clip.source_in) / clip.speed / axis.get_time_per_pixel();
    if ((clip.repeat_count > 1.0f) && (repeat_px >= c_min_tick_px)) {
        const float first = std::max(1.0f, std::floor((visible_x0 - min.x) / repeat_px));
        for (float x = min.x + (first * repeat_px); x < (visible_x1 - 1.0f); x += repeat_px) {
            draw_list->AddLine(ImVec2{x, min.y + 1.0f}, ImVec2{x, max.y - 1.0f}, c_clip_mark_color, 1.0f);
        }
    }

    // The label stays in sight while the start of the clip is panned out
    const float center_y = std::floor((min.y + max.y) * 0.5f);
    const float text_y   = center_y - std::floor(ImGui::GetFontSize() * 0.5f);
    float       text_x   = visible_x0 + 5.0f;
    if (takes_keys) {
        constexpr float size     = 4.5f;
        const ImVec2    center   {text_x + size, center_y};
        draw_list->AddRectFilled(ImVec2{min.x + 1.0f, max.y - 3.0f}, ImVec2{max.x - 1.0f, max.y}, c_edit_clip_color, 1.0f);
        if ((visible_x1 - text_x) > (2.0f * size)) {
            draw_list->AddNgonFilled(center, size, c_edit_clip_color, 4);
        }
        text_x += (2.0f * size) + 4.0f;
    }
    const bool is_reversed = (clip.direction == erhe::scene::Clip_direction::reverse);
    if (is_reversed) {
        text_x += draw_reverse_arrow(*draw_list, text_x, center_y, visible_x1);
    }
    const std::string& label = m_clip_labels[clip_index];
    const ImVec4       clip_rect{visible_x0, min.y, visible_x1 - 3.0f, max.y};
    draw_list->AddText(nullptr, 0.0f, ImVec2{text_x, text_y}, is_muted ? c_muted_text_color : ImGui::GetColorU32(ImGuiCol_Text), label.data(), label.data() + label.size(), 0.0f, &clip_rect);
    if (is_reversed) { // and on to the end of the clip behind the label
        for (float x = text_x + ImGui::CalcTextSize(label.data(), label.data() + label.size()).x + c_arrow_spacing_px; x < visible_x1; x += c_arrow_spacing_px) {
            draw_reverse_arrow(*draw_list, x, center_y, visible_x1);
        }
    }

    if (is_selected(shown.view, clip_index)) {
        draw_list->AddRect(min, max, c_selected_color, rounding, 2.0f);
    }
}

void Timeline_window::inspector(const Shown& shown)
{
    const std::vector<std::size_t>& selection = shown.view.selection;
    if (selection.size() != 1) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (selection.empty()) {
            ImGui::TextWrapped("Select a clip to see its properties.");
        } else {
            ImGui::TextWrapped("%d clips selected. Select one to see its properties.", static_cast<int>(selection.size()));
        }
        ImGui::PopStyleColor();
        return;
    }
    const std::size_t clip = selection.front();
    m_property_editor.reset();
    m_property_editor.push_group({Property_row_id::timeline_clip, clip}, std::string{m_clip_labels[clip]}, ImGuiTreeNodeFlags_DefaultOpen);
    m_property_rows.add_sub_object_rows(m_property_editor, shown.sequence, clip, Property_row_headers::hidden);
    m_property_editor.pop_group();
    m_property_editor.show_entries();
}

} // namespace editor
