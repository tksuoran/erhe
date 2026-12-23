#pragma once

#include "erhe_property/property_value.hpp"

#include <cstdint>

namespace editor {

// What the links of a graph node give in place of a property of it.
class Linked_property_value
{
public:
    erhe::property::Property_value value;         // that of the node in the other components
    uint32_t                       components{0}; // bit c: a link gives component c; all bits when one gives the whole value
};

} // namespace editor
