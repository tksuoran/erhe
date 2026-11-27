from erhe_codegen import *

# Wind of the foliage animation (doc/editor/settings_codegen_scene_reference.md "Wind").
struct("Wind_config",
    reflect=True,
    version=2,
    short_desc="Wind",
    long_desc="Wind that animates vegetation",
    developer=False,
    fields=[
        field("enabled",       Bool,  added_in=1, default="true", short_desc="Enable Wind", long_desc="Animate vegetation with the wind"),
        field("direction_deg", Float, added_in=1, default="0.0f", short_desc="Direction (deg)", long_desc="Heading the wind blows toward, in degrees in the xz plane (0 = +X, 90 = +Z)", ui_min="0.0", ui_max="360.0"),
        field("speed",         Float, added_in=1, default="2.0f", short_desc="Speed (m/s)", long_desc="Mean wind speed in meters per second; a low speed gives the idle animation", ui_min="0.0", ui_max="30.0", hard_min="0.0", hard_max="30.0"),
        field("turbulence",    Float, added_in=1, default="1.0f", short_desc="Turbulence", long_desc="Factor on the turbulent amplitude of the motion", ui_min="0.0", ui_max="4.0", hard_min="0.0", hard_max="4.0"),
        field("gust_strength", Float, added_in=2, default="0.5f", short_desc="Gust Strength", long_desc="Share by which gusts raise and lower the wind strength; 0 gives a steady wind", ui_min="0.0", ui_max="1.0", hard_min="0.0", hard_max="1.0"),
        field("gust_size",     Float, added_in=2, default="20.0f", short_desc="Gust Size (m)", long_desc="Length of a gust front along the wind, in meters; gust fronts travel downwind at the wind speed", ui_min="1.0", ui_max="200.0", hard_min="1.0", hard_max="200.0"),
    ],
)
