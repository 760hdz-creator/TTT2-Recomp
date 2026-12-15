// GLB loading for the Fighting Lounge (see lounge_assets.h). glTF is right-handed with -Z forward and
// counter-clockwise fronts; the game is left-handed with +Z forward and clockwise fronts. One mirror of Z does it:
// positions, normals and tangents get z negated, a node matrix M becomes S * M * S with S = diag(1, 1, -1),
// the tangent's handedness flips and each triangle's winding is reversed.
#include "lounge_assets.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CGLTF_IMPLEMENTATION
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#endif
#include "../../../third_party/cgltf/cgltf.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

namespace lounge_assets {
namespace {
using lounge_level::Vec3;

// The text of `"key": "value"` in an extras JSON; empty when absent.
std::string ExtraText(const char* json, const char* key)
{
    if (!json) return {};
    const std::string quoted = std::string("\"") + key + "\"";
    const char* at = std::strstr(json, quoted.c_str());
    if (!at) return {};
    at = std::strchr(at + quoted.size(), ':');
    if (!at) return {};
    at = std::strchr(at, '"');
    if (!at) return {};
    const char* end = std::strchr(++at, '"');
    return end ? std::string(at, end) : std::string();
}
bool ReadFile(const std::string& path, std::vector<uint8_t>& bytes)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    bytes.resize(size > 0 && size < (64 << 20) ? size_t(size) : 0);
    const bool ok = !bytes.empty() && std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size();
    std::fclose(f);
    return ok;
}
int Extra(const char* json, const char* key, float* out, int max);
// Numbers of `"key": 1.5` or `"key": [1, 2, 3]` in a node's extras JSON. Returns how many were read.
int Extra(const cgltf_node& node, const char* key, float* out, int max) { return Extra(node.extras.data, key, out, max); }
int Extra(const char* json, const char* key, float* out, int max)
{
    if (!json) return 0;
    const std::string quoted = std::string("\"") + key + "\"";
    const char* at = std::strstr(json, quoted.c_str());
    if (!at) return 0;
    at = std::strchr(at + quoted.size(), ':');
    if (!at) return 0;
    ++at;
    while (*at == ' ' || *at == '\t' || *at == '\n' || *at == '\r') ++at;
    const bool list = *at == '[';
    if (list) ++at;
    int count = 0;
    while (count < max) {
        char* end = nullptr;
        const float value = std::strtof(at, &end);
        if (end == at) break;
        out[count++] = value;
        at = end;
        if (!list) break;
        while (*at == ' ' || *at == ',' || *at == '\n' || *at == '\r' || *at == '\t') ++at;
        if (*at == ']') break;
    }
    return count;
}

struct World { float x[3], y[3], z[3], t[3]; };
World GameWorld(const cgltf_node& node)
{
    float m[16];
    cgltf_node_transform_world(&node, m);            // column-major, glTF space
    World w;
    for (int i = 0; i < 3; ++i) {
        const float flipRow = i == 2 ? -1.0f : 1.0f;
        w.x[i] = m[0 + i] * flipRow;
        w.y[i] = m[4 + i] * flipRow;
        w.z[i] = m[8 + i] * -flipRow;                // the local Z column is mirrored as well
        w.t[i] = m[12 + i] * flipRow;
    }
    return w;
}
float Length(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
bool StartsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }
int Number(const std::string& s, size_t at) { return at + 1 < s.size() && std::isdigit(uint8_t(s[at])) && std::isdigit(uint8_t(s[at + 1])) ? (s[at] - '0') * 10 + s[at + 1] - '0' : -1; }

lounge_level::Marker MarkerOf(const std::string& name, const World& w, const cgltf_node& node)
{
    lounge_level::Marker m;
    m.name = name;
    m.position = {w.t[0], w.t[1], w.t[2]};
    const float len = Length(w.z);
    if (len > 1e-6f) m.forward = {w.z[0] / len, w.z[1] / len, w.z[2] / len};
    float c[3];
    if (Extra(node, "color", c, 3) == 3) m.color = {c[0], c[1], c[2]};
    return m;
}
} // namespace

bool LoadGlb(const std::string& path, Scene& scene, std::string& error)
{
    scene = {};
    cgltf_options options{};
    cgltf_data* data = nullptr;
    cgltf_result result = cgltf_parse_file(&options, path.c_str(), &data);
    if (result == cgltf_result_success) result = cgltf_load_buffers(&options, data, path.c_str());
    if (result == cgltf_result_success) result = cgltf_validate(data);
    if (result != cgltf_result_success) {
        error = "cannot read " + path + " (cgltf " + std::to_string(int(result)) + ")";
        if (data) cgltf_free(data);
        return false;
    }
    struct Free { cgltf_data* d; ~Free() { cgltf_free(d); } } release{data};

    for (cgltf_size i = 0; i < data->images_count; ++i) {
        const cgltf_image& in = data->images[i];
        Image image;
        image.name = in.name ? in.name : "";
        image.mime = in.mime_type ? in.mime_type : "";
        if (in.buffer_view && in.buffer_view->buffer->data) {
            const auto* bytes = static_cast<const uint8_t*>(in.buffer_view->buffer->data) + in.buffer_view->offset;
            image.bytes.assign(bytes, bytes + in.buffer_view->size);
        }
        scene.images.push_back(std::move(image));
    }
    for (cgltf_size i = 0; i < data->materials_count; ++i) {
        const cgltf_material& in = data->materials[i];
        Material m;
        m.name = in.name ? in.name : "";
        if (in.has_pbr_metallic_roughness) {
            const auto& pbr = in.pbr_metallic_roughness;
            std::copy(pbr.base_color_factor, pbr.base_color_factor + 4, m.base);
            m.roughness = pbr.roughness_factor;
            m.metallic = pbr.metallic_factor;
            if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image)
                m.image = int(pbr.base_color_texture.texture->image - data->images);
        }
        const float strength = in.has_emissive_strength ? in.emissive_strength.emissive_strength : 1.0f;
        for (int c = 0; c < 3; ++c) m.emissive[c] = in.emissive_factor[c] * strength;
        m.blend = in.alpha_mode == cgltf_alpha_mode_blend;
        m.doubleSided = in.double_sided;
        m.surface = ExtraText(in.extras.data, "surface");
        if (float tile = 1; Extra(in.extras.data, "tile", &tile, 1) == 1 && tile > .01f) m.tile = tile;
        Extra(in.extras.data, "reflect", &m.reflect, 1);
        scene.materials.push_back(std::move(m));
    }
    // texture sets: one copy of each file however many materials name the surface; all three files or none
    {
        const size_t slash = path.find_last_of("/\\");
        const std::string folder = (slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) + "textures/";
        for (size_t i = 0; i < scene.materials.size(); ++i) {
            Material& m = scene.materials[i];
            if (m.surface.empty()) continue;
            const auto same = std::find_if(scene.materials.begin(), scene.materials.begin() + std::ptrdiff_t(i),
                                           [&](const Material& o) { return o.surface == m.surface; });
            if (same != scene.materials.begin() + std::ptrdiff_t(i)) { m.albedo = same->albedo; m.normal = same->normal; m.orm = same->orm; continue; }
            const char* kinds[3] = {"_albedo.png", "_normal.png", "_orm.png"};
            Image loaded[3];
            bool all = true;
            for (int k = 0; k < 3 && all; ++k) {
                loaded[k].name = m.surface + kinds[k];
                loaded[k].mime = "image/png";
                loaded[k].linear = k != 0;
                all = ReadFile(folder + loaded[k].name, loaded[k].bytes);
            }
            if (!all) { scene.warnings.push_back("texture set '" + m.surface + "' not found in " + folder); continue; }
            m.albedo = int(scene.images.size()); m.normal = m.albedo + 1; m.orm = m.albedo + 2;
            for (auto& image : loaded) scene.images.push_back(std::move(image));
        }
    }
    if (scene.materials.empty()) scene.materials.push_back({"default"});

    // meshes: one per primitive
    std::vector<std::vector<int>> meshOf(data->meshes_count);
    for (cgltf_size mi = 0; mi < data->meshes_count; ++mi) {
        const cgltf_mesh& in = data->meshes[mi];
        for (cgltf_size pi = 0; pi < in.primitives_count; ++pi) {
            const cgltf_primitive& prim = in.primitives[pi];
            const cgltf_accessor *position = nullptr, *normal = nullptr, *tangent = nullptr, *uv = nullptr;
            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                const cgltf_attribute& attribute = prim.attributes[a];
                if (attribute.type == cgltf_attribute_type_position) position = attribute.data;
                else if (attribute.type == cgltf_attribute_type_normal) normal = attribute.data;
                else if (attribute.type == cgltf_attribute_type_tangent) tangent = attribute.data;
                else if (attribute.type == cgltf_attribute_type_texcoord && attribute.index == 0) uv = attribute.data;
            }
            if (prim.type != cgltf_primitive_type_triangles || !position || !normal || !prim.indices || prim.indices->count % 3) {
                error = std::string("mesh ") + (in.name ? in.name : "?") + ": indexed triangles with normals are required";
                return false;
            }
            Mesh mesh;
            mesh.name = in.name ? in.name : "";
            mesh.firstVertex = uint32_t(scene.vertices.size());
            mesh.vertexCount = uint32_t(position->count);
            mesh.firstIndex = uint32_t(scene.indices.size());
            mesh.indexCount = uint32_t(prim.indices->count);
            mesh.material = prim.material ? int(prim.material - data->materials) : 0;
            float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f};
            for (cgltf_size v = 0; v < position->count; ++v) {
                Vertex out{};
                float t[4] = {1, 0, 0, 1};
                cgltf_accessor_read_float(position, v, out.position, 3);
                cgltf_accessor_read_float(normal, v, out.normal, 3);
                if (tangent) cgltf_accessor_read_float(tangent, v, t, 4);
                if (uv) cgltf_accessor_read_float(uv, v, out.uv, 2);
                out.position[2] = -out.position[2];
                out.normal[2] = -out.normal[2];
                out.tangent[0] = t[0]; out.tangent[1] = t[1]; out.tangent[2] = -t[2]; out.tangent[3] = -t[3];
                for (int c = 0; c < 3; ++c) { low[c] = (std::min)(low[c], out.position[c]); high[c] = (std::max)(high[c], out.position[c]); }
                scene.vertices.push_back(out);
            }
            for (int c = 0; c < 3; ++c) mesh.center[c] = (low[c] + high[c]) / 2;
            for (uint32_t v = mesh.firstVertex; v < mesh.firstVertex + mesh.vertexCount; ++v) {
                const float d[3] = {scene.vertices[v].position[0] - mesh.center[0], scene.vertices[v].position[1] - mesh.center[1], scene.vertices[v].position[2] - mesh.center[2]};
                mesh.radius = (std::max)(mesh.radius, Length(d));
            }
            for (cgltf_size t = 0; t < prim.indices->count; t += 3) {
                const uint32_t a = uint32_t(cgltf_accessor_read_index(prim.indices, t));
                const uint32_t b = uint32_t(cgltf_accessor_read_index(prim.indices, t + 1));
                const uint32_t c = uint32_t(cgltf_accessor_read_index(prim.indices, t + 2));
                if (a >= mesh.vertexCount || b >= mesh.vertexCount || c >= mesh.vertexCount) { error = "mesh " + mesh.name + ": index out of range"; return false; }
                scene.indices.push_back(a); scene.indices.push_back(c); scene.indices.push_back(b);   // reversed winding
            }
            meshOf[mi].push_back(int(scene.meshes.size()));
            scene.meshes.push_back(std::move(mesh));
        }
    }

    // nodes: instances and markers
    lounge_level::LevelData& level = scene.level;
    level = {};
    level.native = true;
    int cabinets = 0, seats = 0, benches = 0, spawns = 0, screens = 0;
    bool seen[lounge_level::Cabinets] = {}, seenSeat[lounge_level::Seats] = {}, seenBench[lounge_level::Benches] = {};
    for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
        const cgltf_node& node = data->nodes[ni];
        const std::string name = node.name ? node.name : "";
        const World w = GameWorld(node);
        if (node.mesh) {
            for (int mesh : meshOf[size_t(node.mesh - data->meshes)]) {
                Instance instance;
                instance.name = name;
                instance.mesh = mesh;
                std::copy(w.x, w.x + 3, instance.axisX); std::copy(w.y, w.y + 3, instance.axisY);
                std::copy(w.z, w.z + 3, instance.axisZ); std::copy(w.t, w.t + 3, instance.origin);
                if (StartsWith(name, "cab") && Number(name, 3) >= 1 && Number(name, 3) <= lounge_level::Cabinets) {
                    instance.cabinet = Number(name, 3) - 1;
                    if (name.find(".screen") != std::string::npos) instance.part = Part::CabinetScreen;
                    else if (name.find(".marquee") != std::string::npos) instance.part = Part::CabinetMarquee;
                } else if (name == "screen.featured") instance.part = Part::FeaturedScreen;
                scene.triangles += scene.meshes[size_t(mesh)].indexCount / 3;
                scene.instances.push_back(std::move(instance));
            }
            continue;
        }
        const Vec3 position{w.t[0], w.t[1], w.t[2]};
        const float yaw = std::atan2(w.z[0], w.z[2]);
        float value[2];
        if (StartsWith(name, "CAB_")) {
            const int i = Number(name, 4) - 1;
            if (i < 0 || i >= lounge_level::Cabinets || seen[i]) { error = "bad or repeated marker " + name; return false; }
            seen[i] = true; ++cabinets;
            level.cabinets[size_t(i)] = {position, yaw};
        } else if (StartsWith(name, "SEAT_")) {
            const int i = Number(name, 5) - 1;
            const int slot = name.size() == 9 && name[7] == '_' ? name[8] - 'A' : -1;
            if (i < 0 || i >= lounge_level::Cabinets || slot < 0 || slot > 1 || seenSeat[i * 2 + slot]) { error = "bad or repeated marker " + name; return false; }
            seenSeat[i * 2 + slot] = true; ++seats;
            level.seats[size_t(i * 2 + slot)] = {position, yaw};
        } else if (StartsWith(name, "BENCH_")) {
            const int i = name.size() == 7 ? name[6] - '1' : -1;
            if (i < 0 || i >= lounge_level::Benches || seenBench[i]) { error = "bad or repeated marker " + name; return false; }
            seenBench[i] = true; ++benches;
            level.benches[size_t(i)] = {position, yaw};
        } else if (StartsWith(name, "SPAWN_")) {
            ++spawns;
            level.spawn = {position, yaw};
        } else if (StartsWith(name, "SCREEN_")) {
            ++screens;
            level.screen = {position, yaw};
            if (Extra(node, "width", value, 1)) level.screenWidth = value[0];
            if (Extra(node, "height", value, 1)) level.screenHeight = value[0];
        } else if (StartsWith(name, "CAM_")) {
            auto m = MarkerOf(name, w, node);
            m.value = Extra(node, "fov", value, 1) ? value[0] : 55.0f;
            level.cameras.push_back(std::move(m));
        } else if (StartsWith(name, "FX_")) {
            auto m = MarkerOf(name, w, node);
            if (Extra(node, "rate", value, 1)) m.value = value[0];
            if (Extra(node, "radius", value, 1)) m.radius = value[0];
            level.emitters.push_back(std::move(m));
        } else if (StartsWith(name, "LIGHT_")) {
            auto m = MarkerOf(name, w, node);
            if (Extra(node, "intensity", value, 1)) m.value = value[0];
            m.radius = Extra(node, "radius", value, 1) ? value[0] : 8.0f;
            level.lights.push_back(std::move(m));
        } else if (StartsWith(name, "SUN_")) {
            level.sun = MarkerOf(name, w, node);
            if (Extra(node, "intensity", value, 1)) level.sun.value = value[0];
        } else if (StartsWith(name, "LABEL_")) {
            level.labels.push_back(MarkerOf(name, w, node));
        } else if (StartsWith(name, "COL_") || StartsWith(name, "WALK_")) {
            const float half[3] = {Length(w.x), Length(w.y), Length(w.z)};
            if (half[0] < 1e-4f || half[1] < 1e-4f || half[2] < 1e-4f) { error = "volume " + name + " has no size"; return false; }
            if (name[0] == 'C') {
                level.blockers.push_back({position, {half[0], half[1], half[2]}, yaw});
            } else {
                lounge_level::Surface s;
                s.center = position; s.half = {half[0], half[1], half[2]};
                s.ax = {w.x[0] / half[0], w.x[1] / half[0], w.x[2] / half[0]};
                s.ay = {w.y[0] / half[1], w.y[1] / half[1], w.y[2] / half[1]};
                s.az = {w.z[0] / half[2], w.z[1] / half[2], w.z[2] / half[2]};
                level.walk.push_back(s);
            }
        }
    }
    if (cabinets != lounge_level::Cabinets || seats != lounge_level::Seats || benches != lounge_level::Benches || spawns != 1 || screens != 1) {
        char text[160];
        std::snprintf(text, sizeof(text), "level markers: %d CAB_ (20), %d SEAT_ (40), %d BENCH_ (6), %d SPAWN_ (1), %d SCREEN_ (1)", cabinets, seats, benches, spawns, screens);
        error = text;
        return false;
    }
    if (level.walk.empty()) { error = "level has no WALK_ surface"; return false; }
    float ground = 0;
    if (!lounge_level::GroundHeight(level, level.spawn.position.x, level.spawn.position.z, level.spawn.position.y + .1f, ground)
        || lounge_level::Blocked(level, {level.spawn.position.x, ground, level.spawn.position.z})) {
        error = "the spawn marker is not on open floor";
        return false;
    }
    std::stable_sort(scene.instances.begin(), scene.instances.end(), [](const Instance& a, const Instance& b) { return a.mesh < b.mesh; });
    std::sort(level.cameras.begin(), level.cameras.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    return true;
}
} // namespace lounge_assets
