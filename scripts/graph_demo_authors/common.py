"""The Demo_author of scripts/graph_demo_author.py: what the demonstration graphs share."""

import contextlib

from kit_shape_authors.common import Shape_author

COLUMN = 340  # canvas units from a node to the one its output goes to


class Demo_author(Shape_author):
    """The entered group of one demonstration graph, which becomes its group file. It starts with one node of the type `first`,
    self.first. Nodes, links, formulas and the canvas places are those of Shape_author; a source is a node, whose first output it
    is, or (node, the slot or the name of the output)."""

    def __init__(self, editor, label, first):
        super().__init__(editor, label, part=first)
        self.first = self.part
        self.output_count = 0

    def value(self, position, name, type_name, default, description, range_=None, unit=None):
        """An input of the group with its default, None for a type that has none; range_ is (min, max) of a number."""
        fields = {"name": name, "type": type_name, "description": description}
        if default is not None:
            fields["default"] = default
        if range_ is not None:
            fields["min"], fields["max"] = range_
        if unit is not None:
            fields["unit"] = unit
        return self.input(position, **fields)

    def result(self, position, name, type_name, source):
        """An output of the group, in the order of the calls."""
        node = self.add("group_output", position, name=name, type=type_name, order=self.output_count)
        self.output_count += 1
        self.refresh(node)  # its pin has the name of the type
        self.link(source, node, self.pins[node][0])
        return node

    def place(self, node, position, **parameters):
        """Puts a node that exists, as self.first, at its place, with parameters."""
        self.placed[node] = position
        if parameters:
            self.set(node, **parameters)
        return node

    @contextlib.contextmanager
    def group(self, position, label, first):
        """A group with a label in the graph: inside the block the methods add to it, value() and result() make its pins, and the
        block gets a Group, whose `first` is the node of that type it starts with. Afterwards its `node` is the group node: link its
        pins by name, and instance() adds another one."""
        start = self.add(first)
        node = self.editor.call("geometry_graph_group_selected", {"node_ids": [start], "label": label})["id"]
        self.editor.call("geometry_graph_group", {"action": "enter", "node_id": node})
        self.wait_layout()
        outer = (self.placed, self.input_count, self.output_count)
        self.placed, self.input_count, self.output_count = {}, 0, 0
        holder = Group(node, next(inner["id"] for inner in self.nodes() if inner["type"] == first))
        yield holder
        self.place_nodes(label)
        self.editor.call("geometry_graph_group", {"action": "leave"})
        self.wait_layout()
        self.placed, self.input_count, self.output_count = outer
        self.placed[node] = position
        self.refresh(node)

    def instance(self, position, group):
        """Another node of a group made by group()."""
        entry = next(node for node in self.nodes() if node["id"] == group.node)["group"]["entry"]
        return self.add(entry, position)

    def plate_group(self, position):
        """The group Plate: a region as a plate that lies on the ground at the input `at`, its top at the height `top`, with its
        area. y of the region is away from the viewer, -Z. Set `at` and `top` of each instance by its values."""
        with self.group(position, "Plate", "extrude_region") as plate:
            region = self.value((0, 0), "region", "region", None, "The outline of the plate")
            top = self.value((0, 170), "top", "float", 0.08, "Height of the plate", (0.01, 1.0), "m")
            at = self.value((2 * COLUMN, 400), "at", "vec3", [0.0, 0.0, 0.0], "Where the origin of the region lies on the ground")
            self.place(plate.first, (COLUMN, 0), axis="z", back=0.0)
            self.link(region, plate.first, "region")
            self.link(top, plate.first, "front")
            mesh = self.add("part_to_geometry", (2 * COLUMN, 0))
            self.link(plate.first, mesh, "part")
            laid = self.add("transform", (3 * COLUMN, 0), rotation=[-90.0, 0.0, 0.0])
            self.link(mesh, laid, "in")
            self.link(at, laid, "translation")
            measure = self.add("mesh_measure", (3 * COLUMN, 400))
            self.link(mesh, measure, "geometry")
            area = self.formulas((4 * COLUMN, 400), {"volume": (measure, "volume"), "top": top}, ["area = volume / top"], width=260)
            self.result((4 * COLUMN, 0), "plate", "geometry", laid)
            self.result((5 * COLUMN, 400), "area", "float", area["area"])
        return plate

    def plate(self, position, group, region, at, top):
        """A plate of the region: the node of plate_group() itself where it has no region yet, else another instance of it."""
        if not hasattr(group, "used"):
            group.used, node = True, group.node
            self.placed[node] = position
        else:
            node = self.instance(position, group)
        self.set(node, values={"at": [float(value) for value in at], "top": float(top)})
        self.link(region, node, "region")
        return node

    def join(self, position, *sources):
        node = self.add("join", position)
        for source in sources:
            self.link(source, node, "in")
        return node


class Case:
    """Values of inputs of a demonstration graph and what it then gives, for scripts/graph_demos_verify.py. values is
    {input: value}; an input left out has its default. outputs is {value output: value}, reports {mesh output: the fields of its
    mesh report that are checked, None in a list for a number that is not}, and warnings the (node name, text) of every warning the case is meant to show, among all nodes
    of the graph and of the groups in it. empty names the mesh outputs that are meant to have no facets in the case. Every case gets an
    image; that of the first one is the image of the demonstration."""

    def __init__(self, label, values, outputs, reports, warnings=(), empty=()):
        self.label, self.values, self.outputs, self.reports, self.warnings, self.empty = label, values, outputs, reports, list(warnings), tuple(empty)


class Demo:
    """A demonstration graph: the function that makes it, the material of each mesh output (fields of the MCP tool
    create_material), the camera of its images (eye, target) and its cases."""

    def __init__(self, author, materials, eye, target, cases):
        self.author, self.materials, self.eye, self.target, self.cases = author, materials, eye, target, cases


class Group:
    """What the block of Demo_author.group() gets: `first` is the node inside, `node` the group node in the graph around."""

    def __init__(self, node, first):
        self.node, self.first = node, first
