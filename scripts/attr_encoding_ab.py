"""A/B image set for the optimized variant's compact attribute encodings.

    python3 scripts/attr_encoding_ab.py [--editor <path>] [--scene <file>]

Produces, in logs/attr_encoding_ab/, the images the user looks at to accept or
reject doc/erhe/meshoptimizer_attribute_encodings.md. Rendering identity is NOT
the criterion here: every encoding in that plan is lossy by design, so the
expected result is a small non-zero difference. The acceptance test is visual.

ABeautifulGame only - Bistro is out of scope for this work.

What it captures (mesh_ab_capture.capture(), one headless editor launch each):

    off_a     optimize_meshes = false                      control
    off_b     optimize_meshes = false                      control
    on_qoff   optimize_meshes = true,  quantize = false    attribute encodings only
    on_qon    optimize_meshes = true,  quantize = true     attributes + positions

quantize_vertex_positions only ever affects the OPTIMIZED variant (requirement 8
of doc/erhe/meshoptimizer_integration.md: the base variant is always float3), which
is what makes the on_qoff / on_qon split meaningful and why there is only one
`off` side. The comparisons written out are:

    control       off_a  vs off_b    the noise floor - read every other number
                                     relative to THIS, not to zero
    attributes    off_a  vs on_qoff  what the TBN quaternion, the unorm16 UVs,
                                     the unorm8 colors and the implicit-sum
                                     weights cost, with positions float on both
                                     sides
    all           off_a  vs on_qon   the whole optimized variant
    positions     on_qoff vs on_qon  the position quantization epsilon alone,
                                     already accepted in earlier work

For each comparison: a side-by-side PNG, an amplified difference PNG (absolute
difference times 8, so a 1-LSB difference is actually visible), and the
differing-pixel percentage over the image.

It also records what the GPU buffers actually contain, because a passing control
pair is necessary and NOT sufficient - the code path under test may not be
reached at all. If the optimized stride in summary.txt is not smaller than the
base one, the images below are comparing two float builds and mean nothing.
"""
import argparse
import os

import editor_build
import mesh_ab_capture

REPO    = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_DIR = os.path.join(REPO, "logs", "attr_encoding_ab")

CAPTURES = [
    # name,      optimize_meshes, quantize_vertex_positions
    ("off_a",    False, False),
    ("off_b",    False, False),
    ("on_qoff",  True,  False),
    ("on_qon",   True,  True),
]

COMPARISONS = [
    ("control",   "off_a",   "off_b",  "noise floor - read everything else against this"),
    ("attributes", "off_a",  "on_qoff", "TBN quaternion + unorm16 UVs + unorm8 color + implicit-sum weights"),
    ("all",       "off_a",   "on_qon",  "the whole optimized variant"),
    ("positions", "on_qoff", "on_qon",  "position quantization alone (already accepted)"),
]


def describe_buffers(editor, scene):
    """What the GPU vertex buffers actually hold, per variant.

    A passing control pair is necessary and not sufficient: it cannot tell you
    the optimized variant was built and selected at all. This can. Reports the
    per-stream strides and attribute formats of the first few nodes that have a
    buffer mesh at all.
    """
    lines = []
    names = [node["name"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]]
    reported = 0
    for node_name in [n for n in names if n]:
        if reported >= 3:
            break
        rows = []
        for variant in ("original", "optimized"):
            try:
                info = editor.call("get_mesh_buffer_info", {"scene_name": scene, "node_name": node_name, "variant": variant})
            except RuntimeError as error:
                rows.append("  %-26s %-10s %s" % (node_name, variant, str(error)[:120]))
                continue
            rows.append("  %-26s %-10s position_encoding %s"
                        % (node_name, variant, info.get("position_encoding")))
            for stream in info["vertex_streams"]:
                formats = ",".join(
                    "%s%s=%s" % (a.get("usage"), a.get("usage_index"), a.get("format"))
                    for a in stream.get("attributes", [])
                )
                rows.append("  %-26s %-10s stream %d stride %-3s %s"
                            % (node_name, variant, stream.get("stream", -1), stream.get("stride"), formats))
        # Only nodes that actually resolved to a mesh are worth printing.
        if any("stride" in row for row in rows):
            lines += rows
            reported += 1
    if not lines:
        lines.append("  (no node resolved to a buffer mesh - check get_mesh_buffer_info by hand)")
    return lines


def load_image(path):
    from PIL import Image
    import numpy as np
    image = Image.open(path).convert("RGB")
    return image, np.asarray(image).astype("int16")


def compare(name, left_name, right_name, note, summary, results):
    from PIL import Image
    import numpy as np

    left_image, left = load_image(os.path.join(OUT_DIR, left_name + ".png"))
    right_image, right = load_image(os.path.join(OUT_DIR, right_name + ".png"))
    if left.shape != right.shape:
        summary.append("%-11s SHAPE MISMATCH %s vs %s" % (name, left.shape, right.shape))
        return

    difference = np.abs(left - right)
    differing = np.any(difference > 0, axis=2)
    percent = 100.0 * float(differing.sum()) / float(differing.size)
    channel_difference = difference[difference > 0]
    worst = int(channel_difference.max()) if channel_difference.size else 0
    within_4 = (100.0 * float((channel_difference <= 4).sum()) / float(channel_difference.size)) if channel_difference.size else 100.0

    # Saturation check: a blown-out image compares equal to another blown-out
    # one, and that meaningless 0 reads exactly like a passing A/B.
    saturated = 100.0 * float(np.all(left >= 254, axis=2).sum()) / float(differing.size)

    side_by_side = Image.new("RGB", (left_image.width * 2, left_image.height))
    side_by_side.paste(left_image, (0, 0))
    side_by_side.paste(right_image, (left_image.width, 0))
    side_by_side.save(os.path.join(OUT_DIR, "cmp_%s_side_by_side.png" % name))

    # x8, so a 1-LSB difference is actually visible to a human.
    Image.fromarray(np.clip(difference * 8, 0, 255).astype("uint8")).save(
        os.path.join(OUT_DIR, "cmp_%s_diff_x8.png" % name)
    )

    results[name] = percent
    summary.append(
        "%-11s %-9s vs %-9s  differing %6.3f%%  worst %3d LSB  <=4 LSB %5.1f%%  saturated %5.1f%%   %s"
        % (name, left_name, right_name, percent, worst, within_4, saturated, note)
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="the same for every capture")
    parser.add_argument("--scene", default=mesh_ab_capture.DEFAULT_SCENE)
    args = parser.parse_args()
    os.makedirs(OUT_DIR, exist_ok=True)
    buffer_report = []
    for name, optimize, quantize in CAPTURES:
        lines = mesh_ab_capture.capture(
            os.path.join(OUT_DIR, name + ".png"), {"optimize_meshes": optimize, "quantize_vertex_positions": quantize},
            args.scene, args.editor, inspect=describe_buffers
        )
        buffer_report.append((name, lines))

    summary = []
    results = {}
    for name, left, right, note in COMPARISONS:
        compare(name, left, right, note, summary, results)

    text = ["Optimized-variant attribute encodings, A/B on %s" % args.scene, ""]
    text.append("executable: %s" % args.editor)
    text.append("")
    text += summary
    text.append("")
    # A non-zero control means the two identical runs did not converge - a shot
    # taken before the scene settled, most often - and every other row in the
    # batch is then measuring that too. It happens; just run the script again.
    if results.get("control", 0.0) > 0.0:
        text.append("*** BATCH INVALID: the control pair differs (%.3f%%). Two identical runs" % results["control"])
        text.append("*** must render identically. Re-run before reading anything below.")
    else:
        text.append("Control pair is identical: this batch is valid.")
    text.append("")
    text.append("Read every percentage against the `control` row, not against zero.")
    text.append("The `attributes` and `all` rows are EXPECTED to be non-zero: the")
    text.append("encodings are lossy by design, and a non-zero there is also the")
    text.append("proof the optimized variant is what is being rendered.")
    text.append("")
    text.append("GPU vertex buffers per variant (the optimized stride must be the")
    text.append("smaller one, or the images above compare two float builds):")
    for name, lines in buffer_report:
        text.append("  [%s]" % name)
        text += lines
    body = "\n".join(text)
    open(os.path.join(OUT_DIR, "summary.txt"), "w", encoding="utf-8", newline="\n").write(body + "\n")
    print()
    print(body)
    print()
    print("images in", OUT_DIR)


if __name__ == "__main__":
    main()
