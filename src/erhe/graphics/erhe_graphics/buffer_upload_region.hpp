#pragma once

#include <cstddef>

namespace erhe::graphics {

// One piece of a scattered buffer upload: bytes of the source data and where they go in the target buffer.
class Buffer_upload_region
{
public:
    std::size_t source_offset{0};
    std::size_t target_offset{0};
    std::size_t byte_count   {0};
};

} // namespace erhe::graphics
