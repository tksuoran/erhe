"""The entry of each shape scripts/kit_shape_author.py makes, one module per kit."""

from . import architecture, basic, harbour, industrial, light, machine, nature, nature_plants, prop, ruin, traversal

AUTHORS = {}
for _kit in (architecture, basic, harbour, industrial, light, machine, nature, nature_plants, prop, ruin, traversal):
    AUTHORS.update(_kit.AUTHORS)
