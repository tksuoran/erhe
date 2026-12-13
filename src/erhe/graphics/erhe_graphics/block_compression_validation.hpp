#pragma once

#include "erhe_graphics/block_compressor.hpp"

#include <optional>
#include <string>

namespace erhe::graphics {

enum class Block_compression_target : unsigned int {
    encodable,
    not_encodable // the encoder cannot write the requested format
};

// A result without blocks, logged as a warning.
[[nodiscard]] auto make_block_compression_failure(
    const Block_compression_request& request,
    Block_compression_status         status,
    std::string                      error
) -> Block_compression_result;

// The failure of a request no backend accepts (doc/erhe/graphics.md "GPU block compressor"); empty when it is valid.
[[nodiscard]] auto find_block_compression_error(
    const Block_compression_request& request,
    Block_compression_target         target
) -> std::optional<Block_compression_result>;

} // namespace erhe::graphics
