"""The Shape_author of scripts/kit_shape_author.py and the helpers that shapes share."""

import ast
import os
import re
import struct

WINDOW = "Geometry Graph"
IMAGE = None  # the PNG of the graph; those of the groups in it stand beside it
SEED = {"name": "seed", "type": "int", "default": 1, "min": 0, "max": 1000000, "description": "Random seed; equal seeds give equal meshes and equal derived values"}


def circle_point(index="i", count="total", angle="angle", x="cx", z="cz"):
    """The rows of a point of `count` on the unit circle, from +X toward -Z as those of a lathe's ring."""
    return [f"{angle} = 2 * pi * {index} / {count}", f"{x} = cos({angle})", f"{z} = -sin({angle})"]


def drawn(index, low=0, high=1):
    """The draw `index` of `seed`, an input, from low to high, in a formula. The C++ shapes take their draws in this order."""
    return f"lerp({low}, {high}, draw(seed, {index}))"


def pick(index, values):
    """The value at the index, a name, in a formula."""
    values = list(values)
    text = str(values[-1])
    for i in range(len(values) - 2, -1, -1):
        text = f"select(eq({index}, {i}), {values[i]}, {text})"
    return text


# Float arithmetic in formulas, each result rounded as the C++ shapes round it. Lumpy clumps have slivers among their facets, whose
# normals show the last bit of a point; so the places of clumps are computed by these.
TURN = "single(2 * pi)"


def mul(*factors):
    text = factors[0]
    for factor in factors[1:]:
        text = f"single({text} * {factor})"
    return text


def add(*terms):
    text = terms[0]
    for term in terms[1:]:
        text = f"single({text} + {term})"
    return text


def cosine(angle):
    return f"single(cos({angle}))"


def sine(angle):
    return f"single(sin({angle}))"


def constant(value):
    return f"single({value})"


def float_drawn(index, low, high):
    """drawn() with the roundings of Kit_random::next_range()."""
    return add(constant(low), mul(f"single({constant(high)} - {constant(low)})", f"draw(seed, {index})"))


def signed(index):
    """draw_kit_signed(): a draw from -1 to 1, which is exact."""
    return f"(2 * draw(seed, {index}) - 1)"


def rounded(formula):
    """The formula with every operation and constant rounded to a float in the order it is written, as C++ float code computes it. Its
    names are floats already, and so is a draw."""
    exact = ("select", "max", "min", "clamp", "abs", "floor", "ceil", "round", "eq", "lt", "le", "gt", "ge", "and_", "or_", "not_", "single")
    signs = {ast.Add: "+", ast.Sub: "-", ast.Mult: "*", ast.Div: "/", ast.Pow: "^", ast.Mod: "%"}

    def text(node):
        if isinstance(node, ast.BinOp):
            return f"single({text(node.left)} {signs[type(node.op)]} {text(node.right)})"
        if isinstance(node, ast.UnaryOp):
            return f"-{text(node.operand)}"
        if isinstance(node, ast.Constant):
            return str(node.value) if float(node.value) == _to_float(node.value) else f"single({node.value})"
        if isinstance(node, ast.Call):
            if node.func.id.startswith(("draw", "stream_draw")):
                return ast.unparse(node)
            call = f"{node.func.id.rstrip('_')}({', '.join(text(argument) for argument in node.args)})"
            return call if node.func.id in exact else f"single({call})"
        return "single(pi)" if ast.unparse(node) == "pi" else ast.unparse(node)

    for word in ("and", "or", "not"):
        formula = formula.replace(f"{word}(", f"{word}_(")
    return text(ast.parse(formula.replace("^", "**"), mode="eval").body)


def rounded_rows(*rows):
    """rounded() for each part of each row: after "name =", between ";", but for "if condition:" and rows of an int or a bool."""
    def make(row):
        head, _, rest = row.partition(" = ")
        if head.startswith(("int ", "bool ")) or row.startswith("if "):
            return row
        named = f"{head} = " if rest else ""
        return named + "; ".join(rounded(part.strip()) for part in (rest or head).split(";"))

    return [make(row) for row in rows]


def float_rows(*rows):
    """rounded_rows() with the sine, cosine and tangent of a float, for points far from the origin whose small facets show every bit."""
    return [re.sub(r"\b(sin|cos|tan)\(", r"single_\1(", row) for row in rounded_rows(*rows)]


def _to_float(value):
    return struct.unpack("f", struct.pack("f", value))[0]


class Stream:
    """The draws of the input `seed` in a stream with a name, as the functions above give those of the seed alone."""

    def __init__(self, name):
        self.name = name

    def unit(self, index):
        return f"stream_draw('{self.name}', seed, {index})"

    def whole(self, index, count):
        return f"stream_draw_int('{self.name}', seed, {index}, {count})"

    def between(self, index, low, high):
        return add(constant(low), mul(f"single({constant(high)} - {constant(low)})", self.unit(index)))

    def turn(self, index):
        return f"{TURN} * {self.unit(index)}"

    def signed(self, index):
        return f"(2 * {self.unit(index)} - 1)"


def golden_angle(first, index, draw):
    """The angle of the index in steps of 2.4 from the first, with a draw."""
    return add(first, mul(constant(2.4), index), mul(constant(0.4), signed(draw)))


class Rows(dict):
    """The rows of a formulas node: rows["name"] is the source of a link."""

    def __init__(self, node, names):
        super().__init__({name: (node, name) for name in names})
        self.node = node

    def take(self, *names, **typed):
        """These rows as the inputs of another node; name="int" takes one that is no float."""
        return {**{name: self[name] for name in names}, **{name: (type_name, self[name]) for name, type_name in typed.items()}}


class For_each:
    """The group of a for_each_part node while its nodes are added: with shape.for_each(...) as each. After it, each.node is the
    source of the joined part."""

    def __init__(self, shape, position, label, part, count, inputs):
        self.shape, self.position, self.label, self.part_type, self.count, self.sources = shape, position, label, part, count, inputs

    def __enter__(self):
        shape, editor = self.shape, self.shape.editor
        # What becomes the group: the part. A node that takes it for the moment gives the group its output.
        part, taker = shape.add(self.part_type), shape.add("part_to_geometry")
        shape.link(part, taker, "part")
        self.node = editor.call("geometry_graph_group_selected", {"node_ids": [part], "label": self.label})["id"]
        editor.call("geometry_graph_remove_node", {"node_id": taker})
        editor.call("geometry_graph_group", {"action": "enter", "node_id": self.node})
        shape.wait_layout()
        self.outer_placed, shape.placed = shape.placed, {}
        nodes = {node["type"]: node["id"] for node in shape.nodes()}
        self.part, self.output = nodes[self.part_type], nodes["group_output"]
        shape.set(self.output, name="part")
        self.inputs = Rows(None, ())
        for order, (name, (type_name, _)) in enumerate({"count": ("int", None), **self.sources}.items()):
            default = {"default": 1} if type_name == "int" else {}
            self.inputs[name] = shape.add("group_input", (0, 170 * order), name=name, type=type_name, order=order, **default)
        self.index = shape.add("for_each_index", (0, 170 * (len(self.inputs))))
        self.i, self.n = (self.index, "index"), (self.index, "count")
        return self

    def formulas(self, rows, width=340, position=(340, 340), **more):
        """Formulas in the body over i, the inputs of the group and more of them, name=source, which may give an input of the group a type."""
        inputs = {"i": self.i, **{name: ("bool", self.inputs[name]) if type_name == "bool" else self.inputs[name] for name, (type_name, _) in self.sources.items()
                                      if type_name in ("float", "int", "bool")}, **more}
        return self.shape.formulas(position, inputs, rows, width=width)

    def boxes(self, *specs):
        """The boxes of one index in a group of the part type box, in their order: (low, high, parameters), low and high as
        box() takes them."""
        for n, (low, high, parameters) in enumerate(specs):
            box = self.shape.box((900, 340 + 520 * n), low, high, node=self.part if n == 0 else None, **parameters)
            if n > 0:
                self.shape.link(box, self.output, "part")
        self.shape.placed[self.output] = (1240, 340)

    def __exit__(self, error, *_):
        shape = self.shape
        if error is not None:
            return
        shape.place_nodes(self.label)
        shape.editor.call("geometry_graph_group", {"action": "leave"})
        shape.wait_layout()
        shape.placed = {**self.outer_placed, self.node: self.position}
        shape.refresh(self.node)
        shape.set(self.node, for_each=True)
        for name, source in {"count": self.count, **{name: source for name, (_, source) in self.sources.items()}}.items():
            shape.link(source, self.node, name)


class Shape_author:
    """The entered group of one shape. Nodes are added at a canvas position, links go (source, sink, pin name). A source is a node,
    whose first output it is, or (node, the slot or the name of the output)."""

    def __init__(self, editor, label, part="box"):
        self.editor = editor
        editor.call("create_scene")
        editor.wait_idle()
        scene = editor.scene_names()[-1]
        editor.call("create_graph_mesh", {"scene_name": scene, "name": label})
        editor.wait_idle()
        editor.call("set_window_layout", {"placements": [{"window": WINDOW}]})
        # What becomes the group: a part. Its shape_output gives the group its output.
        self.pins = {}
        self.outputs = {}
        group = editor.call("geometry_graph_group_selected", {"node_ids": [self.add(part)], "label": label})["id"]
        editor.call("geometry_graph_group", {"action": "enter", "node_id": group})
        self.wait_layout()
        nodes = {node["type"]: node["id"] for node in self.nodes()}
        self.part = nodes[part]
        self.output = None
        self.derived_inputs = []
        self.member_place = (0, 0)
        self.input_count = 0
        self.connector_count = 0
        self.handle_count = 0
        self.check_count = 0
        self.light_frame_count = 0
        self.placed = {}
        self.widths = {}  # canvas units, of the nodes with a width of their own
        self.image_zoom = 0.7
        self.group_image_zoom = 0.9

    def nodes(self):
        return self.editor.call("get_geometry_graph")["nodes"]

    def wait_layout(self):
        while self.editor.call("get_geometry_graph")["layout_pending"]:
            self.editor.wait_frames()

    def add(self, type_name, position=None, **parameters):
        node = self.editor.call("geometry_graph_add_node", {"type": type_name})
        node_id = node["id"]
        self.take_pins(node)
        if parameters:
            self.set(node_id, **parameters)
        if position is not None:
            self.placed[node_id] = position
        return node_id

    def set(self, node_id, **parameters):
        self.editor.call("geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters})

    def take_pins(self, node):
        self.pins[node["id"]]    = [pin["name"] for pin in node["inputs"]]
        self.outputs[node["id"]] = [pin["name"] for pin in node["outputs"]]

    def is_number(self, count):
        """Whether a count is a number; the id of a node, an int too, is a source."""
        return isinstance(count, int) and count not in self.pins

    def refresh(self, node_id):
        """Reads the pins of a node again, once a parameter or its group has changed them."""
        self.take_pins(next(node for node in self.nodes() if node["id"] == node_id))

    def find_link(self, source, sink, pin):
        node, output = source if isinstance(source, tuple) else (source, 0)
        for node_id in (node, sink):
            if node_id not in self.pins:
                self.refresh(node_id)
        slot = self.outputs[node].index(output) if isinstance(output, str) else output
        return {"source_node_id": node, "source_slot": slot, "sink_node_id": sink, "sink_slot": self.pins[sink].index(pin)}

    def link(self, source, sink, pin):
        self.editor.call("geometry_graph_connect", self.find_link(source, sink, pin))

    def input(self, position, **parameters):
        self.input_count += 1
        node = self.add("group_input", position, order=self.input_count - 1, **parameters)
        if "derive" in parameters:
            self.pins[node] = ["seed"]  # the pin comes with the rule
            self.derived_inputs.append(node)
        return node

    def seed(self, position):
        """The input seed, linked to every input made so far that can take its value from it."""
        node = self.input(position, **SEED)
        for derived in self.derived_inputs:
            self.link(node, derived, "seed")
        return node

    def shape_output(self, position, members, part, **parameters):
        """The node that states the shape. members is where the first member() goes; the others go below it."""
        self.output = self.add("shape_output", position, **parameters)
        self.link(part, self.output, "mesh")
        self.member_place = members
        return self.output

    def member(self, type_name, pin, height, **parameters):
        """A node that is of the shape by its link to the pin of the shape_output."""
        x, y = self.member_place
        node = self.add(type_name, (x, y), **parameters)
        self.member_place = (x, y + height)
        self.link(node, self.output, pin)
        return node

    def length(self, position, name, description, default, range_, derive, scale="modules", **rule):
        """A length in meters; derive is (min, max, step). by_default=True takes the value from the seed unless one is set."""
        return self.input(position, name=name, type="float", default=default, description=description, unit="m", min=range_[0], max=range_[1],
                          default_scale=scale, derive={**dict(zip(("min", "max", "step"), derive)), **rule})

    def times(self, position, source, factor):
        node = self.add("math", position, operation=2, b=factor)
        self.link(source, node, "A")
        return node

    def expression(self, position, formula, *sources):
        """The formula over a, b, ... which are the sources in their order."""
        node = self.add("expression", position, formula=formula)
        for source, name in zip(sources, "abcdefgh"):
            self.link(source, node, name)
        return node

    def add_formulas(self, type_name, position, inputs, **parameters):
        """A node with formulas over named inputs (formula_inputs())."""
        entries, links = self.formula_inputs(inputs)
        node = self.add(type_name, position, inputs=entries, **parameters)
        self.refresh(node)
        for name, source in links.items():
            self.link(source, node, name)
        return node

    @staticmethod
    def formula_inputs(inputs):
        """{name: source or float}, or ("int" or "bool", source) for an input of that type, as the field of a node and the links."""
        entries, links = [], {}
        for name, source in inputs.items():
            is_typed = isinstance(source, tuple) and isinstance(source[0], str)
            entry = {"name": name, "type": source[0]} if is_typed else {"name": name}
            value = source[1] if is_typed else source
            if isinstance(value, float):
                entry["value"] = value
            else:
                links[name] = value
            entries.append(entry)
        return entries, links

    def formulas(self, position, inputs, rows, width=460):
        """Named formulas in one node over inputs (add_formulas()): rows are "name = formula" over the inputs and the rows above,
        with int, bool or vec3 (x; y; z) before a name of that type; p.x, p.y and p.z read a vec3 p. Returns the Rows: rows["name"]
        is a source."""
        node = self.add_formulas("formulas", position, inputs, rows=list(rows))
        self.widths[node] = width
        return Rows(node, self.outputs[node])

    def for_each(self, position, label, part, count, **inputs):
        """A for_each_part node whose group makes the part of one index; part is the type of its part node. inputs are
        name=(type, source). In its body the methods of the shape add to the group, whose nodes are each.part, each.inputs[name],
        each.i and each.n (the index and the count) and each.output."""
        typed = {name: source if isinstance(source, tuple) and isinstance(source[0], str) else ("float", source) for name, source in inputs.items()}
        return For_each(self, position, label, part, count, typed)

    def part_node(self, type_name, position, links, node=None, **parameters):
        """A node of that type, or the one given, with its links by pin: links is {pin: source}."""
        if node is None:
            node = self.add(type_name, position, **parameters)
        else:
            self.placed[node] = position
            if parameters:
                self.set(node, **parameters)
        for pin, source in links.items():
            self.link(source, node, pin)
        return node

    def drop_first_part(self):
        """Takes out the part node the shape began with, for a shape whose parts are all made by for_each()."""
        self.editor.call("geometry_graph_remove_node", {"node_id": self.part})
        self.part = None

    def show_parts(self, *parts):
        """Adds parts to the mesh after the one shape_output() was given."""
        for part in parts:
            self.link(part, self.output, "mesh")

    def base_and_top(self, position, height):
        """The connectors 'base' at the origin and 'top' over it, 210 below each other."""
        x, y = position
        self.connector((x, y), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
        self.connector((x, y + 210), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))

    def seeded_int(self, position, name, description, default, range_, derive=None, by_default=False, **parameters):
        """An int input with a range; derive is the (min, max) a seed draws from, by_default as for length()."""
        rule = {} if derive is None else {"derive": {"min": derive[0], "max": derive[1], **({"by_default": True} if by_default else {})}}
        return self.input(position, name=name, type="int", default=default, description=description, unit="count", min=range_[0], max=range_[1], **rule, **parameters)

    def choice(self, position, name, description, labels, default=0):
        """An enum: an int input with a name for each value, which a seed draws from."""
        return self.input(position, name=name, type="int", default=default, labels=list(labels), derive={}, description=description)

    def from_base_handle(self, parameter, side, at=(0.5, 0.5, 0.5), **parameters):
        """A line handle from the base to the side."""
        self.handle(parameter, side, "from_base", kind="line", at=at, **parameters)

    def connector(self, position, name, outward, up=(0.0, 1.0, 0.0), at=None, only_if=None, **parameters):
        """at is (axis, source node); without it the connector is at the origin. only_if is a bool source: where it is false the piece has
        not the connector."""
        node = self.add("connector", position, name=name, order=self.connector_count, outward=list(outward), up=list(up), **parameters)
        self.connector_count += 1
        self.link(node, self.output, "connectors")
        if at is not None:
            self.link(at[1], node, at[0])
        if only_if is not None:
            self.link(only_if, node, "only if")
        return node

    def handle(self, parameter, side, span="centered", at=(0.5, 0.5, 0.5), only_if=None, starts_at=None, **parameters):
        """parameter is an input node. at has for each axis a share of the bounds, or (factor, input node) from the origin; (meters, None) too.
        only_if is (input node with labels, the labels)."""
        if only_if is not None:
            parameters["condition_values"] = list(only_if[1])
        coordinates = [{"unit": "from_origin", "value": entry[0]} if isinstance(entry, tuple) else {"unit": "bounds_share", "value": entry} for entry in at]
        node = self.member("handle", "handles", 120, order=self.handle_count, side=side, span=span, at=coordinates, **parameters)
        self.handle_count += 1
        self.link(parameter, node, "parameter")
        if only_if is not None:
            self.link(only_if[0], node, "only if")
        for axis, entry in zip("xyz", at):
            if isinstance(entry, tuple) and entry[1] is not None:
                self.link(entry[1], node, f"{axis} of")
        if starts_at is not None:
            self.link(starts_at, node, "starts at")

    def supply(self, connector, property_name, length=None, **parameters):
        """The value of the property over a connector node: the length of a node, or a material slot."""
        node = self.member("supply", "supplies", 130, property=property_name, **parameters)
        self.link(connector, node, "connector")
        if length is not None:
            self.link(length, node, "length")

    def map_property(self, property_name, parameter=None, **parameters):
        """Where the property goes: to an input node, or to a material slot."""
        node = self.member("map_property", "properties", 110, property=property_name, **parameters)
        if parameter is not None:
            self.link(parameter, node, "parameter")

    def detail_count(self, parameter, **parameters):
        node = self.member("detail_count", "detail counts", 160, **parameters)
        self.link(parameter, node, "parameter")

    def check(self, position, kind, failure, message, *sources):
        """The message shows when the first source is less, or greater, than the second. A source is a node, (node, output slot) or a
        float; {a}, {b}, ... in the message show them."""
        node = self.add("check", position, order=self.check_count, kind=kind, failure=failure, message=message)
        self.check_count += 1
        self.link(node, self.output, "checks")
        for source, name in zip(sources, "abcd"):
            if isinstance(source, float):
                self.set(node, **{name: source})
            else:
                self.link(source, node, name)
        return node

    def light_frame(self, position, name, at=(), **parameters):
        """at is (axis, source node) pairs; the other coordinates are those of the field position."""
        node = self.add("light_frame", position, order=self.light_frame_count, name=name, **parameters)
        self.light_frame_count += 1
        self.link(node, self.output, "light frames")
        for axis, source in at:
            self.link(source, node, axis)
        return node

    def formula_profile(self, position, inputs, rows, count=None, before=None):
        """rows are "x; y" or "x; y; slot" over the inputs (add_formulas()), i and n, with "if condition:" before it for a point that
        is not always there, or "name = formula" for the rows below; count is the source of n, or its number; 1 without it.
        The points follow those of the profile before."""
        node = self.add_formulas("formula_profile", position, inputs, rows=list(rows))
        if self.is_number(count):
            self.set(node, count=count)
        elif count is not None:
            self.link(count, node, "count")
        if before is not None:
            self.link(before, node, "before")
        return node

    def lathe(self, position, profile, links=None, node=None, **parameters):
        return self.part_node("lathe", position, {"profile": profile, **(links or {})}, node=node, **parameters)

    def ring(self, position, profile, segments, links=None, node=None, **parameters):
        """A lathe of a closed profile (ring_rows())."""
        return self.lathe(position, profile, links, node=node, segments=segments, bottom="loop", top="loop", **parameters)

    def turned(self, position, inputs, rows, links=None, count=None, node=None, **parameters):
        """A lathe with the formula_profile of its points beside it."""
        profile = self.formula_profile((position[0] - 380, position[1]), inputs, rows, count=count)
        return self.lathe(position, profile, links, node=node, **parameters)

    def formula_points(self, position, inputs, rows, over=None, count=None, around=None, width=460, before=None):
        """Points in space: rows are "x; y; z" as those of formula_profile(). Each runs for j from 0 to m, the source or number around (1
        without it), at every i: a ring. over is a profile whose points are counted in place of count; the one at i is p.x and p.y. The
        points follow those of the points before."""
        node = self.add_formulas("formula_points", position, inputs, rows=list(rows))
        self.widths[node] = width
        if self.is_number(count):
            self.set(node, count=count)
            count = None
        if self.is_number(around):
            self.set(node, around=around)
            around = None
        for source, pin in ((over, "over"), (count, "count"), (around, "around"), (before, "before")):
            if source is not None:
                self.link(source, node, pin)
        return node

    def faces(self, position, points, inputs, rows, node=None, count=None, around=None, width=420, links=None, **parameters):
        """Facets over a list of points: rows are "a; b; c", the numbers of the points counter-clockwise seen from outside, over the
        inputs (add_formulas()), i of count and j of around; "slot s: a; b; c" has a slot, "planar a; b; c" a map of its own and
        "hard a; b" is a hard edge. links is {pin: source} for the other pins."""
        entries, sources = self.formula_inputs(inputs)
        for name, value in (("count", count), ("around", around)):
            if self.is_number(value):
                parameters[name] = value
            elif value is not None:
                sources[name] = value
        node = self.part_node("faces", position, {}, node=node, inputs=entries, rows=list(rows), **parameters)
        self.refresh(node)
        self.widths[node] = width
        for pin, source in {"points": points, **sources, **(links or {})}.items():
            self.link(source, node, pin)
        return node

    def weld(self, position, *parts, node=None, **parameters):
        """The parts as one skin: their points at one place are one."""
        node = self.part_node("weld", position, {}, node=node, **parameters)
        for part in parts:
            self.link(part, node, "part")
        return node

    def box(self, position, low, high, node=None, frame=None, **parameters):
        """low and high have for each axis a source node or a float; node is a box node to use instead of a new one."""
        numbers = [[value if isinstance(value, float) else 0.0 for value in corner] for corner in (low, high)]
        links = {f"{name} {axis}": value for name, corner in (("low", low), ("high", high)) for axis, value in zip("xyz", corner) if not isinstance(value, float)}
        if frame is not None:
            links["frame"] = frame
        return self.part_node("box", position, links, node=node, lo=numbers[0], hi=numbers[1], **parameters)

    def join_option(self, switch, option, *parts):
        """The parts of an option of a switch_part node, joined in this order."""
        for part in parts:
            self.link(part, switch, f"option {option}")

    def place_nodes(self, group_label=None):
        """Gives the nodes of the entered level their places, and takes its picture; that of a group in the shape has its label."""
        self.wait_layout()  # the edits ask for the automatic layout; the places given are set after it
        for node_id, position in self.placed.items():
            size = {"width": self.widths[node_id]} if node_id in self.widths else {}
            self.editor.call("geometry_graph_set_node_layout", {"node_id": node_id, "position": list(position), **size})
        self.editor.wait_frames(3)
        if IMAGE:
            stem, extension = os.path.splitext(os.path.abspath(IMAGE))
            path = f"{stem}{extension}" if group_label is None else f"{stem}.{group_label.lower().replace(' ', '_')}{extension}"
            self.editor.call("geometry_graph_set_view", {"zoom": self.image_zoom if group_label is None else self.group_image_zoom})
            self.editor.wait_frames(5)
            self.editor.call("capture_screenshot", {"path": path})

    def save(self, path):
        self.place_nodes()
        self.editor.call("geometry_graph_group", {"action": "save_as", "path": os.path.abspath(path)})


def box_part(shape, across, up, deep):
    """The box of a shape that is one: centered on its base in x and z. Returns its reaches by side."""
    left, right = shape.times((320, -260), across, -0.5), shape.times((320, -130), across, 0.5)
    back, front = shape.times((320, 760), deep, -0.5), shape.times((320, 890), deep, 0.5)
    for source, pin in ((left, "low x"), (back, "low z"), (right, "high x"), (up, "high y"), (front, "high z")):
        shape.link(source, shape.part, pin)
    shape.seed((-300, -130))
    shape.placed[shape.part] = (640, -130)
    return {"-x": ("x", left), "+x": ("x", right), "+y": ("y", up), "-z": ("z", back), "+z": ("z", front)}


SIDES = {"-x": (-1.0, 0.0, 0.0), "+x": (1.0, 0.0, 0.0), "-y": (0.0, -1.0, 0.0), "+y": (0.0, 1.0, 0.0), "-z": (0.0, 0.0, -1.0), "+z": (0.0, 0.0, 1.0)}
ALL_SIDES = ["-x", "+x", "-y", "+y", "-z", "+z"]
FACE_HANDLES = (("+x", "centered"), ("-x", "centered"), ("+y", "from_base"), ("+z", "centered"), ("-z", "centered"))


def box_connectors(shape, connectors, x=640):
    """connectors is (name, side, more fields). Returns the nodes by name."""
    rows = ("-y", "+y", "+z", "-z", "-x", "+x")  # the top beside the height, so that its link crosses no node
    nodes = {}
    for name, side, fields in connectors:
        up = (0.0, 0.0, 1.0) if side in ("-y", "+y") else (0.0, 1.0, 0.0)
        nodes[name] = shape.connector((x, 420 + 210 * rows.index(side)), name, SIDES[side], up=up, at=shape.reaches.get(side), **fields)
    return nodes


def wall_supplies(shape, connectors, length, height, thickness=None):
    """What the walls of a run and the riders on the top take."""
    for name in ("start", "end"):
        if thickness is not None:
            shape.supply(connectors[name], "wall.thickness", thickness)
        shape.supply(connectors[name], "room.height",    height)
        shape.supply(connectors[name], "wall.material",  slot="wall")
    if thickness is not None:
        shape.supply(connectors["top"], "wall.thickness", thickness)
    shape.supply(connectors["top"], "child.length",   length)


def wall_properties(shape, length, height, thickness=None):
    shape.map_property("room.height",    height)
    shape.map_property("child.length",   length)
    shape.map_property("wall.material",  slot="wall")
    if thickness is not None:
        shape.map_property("wall.thickness", thickness)


CLEAR_WIDTH = 4  # the output of the agent node: twice its radius and the margin
CLEAR_HEIGHT = 5  # its height and the margin
