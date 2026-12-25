#pragma once

#include "erhe_utility/debug_label.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace erhe::graphics {
    class Bind_group_layout;
    class Command_buffer;
    class Compute_command_encoder;
    class Device;
    class Render_command_encoder;
    class Sampler;
    class Texture;
}
namespace erhe::primitive {
    class Material;
}

namespace erhe::scene_renderer {

class Material_interface;

// Handle to a material registered in one Material_set. The index is stable
// (free-listed) and IS the GPU slot the shader indexes with; the generation
// detects use of a handle whose slot has since been freed and reused.
class Material_slot_id
{
public:
    uint32_t index     {invalid_index};
    uint32_t generation{0};

    static constexpr uint32_t invalid_index = 0xffffffffu;

    [[nodiscard]] auto is_valid() const -> bool { return index != invalid_index; }
    [[nodiscard]] auto operator==(const Material_slot_id&) const -> bool = default;
};

// The layer slots of a slot that holds none.
inline constexpr std::array<uint32_t, 8> c_no_layer_slots{
    Material_slot_id::invalid_index, Material_slot_id::invalid_index, Material_slot_id::invalid_index, Material_slot_id::invalid_index,
    Material_slot_id::invalid_index, Material_slot_id::invalid_index, Material_slot_id::invalid_index, Material_slot_id::invalid_index
};

// One registered material. Owns the material for as long as it is registered,
// so a cached record naming this slot keeps meaning the same material until
// the record is rewritten or dropped.
class Material_slot
{
public:
    std::shared_ptr<erhe::primitive::Material> material{};

    // The two reference sources, kept apart because they reconcile
    // differently. The content library is regenerated whole on every update
    // and so reconciles by diff; object references arrive and depart with
    // object lifetimes and so are counted. Counting a regenerated source would
    // leak - every material ever previewed would hold a slot and a strong
    // reference for the session.
    bool     in_library {false};
    // The sync_library() call that listed the material last.
    uint64_t library_sync_serial{0};
    uint32_t use_count  {0};
    // References from the layer lists of other slots (sync_layer_materials()).
    uint32_t layer_use_count{0};

    // The slots of the material's layer materials this slot holds a layer reference to, invalid_index for an empty
    // entry; held only while the slot has a library or object reference. A layer that is held only as a layer holds
    // no layers of its own, so a cycle of layer lists frees with its last outside reference.
    std::array<uint32_t, 8>  layer_slots{c_no_layer_slots};
    // The material's change serial the layer slots were taken at; empty while the slot holds none.
    std::optional<uint64_t>  layer_serial{};

    // The material's change serial as of the record write that last covered
    // this slot. Empty while the slot has never been written - a freshly
    // allocated or reused slot must be gathered whatever the material's serial
    // happens to be, and a material's serial starts at zero, so "not yet
    // written" cannot be spelled as a serial value. A serial that moved
    // dirties the buffer. This is the material layer's own concern;
    // shader-variant identity is the draw list's, and lives there.
    std::optional<uint64_t> recorded_serial{};

    uint32_t generation {0};
    bool     alive      {false};
};

// What a GPU-backed Material_set needs to build its buffer and its texture
// heap. A Material_set constructed without one is membership-only: the slot
// table works, and update() / bind() are not available.
class Material_set_create_info
{
public:
    erhe::graphics::Device*                  graphics_device  {nullptr};
    Material_interface*                      material_interface{nullptr};
    // Set-1 layout the texture heap allocates descriptors against; from
    // Program_interface.
    const erhe::graphics::Bind_group_layout* bind_group_layout{nullptr};
    // Shared fallback pair, owned once by the application rather than per
    // renderer (D3).
    const erhe::graphics::Texture*           fallback_texture {nullptr};
    const erhe::graphics::Sampler*           fallback_sampler {nullptr};
    // Hard upper bound on distinct texture/sampler pairs (D2a); meaningful on
    // Vulkan, accepted and ignored elsewhere.
    std::size_t                              max_textures     {4096};
    // What the buffer is sized for up front. It grows past this on demand, so
    // this only decides how much is reserved (D9).
    std::size_t                              initial_material_count{256};
    erhe::utility::Debug_label               debug_label      {};
};

// Which materials are members of one slot space, and at which slots.
//
// Membership is by reference: a material belongs while anything references it
// IN THIS SET, rather than because a caller passed it in a list. A Material may
// be a member of any number of sets at once; its slot is a property of the set,
// not of the material, and two sets holding the same Material are wholly
// independent - which is what keeps one scene's or one render path's slot
// numbering out of another's.
//
// Every mutator is non-const and every lookup is const, so a record writer can
// be handed a `const Material_set*` and then cannot do anything but look slots
// up: slots are assigned ahead of every record write, never by one.
//
// The GPU half - the material buffer, the texture heaps and
// update / bind / unbind - is written from that same slot table and is owned
// here too: a heap handle baked into a record is only meaningful in the heap
// it was allocated from, so heap and buffer are reset and rewritten together,
// always, in the one place either is rewritten. Each written copy has a heap
// of its own, so a frame still in flight keeps the pair it was published with.
class Material_set final
{
public:
    // The slots a primitive with no material of its own names. Both are
    // reserved at construction, hold no Material and are never handed out by
    // allocate_slot(); update() writes get_default_material_record_inputs()
    // into the first and get_vertex_colored_default_material_record_inputs()
    // into the second. An unbound primitive without authored vertex colors
    // names the first and renders erhe's default look (0.18 grey); one whose
    // source authored vertex colors (Buffer_mesh::has_vertex_colors) names
    // the second, whose white base color leaves the vertex color as the
    // albedo - the way Storm shades a mesh with no material binding by its
    // primvars:displayColor, where a bound material's base color multiplies
    // the vertex color (glTF COLOR_0). Slots for materials therefore start at
    // first_material_slot_index.
    static constexpr uint32_t default_material_slot_index                = 0;
    static constexpr uint32_t vertex_colored_default_material_slot_index = 1;
    static constexpr uint32_t first_material_slot_index                  = 2;

    // Membership-only. No device, no buffer, no heap: the slot table is pure
    // bookkeeping and is tested that way (R16).
    Material_set();
    explicit Material_set(const Material_set_create_info& create_info);
    ~Material_set() noexcept;
    Material_set   (const Material_set&) = delete;
    void operator= (const Material_set&) = delete;
    Material_set   (Material_set&&)      = delete;
    void operator= (Material_set&&)      = delete;

    // Library membership, after each change of the list. Materials that left the library
    // lose their library reference; their slot survives while object
    // references remain. Main thread only.
    void sync_library(std::span<const std::shared_ptr<erhe::primitive::Material>> materials);

    // Object membership, refcounted. Main thread only.
    auto add_ref(const std::shared_ptr<erhe::primitive::Material>& material) -> Material_slot_id;
    void release(const erhe::primitive::Material* material);

    // Deferral for callers that can run on a worker thread (mesh registration
    // during async glTF load): enqueue off-thread, apply on the main thread.
    // The object key identifies the referencing object; a second
    // enqueue_object_materials() for the same key replaces its list, and the
    // difference against the previous one is what is applied, so a material
    // shared between the old and the new list keeps a positive count
    // throughout.
    void enqueue_object_materials(uint64_t object_key, std::span<const std::shared_ptr<erhe::primitive::Material>> materials);
    void enqueue_release_object  (uint64_t object_key);
    // Applies every enqueued operation, in the order they were enqueued. Main
    // thread only.
    void flush_pending();
    [[nodiscard]] auto get_pending_count() const -> std::size_t;

    // Object membership applied directly, for a caller that is already on the
    // main thread inside its own flush. Same diff rule as the enqueued form.
    void sync_object_materials   (uint64_t object_key, std::span<const std::shared_ptr<erhe::primitive::Material>> materials);
    void release_object_materials(uint64_t object_key);

    // Layer membership (doc/erhe/scene_renderer.md "Layer materials in a material set"): every live slot that has a
    // library or object reference takes a layer reference to each layer material of its material, so a layer
    // material is a member, its record and textures written, while a layered material is; a slot that lost those
    // references lets its layers go. Rereads a slot's layer list only when its material's change serial moved.
    // update() calls it first; main thread only.
    void sync_layer_materials();
    // The slot of each layer of the material at `index` as the last sync_layer_materials() registered them
    // (invalid_index for an empty entry or a slot that holds no layers).
    [[nodiscard]] auto get_layer_slots(uint32_t index) const -> const std::array<uint32_t, 8>&;

    // Compares each live member's change serial with the one recorded at its
    // last record write and, if any of them moved, writes a fresh copy of the
    // whole record payload and repopulates the texture heap from it. Otherwise
    // it returns after the compares and the copy bound on every later frame is
    // the one already there: a frame in which no material changed costs one
    // integer compare per live slot and nothing else.
    //
    // Call once per frame, after the frame's sync_library(), if any, and flush_pending() have
    // settled membership: the slots a record can name this frame must all be
    // covered by the copy this writes. Every call - written or clean -
    // publishes the current copy and its texture heap as the pair the
    // caller's device frame (the role-keyed Device::get_frame_index()) binds,
    // so it runs on the thread that prepares the frame, before the frame's
    // first bind(). A write goes to a copy and a heap no unretired frame was
    // published with.
    void update(erhe::graphics::Command_buffer& command_buffer);

    // Binds the copy and the texture heap update() published for the
    // caller's device frame; reads nothing update() of a later frame writes,
    // so the thread recording frame F may bind while the thread preparing
    // frame F + 1 updates. False when nothing has been committed yet, which
    // is not an error - the heap is bound either way. ERHE_VERIFY that
    // update() ran for the frame.
    auto bind  (erhe::graphics::Render_command_encoder&  encoder) -> bool;
    auto bind  (erhe::graphics::Compute_command_encoder& encoder) -> bool;
    void unbind(erhe::graphics::Command_buffer& command_buffer);

    // Forces the next update() to rewrite, for changes no material's change
    // serial can see (device loss, an externally rebuilt heap).
    void invalidate();

    [[nodiscard]] auto has_gpu() const -> bool;
    // How many copies update() has written, and how many record bytes those
    // writes came to. Observability for the property persistence exists for:
    // on a steady-state frame both stop increasing, where the previous design
    // rewrote the whole buffer and reset the texture heap once per pass
    // (R10, R11).
    [[nodiscard]] auto get_write_count     () const -> std::size_t;
    [[nodiscard]] auto get_written_byte_count() const -> std::size_t;
    // Moves with every update() that wrote another record of a material a tint caster may read (doc/erhe/shadows.md
    // "Transparent shadows").
    [[nodiscard]] auto get_tint_caster_serial() const -> uint64_t;

    // Lookups. Const, and none of them assigns a slot.
    [[nodiscard]] auto find          (const erhe::primitive::Material* material) const -> Material_slot_id;
    [[nodiscard]] auto get_slot      (const erhe::primitive::Material* material) const -> std::optional<uint32_t>;
    [[nodiscard]] auto is_valid      (const Material_slot_id& id) const -> bool;
    // The material a slot id names, or null when the id no longer validates.
    // What a record writer resolves an object's own slot ids through.
    [[nodiscard]] auto get_material   (const Material_slot_id& id) const -> const erhe::primitive::Material*;
    // Highest live slot + 1, i.e. how many slots the GPU write covers. Holes
    // inside it are zero-filled. Never zero: the reserved default slot is
    // always live.
    [[nodiscard]] auto get_slot_count() const -> std::size_t;
    // How many slots are actually live, holes excluded.
    [[nodiscard]] auto get_live_count() const -> std::size_t;
    // Slot-indexed; Material_slot::alive marks the live entries.
    [[nodiscard]] auto get_materials () const -> std::span<const Material_slot>;

    // True when a slot was assigned or freed since the dirty edge was last
    // cleared. Exact: a sync_library() that changes nothing, a repeated
    // add_ref() of an already-referenced material and a release() that leaves
    // the count above zero all leave it alone. The GPU update consumes this
    // edge (phase 3); it is public so a test can too.
    [[nodiscard]] auto is_membership_dirty   () const -> bool;
    void               clear_membership_dirty();

private:
    void reserve_default_slots();

    class Gpu;

    class Pending_op
    {
    public:
        uint64_t                                                object_key{0};
        std::vector<std::shared_ptr<erhe::primitive::Material>>  materials {};
        bool                                                     release   {false};
    };

    [[nodiscard]] auto allocate_slot(const std::shared_ptr<erhe::primitive::Material>& material) -> uint32_t;
    // Frees the slot when no reference source holds it any more; a slot left with layer references only lets its
    // own layers go.
    void release_slot_if_unreferenced(uint32_t index);
    void release_layer_slots         (uint32_t index);
    // Whether a tint caster material in object use, or a layer of one, changed since its last record write.
    [[nodiscard]] auto has_tint_caster_change() const -> bool;

    std::vector<Material_slot>                                     m_materials;   // holes: alive == false
    std::vector<uint32_t>                                          m_free_slots;
    std::unordered_map<const erhe::primitive::Material*, uint32_t> m_index_by_material;
    // The material list each registered object last contributed, keyed by the
    // object key. What a new list is diffed against.
    std::unordered_map<uint64_t, std::vector<std::shared_ptr<erhe::primitive::Material>>> m_object_materials;

    mutable std::mutex                                             m_pending_mutex;
    std::vector<Pending_op>                                        m_pending;
    // flush_pending() swaps m_pending with this and clears it after the
    // ops ran, so both vectors keep their capacity across frames.
    std::vector<Pending_op>                                        m_flushing;

    uint64_t                                                       m_library_sync_serial{0};
    bool                                                           m_membership_dirty{true};
    uint64_t                                                       m_tint_caster_serial{0};

    // Null for a membership-only set.
    std::unique_ptr<Gpu>                                           m_gpu;
};

} // namespace erhe::scene_renderer
