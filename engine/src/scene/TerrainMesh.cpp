#include "engine/scene/TerrainMesh.hpp"

namespace engine {

Mesh generateTerrainMesh(const Terrain& terrain)
{
    Mesh mesh;
    mesh.name = "terrain";

    const size_t resolution = terrain.resolution();
    const float half = terrain.worldSize() / 2.0F;
    const float step = terrain.worldSize() / static_cast<float>(resolution - 1);
    const auto heights = terrain.heights2d();

    mesh.vertices.resize(resolution * resolution);
    for (size_t ix = 0; ix < resolution; ++ix) {
        for (size_t iz = 0; iz < resolution; ++iz) {
            const float x = static_cast<float>(ix) * step - half;
            const float z = static_cast<float>(iz) * step - half;

            Vertex& v = mesh.vertices[ix * resolution + iz];
            v.position = {x, heights[ix, iz], z};
            v.normal = terrain.normalAt(x, z);
            v.uv = {static_cast<float>(ix) / static_cast<float>(resolution - 1),
                static_cast<float>(iz) / static_cast<float>(resolution - 1)};
        }
    }

    mesh.indices.reserve((resolution - 1) * (resolution - 1) * 6);
    for (size_t ix = 0; ix + 1 < resolution; ++ix) {
        for (size_t iz = 0; iz + 1 < resolution; ++iz) {
            const unsigned a = static_cast<unsigned>(ix * resolution + iz);
            const unsigned b = static_cast<unsigned>((ix + 1) * resolution + iz);
            const unsigned c = a + 1;
            const unsigned d = b + 1;
            // Cut each quad along the b-c ANTI-DIAGONAL — exactly the
            // triangulation btHeightfieldTerrainShape generates with
            // flipQuadEdges = false (see its processAllTriangles: triangles
            // (x,j) (x,j+1) (x+1,j) and (x+1,j) (x,j+1) (x+1,j+1), i.e. our
            // (a,c,b) and (b,c,d)). The old a-d diagonal disagreed with the
            // collider on every sloped quad, so bodies rested on planes up to
            // the diagonal skew BELOW the rendered surface — props visibly
            // sank into hillsides (invisible on the flat selftest plain).
            // Winding stays CCW from above (Y-up) for GL_CCW front faces.
            mesh.indices.insert(mesh.indices.end(), {a, c, b, b, c, d});
        }
    }

    mesh.computeAabb();
    return mesh;
}

} // namespace engine
