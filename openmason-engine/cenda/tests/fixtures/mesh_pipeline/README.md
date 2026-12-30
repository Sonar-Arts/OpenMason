# mesh_pipeline fixtures (OpenMason #175 F3)

Golden expectations for the native mesh pipeline (`cenda/model_mesh.h`), written by HAND-TRACING the Java classes of
`engine-modeling` (VertexWelder, MeshImporter, PolygonTriangulator, RenderMeshBuilder, MeshTopologyBuilder,
MeshGeometry, EdgeClassifier) - no Java ran to produce them. The native ctest `mesh_pipeline` checks every `*.json`
here. The Java classes were held to it, too, until they went (#10).

## File format (`"format": "openmason.meshPipelineFixture"`, version 1)

```
{
  "format": "openmason.meshPipelineFixture", "version": 1,
  "name": "...", "javaSource": "the Java test / code path it mirrors", "notes": "...",
  "tolerance": 1e-6,                       // float comparisons (absolute); ints are exact
  "input": {
    "kind": "soup" | "editable" | "weld",
    // soup     -> MeshImporter.importSoup(vertices, texCoords, indices, triangleToFaceId)
    "vertices": [x,y,z,...], "texCoords": [u,v,...] (optional), "indices": [...], "triangleToFaceId": [...] (optional),
    // weld     -> VertexWelder.weld(vertices, epsilon)
    "epsilon": 1e-4 (optional),
    // editable -> an EditableMesh: positions + faces in insertion order (addFaceWithId)
    "positions": [x,y,z,...], "faces": [{"id": 0, "loop": [...], "cornerUVs": [...] (optional)}],
    "faceIdUpperBound": n (optional),
    // all kinds with faces: FaceTextureManager content
    "faceMappings": [{"faceId", "materialId", "u0", "v0", "u1", "v1", "rotation": 0|90|180|270,
                      "authoredUVs": false (optional; FaceTextureMapping.authoredUVs)}] (optional)
  },
  "expected": {                             // every section optional
    "weld":   {"soupToVertex": [...], "positions": [...], "vertexToSoup": [[...], ...]},
    "faces":  {"faces": [{"id", "loop", "cornerUVs": [...] | null}], "faceIdUpperBound": n,
               "warnings": [{"kind": "BOUNDARY_WALK_FAILED"|"DEGENERATE_FACE"|"CORRUPT_INDICES", "faceId", "value"}]},
    "render": {"vertices", "texCoords", "indices", "triangleToFaceId", "cornerToVertexId",
               "vertexIdToCorners": [[...]], "triangleCount"},
    "topology": {"edges": [[a,b],...], "edgeFaces": [[...]], "faceEdges": {"<faceId>": [...]},
                 "vertexEdges": [[...]], "vertexFaces": [[...]],
                 "faceAdjacency": {"<faceId>": {"faces": [...], "edges": [...]}},   // ids without an entry: empty
                 "faceNormals"/"faceCentroids": {"<faceId>": [x,y,z]}, "faceAreas": {"<faceId>": a},
                 "edgeKinds": ["OPEN"|"MANIFOLD"|"NON_MANIFOLD"], "edgeDihedral": [... | null for NaN]}
  }
}
```

Floats are written so that `Float.parseFloat` / `strtof` give the intended float (the native test parses with
`strtof`, never via double). Orders are significant everywhere (they are what the Java code produces).

Java name mapping: `vertexToSoup` = `ImportResult.vertexIdToSoupIndices`; `faces` = `mesh.faces()` order with
`faceId()`, `loop()`, `cornerUVs()`; `render.*` = the `RenderMesh` record components; `topology.edges[e]` =
`getEdge(e).vertexA/B`, `edgeFaces[e]` = `getEdge(e).adjacentFaceIds()`, `faceEdges[id]` = `getFace(id).edgeIds()`,
`vertexEdges[v]` = `getEdgesForVertex(v)`, `vertexFaces[v]` = `getFacesForVertex(v)`, `faceAdjacency[id].faces` =
`getAdjacentFaces(id)`, `.edges[i]` = `getSharedEdge(id, faces[i]).edgeId()`, `faceNormals` = `getFaceNormal`,
`faceCentroids` = `getFaceCentroid`, `faceAreas` = `getFaceArea`, `edgeKinds`/`edgeDihedral` = `getEdgeKind`/
`getDihedralAngle`. These follow the #175 Java topology (C2): vertex normals, sharp / seam / crease flags and the
auto-sharp threshold are gone from MeshTopology (smooth shading = the native shading store), so neither side has them.
