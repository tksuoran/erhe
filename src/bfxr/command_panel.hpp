#pragma once

namespace bfxr {

class Commands;

// The buttons that play, save, open, copy and mix (I19 - I23)
class Command_panel
{
public:
    explicit Command_panel(Commands& commands);

    void draw();

private:
    Commands& m_commands;
};

} // namespace bfxr
