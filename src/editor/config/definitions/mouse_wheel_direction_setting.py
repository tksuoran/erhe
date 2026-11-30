from erhe_codegen import *

# Which way a device wheel step counts (doc/editor/editor.md "Mouse wheel direction").
enum("Mouse_wheel_direction_setting",
    value("platform_default", 0, short_desc="Platform default (inverted on macOS)"),
    value("normal",           1, short_desc="Normal"),
    value("inverted",         2, short_desc="Inverted"),
    underlying_type=UInt,
)
