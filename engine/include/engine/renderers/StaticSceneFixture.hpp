#pragma once

#include <stdexcept>
#include <glm/gtc/matrix_transform.hpp>
#include "engine/renderers/SceneRenderer.hpp"
#include "engine/geometry/Primitives.hpp"
#include "engine/assets/Terrain.hpp"

namespace engine {

struct StaticSceneFixture {
    TerrainDraw terrain;
    MeshHandle box;
    MeshHandle triangle;
};

inline StaticSceneFixture uploadStaticSceneFixture(SceneRenderer& renderer)
{
    StaticSceneFixture fixture;
    fixture.terrain.mesh = renderer.uploadTerrainMesh(generateTerrainMesh(Terrain::makeHills()));
    constexpr std::array paths{"blendMap", "grass", "rTexture", "gTexture", "bTexture"};
    for (size_t i = 0; i < paths.size(); ++i) {
        fixture.terrain.textures[i] = renderer.createTextureFromFile(
            std::string{"assets/terrain/"} + paths[i] + ".png", true);
        if (!fixture.terrain.textures[i]) { throw std::runtime_error("Static fixture texture upload failed"); }
    }
    fixture.box = renderer.uploadMesh(makeBoxMesh(glm::vec3{1.0F}));
    if (!fixture.terrain.mesh || !fixture.box) { throw std::runtime_error("Static fixture mesh upload failed"); }
    Mesh triangle;
    triangle.vertices.resize(3);
    triangle.vertices[0].position = {-1,0,0};
    triangle.vertices[1].position = {1,0,0};
    triangle.vertices[2].position = {0,2,0};
    for (auto& vertex : triangle.vertices) { vertex.normal = {0,0,1}; }
    triangle.indices = {0,1,2};
    fixture.triangle = renderer.uploadMesh(triangle);
    return fixture;
}

inline Environment staticSceneEnvironment(float aspect)
{
    Environment environment;
    environment.cameraPosition = {12, 12, 22};
    environment.view = glm::lookAt(environment.cameraPosition, glm::vec3{0}, glm::vec3{0, 1, 0});
    environment.projection = glm::perspective(glm::radians(60.0F), aspect, 0.1F, 600.0F);
    return environment;
}

inline void drawStaticSceneFixture(SceneRenderer& renderer, const StaticSceneFixture& fixture)
{
    renderer.draw(fixture.terrain);
    renderer.draw(MeshDraw{fixture.box, glm::translate(glm::mat4{1}, {0, 2, 0}), {0.8F, 0.2F, 0.1F}});
    InstancedDraw instances;
    instances.mesh = fixture.box;
    instances.color = {0.2F, 0.6F, 0.9F};
    instances.instances = {glm::translate(glm::mat4{1}, {-4, 2, 0}),
        glm::translate(glm::mat4{1}, {4, 2, 0})};
    renderer.draw(instances);
    // A second instance batch must read its own SSBO range, with a non-uniform normal matrix.
    renderer.draw(InstancedDraw{fixture.box,
        {glm::translate(glm::mat4{1}, {0,3,6}) * glm::scale(glm::mat4{1}, {1.5F,0.5F,1.0F})},
        {0.2F,0.8F,0.3F}});
    // Draw the nearer object first: depth must reject the later, larger rear box.
    renderer.draw(MeshDraw{fixture.box, glm::translate(glm::mat4{1}, {-2,3,-6}), {0.8F,0.7F,0.2F}});
    renderer.draw(MeshDraw{fixture.box, glm::translate(glm::mat4{1}, {-2,3,-10})
        * glm::scale(glm::mat4{1}, {2,3,0.5F}), {0.5F,0.2F,0.8F}});
    // One front-facing triangle and its back-facing twin exercise raster culling.
    renderer.draw(MeshDraw{fixture.triangle, glm::translate(glm::mat4{1}, {-8,3,0}), {0.9F,0.1F,0.5F}});
    renderer.draw(MeshDraw{fixture.triangle, glm::translate(glm::mat4{1}, {8,3,0})
        * glm::rotate(glm::mat4{1}, glm::pi<float>(), {0,1,0}), {0.9F,0.1F,0.5F}});
    // These bright boxes must be clipped before the near plane and beyond the far plane.
    const glm::vec3 eye{12,12,22};
    const glm::vec3 forward = glm::normalize(-eye);
    renderer.draw(MeshDraw{fixture.box, glm::translate(glm::mat4{1}, eye + forward*0.04F)
        * glm::scale(glm::mat4{1}, glm::vec3{0.01F}), {1,0,1}});
    renderer.draw(MeshDraw{fixture.box, glm::translate(glm::mat4{1}, eye + forward*650.0F)
        * glm::scale(glm::mat4{1}, glm::vec3{30}), {1,0,1}});
}

} // namespace engine
