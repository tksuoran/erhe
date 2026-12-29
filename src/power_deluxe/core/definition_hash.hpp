#pragma once

#include <cstdint>
#include <string>

namespace power_deluxe {

class Tiles;

// FNV-1a over values in a fixed byte order, so it is the same on every platform
class Content_hash
{
public:
    void add(uint32_t value);
    void add(uint64_t value);
    void add(int value);
    void add(float value);
    void add(const std::string& value);

    [[nodiscard]] auto get() const -> uint64_t;

private:
    void add_byte(uint8_t value);

    uint64_t m_hash{0xcbf29ce484222325u};
};

// Of all unit and terrain types as they are now, and which terrain the tiles of each group are.
// Two players can play together only when theirs are equal.
[[nodiscard]] auto get_definition_hash(const Tiles& tiles) -> uint64_t;

} // namespace power_deluxe
