# Conway Gyro

## Operation

The gyro operator (Conway notation: **g**) replaces each face with a ring of
pentagons that spiral around the face center. It is a chiral operation - the
result has a twist that breaks mirror symmetry. Applied to a Platonic solid,
gyro produces the corresponding pentagonal polyhedron (e.g., gyro of cube =
pentagonal icositetrahedron).

## Topology

- Input: V vertices, E edges, F faces
- Output: V + F + 2E vertices, 2E pentagonal faces, 5E edges

## Algorithm

1. Copy all source vertices to destination.
2. Create a centroid vertex for each source face.
3. Create two new vertices per edge at t=|ratio| and t=1-|ratio|.
4. For each corner (vertex b) of each source face, create a pentagon from
   five vertices: [prev_edge_mid_1, b, next_edge_mid_0, face_centroid,
   prev_edge_mid_0].
5. Interpolate attributes and recompute normals/connectivity.

## Parameters

`ratio` (default 1/3), clamped to -0.5 .. 0.5: the edge split positions are
|ratio| and 1 - |ratio|, and the sign is the direction of the twist
(`doc/erhe/geometry.md` "Gyro ratio"). The steps above are those of a positive
ratio.
