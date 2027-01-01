"""The demonstration graphs scripts/graph_demo_author.py makes and scripts/graph_demos_verify.py checks, one module per file of
res/editor/graphs/demo. A module's DEMO is its common.Demo."""

from . import mesh_report, modifiers, region_booleans, region_extrude_holes, region_offset_fillet, selection_bevel_inset, selection_extrude, tags_and_selection

DEMOS = {"mesh_report": mesh_report.DEMO, "modifiers": modifiers.DEMO, "region_booleans": region_booleans.DEMO, "region_extrude_holes": region_extrude_holes.DEMO,
         "region_offset_fillet": region_offset_fillet.DEMO, "selection_bevel_inset": selection_bevel_inset.DEMO,
         "selection_extrude": selection_extrude.DEMO, "tags_and_selection": tags_and_selection.DEMO}
