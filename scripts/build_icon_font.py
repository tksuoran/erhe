#!/usr/bin/env python3
"""Build res/fonts/icons.ttf, the editor's icon font, from res/editor/icons/*.svg.

Usage:
    py -3 scripts/build_icon_font.py [--icons <dir>] [--output <ttf>] [--sheet <png>]

Each SVG file becomes one glyph named after the file. The glyphs are sorted
by name and take the code points U+EA01, U+EA02, ...; the editor names them
in src/editor/graphics/icon_set.cpp. A new icon whose name sorts before an
existing one moves the code points after it: update icon_set.cpp with it.

A file res/editor/icons/outlines/<name>.svg, when there is one, is the
source of the glyph in place of <name>.svg: the outline form of an icon whose
drawing uses strokes or gradients.

The view box of an icon maps to the em square (1000 units, the base line at
the bottom edge). The output holds no time stamp: the same SVG files give
the same bytes.

What an icon may use:
    - svg, g, path, rect, circle, ellipse, polygon, polyline, line;
    - the transform attribute; display:none hides an element;
    - fill-rule nonzero (the default). A hole is a subpath that winds
      against the subpath around it.
An icon holds filled outlines only (in Inkscape: Path > Stroke to Path).
Anything else stops the build: a stroke, a fill that is none, a gradient or
a pattern, text, images, use, clip paths, masks, filters, opacity below one,
fill-rule evenodd. Shapes that overlap add up, as in an SVG viewer.

--sheet draws every glyph of the built font at 16, 32 and 64 pixels with its
name, on a dark and on a light background (needs Pillow).

Needs fontTools.
"""

from __future__ import annotations

import argparse
import math
import re
import sys
import xml.etree.ElementTree as ElementTree
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.misc.transform import Identity, Transform
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.recordingPen import RecordingPen
from fontTools.pens.reverseContourPen import ReverseContourPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.svgLib.path import parse_path

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_ICONS = REPO_ROOT / "res" / "editor" / "icons"
DEFAULT_OUTPUT = REPO_ROOT / "res" / "fonts" / "icons.ttf"

UNITS_PER_EM = 1000
ASCENT = 1000
DESCENT = 0
FIRST_CODE_POINT = 0xEA01
OUTLINES_SUBDIRECTORY = "outlines"
SPECIAL_GLYPHS = [".notdef", ".null", "nonmarkingreturn"]
CURVE_TOLERANCE = 0.25  # font units, cubic to quadratic
FIXED_TIME_STAMP = 2082844800  # head.created and head.modified: 1970-01-01, seconds since 1904

SVG_NAMESPACE = "{http://www.w3.org/2000/svg}"
SHAPE_ELEMENTS = {"path", "rect", "circle", "ellipse", "polygon", "polyline", "line"}
SKIPPED_ELEMENTS = {"defs", "title", "desc", "metadata", "style"}
REFUSED_ATTRIBUTES = ("clip-path", "mask", "filter")


class Icon_error(Exception):
    pass


def local_name(element):
    return element.tag[len(SVG_NAMESPACE):] if element.tag.startswith(SVG_NAMESPACE) else None


def properties_of(element):
    """Presentation attributes and the style attribute of one element; style wins."""
    properties = {key: value.strip() for key, value in element.attrib.items() if not key.startswith("{")}
    for declaration in element.get("style", "").split(";"):
        if ":" in declaration:
            key, value = declaration.split(":", 1)
            properties[key.strip()] = value.strip()
    return properties


def numbers_of(text):
    return [float(number) for number in re.findall(r"[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?", text)]


def length_of(text, what):
    match = re.fullmatch(r"\s*([-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?)\s*(px)?\s*", text)
    if match is None:
        raise Icon_error(f"{what}: unsupported length '{text}'")
    return float(match.group(1))


def transform_of(text):
    result = Identity
    position = 0
    for match in re.finditer(r"\s*([a-zA-Z]+)\s*\(([^)]*)\)\s*,?", text):
        if match.start() != position:
            break
        position = match.end()
        name = match.group(1)
        arguments = numbers_of(match.group(2))
        count = len(arguments)
        if (name == "matrix") and (count == 6):
            result = result.transform(tuple(arguments))
        elif (name == "translate") and (count in (1, 2)):
            result = result.translate(arguments[0], arguments[1] if count == 2 else 0.0)
        elif (name == "scale") and (count in (1, 2)):
            result = result.scale(arguments[0], arguments[1] if count == 2 else arguments[0])
        elif (name == "rotate") and (count in (1, 3)):
            if count == 3:
                result = result.translate(arguments[1], arguments[2])
            result = result.rotate(math.radians(arguments[0]))
            if count == 3:
                result = result.translate(-arguments[1], -arguments[2])
        elif (name == "skewX") and (count == 1):
            result = result.skew(math.radians(arguments[0]), 0.0)
        elif (name == "skewY") and (count == 1):
            result = result.skew(0.0, math.radians(arguments[0]))
        else:
            raise Icon_error(f"unsupported transform '{text}'")
    if text[position:].strip() != "":
        raise Icon_error(f"unsupported transform '{text}'")
    return result


def ellipse_path(cx, cy, rx, ry):
    return (f"M{cx - rx},{cy} A{rx},{ry} 0 1 0 {cx + rx},{cy} "
            f"A{rx},{ry} 0 1 0 {cx - rx},{cy} Z")


def path_data_of(name, element, properties):
    """The outline of a shape element as path data, or None when it encloses no area."""
    def number(key, default=None):
        text = properties.get(key)
        if text is None:
            if default is None:
                raise Icon_error(f"<{name}> without {key}")
            return default
        return length_of(text, f"<{name}> {key}")

    if name == "path":
        return properties.get("d", "")
    if name == "rect":
        x, y, width, height = number("x", 0.0), number("y", 0.0), number("width"), number("height")
        rx = number("rx", -1.0)
        ry = number("ry", -1.0)
        rx, ry = (ry if rx < 0.0 else rx), (rx if ry < 0.0 else ry)
        rx, ry = min(max(rx, 0.0), width / 2.0), min(max(ry, 0.0), height / 2.0)
        if (rx == 0.0) or (ry == 0.0):
            return f"M{x},{y} H{x + width} V{y + height} H{x} Z"
        return (f"M{x + rx},{y} H{x + width - rx} A{rx},{ry} 0 0 1 {x + width},{y + ry} "
                f"V{y + height - ry} A{rx},{ry} 0 0 1 {x + width - rx},{y + height} "
                f"H{x + rx} A{rx},{ry} 0 0 1 {x},{y + height - ry} "
                f"V{y + ry} A{rx},{ry} 0 0 1 {x + rx},{y} Z")
    if name == "circle":
        return ellipse_path(number("cx", 0.0), number("cy", 0.0), number("r"), number("r"))
    if name == "ellipse":
        return ellipse_path(number("cx", 0.0), number("cy", 0.0), number("rx"), number("ry"))
    if name in ("polygon", "polyline"):
        points = numbers_of(properties.get("points", ""))
        if (len(points) < 6) or ((len(points) % 2) != 0):
            return None
        pairs = [f"{points[i]},{points[i + 1]}" for i in range(0, len(points), 2)]
        return "M" + " L".join(pairs) + " Z"
    return None  # line


class Icon_reader:
    def __init__(self, path):
        self.path = path
        self.shapes = []  # the pen operations of each shape element

    def fail(self, message):
        raise Icon_error(f"{self.path.parent.name}/{self.path.name}: {message}")

    def read(self):
        try:
            root = ElementTree.parse(self.path).getroot()
        except ElementTree.ParseError as error:
            self.fail(f"not XML: {error}")
        if local_name(root) != "svg":
            self.fail("the root element is not <svg>")
        view_box = numbers_of(root.get("viewBox", ""))
        if (len(view_box) != 4) or (view_box[2] <= 0.0) or (view_box[3] <= 0.0):
            self.fail("no viewBox")
        if abs(view_box[2] - view_box[3]) > (1e-6 * view_box[3]):
            self.fail("the viewBox is not square")
        scale = UNITS_PER_EM / view_box[3]
        # SVG y points down from the top of the view box, font y up from the base line.
        to_font = Transform(scale, 0.0, 0.0, -scale, -view_box[0] * scale, ASCENT + (view_box[1] * scale))
        try:
            self.walk(root, to_font, {})
        except Icon_error as error:
            self.fail(str(error))
        return self.shapes

    def walk(self, element, transform, inherited):
        name = local_name(element)
        if name is None:
            return  # editor metadata in another namespace (sodipodi, inkscape)
        if name in SKIPPED_ELEMENTS:
            return
        properties = dict(inherited)
        own = properties_of(element)
        properties.update({key: own[key] for key in ("fill", "fill-rule", "stroke", "stroke-width") if key in own})
        if own.get("display") == "none":
            return
        for attribute in REFUSED_ATTRIBUTES:
            if own.get(attribute, "none") != "none":
                raise Icon_error(f"<{name}> uses {attribute}")
        for key in ("opacity", "fill-opacity"):
            if (key in own) and (length_of(own[key], key) < 1.0):
                raise Icon_error(f"<{name}> uses {key} below one")
        if "transform" in own:
            transform = transform.transform(transform_of(own["transform"]))
        if name in ("svg", "g"):
            for child in element:
                self.walk(child, transform, properties)
            return
        if name not in SHAPE_ELEMENTS:
            raise Icon_error(f"unsupported element <{name}>")
        fill = properties.get("fill", "black")
        if fill.startswith("url(") or (fill == "none"):
            raise Icon_error(f"<{name}> has the fill '{fill}': an icon holds filled outlines")
        if properties.get("fill-rule", "nonzero") != "nonzero":
            raise Icon_error(f"<{name}> uses fill-rule {properties['fill-rule']}")
        stroke_width = properties.get("stroke-width", "1")
        if (properties.get("stroke", "none") != "none") and (length_of(stroke_width, "stroke-width") > 0.0):
            raise Icon_error(f"<{name}> has a stroke: an icon holds filled outlines")
        own.update({key: value for key, value in properties.items() if key not in own})
        data = path_data_of(name, element, own)
        if not data:
            return
        pen = RecordingPen()
        try:
            parse_path(data, TransformPen(pen, transform))
        except Exception as error:
            raise Icon_error(f"<{name}>: path data not understood ({error})")
        self.shapes.append(pen.value)


def contours_of(operations):
    """Split recorded pen operations into closed contours; a subpath left open is closed, as a fill does."""
    contours = []
    current = []
    for operator, operands in operations:
        if operator == "moveTo":
            if len(current) > 1:
                contours.append(current + [("closePath", ())])
            current = [(operator, operands)]
        elif operator in ("closePath", "endPath"):
            if len(current) > 1:
                contours.append(current + [("closePath", ())])
            current = []
        else:
            current.append((operator, operands))
    if len(current) > 1:
        contours.append(current + [("closePath", ())])
    return contours


def polygon_of(contour):
    points = []
    for operator, operands in contour:
        points.extend(operands)
    return points


def signed_area(points):
    area = 0.0
    for index, (x0, y0) in enumerate(points):
        x1, y1 = points[(index + 1) % len(points)]
        area += (x0 * y1) - (x1 * y0)
    return area / 2.0


def glyph_of(shapes):
    """A TrueType glyph of the shapes of one icon.

    The largest contour of each shape is made to wind clockwise, the TrueType
    direction of an outer contour: shapes that overlap then add up under the
    non-zero rule, as separately filled SVG elements do, and the holes inside
    one shape stay holes.
    """
    glyph_pen = TTGlyphPen(None)
    to_quadratic = Cu2QuPen(glyph_pen, CURVE_TOLERANCE, all_quadratic=True)
    for operations in shapes:
        contours = contours_of(operations)
        areas = [signed_area(polygon_of(contour)) for contour in contours]
        counter_clockwise = (len(areas) > 0) and (max(areas, key=abs) > 0.0)
        pen = ReverseContourPen(to_quadratic) if counter_clockwise else to_quadratic
        for contour in contours:
            for operator, operands in contour:
                getattr(pen, operator)(*operands)
    return glyph_pen.glyph()


def notdef_glyph():
    pen = TTGlyphPen(None)
    for (x0, y0, x1, y1), clockwise in (((100, 100, 900, 900), True), ((180, 180, 820, 820), False)):
        corners = [(x0, y0), (x0, y1), (x1, y1), (x1, y0)]
        if not clockwise:
            corners.reverse()
        pen.moveTo(corners[0])
        for corner in corners[1:]:
            pen.lineTo(corner)
        pen.closePath()
    return pen.glyph()


def build_font(icons_directory):
    files = sorted(icons_directory.glob("*.svg"), key=lambda path: path.stem)
    if len(files) == 0:
        raise Icon_error(f"no SVG files in {icons_directory}")
    glyphs = {".notdef": notdef_glyph(), ".null": TTGlyphPen(None).glyph(), "nonmarkingreturn": TTGlyphPen(None).glyph()}
    character_map = {}
    outlines_directory = icons_directory / OUTLINES_SUBDIRECTORY
    outlines = {path.stem: path for path in outlines_directory.glob("*.svg")}
    for name in sorted(set(outlines) - {path.stem for path in files}):
        raise Icon_error(f"{OUTLINES_SUBDIRECTORY}/{name}.svg: no icon of that name")
    for index, path in enumerate(files):
        name = path.stem
        if re.fullmatch(r"[a-z][a-z0-9_]*", name) is None:
            raise Icon_error(f"{path.name}: an icon name is lower case letters, digits and underscores")
        reader = Icon_reader(outlines.get(name, path))
        glyph = glyph_of(reader.read())
        if glyph.numberOfContours == 0:
            raise Icon_error(f"{path.name}: nothing to fill")
        glyphs[name] = glyph
        character_map[FIRST_CODE_POINT + index] = name

    glyph_order = SPECIAL_GLYPHS + [path.stem for path in files]
    builder = FontBuilder(UNITS_PER_EM, isTTF=True)
    builder.setupGlyphOrder(glyph_order)
    builder.setupCharacterMap(character_map)
    builder.setupGlyf(glyphs)
    glyph_table = builder.font["glyf"]
    metrics = {}
    for name in glyph_order:
        advance = 0 if name == ".null" else UNITS_PER_EM
        glyph = glyph_table[name]
        metrics[name] = (advance, glyph.xMin if glyph.numberOfContours > 0 else 0)
    builder.setupHorizontalMetrics(metrics)
    builder.setupHorizontalHeader(ascent=ASCENT, descent=DESCENT, lineGap=0)
    builder.setupNameTable({"familyName": "icons", "styleName": "Regular"})
    builder.setupOS2(sTypoAscender=ASCENT, sTypoDescender=DESCENT, sTypoLineGap=90, usWinAscent=1090, usWinDescent=0,
                     achVendID="erhe", fsType=0)
    builder.setupPost(isFixedPitch=1)
    builder.setupHead(created=FIXED_TIME_STAMP, modified=FIXED_TIME_STAMP)
    builder.font.recalcTimestamp = False
    return builder.font


def draw_sheet(font_path, sheet_path):
    from fontTools.ttLib import TTFont
    from PIL import Image, ImageDraw, ImageFont

    character_map = TTFont(font_path).getBestCmap()
    sizes = (64, 32, 16)
    fonts = {size: ImageFont.truetype(str(font_path), size) for size in sizes}
    label_font = ImageFont.load_default()
    columns = 6
    cell_width, cell_height = 150, 92
    rows = (len(character_map) + columns - 1) // columns
    themes = (((46, 46, 50), (232, 232, 232)), ((236, 236, 236), (28, 28, 28)))
    image = Image.new("RGB", (columns * cell_width, rows * cell_height * len(themes)))
    draw = ImageDraw.Draw(image)
    for theme_index, (background, foreground) in enumerate(themes):
        top = theme_index * rows * cell_height
        draw.rectangle((0, top, image.width, top + (rows * cell_height)), fill=background)
        for index, (code_point, name) in enumerate(sorted(character_map.items())):
            x = (index % columns) * cell_width
            y = top + ((index // columns) * cell_height)
            offset = 6
            for size in sizes:
                # The em square of the glyph is the size x size cell whose top is at y + 6 + (64 - size).
                draw.text((x + offset, y + 6 + (64 - size)), chr(code_point), font=fonts[size], fill=foreground)
                offset += size + 8
            draw.text((x + 6, y + 74), f"{name} {code_point:04X}", font=label_font, fill=foreground)
    image.save(sheet_path)


def main():
    parser = argparse.ArgumentParser(description="Build the editor's icon font from SVG files.")
    parser.add_argument("--icons", type=Path, default=DEFAULT_ICONS, help="directory of the SVG files")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT, help="the font file to write")
    parser.add_argument("--sheet", type=Path, help="write a contact sheet (PNG) of the built font")
    arguments = parser.parse_args()
    try:
        font = build_font(arguments.icons)
    except Icon_error as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    font.save(arguments.output)
    print(f"{arguments.output}: {len(font.getGlyphOrder()) - len(SPECIAL_GLYPHS)} icons")
    if arguments.sheet is not None:
        draw_sheet(arguments.output, arguments.sheet)
        print(f"{arguments.sheet}: contact sheet")
    return 0


if __name__ == "__main__":
    sys.exit(main())
