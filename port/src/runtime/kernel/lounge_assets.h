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
    // A fighter's own maps over the same texture coordinates (glTF normalTexture and metallicRoughnessTexture), -1 for
    // none. The second is not glTF's packing: red = specular strength, green = roughness, blue = how much it mirrors.
    int normalImage = -1, specImage = -1;
    // extras "detail": repeats of the fine detail (lounge_detail.h) across one repeat of the texture, 0 for none; the
    // specular image's alpha then says which kind a texel is (0 skin, 128 cloth, 255 hard)
    float detail = 0;
    bool clampS = false, clampT = false;   // the base colour texture's glTF sampler: stop at the edge instead of repeating
    // A texture set projected in world space (extras "surface" and "tile" of the glTF material): three files next to
    // the level, textures/<surface>_albedo.png, _normal.png, _orm.png. -1 when the material has none or a file is missing.
    std::string surface;
    float tile = 1;               // metres to a repeat
    float reflect = 0;            // extras "reflect": a level floor at y = 0 that mirrors the scene where it is wet
    float glow = 0;               // extras "glow": how much of its own colour it gives off (a lit picture)
    // extras "banner" (1-4, here 0-3; -1 none): a banner's picture (it has an image) or its cloth. With Scene::bannerArt
    // the renderer shows those pictures on it in turn, and gives the cloth the colour of the picture's frame.
    int banner = -1;
    // extras "water": a pool's surface (ripples, bubbles, the sky in it); "steam": an upright card of drifting steam.
    // Both are drawn by the renderer from the frame's time, blended, with no texture.
    float water = 0, steam = 0;
    float flame = 0;              // extras "flame": an upright card the renderer draws a moving flame on (two-sided, cut out)
    int albedo = -1, normal = -1, orm = -1;
    bool blend = false, doubleSided = false;
    float cutoff = 0;             // alpha test (glTF MASK): pixels below it are not drawn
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
// A skinned model (a fighter avatar): for each vertex the joints that move it and their weights (sum 255), and the
// skin's joints with their bind positions in game space. A joint with `hang` has a child node `tip`.
struct Skin { uint8_t joint[4] = {}, weight[4] = {255, 0, 0, 0}; };
struct Joint {
    std::string name;
    int parent = -1;                                 // a joint's number, -1 for a root
    float pivot[3] = {}, tip[3] = {};
    bool hang = false;                               // it has a `tip`: a child node of that name
};
struct Scene;
// How far a sight line from `from` to `to` gets before it meets a triangle of the scene's instances: a fraction in
// 0..1 (1: nothing in the way). Materials that are see-through (blended, or base alpha under 1) do not count. Reads only.
float SightClear(const Scene& scene, const float from[3], const float to[3]);
struct Scene {
    std::vector<Vertex> vertices;
    std::vector<Skin> skin;                          // empty, or one per vertex
    std::vector<Joint> joints;
    std::vector<uint32_t> indices;                   // relative to the mesh's firstVertex
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    std::vector<Image> images;
    std::vector<int> bannerArt;                      // UseGameArt: the images that are banner pictures
    std::vector<Instance> instances;                 // sorted by mesh, so equal meshes are neighbours
    lounge_level::LevelData level;
    size_t triangles = 0;                            // over all instances
    std::vector<std::string> warnings;               // what was left out without failing the load (a missing texture set)
};
// False with `error` set when the file is missing, malformed or lacks a required marker
// (exactly 20 CAB_, 40 SEAT_, 6 BENCH_, 1 SPAWN_ and 1 SCREEN_).
// level = false: a model with no markers (a fighter avatar), every check of the level's markers is skipped.
bool LoadGlb(const std::string& path, Scene& scene, std::string& error, bool level = true);
// The level's game art. Material "M_game_art" (the sides of the cabinets) has an empty picture in the level file:
// where `folder` holds game_art.png that file is put in its place and the cabinets' own crests ("M_crest") are taken
// out. The banners' pictures: game_art_banner0.png, 1, ... (as many as are there, at most 32) are added to the
// scene's images and listed in Scene::bannerArt; the renderer shows them in turn on the materials that carry `banner`.
// The files are PNGs that port/tools/lounge_re/avatars.py --art cuts from the player's own install; never shipped.
// True when any was put in; what has no file stays as it was. Call before the images are decoded.
bool UseGameArt(Scene& scene, const std::string& folder);
} // namespace lounge_assets
