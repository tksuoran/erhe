#pragma once

namespace bfxr {

class Collection_model;
class File_commands;

// The buttons that play, save, open, copy and mix (I19 - I23)
class Command_panel
{
public:
    Command_panel(Collection_model& model, File_commands& file_commands);

    void draw();

private:
    Collection_model& m_model;
    File_commands&    m_file_commands;
};

} // namespace bfxr
