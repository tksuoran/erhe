#pragma once

namespace bfxr {

class Collection_model;

// The tabs of the synths, wrapped to the width of the window so that all are in view (I11)
class Tab_bar
{
public:
    explicit Tab_bar(Collection_model& model);

    void draw();

private:
    Collection_model& m_model;
};

} // namespace bfxr
