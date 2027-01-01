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
        """An input of the group with its default; range_ is (min, max) of a number."""
        fields = {"name": name, "type": type_name, "default": default, "description": description}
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

    def join(self, position, *sources):
        node = self.add("join", position)
        for source in sources:
            self.link(source, node, "in")
        return node


class Case:
    """Values of inputs of a demonstration graph and what it then gives, for scripts/graph_demos_verify.py. values is
    {input: value}; an input left out has its default. outputs is {value output: value}, reports {mesh output: the fields of its
    mesh report that are checked, None in a list for a number that is not}, and warnings the (node name, text) of every warning the case is meant to show, among all nodes
    of the graph and of the groups in it. Every case gets an image; that of the first one is the image of the demonstration."""

    def __init__(self, label, values, outputs, reports, warnings=()):
        self.label, self.values, self.outputs, self.reports, self.warnings = label, values, outputs, reports, list(warnings)


class Demo:
    """A demonstration graph: the function that makes it, the material of each mesh output (fields of the MCP tool
    create_material), the camera of its images (eye, target) and its cases."""

    def __init__(self, author, materials, eye, target, cases):
        self.author, self.materials, self.eye, self.target, self.cases = author, materials, eye, target, cases


class Group:
    """What the block of Demo_author.group() gets: `first` is the node inside, `node` the group node in the graph around."""

    def __init__(self, node, first):
        self.node, self.first = node, first
