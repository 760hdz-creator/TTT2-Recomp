"""Lounge GLB loader checks on the real level file: winding, normals, tangents, markers, collision, a walk to the terrace."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from test_vcmpgtuh import compile_one

ROOT = Path(__file__).resolve().parents[2]
KERNEL = ROOT / "port/src/runtime/kernel"
CHECKER = r'''
#include "lounge_assets.cpp"
#include "lounge_view.h"
#include <filesystem>
#include <cstdio>
using namespace lounge_assets;
using lounge_level::Vec3;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
static Vec3 V(const float* p) { return {p[0], p[1], p[2]}; }
static Vec3 Cross(Vec3 a, Vec3 b) { return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x}; }
static float Len(Vec3 a) { return std::sqrt(Dot(a, a)); }
int main(int argc, char** argv) {
    int checks = 0;
    Scene scene; std::string error;
    CHECK(!LoadGlb(std::string(argv[1]) + ".missing", scene, error) && !error.empty());
    if (!LoadGlb(argv[1], scene, error)) { std::fprintf(stderr, "FAIL load: %s\n", error.c_str()); return 1; }
    CHECK(!scene.meshes.empty() && !scene.instances.empty() && scene.triangles > 1000);
    // every triangle: clockwise front (left-handed cross agrees with the normals), unit normals, sane tangents
    size_t wound = 0, textured = 0;
    for (const Mesh& m : scene.meshes) {
        CHECK(m.material >= 0 && size_t(m.material) < scene.materials.size() && m.radius > 0);
        const bool hasTexture = scene.materials[m.material].image >= 0 || scene.materials[m.material].surface == "flagstone";   // the floor keeps real texture coordinates
        for (uint32_t i = 0; i < m.indexCount; i += 3) {
            const Vertex& a = scene.vertices[m.firstVertex + scene.indices[m.firstIndex + i]];
            const Vertex& b = scene.vertices[m.firstVertex + scene.indices[m.firstIndex + i + 1]];
            const Vertex& c = scene.vertices[m.firstVertex + scene.indices[m.firstIndex + i + 2]];
            const Vec3 face = Cross(V(b.position) - V(a.position), V(c.position) - V(a.position));
            if (Len(face) < 1e-9f) continue;
            if (Dot(face, V(a.normal) + V(b.normal) + V(c.normal)) <= 0) { std::fprintf(stderr, "FAIL winding in %s\n", m.name.c_str()); return 1; }
            ++wound;
            if (!hasTexture) continue;
            // the tangent follows +u; cross(n, t) * w follows the image's up, which is -v (glTF: v runs down, normal maps are green-up)
            const float du1 = b.uv[0]-a.uv[0], dv1 = b.uv[1]-a.uv[1], du2 = c.uv[0]-a.uv[0], dv2 = c.uv[1]-a.uv[1];
            const float det = du1*dv2 - du2*dv1;
            if (std::abs(det) < 1e-9f) continue;
            const Vec3 e1 = V(b.position) - V(a.position), e2 = V(c.position) - V(a.position);
            const Vec3 alongU = (e1*dv2 - e2*dv1) * (1/det), alongV = (e2*du1 - e1*du2) * (1/det);
            const Vec3 t = V(a.tangent);
            if (Dot(t, alongU) <= 0) { std::fprintf(stderr, "FAIL tangent in %s\n", m.name.c_str()); return 1; }
            if (Dot(Cross(V(a.normal), t) * a.tangent[3], alongV) >= 0) { std::fprintf(stderr, "FAIL bitangent in %s\n", m.name.c_str()); return 1; }
            ++textured;
        }
    }
    for (const Vertex& v : scene.vertices) {
        if (std::abs(Len(V(v.normal)) - 1) > 1e-3f || std::abs(Len(V(v.tangent)) - 1) > 1e-3f || std::abs(std::abs(v.tangent[3]) - 1) > 1e-6f) {
            std::fprintf(stderr, "FAIL normal or tangent length\n"); return 1;
        }
    }
    CHECK(wound > 1000 && textured > 0);
    // instances: right-handed bases are mirrored once (det > 0 in game space), cabinets are 20 x 68 parts
    int parts = 0, screens = 0, marquees = 0, featured = 0;
    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const Instance& in = scene.instances[i];
        CHECK(Dot(Cross(V(in.axisX), V(in.axisY)), V(in.axisZ)) > 0);
        if (i) CHECK(scene.instances[i-1].mesh <= in.mesh);
        if (in.cabinet >= 0) ++parts;
        screens += in.part == Part::CabinetScreen; marquees += in.part == Part::CabinetMarquee; featured += in.part == Part::FeaturedScreen;
    }
    CHECK(parts == 1360 && screens == 20 && marquees == 20 && featured == 1);
    CHECK(!scene.images.empty() && scene.images[0].bytes.size() > 100);
    // markers
    const auto& level = scene.level;
    CHECK(level.native && level.cameras.size() == 6 && level.lights.size() >= 8 && level.labels.size() == 4 && level.emitters.size() >= 2);
    auto near = [](Vec3 a, Vec3 b) { return Len(a - b) < 2e-3f; };
    CHECK(near(level.cabinets[0].position, {-29, 0, 10.4f}) && std::abs(std::abs(level.cabinets[0].yaw) - lounge_level::Pi) < 1e-3f);
    CHECK(near(level.cabinets[5].position, {-29, 0, -11.5f}) && std::abs(level.cabinets[5].yaw) < 1e-3f);
    CHECK(near(level.cabinets[19].position, {29, 0, -11.5f}));
    CHECK(near(level.spawn.position, {0, 0, -15}) && std::abs(level.spawn.yaw) < 1e-3f);
    CHECK(near(level.screen.position, {0, 5, 16.6f}) && level.screenWidth == 13 && std::abs(level.screenHeight - 5.6f) < 1e-4f);
    for (int i = 0; i < 20; ++i) {
        const Vec3 forward = lounge_level::Forward(level.cabinets[i].yaw);
        const Vec3 a = level.seats[i*2].position, b = level.seats[i*2+1].position;
        CHECK(Dot((a + b) * .5f - level.cabinets[i].position, forward) > .5f);            // the cabinet faces its seats
        CHECK(Dot(level.cabinets[i].position - a, lounge_level::Forward(level.seats[i*2].yaw)) > .5f);   // and they face it
        CHECK(a.x < b.x && std::abs(a.y - .55f) < 1e-3f);
    }
    for (int i = 0; i < lounge_level::Benches; i += 2) {                                               // a bench's two seats: side by side
        const Vec3 across = level.benches[i+1].position - level.benches[i].position;
        CHECK(std::abs(level.benches[i].yaw - level.benches[i+1].yaw) < 1e-3f && std::abs(std::sqrt(Dot(across, across)) - .9f) < 1e-3f);
        CHECK(std::abs(Dot(across, lounge_level::Forward(level.benches[i].yaw))) < 1e-3f);
    }
    CHECK(Dot(level.spawn.position - level.screen.position, lounge_level::Forward(level.screen.yaw)) > 10);
    CHECK(level.sun.forward.y < -.3f && std::abs(level.lights[0].color.x - 1) < 1e-3f && level.lights[0].value > 1 && level.lights[0].radius > 1);
    for (const auto& camera : level.cameras) CHECK(std::abs(Len(camera.forward) - 1) < 1e-3f && camera.value == 55);
    {   // texture sets: every surface a material names is loaded once, colour first, then two data images
        CHECK(scene.warnings.empty());
        int sets = 0;
        for (const auto& m : scene.materials) {
            if (m.surface.empty()) { CHECK(m.albedo < 0 && m.normal < 0 && m.orm < 0); continue; }
            ++sets;
            CHECK(m.tile > .1f && m.tile < 10);
            CHECK(m.albedo >= 0 && m.normal == m.albedo + 1 && m.orm == m.albedo + 2 && size_t(m.orm) < scene.images.size());
            CHECK(!scene.images[m.albedo].linear && scene.images[m.normal].linear && scene.images[m.orm].linear);
            for (int k = 0; k < 3; ++k) CHECK(scene.images[m.albedo + k].bytes.size() > 1000 && scene.images[m.albedo + k].bytes[1] == 'P');
            for (const auto& other : scene.materials) if (other.surface == m.surface) CHECK(other.albedo == m.albedo);
        }
        // the cut-out cards of the trees (generate_trees.py) and of the grass (generate_grass.py): three pictures each inside
        // the level file, each a mask seen from both sides
        int cards = 0;
        for (const auto& m : scene.materials) {
            if (m.image < 0) continue;
            ++cards;
            CHECK(size_t(m.image) < scene.images.size() && !scene.images[size_t(m.image)].linear && m.surface.empty());
            CHECK(m.cutoff > .1f && m.cutoff < .9f && m.doubleSided && !m.blend);
        }
        CHECK(cards == 12);                                 // three of the trees, three of the grass, the floor medallion, the logo and four banner pictures
        CHECK(sets >= 9 && scene.images.size() == 8 * 3 + 12);   // eight texture sets in use (the beds' grass is the eighth)
        {   // game art: empty pictures in the file; the player's own come in and the cabinets' crests go
            lounge_assets::Scene copy = scene;
            CHECK(!lounge_assets::UseGameArt(copy, "no_such_folder") && copy.instances.size() == scene.instances.size());
            int art = -1, crests = 0, arts = 0, banners = 0, cloths = 0, pictures = 0;
            for (size_t i = 0; i < scene.materials.size(); ++i) {
                const auto& m = scene.materials[i];
                if (m.name == "M_game_art") art = m.image;
                if (m.banner >= 0) { CHECK(m.banner < 4); (m.image >= 0 ? pictures : cloths) += 1; }
            }
            CHECK(art >= 0 && scene.images[size_t(art)].bytes.size() < 4000 && pictures == 4 && cloths == 4 && scene.bannerArt.empty());
            for (const auto& instance : scene.instances) {
                const auto& material = scene.materials[size_t(scene.meshes[size_t(instance.mesh)].material)];
                crests += material.name == "M_crest"; arts += material.name == "M_game_art"; banners += material.banner >= 0;
            }
            CHECK(crests == 41 && arts == 41 && banners == 12);   // cabinet sides and the floor's middle;   // per banner a cloth and a picture on each face
            const char* temp = std::getenv("TEMP");
            const std::string folder = std::string(temp ? temp : ".") + "/ttt2_lounge_art_test";
            { std::error_code ec; std::filesystem::create_directories(folder, ec); }
            std::vector<uint8_t> picture(600, 7);
            const uint8_t magic[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
            std::memcpy(picture.data(), magic, 8);
            auto write = [&](const char* name) { if (FILE* f = std::fopen((folder + "/" + name).c_str(), "wb")) { std::fwrite(picture.data(), 1, picture.size(), f); std::fclose(f); } };
            write("game_art_banner0.png"); write("game_art_banner1.png"); write("game_art_banner3.png");   // 2 is missing: two are read
            CHECK(lounge_assets::UseGameArt(copy, folder));
            CHECK(copy.bannerArt.size() == 2 && copy.images.size() == scene.images.size() + 2 && copy.images[size_t(copy.bannerArt[1])].bytes == picture);
            CHECK(copy.images[size_t(art)].bytes == scene.images[size_t(art)].bytes && copy.instances.size() == scene.instances.size());
            write("game_art.png");                           // the logo: the cabinets' crests go
            lounge_assets::Scene both = scene;
            CHECK(lounge_assets::UseGameArt(both, folder));
            CHECK(both.images[size_t(art)].bytes == picture && both.instances.size() == scene.instances.size() - 41);
            CHECK(both.triangles < scene.triangles && both.bannerArt.size() == 2);
            picture[1] = 'X';                                // not a PNG: left alone
            write("game_art.png"); write("game_art_banner0.png");
            lounge_assets::Scene other = scene;
            CHECK(!lounge_assets::UseGameArt(other, folder) && other.images[size_t(art)].bytes == scene.images[size_t(art)].bytes && other.bannerArt.empty());
            for (const char* name : {"game_art.png", "game_art_banner0.png", "game_art_banner1.png", "game_art_banner3.png"}) std::remove((folder + "/" + name).c_str());
            { std::error_code ec; std::filesystem::remove(folder, ec); }
        }
        CHECK(scene.level.lights.size() == 15);
        CHECK(scene.level.mobs.size() == 4);                // the pool's mobs sit inside its blocker, facing its middle
        for (const auto& mob : scene.level.mobs) {
            const lounge_level::Vec3 to = lounge_level::Vec3{24.5f, mob.position.y, -1.5f} - mob.position, facing = lounge_level::Forward(mob.yaw);
            CHECK(lounge_level::Dot(to, facing) > 1.2f && mob.position.y > 0 && mob.position.y < .3f);
        }
        { int water = 0, steam = 0, flame = 0;
          for (const auto& m : scene.materials) { water += m.water > 0 && m.blend; steam += m.steam > 0 && m.blend && m.doubleSided; flame += m.flame > 0 && m.cutoff > 0; }
          CHECK(water == 1 && steam == 1 && flame == 1); }
    }
    // collision through the game's own movement code
    lounge_level::SetActive(level);
    using namespace lounge_view;
    Local l; l.position = lounge_level::Active().spawn.position;
    for (int i = 0; i < 400; ++i) Move(l, 0, 1, true, 1/60.0f);                          // north, over the medallion, up the steps
    CHECK(std::abs(l.position.y - 1.2f) < 1e-3f && l.position.z > 15.5f && l.position.z < 16.2f);   // on the terrace, stopped by the screen
    {   // the same climb at walking pace, at odd frame times and across the width of the steps: once up, a player
        // stays up (a gap between two walk surfaces would drop them to the courtyard floor under the terrace)
        for (float dt : {1/60.0f, 1/144.0f, 1/240.0f, 1/30.0f, .25f})
            for (float x : {0.0f, .01f, -2.5f, 4.0f, -6.5f, 8.0f, -9.0f, 11.0f, -14.0f}) {
                Local w; w.position = {x, 0, 4};
                float top = 0;
                for (int i = 0; i < 6000 && w.position.z < 13.5f; ++i) {
                    Move(w, 0, 1, false, dt);
                    if (w.position.y < top - .26f) { std::printf("drop dt %.4f x %.2f at %.3f %.3f %.3f from %.3f\n", dt, x, w.position.x, w.position.y, w.position.z, top); break; }
                    CHECK(w.position.y >= top - .26f);                      // never more than one riser down
                    top = (std::max)(top, w.position.y);
                }
                // up on the terrace, or stopped by the front of the stage: never under it
                const bool up = std::abs(w.position.y - 1.2f) < 1e-3f, stopped = w.position.z < 12.5f - .3f;
                if (!up && !stopped) std::printf("walk dt %.4f from x %.2f ends at %.2f %.2f %.2f\n", dt, x, w.position.x, w.position.y, w.position.z);
                CHECK(up || stopped);
                CHECK(up || std::abs(x) > 6);
            }
    }
    for (int i = 0; i < 900; ++i) Move(l, 0, -1, true, 1/60.0f);                         // back south, down both stairs
    CHECK(std::abs(l.position.y + 1.6f) < 1e-3f && l.position.z < -22.5f && l.position.z > -23.5f);   // the landing, stopped by the gate door
    l.position = {0, 0, 5};
    for (int i = 0; i < 900; ++i) Move(l, -1, 0, true, 1/60.0f);
    if (!(l.position.x > -32 && l.position.x < -31)) std::printf("west walk ends at %.2f %.2f %.2f\n", l.position.x, l.position.y, l.position.z);
    CHECK(l.position.x > -32 && l.position.x < -31 && l.position.y == 0);                // the west wall
    l.position = {-29, 0, 5};
    for (int i = 0; i < 300; ++i) Move(l, 0, 1, false, 1/60.0f);
    CHECK(l.position.z < 9.6f && NearestCabinet(l.position) == 0);                       // stopped in front of cabinet 01
    const Vec3 up = StandUp(SeatPosition(0, 0), CabinetFacing(0), lounge_level::Active().seatStandOff);
    CHECK(up.y == 0 && !lounge_level::Blocked(lounge_level::Active(), up));
    CHECK(lounge_level::ClipCamera(lounge_level::Active(), {0, 1.5f, 20}, {0, 1.5f, 30}) < .5f);   // the north wall stops the camera
    std::printf("PASS %d lounge asset checks (%zu meshes, %zu instances, %zu triangles, %zu walk, %zu blockers)\n", checks,
        scene.meshes.size(), scene.instances.size(), scene.triangles, level.walk.size(), level.blockers.size());
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--glb", type=Path, default=ROOT / "lounge/environments/temple_courtyard/temple_courtyard.glb")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="lounge-assets-", dir=args.work_dir) as folder:
        exe = compile_one(Path(folder), "assets", CHECKER, [KERNEL])
        result = subprocess.run([str(exe), str(args.glb)], capture_output=True, text=True)
        print(result.stdout + result.stderr, end="")
        result.check_returncode()


if __name__ == "__main__":
    main()
