"""Reads the floats of a get_shadow_fit_debug dump, which writes them as hex
float strings ("0x1.8p+1") so that they round-trip exactly."""
import re

HEX_FLOAT = re.compile(r"-?(0x[0-9a-f]+(\.[0-9a-f]*)?p[+-]?[0-9]+|inf|nan)")


def decode(value):
    """The value with every hex float string in it replaced by a float."""
    if isinstance(value, str):
        return float.fromhex(value) if HEX_FLOAT.fullmatch(value) else value
    if isinstance(value, list):
        return [decode(v) for v in value]
    if isinstance(value, dict):
        # A light's name is text, whatever it looks like.
        return {k: v if (k == "name") else decode(v) for k, v in value.items()}
    return value
