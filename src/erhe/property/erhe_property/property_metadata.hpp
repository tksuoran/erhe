#pragma once

#include "erhe_property/property_value.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <optional>
#include <span>
#include <string_view>

namespace erhe::property {

class Dependency_object;
class Dependency_property;

// Where the base value of a property on an object comes from.
enum class Value_source : uint8_t {
    default_value = 0, // metadata default
    inherited     = 1, // closest ancestor's effective value (inherits flag)
    local         = 2, // set_value on this object
    expression    = 3, // a formula on this object (D22); the local layer
    style         = 4, // the object's Property_style (D25); between local and inherited
    computed      = 5, // the owner's value provider (D26); read-only, no layers
    reference     = 6, // the object's reference counterpart (D33); between style and inherited
    animated      = 7  // a playback pose (D5); above local, never authored
};

[[nodiscard]] constexpr auto c_str(const Value_source source) -> const char*
{
    switch (source) {
        case Value_source::default_value: return "default";
        case Value_source::inherited:     return "inherited";
        case Value_source::local:         return "local";
        case Value_source::expression:    return "expression";
        case Value_source::style:         return "style";
        case Value_source::computed:      return "computed";
        case Value_source::reference:     return "reference";
        case Value_source::animated:      return "animated";
    }
    return "?";
}

class Property_changed_args
{
public:
    const Dependency_property& property;
    const Property_value&      old_value;
    const Property_value&      new_value;
    Value_source               old_source;
    Value_source               new_source;
};

using Property_changed_callback = std::function<void(Dependency_object&, const Property_changed_args&)>;
using Coerce_callback           = std::function<Property_value(const Dependency_object&, const Property_value&)>;
using Validate_callback         = std::function<bool(const Property_value&)>;
// Value provider of a computed property (doc/erhe/property_system.md D26):
// the effective value is whatever it returns, read on every get_value.
using Compute_callback          = std::function<Property_value(const Dependency_object&)>;
// Setter of a writable computed property (D26): set_value hands the value
// to it, and it writes the underlying stored property the provider derives
// its value from (a light's flux setter writes the intensity).
using Compute_set_callback      = std::function<void(Dependency_object&, const Property_value&)>;
// Per-object default of a property (doc/erhe/property_system.md D31): the
// default layer - below inherited, style and local - is whatever it
// returns for the object, so an item derives its own default from state
// it already holds (Item_base::purpose_property from the editor-only
// flag bits) and an authored value still overrides it.
using Compute_default_callback  = std::function<Property_value(const Dependency_object&)>;

// What a change of the property affects. Data only: the library never acts
// on these, the editor reads them (App_context::on_item_property_changed).
class Property_flags
{
public:
    static constexpr uint32_t none                         = 0u;
    static constexpr uint32_t affects_transform            = (1u << 0);
    static constexpr uint32_t affects_draw_list_partition  = (1u << 1);
    static constexpr uint32_t affects_shader_variant       = (1u << 2);
    static constexpr uint32_t serialize                    = (1u << 3);
    // D24: the write is accepted on a sealed object. For the property that
    // owns the seal (Item_base::lock_edit_property), which must stay
    // writable so the seal can be lifted through it.
    static constexpr uint32_t writable_when_sealed         = (1u << 4);
    // The glTF exporter writes this property's value through a native glTF
    // field or a typed ERHE_* extension field whenever it differs from the
    // property's default, so a property serializer must not write a value
    // entry of its own for it: the native field plus the default elision of
    // clear_default_valued_local_properties reconstructs the local layer,
    // and an external tool's edit of the native field always wins. Data
    // only, like the flags above: the library never reads it.
    static constexpr uint32_t native_gltf                  = (1u << 5);
    // A write of the animated layer is complete without an operation, on any frame (doc/erhe/property_system.md D4).
    static constexpr uint32_t animatable                   = (1u << 6);
    // The value is one bit of the item's flags (Item_base::register_flag_bit_property).
    static constexpr uint32_t item_flag                    = (1u << 7);
    // The program sets the value on the items it makes, so a set value is not known to be the user's.
    static constexpr uint32_t set_by_program               = (1u << 8);

    // The value is an item flag that only the user sets.
    [[nodiscard]] static constexpr auto is_user_flag(const uint32_t flags) -> bool
    {
        return (flags & (item_flag | set_by_program)) == item_flag;
    }
};

// What a row shows of one object's value where objects of one type differ
// (Property_ui::object_ui). The views are of what the object holds.
class Property_object_ui
{
public:
    std::optional<float>         min         {};
    std::optional<float>         max         {};
    std::optional<float>         step        {};
    std::string_view             unit        {}; // after the number
    std::span<const std::string> value_labels{}; // integer: the names of the values from 0
    std::string_view             description {}; // before the tooltip of the property
};

// What the Properties window needs to draw the row. Data only.
class Property_ui
{
public:
    enum class Presentation : uint8_t {
        plain = 0,
        color,          // vec3 / vec4 color edit
        angle_degrees,  // float / vec3 stored in radians, shown in degrees
        slider          // float / int slider within min..max
    };

    // Whether the generic array row lets the user add and remove elements
    // (doc/erhe/property_system.md D34). `fixed`: the
    // element count is produced elsewhere (a grid axis's track count, a
    // primvar's element count), so the row edits elements only.
    enum class Array_size : uint8_t {
        fixed = 0,
        editable
    };

    // When an edit of the row writes the value: in every step of it, or once
    // at its end (a value whose consequence is too slow for every step); the
    // row shows the edited value meanwhile.
    enum class Commit : uint8_t {
        every_step = 0,
        on_release
    };

    // Row shown only while this returns true for the inspected object
    // (e.g. a material's alpha cutoff only in the alpha-test blending
    // mode); unset = always shown.
    using Visible_when = std::function<bool(const Dependency_object&)>;

    // The range, step, unit and labels of the inspected object's own; unset =
    // min, max and step below hold for every object. Called for each drawn
    // row, so it allocates nothing.
    using Object_ui = std::function<Property_object_ui(const Dependency_object&)>;

    // What holds for the object: read this, not min, max and step.
    [[nodiscard]] auto get_object_ui(const Dependency_object& object) const -> Property_object_ui
    {
        return object_ui ? object_ui(object) : Property_object_ui{.min = min, .max = max, .step = step};
    }

    std::optional<float> min           {};
    std::optional<float> max           {};
    std::optional<float> step          {};
    Presentation         presentation  {Presentation::plain};
    bool                 logarithmic   {false}; // slider presentation: logarithmic scale (D20)
    std::string_view     group         {};
    uint16_t             group_id      {0}; // set at registration: Property_registry::get_group_id(group)
    std::string_view     tooltip       {};
    bool                 developer_only{false};
    Commit               commit        {Commit::every_step};
    Array_size           array_size    {Array_size::fixed}; // array rows: may the user add and remove elements
    std::string_view     label         {}; // row label; empty = the property name
    Visible_when         visible_when  {};
    Object_ui            object_ui     {};
    // Object properties (D28), and string properties that hold an item
    // name: the item type mask the row accepts as a
    // drop / picker candidate (erhe::Item_type bits, opaque here), and
    // whether the row offers a clear button.
    uint64_t             reference_item_types{0};
    bool                 show_clear_button   {true};
};

// Storage outside the object's entry store (doc/erhe/property_system.md
// D18): when `get` is bound, the property's local value is whatever `get`
// returns and set_value / clear_value go through `set`. The object never
// gets an entry for the property, it always reports Value_source::local,
// it never inherits, and its coerce callback runs on every read. For state
// that already has an engineered representation the object must keep
// (Node's transform with its deferred matrix decomposition).
class Property_bridge
{
public:
    std::function<Property_value(const Dependency_object&)>        get{};
    std::function<void(Dependency_object&, const Property_value&)> set{};
    // Optional object-level validation, run by Dependency_object::set_value
    // before anything is written and by callers that want the reason ahead of
    // the write (Dependency_object::validate_value). Unlike
    // Dependency_property::validate, which sees the value alone, this sees the
    // object, which is what a name that must be unique among siblings needs
    // (doc/erhe/usd_compatibility_design.md M2).
    std::function<bool(const Dependency_object&, const Property_value&, std::string&)> validate{};

    [[nodiscard]] auto is_bound() const -> bool { return static_cast<bool>(get); }
};

class Property_metadata
{
public:
    // nullopt: the zero value of the property type (zero_value()), or the
    // first table entry for an enumeration.
    std::optional<Property_value> default_value   {};
    Property_changed_callback     property_changed{};
    Coerce_callback               coerce          {};
    bool                          inherits        {false};
    uint32_t                      flags           {Property_flags::serialize};
    Property_ui                   ui              {};
    Property_bridge               bridge          {};
    // D26: bound only on a computed property (registered read-only through
    // Property<T>::register_computed). The object has no entry for it, no
    // layer applies, and the owner pushes changes to expressions with
    // invalidate_dependents.
    Compute_callback              compute         {};
    // D26: a computed property with a setter is writable: set_value calls
    // `compute_set`, which writes `compute_writes` - the stored property the
    // value is derived from and the one an undoable edit of this property
    // records. Clearing and expressions stay rejected (no local layer).
    Compute_set_callback          compute_set     {};
    const Dependency_property*    compute_writes  {nullptr};
    // D31: bound when the default layer is per-object. `default_value`
    // stays the registration-time default (it carries the type check and
    // is what a reader without an object shows); `compute_default` is what
    // an object reads.
    Compute_default_callback      compute_default {};
    // D31: bound when the default layer is the effective value of another
    // property of the same object (Ik.rest_rotation defaults to
    // Rig.rest_rotation). The source must be registered first and have the
    // same type; exclusive with compute_default. A change of the source's
    // effective value on an object notifies this property there too (as a
    // default-layer change, only while the object's value comes from its
    // default), so observers, expression dependents and property_changed
    // follow the source without polling. Registration metadata only (not an
    // override).
    const Dependency_property*    default_from    {nullptr};

    [[nodiscard]] auto is_computed         () const -> bool { return static_cast<bool>(compute); }
    [[nodiscard]] auto is_computed_writable() const -> bool { return static_cast<bool>(compute_set); }
    [[nodiscard]] auto has_computed_default() const -> bool { return static_cast<bool>(compute_default) || (default_from != nullptr); }
};

} // namespace erhe::property
