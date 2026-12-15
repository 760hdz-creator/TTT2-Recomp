// Fighting Lounge asset loading: a GLB file into CPU-side meshes, materials, instances and level markers.
// Platform-neutral (cgltf only). Everything is converted to game space on load: metres, left-handed, +Z forward,
// front faces clockwise (see lounge_level.h). The renderer and the tests read the same Scene.
#pragma once
#include "lounge_level.h"
#include <cstdint>
#include <string>
#include <vector>

namespace lounge_assets {
struct Vertex {
    float position[3], normal[3], tangent[4], uv[2];
};
struct Material {
    std::string name;
    float base[4] = {1, 1, 1, 1}, emissive[3] = {0, 0, 0};
    float roughness = 1, metallic = 0;
    int image = -1;               // base colour texture: index into Scene::images
    // A texture set projected in world space (extras "surface" and "tile" of the glTF material): three files next to
    // the level, textures/<surface>_albedo.png, _normal.png, _orm.png. -1 when the material has none or a file is missing.
    std::string surface;
    float tile = 1;               // metres to a repeat
    float reflect = 0;            // extras "reflect": a level floor at y = 0 that mirrors the scene where it is wet
    int albedo = -1, normal = -1, orm = -1;
    bool blend = false, doubleSided = false;
};
struct Image {
    std::string name, mime;       // encoded PNG or JPEG bytes, decoded by the renderer
    bool linear = false;          // data (normals, roughness), not colour: no sRGB decode
    std::vector<uint8_t> bytes;
};
struct Mesh {                      // one glTF primitive
    std::string name;
    uint32_t firstIndex = 0, indexCount = 0, firstVertex = 0, vertexCount = 0;
    int material = 0;
    float center[3] = {0, 0, 0}, radius = 0;   // bounding sphere in mesh space
};
enum class Part { None, CabinetScreen, CabinetMarquee, FeaturedScreen };
struct Instance {
    std::string name;
    int mesh = 0;
    float axisX[3], axisY[3], axisZ[3], origin[3];   // world = origin + x * axisX + y * axisY + z * axisZ
    int cabinet = -1;                                // 0-19 for the parts of a cabinet ("cabNN.*")
    Part part = Part::None;
};
struct Scene {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;                   // relative to the mesh's firstVertex
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    std::vector<Image> images;
    std::vector<Instance> instances;                 // sorted by mesh, so equal meshes are neighbours
    lounge_level::LevelData level;
    size_t triangles = 0;                            // over all instances
    std::vector<std::string> warnings;               // what was left out without failing the load (a missing texture set)
};
// False with `error` set when the file is missing, malformed or lacks a required marker
// (exactly 20 CAB_, 40 SEAT_, 6 BENCH_, 1 SPAWN_ and 1 SCREEN_).
bool LoadGlb(const std::string& path, Scene& scene, std::string& error);
} // namespace lounge_assets
