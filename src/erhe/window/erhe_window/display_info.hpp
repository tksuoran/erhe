#pragma once

#include <string>

namespace erhe::window {

// One display as the window system reports it (Context_window::enumerate_displays).
class Display_info
{
public:
    std::string name;
    int         width                 {0};   // current mode, pixels
    int         height                {0};
    float       refresh_rate          {0.0f}; // current mode, Hz; 0 when unknown
    double      refresh_period_seconds{0.0};  // exact, from the mode's numerator / denominator when reported
    bool        primary               {false};
    bool        hosts_window          {false}; // the display the window is on
    bool        hdr_enabled           {false};
};

// HDR properties of the display the window is on (Context_window::get_hdr_state).
class Window_hdr_state
{
public:
    bool  hdr_enabled       {false};
    float sdr_white_level   {1.0f}; // the white SDR content renders at, in units of 80 nits (scRGB 1.0)
    float hdr_headroom      {1.0f}; // display peak relative to sdr_white_level
    float os_sdr_white_level{1.0f}; // the OS SDR white level (Windows: SDR content brightness)
    float hdr_potential_headroom{1.0f}; // the largest hdr_headroom the display reaches; hdr_headroom where the OS reports no other
    bool  white_level_is_absolute{true}; // false: values are relative to the OS SDR white (macOS EDR), no reference white applies
};

} // namespace erhe::window
