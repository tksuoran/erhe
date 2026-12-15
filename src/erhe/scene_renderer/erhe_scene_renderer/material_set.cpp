#include "erhe_scene_renderer/material_set.hpp"

#include "erhe_scene_renderer/material_buffer.hpp"
#include "erhe_scene_renderer/shadow_caster_class.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/compute_command_encoder.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/multi_copy_buffer.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/texture_heap.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>

namespace erhe::scene_renderer {

static_assert(std::tuple_size_v<decltype(Material_slot::layer_slots)> == erhe::primitive::max_layer_material_count);

// The GPU half, held apart only so that a membership-only set costs nothing
// and needs no device (R16). Buffer and heap are always reset and rewritten
// together: a heap handle baked into a record is meaningless in any other
// heap, and, with the record persisting, meaningless once this heap drops the
// allocation.
//
// Frames in flight: update() runs on the thread that prepares a frame and
// bind() / unbind() may run on the thread that records the previous one, so
// every write produces a new buffer copy AND a heap of its own, and the pair
// a frame binds is the pair update() published for that frame
// (Multi_copy_buffer::publish() for the buffer, frame_heaps for the heap).
// A heap is reset only when no unretired frame was published with it, the
// same rule the buffer copies follow, so the heap a recording thread binds is
// never the one being repopulated.
class Material_set::Gpu
{
public:
    Gpu(const Material_set_create_info& create_info)
        : device{*create_info.graphics_device}
        , fallback_texture{*create_info.fallback_texture}
        , fallback_sampler{*create_info.fallback_sampler}
        , bind_group_layout{create_info.bind_group_layout}
        , max_textures{create_info.max_textures}
        , material_buffer{*create_info.graphics_device, *create_info.material_interface}
        , buffer{
            *create_info.graphics_device,
            erhe::graphics::Multi_copy_buffer_create_info{
                .initial_copy_byte_count = create_info.initial_material_count *
                    create_info.material_interface->material_struct.get_size_bytes(),
                .copy_count              = 0,
                .buffer_target           = create_info.material_interface->material_block.get_binding_target(),
                .binding_point           = create_info.material_interface->material_block.get_binding_point(),
                .debug_label             = create_info.debug_label
            }
        }
    {
        const std::size_t frames_in_flight = device.get_number_of_frames_in_flight();
        ERHE_VERIFY(frames_in_flight >= 1);
        frame_heaps.resize(frames_in_flight);
    }

    class Heap
    {
    public:
        std::unique_ptr<erhe::graphics::Texture_heap> texture_heap;
        uint64_t                                      last_used_frame{0};
        bool                                          used           {false};  // last_used_frame is meaningful
    };

    // What bind() / unbind() of one device frame use; written by publish()
    // for that frame only.
    class Frame_heap
    {
    public:
        uint64_t                      frame       {0};
        bool                          published   {false};
        erhe::graphics::Texture_heap* texture_heap{nullptr};
    };

    // A heap no unretired frame was published with, other than the current
    // one; a new heap when every other heap is still in flight. The heap
    // count reaches a high-water mark (frames in flight + 1 for an owner that
    // writes at most once per frame) and stays there.
    [[nodiscard]] auto acquire_write_heap() -> std::size_t
    {
        for (std::size_t i = 0, end = heaps.size(); i < end; ++i) {
            if (i == current_heap) {
                continue;
            }
            const Heap& heap = heaps[i];
            if (!heap.used || device.is_frame_completed(heap.last_used_frame)) {
                return i;
            }
        }
        heaps.push_back(
            Heap{
                .texture_heap = std::make_unique<erhe::graphics::Texture_heap>(
                    device,
                    fallback_texture,
                    fallback_sampler,
                    bind_group_layout,
                    max_textures
                )
            }
        );
        return heaps.size() - 1;
    }

    // Names the current buffer copy and heap as the pair the caller's frame
    // binds, and stamps both as used by that frame.
    void publish()
    {
        buffer.publish();
        const uint64_t frame = device.get_frame_index();
        Frame_heap& frame_heap = frame_heaps[static_cast<std::size_t>(frame % frame_heaps.size())];
        frame_heap.frame        = frame;
        frame_heap.published    = true;
        frame_heap.texture_heap = nullptr;
        if (current_heap == invalid_heap) {
            return;
        }
        Heap& heap = heaps[current_heap];
        heap.last_used_frame    = frame;
        heap.used               = true;
        frame_heap.texture_heap = heap.texture_heap.get();
    }

    // The heap published for the caller's frame; ERHE_VERIFY it was
    // published (update() runs once per frame before the frame's first
    // bind) and that an update has written one.
    [[nodiscard]] auto get_frame_heap() const -> erhe::graphics::Texture_heap&
    {
        const uint64_t    frame      = device.get_frame_index();
        const Frame_heap& frame_heap = frame_heaps[static_cast<std::size_t>(frame % frame_heaps.size())];
        ERHE_VERIFY(frame_heap.published && (frame_heap.frame == frame));
        ERHE_VERIFY(frame_heap.texture_heap != nullptr);
        return *frame_heap.texture_heap;
    }

    static constexpr std::size_t invalid_heap = static_cast<std::size_t>(-1);

    erhe::graphics::Device&                           device;
    const erhe::graphics::Texture&                    fallback_texture;
    const erhe::graphics::Sampler&                    fallback_sampler;
    const erhe::graphics::Bind_group_layout*          bind_group_layout;
    std::size_t                                       max_textures;
    Material_buffer                                   material_buffer;
    erhe::graphics::Multi_copy_buffer                 buffer;
    // Grows on demand, never shrinks; the heap objects do not move when the
    // vector reallocates, so frame_heaps may point at them.
    std::vector<Heap>                                 heaps;
    std::size_t                                       current_heap{invalid_heap};
    // One entry per device frame in flight, indexed by frame % size.
    std::vector<Frame_heap>                           frame_heaps;
    // Slot-ordered view of the table, holes null. A member so the per-write
    // allocation is amortized. Read by update() only.
    std::vector<const erhe::primitive::Material*>     slot_materials;
    // Slot-ordered layer slots of each record, beside slot_materials.
    std::vector<std::array<uint32_t, 8>>              slot_layers;
    bool                                              force_dirty {true};
    std::size_t                                       write_count {0};
    std::size_t                                       written_byte_count{0};
};

// Reserves default_material_slot_index and
// vertex_colored_default_material_slot_index. The slots are alive - so they
// are covered by every GPU write and by get_slot_count() - carry no Material,
// and are reachable by no lookup: they are in neither m_index_by_material nor
// m_free_slots, which is what keeps allocate_slot() from ever handing them out
// and release_slot_if_unreferenced() from ever freeing them.
void Material_set::reserve_default_slots()
{
    ERHE_VERIFY(m_materials.empty());
    for (uint32_t index = 0; index < first_material_slot_index; ++index) {
        Material_slot& slot = m_materials.emplace_back();
        slot.alive = true;
    }
}

Material_set::Material_set()
{
    reserve_default_slots();
}

Material_set::Material_set(const Material_set_create_info& create_info)
{
    reserve_default_slots();
    ERHE_VERIFY(create_info.graphics_device    != nullptr);
    ERHE_VERIFY(create_info.material_interface != nullptr);
    ERHE_VERIFY(create_info.fallback_texture   != nullptr);
    ERHE_VERIFY(create_info.fallback_sampler   != nullptr);
    m_gpu = std::make_unique<Gpu>(create_info);
}

Material_set::~Material_set() noexcept = default;

auto Material_set::has_gpu() const -> bool
{
    return m_gpu != nullptr;
}

auto Material_set::get_write_count() const -> std::size_t
{
    return m_gpu ? m_gpu->write_count : 0;
}

auto Material_set::get_written_byte_count() const -> std::size_t
{
    return m_gpu ? m_gpu->written_byte_count : 0;
}

auto Material_set::get_tint_caster_serial() const -> uint64_t
{
    return m_tint_caster_serial;
}

auto Material_set::has_tint_caster_change() const -> bool
{
    const auto is_changed = [](const Material_slot& slot) -> bool {
        return slot.recorded_serial != slot.material->get_change_serial();
    };
    for (const Material_slot& slot : m_materials) {
        if (!slot.alive || !slot.material || (slot.use_count == 0)) {
            continue;
        }
        if (get_shadow_caster_class(slot.material.get(), Shadow_tint::enabled) != Shadow_caster_class::tint) {
            continue;
        }
        if (is_changed(slot)) {
            return true;
        }
        for (const uint32_t layer_index : slot.layer_slots) {
            if ((layer_index != Material_slot_id::invalid_index) && is_changed(m_materials[layer_index])) {
                return true;
            }
        }
    }
    return false;
}

void Material_set::invalidate()
{
    if (m_gpu) {
        m_gpu->force_dirty = true;
    }
}

void Material_set::update(erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_PROFILE_FUNCTION();
    ERHE_VERIFY(m_gpu);

    // Layer members first: the slots a layered record names are covered by the write below.
    sync_layer_materials();

    // One integer compare per live member. Every write to what a record is
    // built from advances the material's change serial - the colour picker
    // drag and the MCP edit_material tool go through Material's setters and so
    // through on_property_changed, and a texture graph bake that lands a
    // different texture behind a slot's reference notifies the material - so a
    // serial that did not move means the record this slot already carries is
    // still the record write_records() would produce.
    bool dirty = m_gpu->force_dirty || m_membership_dirty;
    if (!dirty) {
        for (const Material_slot& slot : m_materials) {
            if (!slot.alive || (slot.material == nullptr)) {
                continue;
            }
            if (slot.recorded_serial != slot.material->get_change_serial()) {
                dirty = true;
                break;
            }
        }
    }
    if (!dirty) {
        // The copy and heap already current serve this frame too.
        m_gpu->publish();
        return;
    }

    // Before the loop below records the serials.
    if (m_gpu->force_dirty || has_tint_caster_change()) {
        ++m_tint_caster_serial;
    }

    m_membership_dirty = false;
    m_gpu->force_dirty = false;

    const std::size_t slot_count = get_slot_count();
    ERHE_VERIFY(slot_count >= first_material_slot_index); // the reserved default slots are always live
    m_gpu->slot_materials.clear();
    m_gpu->slot_materials.resize(slot_count, nullptr);
    m_gpu->slot_layers.clear();
    m_gpu->slot_layers.resize(slot_count, c_no_layer_slots);
    // The write below covers every slot, so every live slot's serial is
    // recorded here - including the ones whose material did not change and the
    // ones allocated since the previous write.
    for (std::size_t i = 0; i < slot_count; ++i) {
        Material_slot& slot = m_materials[i];
        if (!slot.alive) {
            continue;
        }
        m_gpu->slot_materials[i] = slot.material.get();
        m_gpu->slot_layers[i]    = slot.layer_slots;
        if (slot.material != nullptr) {
            slot.recorded_serial = slot.material->get_change_serial();
        }
    }

    // The heap is repopulated by the record write that follows, and by nothing
    // else, so it is reset here and only here - and it is a heap no
    // unretired frame binds (Gpu::acquire_write_heap).
    const std::size_t heap_index = m_gpu->acquire_write_heap();
    erhe::graphics::Texture_heap& texture_heap = *m_gpu->heaps[heap_index].texture_heap;
    texture_heap.reset_heap(command_buffer);

    const std::size_t entry_byte_count = m_gpu->material_buffer.get_record_byte_count();
    const std::size_t byte_count       = slot_count * entry_byte_count;

    const std::span<std::byte> gpu_data = m_gpu->buffer.begin_write(byte_count);
    m_gpu->material_buffer.write_records(gpu_data, texture_heap, m_gpu->slot_materials, m_gpu->slot_layers);
    m_gpu->buffer.commit(byte_count);
    m_gpu->current_heap = heap_index;
    m_gpu->publish();
    ++m_gpu->write_count;
    m_gpu->written_byte_count += byte_count;
}

// bind() / unbind() read only what update() published for the caller's
// frame (Gpu::publish), so they may run on the thread that records frame F
// while the thread that prepares frame F + 1 runs update().
auto Material_set::bind(erhe::graphics::Render_command_encoder& encoder) -> bool
{
    ERHE_VERIFY(m_gpu);
    const bool buffer_bound = m_gpu->buffer.bind(encoder);
    m_gpu->get_frame_heap().bind(encoder);
    return buffer_bound;
}

auto Material_set::bind(erhe::graphics::Compute_command_encoder& encoder) -> bool
{
    ERHE_VERIFY(m_gpu);
    const bool buffer_bound = m_gpu->buffer.bind(encoder);
    m_gpu->get_frame_heap().bind(encoder);
    return buffer_bound;
}

void Material_set::unbind(erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_VERIFY(m_gpu);
    m_gpu->get_frame_heap().unbind(command_buffer);
}

auto Material_set::allocate_slot(const std::shared_ptr<erhe::primitive::Material>& material) -> uint32_t
{
    ERHE_VERIFY(material);
    const auto i = m_index_by_material.find(material.get());
    if (i != m_index_by_material.end()) {
        return i->second;
    }

    uint32_t index = 0;
    if (!m_free_slots.empty()) {
        index = m_free_slots.back();
        m_free_slots.pop_back();
    } else {
        index = static_cast<uint32_t>(m_materials.size());
        m_materials.emplace_back();
    }

    Material_slot& slot = m_materials[index];
    // The generation was bumped when the slot was freed, so a Material_slot_id
    // issued for the previous occupant no longer validates.
    slot.material        = material;
    slot.in_library      = false;
    slot.use_count       = 0;
    slot.layer_use_count = 0;
    slot.layer_slots     = c_no_layer_slots;
    slot.layer_serial.reset();
    slot.alive           = true;
    // A reused slot must not carry the previous occupant's recorded serial
    // into the first update after the reuse, and a slot that has never been
    // written must be gathered whatever serial its material carries.
    slot.recorded_serial.reset();
    m_index_by_material.emplace(material.get(), index);
    m_membership_dirty = true;
    return index;
}

void Material_set::release_slot_if_unreferenced(const uint32_t index)
{
    ERHE_VERIFY(index < m_materials.size());
    if (!m_materials[index].alive || m_materials[index].in_library || (m_materials[index].use_count > 0)) {
        return;
    }
    // Held as a layer at most: its own layers go first, which may free this slot through a cycle.
    release_layer_slots(index);
    Material_slot& slot = m_materials[index];
    if (!slot.alive || (slot.layer_use_count > 0)) {
        return;
    }
    m_index_by_material.erase(slot.material.get());
    slot.material.reset();
    slot.alive = false;
    ++slot.generation;
    m_free_slots.push_back(index);
    m_membership_dirty = true;
}

void Material_set::release_layer_slots(const uint32_t index)
{
    // Cleared before the releases, which can come back to this slot through a cycle.
    const std::array<uint32_t, 8> layer_slots = m_materials[index].layer_slots;
    m_materials[index].layer_slots = c_no_layer_slots;
    m_materials[index].layer_serial.reset();
    for (const uint32_t layer_index : layer_slots) {
        if (layer_index == Material_slot_id::invalid_index) {
            continue;
        }
        Material_slot& layer = m_materials[layer_index];
        ERHE_VERIFY(layer.alive && (layer.layer_use_count > 0));
        --layer.layer_use_count;
        release_slot_if_unreferenced(layer_index);
    }
}

void Material_set::sync_layer_materials()
{
    // By index: allocate_slot() can grow the table, and a slot it appends is visited by this same loop.
    for (std::size_t i = first_material_slot_index; i < m_materials.size(); ++i) {
        if (!m_materials[i].alive || !m_materials[i].material) {
            continue;
        }
        const bool held_outside = m_materials[i].in_library || (m_materials[i].use_count > 0);
        if (!held_outside) {
            continue; // release_slot_if_unreferenced() already let its layers go
        }
        const uint64_t serial = m_materials[i].material->get_change_serial();
        if (m_materials[i].layer_serial == serial) {
            continue;
        }
        // The new references first, so a layer in both lists never drops to zero in between.
        const erhe::primitive::Layer_materials layers = m_materials[i].material->get_layer_materials();
        std::array<uint32_t, 8> new_slots = c_no_layer_slots;
        for (std::size_t layer = 0; layer < layers.size(); ++layer) {
            if (!layers[layer]) {
                continue;
            }
            new_slots[layer] = allocate_slot(layers[layer]);
            ++m_materials[new_slots[layer]].layer_use_count;
        }
        const std::array<uint32_t, 8> old_slots = m_materials[i].layer_slots;
        m_materials[i].layer_slots  = new_slots;
        m_materials[i].layer_serial = serial;
        for (const uint32_t layer_index : old_slots) {
            if (layer_index == Material_slot_id::invalid_index) {
                continue;
            }
            ERHE_VERIFY(m_materials[layer_index].layer_use_count > 0);
            --m_materials[layer_index].layer_use_count;
            release_slot_if_unreferenced(layer_index);
        }
    }
}

auto Material_set::get_layer_slots(const uint32_t index) const -> const std::array<uint32_t, 8>&
{
    ERHE_VERIFY(index < m_materials.size());
    return m_materials[index].layer_slots;
}

void Material_set::sync_library(const std::span<const std::shared_ptr<erhe::primitive::Material>> materials)
{
    // Reconciled by difference, not by rebuild: the slot a material already
    // holds must survive a library update that did not mention it, or every
    // cached record naming that slot would have to be rewritten.
    for (const std::shared_ptr<erhe::primitive::Material>& material : materials) {
        if (!material) {
            continue;
        }
        const uint32_t index = allocate_slot(material);
        m_materials[index].in_library = true;
    }

    for (std::size_t i = default_material_slot_index + 1, end = m_materials.size(); i < end; ++i) {
        Material_slot& slot = m_materials[i];
        if (!slot.alive || !slot.in_library) {
            continue;
        }
        const erhe::primitive::Material* material = slot.material.get();
        const bool still_in_library = std::any_of(
            materials.begin(),
            materials.end(),
            [material](const std::shared_ptr<erhe::primitive::Material>& entry) { return entry.get() == material; }
        );
        if (!still_in_library) {
            slot.in_library = false;
            release_slot_if_unreferenced(static_cast<uint32_t>(i));
        }
    }
}

auto Material_set::add_ref(const std::shared_ptr<erhe::primitive::Material>& material) -> Material_slot_id
{
    if (!material) {
        return Material_slot_id{};
    }
    const uint32_t index = allocate_slot(material);
    Material_slot& slot = m_materials[index];
    ++slot.use_count;
    return Material_slot_id{.index = index, .generation = slot.generation};
}

void Material_set::release(const erhe::primitive::Material* material)
{
    if (material == nullptr) {
        return;
    }
    const auto i = m_index_by_material.find(material);
    if (i == m_index_by_material.end()) {
        return;
    }
    const uint32_t index = i->second;
    Material_slot& slot = m_materials[index];
    ERHE_VERIFY(slot.use_count > 0);
    --slot.use_count;
    release_slot_if_unreferenced(index);
}

void Material_set::sync_object_materials(
    const uint64_t                                                    object_key,
    const std::span<const std::shared_ptr<erhe::primitive::Material>> materials
)
{
    // Apply the DIFFERENCE, so a material shared between the old and the new
    // list keeps a positive count throughout and never loses its slot in
    // between - records naming it stay valid across the reassignment.
    std::vector<std::shared_ptr<erhe::primitive::Material>> next;
    for (const std::shared_ptr<erhe::primitive::Material>& material : materials) {
        if (!material) {
            continue;
        }
        const bool already_listed = std::any_of(
            next.begin(),
            next.end(),
            [&material](const std::shared_ptr<erhe::primitive::Material>& entry) { return entry == material; }
        );
        if (!already_listed) {
            next.push_back(material);
        }
    }

    std::vector<std::shared_ptr<erhe::primitive::Material>>& previous = m_object_materials[object_key];
    for (const std::shared_ptr<erhe::primitive::Material>& material : next) {
        const bool held = std::any_of(
            previous.begin(),
            previous.end(),
            [&material](const std::shared_ptr<erhe::primitive::Material>& entry) { return entry == material; }
        );
        if (!held) {
            static_cast<void>(add_ref(material));
        }
    }
    for (const std::shared_ptr<erhe::primitive::Material>& material : previous) {
        const bool kept = std::any_of(
            next.begin(),
            next.end(),
            [&material](const std::shared_ptr<erhe::primitive::Material>& entry) { return entry == material; }
        );
        if (!kept) {
            release(material.get());
        }
    }
    previous = std::move(next);
}

void Material_set::release_object_materials(const uint64_t object_key)
{
    const auto i = m_object_materials.find(object_key);
    if (i == m_object_materials.end()) {
        return;
    }
    // Move the list out first: release() can drop the last reference and
    // destroy the Material, and the map entry being iterated is what holds it.
    const std::vector<std::shared_ptr<erhe::primitive::Material>> materials = std::move(i->second);
    m_object_materials.erase(i);
    for (const std::shared_ptr<erhe::primitive::Material>& material : materials) {
        release(material.get());
    }
}

void Material_set::enqueue_object_materials(
    const uint64_t                                                    object_key,
    const std::span<const std::shared_ptr<erhe::primitive::Material>> materials
)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(
        Pending_op{
            .object_key = object_key,
            .materials  = std::vector<std::shared_ptr<erhe::primitive::Material>>{materials.begin(), materials.end()},
            .release    = false
        }
    );
}

void Material_set::enqueue_release_object(const uint64_t object_key)
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    m_pending.push_back(Pending_op{.object_key = object_key, .materials = {}, .release = true});
}

void Material_set::flush_pending()
{
    std::vector<Pending_op>& pending = m_flushing;
    {
        const std::lock_guard<std::mutex> lock{m_pending_mutex};
        ERHE_VERIFY(pending.empty());
        pending.swap(m_pending);
    }
    // In enqueue order: a register / unregister pair for one object means
    // different things in either order.
    for (const Pending_op& op : pending) {
        if (op.release) {
            release_object_materials(op.object_key);
        } else {
            sync_object_materials(op.object_key, op.materials);
        }
    }
    pending.clear();
}

auto Material_set::get_pending_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_pending_mutex};
    return m_pending.size();
}

auto Material_set::find(const erhe::primitive::Material* material) const -> Material_slot_id
{
    if (material == nullptr) {
        return Material_slot_id{};
    }
    const auto i = m_index_by_material.find(material);
    if (i == m_index_by_material.end()) {
        return Material_slot_id{};
    }
    return Material_slot_id{.index = i->second, .generation = m_materials[i->second].generation};
}

auto Material_set::get_slot(const erhe::primitive::Material* material) const -> std::optional<uint32_t>
{
    const Material_slot_id id = find(material);
    if (!id.is_valid()) {
        return {};
    }
    return id.index;
}

auto Material_set::is_valid(const Material_slot_id& id) const -> bool
{
    if (!id.is_valid() || (id.index >= m_materials.size())) {
        return false;
    }
    const Material_slot& slot = m_materials[id.index];
    return slot.alive && (slot.generation == id.generation);
}

auto Material_set::get_material(const Material_slot_id& id) const -> const erhe::primitive::Material*
{
    if (!is_valid(id)) {
        return nullptr;
    }
    return m_materials[id.index].material.get();
}

auto Material_set::get_slot_count() const -> std::size_t
{
    for (std::size_t i = m_materials.size(); i > 0; --i) {
        if (m_materials[i - 1].alive) {
            return i;
        }
    }
    return 0;
}

auto Material_set::get_live_count() const -> std::size_t
{
    return m_index_by_material.size();
}

auto Material_set::get_materials() const -> std::span<const Material_slot>
{
    return std::span<const Material_slot>{m_materials};
}

auto Material_set::is_membership_dirty() const -> bool
{
    return m_membership_dirty;
}

void Material_set::clear_membership_dirty()
{
    m_membership_dirty = false;
}

} // namespace erhe::scene_renderer
