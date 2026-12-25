#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace erhe::codegen {

// While one exists, collects the keys of the values that the generated deserialize() of this
// thread could not take, for example those of a wrong type. load_config() reports them.
class Deserialize_problems
{
public:
    Deserialize_problems();
    ~Deserialize_problems() noexcept;
    Deserialize_problems (const Deserialize_problems&) = delete;
    void operator=       (const Deserialize_problems&) = delete;

    [[nodiscard]] auto is_empty() const -> bool;
    [[nodiscard]] auto get_text() const -> std::string; // the first keys, and how many there are more

    // For the generated code; nothing happens when none exists
    static void set_current_key(std::string_view key); // a literal
    static void add_wrong_value();

private:
    Deserialize_problems* m_previous{nullptr};
    std::string_view      m_current_key;
    std::string           m_keys;
    std::size_t           m_count   {0};
};

} // namespace erhe::codegen
