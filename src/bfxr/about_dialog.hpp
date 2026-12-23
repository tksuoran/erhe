#pragma once

namespace bfxr {

// About: what the program is, the keys, the credits and the licence (I26)
class About_dialog
{
public:
    void open();
    void draw(); // once per frame outside any window

private:
    bool m_is_open_wanted{false};
};

} // namespace bfxr
