# erhe_graph

Stability: stable

## Purpose
Generic directed acyclic graph (DAG) framework. Nodes have typed input and output pins
that can be connected via links. The graph can be topologically sorted for dependency-ordered
execution. Used as the base for the render graph system.

## Key Types
- `Graph` -- Container of nodes and links. Provides `connect()`, `disconnect()`, `sort()`, and node registration. Extends `erhe::Item_host`.
- `Node` -- Graph node with input/output pins. Extends `erhe::Item`. Has a unique graph ID.
- `Pin` -- A connection point on a node, either source (output) or sink (input). Identified by key and slot index.
- `Link` -- A directed connection from a source pin to a sink pin. Has a unique ID.

## Public API
- `graph.register_node(node)` / `graph.unregister_node(node)` -- Add/remove nodes.
- `graph.connect(source_pin, sink_pin)` -- Create a link between pins, returns `Link*`; refuses pins whose keys `are_keys_compatible()` rejects and links that close a cycle.
- `graph.are_keys_compatible(source_key, sink_key)` -- Virtual; equal keys by default. A graph whose pin types convert (the editor's texture graph) overrides it.
- `graph.disconnect(link)` -- Remove a link.
- `graph.set_sink_index(link, index)` -- Move a link to that place among the links of its sink pin. `get_links()` follows, so a graph saved and read in that order gives the pin the same links in the same order.
- `link.set_source(pin)` / `link.set_sink(pin)` -- For a node that rebuilds its pins: move a link to the new pin of the same node; the caller also moves it between the pins' link lists.
- `graph.sort()` -- Topological sort of nodes.
- `node.base_make_input_pin(key, name)` / `base_make_output_pin(key, name)` -- Create pins on a node.
- `node.base_clear_input_pins()` / `base_clear_output_pins()` -- For derived classes: remove the pins, which have no links. Pins come and go through these four calls alone, which tell the graph.
- `max_pin_count` -- 32, the most input pins and the most output pins of a node. The pins are held in the node itself (`etl::vector`), since links point at them: a pin takes 104 bytes, a node 7 KB (64 bit).
- `graph.get_change_count()` -- Advances with each node, link and pin that comes, goes or, a link at its sink pin, moves; not with `sort()`. State derived from a graph is of the graph as it is while the count and `get_graph_id()` are the same. `node.get_graph_change_count()` gives that of the node's graph.
- `pin.get_links()` -- Get all links connected to a pin.

## Dependencies
- **erhe libraries:** `erhe::item` (public: `Node`, `Pin` and `Graph` derive from its types), `erhe::defer` (private), `erhe::log` (private), `erhe::verify` (private)
- **External:** None

## Notes
- `Node` inherits from `erhe::Item` and uses the item type `graph_node`.
- Each node and link gets a unique auto-incremented ID via `make_graph_id()`.
- The `sort()` method enables dependency-ordered traversal (used by render graph).
- Pins use a key (user-defined semantic) and slot (index within input/output list).
