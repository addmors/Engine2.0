#include "engine/assets/Terrain.hpp"
#include "engine/geometry/Primitives.hpp"

#include <cmath>
#include <iterator>
#include <numbers>

namespace engine {

Mesh makeBoxMesh(const glm::vec3& h)
{
    Mesh mesh;
    mesh.name = "box";

    // Classic cube face table: unit position, normal, uv â€” per face corner.
    // WINDING: every face's corners are CCW viewed from OUTSIDE (GL front face
    // is CCW and the renderer culls GL_BACK; wrong winding makes the rasterizer
    // clip the front faces and the box renders inside-out).
    struct FaceVertex {
        glm::vec3 position;
        glm::vec3 normal;
        glm::vec2 uv;
    };
    constexpr FaceVertex faceData[24] = {
        // +Z
        {{-1, -1, 1}, {0, 0, 1}, {0, 0}}, {{1, -1, 1}, {0, 0, 1}, {1, 0}},
        {{1, 1, 1}, {0, 0, 1}, {1, 1}}, {{-1, 1, 1}, {0, 0, 1}, {0, 1}},
        // -Z
        {{-1, -1, -1}, {0, 0, -1}, {0, 0}}, {{-1, 1, -1}, {0, 0, -1}, {0, 1}},
        {{1, 1, -1}, {0, 0, -1}, {1, 1}}, {{1, -1, -1}, {0, 0, -1}, {1, 0}},
        // +X
        {{1, -1, 1}, {1, 0, 0}, {0, 0}}, {{1, -1, -1}, {1, 0, 0}, {1, 0}},
        {{1, 1, -1}, {1, 0, 0}, {1, 1}}, {{1, 1, 1}, {1, 0, 0}, {0, 1}},
        // -X
        {{-1, -1, -1}, {-1, 0, 0}, {0, 0}}, {{-1, -1, 1}, {-1, 0, 0}, {1, 0}},
        {{-1, 1, 1}, {-1, 0, 0}, {1, 1}}, {{-1, 1, -1}, {-1, 0, 0}, {0, 1}},
        // +Y
        {{-1, 1, 1}, {0, 1, 0}, {0, 1}}, {{1, 1, 1}, {0, 1, 0}, {1, 1}},
        {{1, 1, -1}, {0, 1, 0}, {1, 0}}, {{-1, 1, -1}, {0, 1, 0}, {0, 0}},
        // -Y
        {{-1, -1, -1}, {0, -1, 0}, {0, 0}}, {{1, -1, -1}, {0, -1, 0}, {1, 0}},
        {{1, -1, 1}, {0, -1, 0}, {1, 1}}, {{-1, -1, 1}, {0, -1, 0}, {0, 1}},
    };
    // Uniform per-face pattern: (v0,v1,v2) + (v0,v2,v3), CCW from outside.
    constexpr unsigned faceIndices[36] = {
        0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7, 8, 9, 10, 8, 10, 11,
        12, 13, 14, 12, 14, 15, 16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23,
    };

    mesh.vertices.reserve(24);
    for (const auto& f : faceData) {
        Vertex v;
        v.position = f.position * h; // componentwise scale of the unit cube
        v.normal = f.normal;
        v.uv = f.uv;
        mesh.vertices.push_back(v);
    }
    mesh.indices.assign(std::begin(faceIndices), std::end(faceIndices));
    mesh.computeAabb();
    return mesh;
}

Mesh makeSphereMesh(float radius, int segments, int rings)
{
    Mesh mesh;
    mesh.name = "sphere";

    const int columns = segments + 1;
    mesh.vertices.reserve(static_cast<size_t>(rings + 1) * static_cast<size_t>(columns));
    for (int r = 0; r <= rings; ++r) {
        const float theta = std::numbers::pi_v<float> * static_cast<float>(r) / static_cast<float>(rings);
        for (int s = 0; s <= segments; ++s) {
            const float phi
                = 2.0F * std::numbers::pi_v<float> * static_cast<float>(s) / static_cast<float>(segments);
            Vertex v;
            v.normal = {std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi)};
            v.position = v.normal * radius;
            v.uv = {static_cast<float>(s) / static_cast<float>(segments),
                1.0F - static_cast<float>(r) / static_cast<float>(rings)};
            mesh.vertices.push_back(v);
        }
    }

    mesh.indices.reserve(static_cast<size_t>(rings) * static_cast<size_t>(segments) * 6);
    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < segments; ++s) {
            const unsigned a = static_cast<unsigned>(r * columns + s);
            const unsigned b = a + 1;
            const unsigned c = a + static_cast<unsigned>(columns);
            const unsigned d = c + 1;
            // CCW viewed from outside (matches the terrain's (+Z,+X) winding
            // and the GL_CCW front-face convention; the old (a,c,b) order was
            // CW and the rasterizer culled the outward faces).
            mesh.indices.insert(mesh.indices.end(), {a, b, c, b, d, c});
        }
    }
    mesh.computeAabb();
    return mesh;
}

Mesh makeCylinderMesh(float radius, float halfHeight, int segments)
{
    Mesh mesh;
    mesh.name = "cylinder";

    // Side quads.
    for (int s = 0; s <= segments; ++s) {
        const float phi = 2.0F * std::numbers::pi_v<float> * static_cast<float>(s) / static_cast<float>(segments);
        const glm::vec3 dir{std::cos(phi), 0.0F, std::sin(phi)};
        const glm::vec2 uv{static_cast<float>(s) / static_cast<float>(segments), 0.0F};

        Vertex bottom;
        bottom.position = dir * radius + glm::vec3{0.0F, -halfHeight, 0.0F};
        bottom.normal = dir;
        bottom.uv = uv;

        Vertex top = bottom;
        top.position = dir * radius + glm::vec3{0.0F, halfHeight, 0.0F};
        top.uv = {uv.x, 1.0F};

        mesh.vertices.push_back(bottom);
        mesh.vertices.push_back(top);
    }
    for (int s = 0; s < segments; ++s) {
        const unsigned a = static_cast<unsigned>(s * 2);
        mesh.indices.insert(mesh.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }

    // Caps (triangle fans around a center vertex).
    const auto addCap = [&](float y, const glm::vec3& normal) {
        const unsigned center = static_cast<unsigned>(mesh.vertices.size());
        Vertex capCenter;
        capCenter.position = {0.0F, y, 0.0F};
        capCenter.normal = normal;
        mesh.vertices.push_back(capCenter);

        for (int s = 0; s <= segments; ++s) {
            const float phi
                = 2.0F * std::numbers::pi_v<float> * static_cast<float>(s) / static_cast<float>(segments);
            Vertex v;
            v.position = {radius * std::cos(phi), y, radius * std::sin(phi)};
            v.normal = normal;
            mesh.vertices.push_back(v);
        }
        return center;
    };

    const unsigned bottomCenter = addCap(-halfHeight, {0.0F, -1.0F, 0.0F});
    const unsigned topCenter = addCap(halfHeight, {0.0F, 1.0F, 0.0F});

    for (int s = 0; s < segments; ++s) {
        const unsigned first = bottomCenter + 1 + static_cast<unsigned>(s);
        // CCW viewed from the cap's outward side (see makeSphereMesh note):
        // bottom cap faces -Y, top cap faces +Y, hence mirrored orders.
        mesh.indices.insert(mesh.indices.end(), {bottomCenter, first, first + 1});
        const unsigned topFirst = topCenter + 1 + static_cast<unsigned>(s);
        mesh.indices.insert(mesh.indices.end(), {topCenter, topFirst + 1, topFirst});
    }

    mesh.computeAabb();
    return mesh;
}

} // namespace engine

namespace engine {

Mesh generateTerrainMesh(const Terrain& terrain)
{
    return generateTerrainMesh(terrain, {}, glm::uvec2{static_cast<unsigned>(terrain.resolution() - 1)}, 1);
}

Mesh generateTerrainMesh(const Terrain& terrain, glm::uvec2 first, glm::uvec2 last, unsigned stride)
{
    Mesh mesh;
    mesh.name = "terrain";

    const size_t resolution = terrain.resolution();
    const float half = terrain.worldSize() / 2.0F;
    const float step = terrain.worldSize() / static_cast<float>(resolution - 1);
    const auto heights = terrain.heights2d();

    const unsigned columns = (last.y - first.y + stride - 1) / stride + 1;
    const unsigned rows = (last.x - first.x + stride - 1) / stride + 1;
    const auto addVertex = [&](unsigned ix, unsigned iz) {
        const float x = static_cast<float>(ix) * step - half;
        const float z = static_cast<float>(iz) * step - half;

        Vertex& v = mesh.vertices.emplace_back();
        v.position = {x, heights[ix, iz], z};
        v.normal = terrain.normalAt(x, z);
        v.uv = {static_cast<float>(ix) / static_cast<float>(resolution - 1),
            static_cast<float>(iz) / static_cast<float>(resolution - 1)};
        return static_cast<unsigned>(mesh.vertices.size() - 1);
    };
    mesh.vertices.reserve(rows * columns);
    for (unsigned x = 0; x < rows; ++x) {
        for (unsigned z = 0; z < columns; ++z) {
            addVertex(std::min(first.x + x * stride, last.x), std::min(first.y + z * stride, last.y));
        }
    }

    mesh.indices.reserve((rows - 1) * (columns - 1) * 6);
    for (unsigned x = 0; x + 1 < rows; ++x) {
        for (unsigned z = 0; z + 1 < columns; ++z) {
            const unsigned a = x * columns + z;
            const unsigned b = a + columns;
            const unsigned c = a + 1;
            const unsigned d = b + 1;
            const unsigned x0 = first.x + x * stride;
            const unsigned z0 = first.y + z * stride;
            const unsigned x1 = std::min(x0 + stride, last.x);
            const unsigned z1 = std::min(z0 + stride, last.y);
            const bool left = x0 == first.x && z1 - z0 > 1;
            const bool bottom = z1 == last.y && x1 - x0 > 1;
            const bool right = x1 == last.x && z1 - z0 > 1;
            const bool top = z0 == first.y && x1 - x0 > 1;
            if (left || bottom || right || top) {
                // Use the full-resolution perimeter so independent LODs join at identical vertices.
                Vertex center;
                center.position = (mesh.vertices[b].position + mesh.vertices[c].position) * 0.5F;
                center.uv = (mesh.vertices[b].uv + mesh.vertices[c].uv) * 0.5F;
                center.normal = terrain.normalAt(center.position.x, center.position.z);
                const auto centerIndex = static_cast<unsigned>(mesh.vertices.size());
                mesh.vertices.push_back(center);
                unsigned previous = a;
                const auto connect = [&](unsigned next) {
                    mesh.indices.insert(mesh.indices.end(), {centerIndex, previous, next});
                    previous = next;
                };
                if (left) {
                    for (unsigned iz = z0 + 1; iz < z1; ++iz) { connect(addVertex(x0, iz)); }
                }
                connect(c);
                if (bottom) {
                    for (unsigned ix = x0 + 1; ix < x1; ++ix) { connect(addVertex(ix, z1)); }
                }
                connect(d);
                if (right) {
                    for (unsigned iz = z1 - 1; iz > z0; --iz) { connect(addVertex(x1, iz)); }
                }
                connect(b);
                if (top) {
                    for (unsigned ix = x1 - 1; ix > x0; --ix) { connect(addVertex(ix, z0)); }
                }
                connect(a);
                continue;
            }
            // Preserve the b-c anti-diagonal. PhysicsWorld rotates Jolt's
            // heightfield and reorders its samples to match this surface.
            // Winding stays CCW from above (Y-up) for GL_CCW front faces.
            mesh.indices.insert(mesh.indices.end(), {a, c, b, b, c, d});
        }
    }

    mesh.computeAabb();
    return mesh;
}

} // namespace engine
