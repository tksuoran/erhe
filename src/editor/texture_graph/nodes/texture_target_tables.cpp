#include "texture_graph/nodes/texture_target_tables.hpp"

namespace editor::texture_target_tables {

auto find_key(const std::string& key, const char* const* keys, const int count) -> int
{
    for (int i = 0; i < count; ++i) {
        if (key == keys[i]) {
            return i;
        }
    }
    return -1;
}

} // namespace editor::texture_target_tables
