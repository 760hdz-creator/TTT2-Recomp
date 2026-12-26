// See wiiu_import.h. The file formats are described in port/tools/wiiu_costumes (archive.py, bxml.py, conv.py).
#include <windows.h>
#include "wiiu_import.h"
#include "../../third_party/miniz/miniz.h"
#include "../../third_party/zstd/zstd.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wiiu {
namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
struct Fighter { const char* code; uint32_t picture; };
struct Pack { const char* code; int kind; uint32_t key; };
struct Rule { uint16_t place, wiiu, xbox; };
#include "wiiu_tables.inc"
constexpr uint32_t kNewTextureIds = 0x104F0000;

struct Stopped {};
[[noreturn]] void Bad(const std::string& why) { throw std::runtime_error(why); }
void Need(bool ok, const char* why) { if (!ok) Bad(why); }

uint32_t Get32(const Bytes& d, size_t at)
{
    Need(at + 4 <= d.size(), "A file ends too early.");
    return uint32_t(d[at]) << 24 | uint32_t(d[at + 1]) << 16 | uint32_t(d[at + 2]) << 8 | d[at + 3];
}
uint16_t Get16(const Bytes& d, size_t at) { Need(at + 2 <= d.size(), "A file ends too early."); return uint16_t(d[at] << 8 | d[at + 1]); }
void Put32(Bytes& d, size_t at, uint32_t v) { Need(at + 4 <= d.size(), "A file ends too early."); for (int i = 0; i < 4; ++i) d[at + i] = uint8_t(v >> (24 - 8 * i)); }
void Put16(Bytes& d, size_t at, uint16_t v) { Need(at + 2 <= d.size(), "A file ends too early."); d[at] = uint8_t(v >> 8); d[at + 1] = uint8_t(v); }
void Add32(Bytes& d, uint32_t v) { d.resize(d.size() + 4); Put32(d, d.size() - 4, v); }
void Add(Bytes& d, const Bytes& s, size_t from, size_t to) { Need(from <= to && to <= s.size(), "A file ends too early."); d.insert(d.end(), s.begin() + from, s.begin() + to); }
void Pad16(Bytes& d) { d.resize((d.size() + 15) & ~size_t(15)); }
bool Is(const Bytes& d, size_t at, const char* tag) { return at + 4 <= d.size() && !std::memcmp(&d[at], tag, 4); }

struct File
{
    HANDLE h;
    uint64_t size = 0;
    explicit File(const fs::path& p) : h(CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr))
    {
        if (h == INVALID_HANDLE_VALUE) Bad("Cannot open " + p.filename().string() + ".");
        LARGE_INTEGER n{};
        GetFileSizeEx(h, &n);
        size = uint64_t(n.QuadPart);
    }
    ~File() { CloseHandle(h); }
    File(const File&) = delete;
    Bytes Read(uint64_t at, size_t n) const
    {
        Need(at <= size && n <= size - at, "A file is shorter than it should be: the copy is damaged or incomplete.");
        Bytes b(n);
        for (size_t done = 0; done < n;)
        {
            OVERLAPPED o{};
            o.Offset = DWORD(at + done); o.OffsetHigh = DWORD((at + done) >> 32);
            DWORD got = 0;
            if (!ReadFile(h, &b[done], DWORD(std::min<size_t>(n - done, 1 << 28)), &got, &o) || !got) Bad("A file could not be read.");
            done += got;
        }
        return b;
    }
};
Bytes ReadAll(const fs::path& p) { File f(p); return f.Read(0, size_t(f.size)); }
void WriteAll(const fs::path& p, const Bytes& d)
{
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(d.data()), std::streamsize(d.size()));
    f.close();
    if (!f) Bad("Cannot write to the game folder (is the drive full?).");
}

// ---- .wua (ZArchive): 64 KB blocks, zstd, and a tree of names
class Wua
{
    File f_;
    uint64_t data_ = 0;
    Bytes rec_, names_;
    std::vector<std::array<uint32_t, 4>> tree_;
    std::unordered_map<uint64_t, Bytes> cache_;
    uint64_t Get64(const Bytes& b, size_t at) const { return uint64_t(Get32(b, at)) << 32 | Get32(b, at + 4); }
    std::string Name(uint32_t at) const
    {
        Need(at < names_.size(), "The Wii U file's list of names is damaged.");
        size_t n = names_[at++];
        if (n & 0x80) { Need(at < names_.size(), "The Wii U file's list of names is damaged."); n = (n & 0x7F) | size_t(names_[at++]) << 7; }
        Need(at + n <= names_.size(), "The Wii U file's list of names is damaged.");
        return { reinterpret_cast<const char*>(&names_[0]) + at, n };
    }
    void Walk(uint32_t i, const std::string& path, int depth)
    {
        Need(depth < 64 && i < tree_.size(), "The Wii U file's folder list is damaged.");
        const auto t = tree_[i];
        for (uint64_t k = t[1]; k < uint64_t(t[1]) + t[2]; ++k)
        {
            Need(k < tree_.size(), "The Wii U file's folder list is damaged.");
            const auto& e = tree_[size_t(k)];
            const std::string name = path + Name(e[0] & 0x7FFFFFFF);
            if (e[0] >> 31) files.push_back({ name, e[1] | uint64_t(e[3] & 0xFFFF) << 32, e[2] | uint64_t(e[3] >> 16) << 32 });
            else Walk(uint32_t(k), name + "/", depth + 1);
        }
    }
    const Bytes& Block(uint64_t n)
    {
        if (const auto it = cache_.find(n); it != cache_.end()) return it->second;
        const size_t r = size_t(n / 16 * 40);
        uint64_t at = data_ + Get64(rec_, r);
        for (size_t i = 0; i < n % 16; ++i) at += Get16(rec_, r + 8 + i * 2) + 1u;
        Bytes b = f_.Read(at, Get16(rec_, r + 8 + size_t(n % 16) * 2) + 1u);
        if (b.size() != 65536)
        {
            Bytes out(65536);
            const size_t got = ZSTD_decompress(out.data(), out.size(), b.data(), b.size());
            Need(!ZSTD_isError(got) && got == out.size(), "The Wii U file is damaged (a block does not unpack).");
            b.swap(out);
        }
        if (cache_.size() > 512) cache_.clear();
        return cache_[n] = std::move(b);
    }
public:
    struct Entry { std::string name; uint64_t at, size; };
    std::vector<Entry> files;                             // in the archive's own order
    explicit Wua(const fs::path& p) : f_(p)
    {
        const char* no = "This is not a .wua file.";
        Need(f_.size > 144, no);
        const Bytes b = f_.Read(f_.size - 144, 144);
        Need(Get32(b, 140) == 0x169F52D6, no);
        const auto section = [&](int i) {
            const uint64_t n = Get64(b, i * 16 + 8);
            Need(n < 1u << 30, "The Wii U file is damaged.");
            return f_.Read(Get64(b, i * 16), size_t(n));
        };
        data_ = Get64(b, 0);
        rec_ = section(1);
        names_ = section(2);
        const Bytes t = section(3);
        for (size_t i = 0; i + 16 <= t.size(); i += 16) tree_.push_back({ Get32(t, i), Get32(t, i + 4), Get32(t, i + 8), Get32(t, i + 12) });
        Walk(0, "", 0);
    }
    Bytes Read(const Entry& e, uint64_t offset, uint64_t n)
    {
        Need(offset <= e.size && n <= e.size - offset, "A file in the Wii U copy ends too early.");
        Bytes out;
        out.reserve(size_t(n));
        for (uint64_t at = e.at + offset; n;)
        {
            const Bytes& b = Block(at >> 16);
            const size_t from = size_t(at & 65535), take = size_t(std::min<uint64_t>(n, 65536 - from));
            out.insert(out.end(), b.begin() + from, b.begin() + from + take);
            at += take;
            n -= take;
        }
        return out;
    }
};

// ---- the game's archives (archive.py)
uint32_t Crc(uint32_t reg, const uint8_t* p, size_t n)     // the register as it is, no final flip
{
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1; t[i] = c; }
        return t;
    }();
    while (n--) reg = reg >> 8 ^ table[(reg ^ *p++) & 255];
    return reg;
}
uint32_t KeyOf(const std::string& name) { return ~Crc(0, reinterpret_cast<const uint8_t*>(name.data()), name.size()); }
uint32_t Member(uint32_t pack, uint32_t index)
{
    uint32_t reg = ~pack;
    for (; index; index >>= 2) { const uint8_t digit = index & 3; reg = Crc(reg, &digit, 1); }
    return ~reg;
}
struct Span { size_t at = 0, size = 0; bool found = false; };
Span Chunk(const Bytes& d, const char* tag)
{
    for (size_t pos = 0; pos + 8 <= d.size();)
    {
        const uint32_t size = Get32(d, pos);
        if (size < 8 || size > d.size() - pos) break;
        if (Is(d, pos + 4, tag)) return { pos + 8, size - 8u, true };
        pos += size;
    }
    return {};
}
struct IndexEntry { uint32_t key; uint32_t start, size; };
std::vector<IndexEntry> ParseIndex(const Bytes& d)
{
    const Span names = Chunk(d, "ofsi"), offs = Chunk(d, "ofsd");
    const size_t n = names.size / 8;
    Need(names.found && offs.found && offs.size / 4 == n + 1, "A game archive's index is damaged.");
    std::vector<IndexEntry> out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i)
    {
        const uint32_t a = Get32(d, offs.at + i * 4), start = a & ~15u, end = Get32(d, offs.at + i * 4 + 4) & ~15u, tail = a & 15;
        Need(end >= start, "A game archive's index is damaged.");
        out.push_back({ Get32(d, names.at + i * 8), start, tail ? std::max(end - start, 16u) - 16 + tail : end - start });
    }
    return out;
}
Bytes Unpack(Bytes d, uint32_t key)
{
    uint32_t s[4], x = key;
    for (uint32_t& v : s) v = x = x * 0xBDE95u + 0x8EF345u;
    for (size_t i = 0; i < d.size(); ++i)
    {
        d[i] ^= uint8_t(s[i >> 2 & 3] >> (24 - 8 * (i & 3)));
        if ((i & 15) == 15) for (uint32_t& v : s) v = v * 1531 + 5011;
    }
    if (d.size() < 16 || !Is(d, 0, "NRCZ")) return d;
    Bytes out(Get32(d, 4));
    const size_t got = tinfl_decompress_mem_to_mem(out.data(), out.size(), &d[16], d.size() - 16, TINFL_FLAG_PARSE_ZLIB_HEADER);
    Need(got == out.size(), "A file in the Wii U copy does not unpack.");
    return out;
}

// ---- the 360 game
class Game
{
    struct Where { int archive; uint64_t at; uint32_t size; };    // archive -1: the update
    std::unordered_map<int, std::unique_ptr<File>> files_;
    fs::path folder_;
    Bytes ofs_, bin_;
    fs::path Path(int i) const { char n[16]; std::snprintf(n, sizeof(n), "data%03d.bin", i); return folder_ / n; }
public:
    std::unordered_map<uint32_t, Where> at;
    explicit Game(const fs::path& folder) : folder_(folder)
    {
        Need(fs::exists(folder / "nrfo.bin") && fs::exists(folder / "update/data100.bin"), "The game's files were not found.");
        for (const char* e : { "bin", "ofs" })
        {
            const fs::path from = folder / "update" / (std::string("data100.") + e), keep = from.string() + ".before-wiiu", part = keep.string() + ".new";
            if (fs::exists(keep)) continue;
            fs::copy_file(from, part, fs::copy_options::overwrite_existing);
            fs::rename(part, keep);                       // never half a copy under the name that counts
        }
        ofs_ = ReadAll(folder / "update/data100.ofs.before-wiiu");
        bin_ = ReadAll(folder / "update/data100.bin.before-wiiu");
        for (const auto& e : ParseIndex(ofs_)) at.try_emplace(e.key, Where{ -1, 0x100ull + e.start, e.size });
        const Bytes d = ReadAll(folder / "nrfo.bin");
        const uint32_t count = Get32(d, 0);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t off = Get32(d, 4 + i * 8), size = Get32(d, 8 + i * 8);
            if (!size || !fs::exists(Path(int(i)))) continue;
            Bytes part;
            Add(part, d, off, size_t(off) + size);
            if (!Chunk(part, "ofsi").found) continue;
            for (const auto& e : ParseIndex(part)) at.try_emplace(e.key, Where{ int(i), 0x100ull + e.start, e.size });
        }
    }
    bool Has(uint32_t key) const { return at.count(key) != 0; }
    Bytes Read(uint32_t key, uint32_t offset = 0, uint32_t most = ~0u)
    {
        const auto it = at.find(key);
        Need(it != at.end(), "A file the costumes need is missing from the game.");
        const Where& w = it->second;
        const uint32_t n = std::min(w.size - std::min(offset, w.size), most);
        if (w.archive < 0) { Bytes b; Add(b, bin_, size_t(w.at + offset), size_t(w.at + offset + n)); return b; }
        auto& f = files_[w.archive];
        if (!f) f = std::make_unique<File>(Path(w.archive));
        const uint64_t from = w.at + offset;                      // a few entries run past their archive's end
        return f->Read(std::min(from, f->size), size_t(std::min<uint64_t>(n, f->size - std::min(from, f->size))));
    }
    std::unordered_set<uint32_t> TextureIds(const std::function<void(size_t, size_t)>& step)
    {
        std::vector<std::pair<uint32_t, Where>> all(at.begin(), at.end());
        std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return std::pair(a.second.archive, a.second.at) < std::pair(b.second.archive, b.second.at); });
        std::unordered_set<uint32_t> ids;
        size_t done = 0;
        for (const auto& [key, w] : all)
        {
            if (++done % 4096 == 0) step(done, all.size());
            if (w.size < 0x60) continue;
            const Bytes head = Read(key, 0, 0x60);
            if (head.size() < 0x60 || !Is(head, 0, "NTXR")) continue;
            uint32_t pos = 0x10;
            for (int k = Get16(head, 6); k > 0 && pos < w.size; --k)
            {
                Bytes h = Read(key, pos, 0x90);
                if (h.size() < 0x10) break;
                const uint32_t total = Get32(h, 0), header = Get16(h, 12);
                if (header > h.size()) h = Read(key, pos, header);
                for (size_t g = 0; g + 12 <= h.size(); ++g) if (Is(h, g, "GIDX")) { ids.insert(Get32(h, g + 8)); break; }
                if (!total) break;
                pos += total;
            }
        }
        return ids;
    }
    // The update archive with the new files behind its own.
    void Write(const std::vector<std::pair<uint32_t, Bytes>>& added)
    {
        const Span n = Chunk(ofs_, "ofsi"), o = Chunk(ofs_, "ofsd");
        const size_t old = bin_.size();
        Need(old % 16 == 0, "The game's update archive has an unknown layout.");
        {
            std::unordered_set<uint32_t> have;
            for (const auto& e : ParseIndex(ofs_)) have.insert(e.key);
            for (const auto& a : added) Need(!have.count(a.first), "An update file would be hidden.");
        }
        Bytes names, spans, bin = bin_;
        Add(names, ofs_, n.at, n.at + n.size);
        Add(spans, ofs_, o.at, o.at + o.size / 4 * 4);
        Put32(spans, spans.size() - 4, uint32_t(bin.size() - 0x100));
        for (const auto& [key, data] : added)
        {
            Put32(spans, spans.size() - 4, Get32(spans, spans.size() - 4) | uint32_t(data.size() % 16));
            bin.insert(bin.end(), data.begin(), data.end());
            Pad16(bin);
            Add32(spans, uint32_t(bin.size() - 0x100));
            Add32(names, key);
            Add32(names, 0);
        }
        Bytes ofs;
        Add(ofs, ofs_, 0, n.at - 8);
        const auto chunk = [&](const char* tag, const Bytes& d) { Add32(ofs, uint32_t(d.size() + 8)); ofs.insert(ofs.end(), tag, tag + 4); ofs.insert(ofs.end(), d.begin(), d.end()); };
        chunk("ofsi", names);
        chunk("ofsd", spans);
        Add(ofs, ofs_, o.at + o.size, ofs_.size());
        const char imge[] = "imge";
        const auto at = std::search(bin.begin(), bin.end(), imge, imge + 4);
        Need(at != bin.end() && at - bin.begin() >= 4, "The game's update archive has an unknown layout.");
        const size_t p = size_t(at - bin.begin()) - 4;
        Put32(bin, p, Get32(bin, p) + uint32_t(bin.size() - old));
        const auto check = ParseIndex(ofs);
        for (size_t i = 0; i < added.size(); ++i)
        {
            const IndexEntry& e = check[check.size() - added.size() + i];
            const Bytes& d = added[i].second;
            Need(e.key == added[i].first && e.size == d.size() && std::equal(d.begin(), d.end(), bin.begin() + 0x100 + e.start), "The new update archive did not check out.");
        }
        const fs::path up = folder_ / "update";
        WriteAll(up / "data100.bin.new", bin);
        WriteAll(up / "data100.ofs.new", ofs);
        fs::rename(up / "data100.bin.new", up / "data100.bin");
        fs::rename(up / "data100.ofs.new", up / "data100.ofs");
    }
};

class WiiU
{
    Wua w_;
    struct Where { size_t file; uint64_t at; uint32_t size; };
    std::unordered_map<uint32_t, Where> at_;
public:
    explicit WiiU(const fs::path& p) : w_(p)
    {
        std::unordered_map<std::string, size_t> names;
        for (size_t i = 0; i < w_.files.size(); ++i) names[w_.files[i].name] = i;
        for (const auto& f : w_.files)
        {
            if (f.name.size() < 4 || f.name.compare(f.name.size() - 4, 4, ".ofs")) continue;
            const auto bin = names.find(f.name.substr(0, f.name.size() - 3) + "bin");
            if (bin == names.end()) continue;
            for (const auto& e : ParseIndex(w_.Read(f, 0, f.size))) at_.try_emplace(e.key, Where{ bin->second, 0x100ull + e.start, e.size });
        }
        Need(!at_.empty() && at_.count(KeyOf("pau.xml")), "This is not Tekken Tag Tournament 2: Wii U Edition.");
    }
    Bytes Read(uint32_t key)
    {
        const auto it = at_.find(key);
        Need(it != at_.end(), "A costume file is missing from the Wii U copy (is its update included?).");
        return Unpack(w_.Read(w_.files[it->second.file], it->second.at, it->second.size), key);
    }
};

// ---- textures and models (conv.py, import_wiiu.py)
std::vector<Span> Pictures(const Bytes& d)
{
    std::vector<Span> out;
    size_t at = 0x10;
    for (int n = Get16(d, 6); n > 0; --n) { const uint32_t size = Get32(d, at); out.push_back({ at, size, true }); at += size; }
    return out;
}
template <class F> Bytes TextureFile(const Bytes& d, F&& newId)
{
    Need(Is(d, 0, "NTP3"), "A Wii U texture has an unknown format.");
    Bytes b = d;
    std::memcpy(&b[0], "NTXR", 4);
    for (const Span& s : Pictures(d))
    {
        const size_t size = Get32(d, s.at + 8), p = s.at + Get16(d, s.at + 12);
        Need(p <= d.size() && size <= d.size() - p, "A file ends too early.");
        for (size_t i = p; i + 1 < p + size; i += 2) std::swap(b[i], b[i + 1]);
        size_t g = s.at;
        while (g < p && !Is(d, g, "GIDX")) ++g;
        Need(g < p, "A Wii U texture has no number.");
        Put32(b, g + 8, newId(Get32(d, g + 8)));
    }
    return b;
}
uint32_t PolygonCount(const Bytes& d)
{
    uint32_t n = 0;
    for (int i = 0; i < Get16(d, 0xA); ++i) n += Get16(d, 0x30 + size_t(i) * 0x30 + 0x2A);
    return n;
}
std::set<uint32_t> Materials(const Bytes& d)
{
    std::set<uint32_t> out;
    const size_t at = 0x30 + size_t(Get16(d, 0xA)) * 0x30, n = PolygonCount(d);
    for (size_t i = 0; i < n; ++i)
        for (int j = 0; j < 4; ++j)
            if (const int32_t t = int32_t(Get32(d, at + i * 0x30 + 0x10 + j * 4)); t > 0) out.insert(uint32_t(t));
    return out;
}
Bytes ModelFile(const Bytes& d, const std::map<uint32_t, uint32_t>& ids)
{
    static const auto rules = [] { std::unordered_map<uint32_t, uint16_t> m; for (const Rule& r : kRules) m[uint32_t(r.place) << 16 | r.wiiu] = r.xbox; return m; }();
    Need(Is(d, 0, "NDP3"), "A Wii U model has an unknown format.");
    Bytes b = d;
    std::memcpy(&b[0], "NDXR", 4);
    const auto value = [&](int place, size_t p) { if (const auto r = rules.find(uint32_t(place) << 16 | Get16(d, p)); r != rules.end()) Put16(b, p, r->second); };
    for (const uint32_t m : Materials(d))
    {
        for (int j = 0; j < 16; ++j) value(100 + j, m + size_t(j) * 2);
        for (int k = 0; k < Get16(d, m + 0xA); ++k)
        {
            const size_t t = m + 0x20 + size_t(k) * 0x18;
            for (int j = 4; j < 12; ++j) value(j, t + size_t(j) * 2);
            if (const auto id = ids.find(Get32(d, t)); id != ids.end()) Put32(b, t, id->second);
        }
    }
    // Vertex colours: RGBA on the Wii U, ABGR on the 360.
    const size_t meshes = Get16(d, 0xA), clump = 0x30 + size_t(Get32(d, 0x10)) + Get32(d, 0x14), n = PolygonCount(d);
    for (size_t i = 0; i < n; ++i)
    {
        const size_t h = 0x30 + (meshes + i) * 0x30, at = clump + Get32(d, h + 4), verts = Get16(d, h + 12);
        const uint8_t kind = d[h + 14], uv = d[h + 15];
        if (!(uv & 15)) continue;
        Need((uv & 15) == 2 && kind & 0xF0, "A Wii U model has an unknown vertex layout.");
        const size_t step = 4 + 4 * size_t(uv >> 4);
        for (size_t v = at; v < at + verts * step; v += step) Put32(b, v, uint32_t(d.at(v + 3)) << 24 | uint32_t(d[v + 2]) << 16 | uint32_t(d[v + 1]) << 8 | d[v]);
    }
    return b;
}
// The suits' one new shader, 0x2340xxxx, as its sibling the 360 has, 0x23600019, with the one more value that one reads.
Bytes KnownShaders(const Bytes& d)
{
    std::vector<uint32_t> old;
    for (const uint32_t m : Materials(d)) if (Get16(d, m) == 0x2340) old.push_back(m);
    if (old.empty()) return d;
    const uint32_t clump = Get32(d, 0x10);
    const size_t names = 0x30 + size_t(clump) + Get32(d, 0x14) + Get32(d, 0x18) + Get32(d, 0x1C);
    Bytes block;
    std::map<uint32_t, uint32_t> moved;
    for (const uint32_t m : old)
    {
        moved[m] = uint32_t(0x30 + clump + block.size());
        const size_t first = m + 0x20 + size_t(Get16(d, m + 0xA)) * 0x18;
        size_t end = first;
        while (Get32(d, end)) end += Get32(d, end);
        end += 0x10 + 4 * size_t(Get32(d, end + 8) & 0xFF);
        Add32(block, 0x23600019);
        Add(block, d, m + 4, first);
        for (const uint32_t v : { 0x20u, uint32_t(d.size() - names), 4u, 0u, 0u, 0u, 0u, 0x3F000000u }) Add32(block, v);
        Add(block, d, first, end);
        Pad16(block);
    }
    Bytes b;
    Add(b, d, 0, 0x30 + size_t(clump));
    b.insert(b.end(), block.begin(), block.end());
    Add(b, d, 0x30 + size_t(clump), d.size());
    const char name[] = "NU_vReg_03";
    b.insert(b.end(), name, name + sizeof(name));
    Pad16(b);
    Put32(b, 4, uint32_t(b.size()));
    Put32(b, 0x10, uint32_t(clump + block.size()));
    const size_t meshes = Get16(d, 0xA), n = PolygonCount(d);
    for (size_t i = 0; i < n * 4; ++i)
    {
        const size_t p = 0x30 + meshes * 0x30 + i / 4 * 0x30 + 0x10 + 4 * (i % 4);
        if (const auto m = moved.find(Get32(d, p)); m != moved.end()) Put32(b, p, m->second);
    }
    return b;
}

// ---- the item tables, binary XML (bxml.py, bxmlw.py)
std::wstring Wide(UINT page, const std::string& s)
{
    std::wstring w(size_t(MultiByteToWideChar(page, 0, s.data(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(page, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
std::string Japanese(const std::wstring& w)
{
    BOOL lost = FALSE;
    std::string s(size_t(WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS, w.data(), int(w.size()), nullptr, 0, nullptr, &lost)), 0);
    Need(!lost, "A costume's name cannot be written in the game's table.");
    WideCharToMultiByte(932, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
    return s;
}
constexpr UINT kXbox = 932, kWiiU = CP_UTF8;
struct Element
{
    std::wstring name;
    std::vector<std::pair<std::wstring, std::wstring>> attrs;
    std::vector<Element> kids;
    const std::wstring* Find(const wchar_t* a) const { for (const auto& p : attrs) if (p.first == a) return &p.second; return nullptr; }
    const std::wstring& Get(const wchar_t* a) const { const auto* v = Find(a); Need(v, "An item table has an unknown layout."); return *v; }
};
struct Table
{
    struct Node { uint32_t name, depth; int32_t next, child; uint32_t zero, attrs; int32_t first; };
    Bytes head, pool, gap;
    std::vector<Node> nodes;
    std::vector<std::pair<uint32_t, uint32_t>> attrs;
    explicit Table(const Bytes& d)
    {
        Need(Is(d, 0, "BXML"), "An item table has an unknown format.");
        const uint32_t p = Get32(d, 8), n = Get32(d, 16);
        Need(p <= d.size() && n < d.size() / 28, "An item table is damaged.");
        Add(head, d, 0, 0x20);
        size_t total = 0, at = 0x20 + size_t(n) * 28;
        for (size_t k = 0; k < n; ++k)
        {
            const size_t o = 0x20 + k * 28;
            nodes.push_back({ Get32(d, o), Get32(d, o + 4), int32_t(Get32(d, o + 8)), int32_t(Get32(d, o + 12)), Get32(d, o + 16), Get32(d, o + 20), int32_t(Get32(d, o + 24)) });
            total += nodes.back().attrs;
        }
        Need(total <= d.size() / 8, "An item table is damaged.");
        for (size_t i = 0; i < total; ++i) attrs.emplace_back(Get32(d, at + i * 8), Get32(d, at + i * 8 + 4));
        Add(gap, d, at + total * 8, p);
        Add(pool, d, p, d.size());
    }
    Bytes Data() const
    {
        Bytes b = head;
        for (const Node& n : nodes) for (const uint32_t v : { n.name, n.depth, uint32_t(n.next), uint32_t(n.child), n.zero, n.attrs, uint32_t(n.first) }) Add32(b, v);
        for (const auto& a : attrs) { Add32(b, a.first); Add32(b, a.second); }
        b.insert(b.end(), gap.begin(), gap.end());
        const size_t p = b.size();
        b.insert(b.end(), pool.begin(), pool.end());
        Put32(b, 4, uint32_t(b.size()));
        Put32(b, 8, uint32_t(p));
        Put32(b, 16, uint32_t(nodes.size()));
        return b;
    }
    std::wstring Text(uint32_t at, UINT page) const
    {
        const auto end = std::find(pool.begin() + std::min<size_t>(at, pool.size()), pool.end(), 0);
        Need(end != pool.end(), "An item table is damaged.");
        return Wide(page, std::string(pool.begin() + at, end));
    }
    int Top(int root) const { int k = 0; while (root--) { k = nodes.at(size_t(k)).next; Need(k > 0, "An item table has an unknown layout."); } return k; }
    Element Read(int k, UINT page, int depth = 0) const
    {
        Need(depth < 32, "An item table is damaged.");
        const Node& n = nodes.at(size_t(k));
        Element e{ Text(n.name, page), {}, {} };
        for (uint32_t i = 0; i < n.attrs; ++i) { const auto& a = attrs.at(size_t(n.first) + i); e.attrs.emplace_back(Text(a.first, page), Text(a.second, page)); }
        size_t guard = 0;
        for (int c = n.child; c > 0; c = nodes[size_t(c)].next) { Need(++guard <= nodes.size(), "An item table is damaged."); e.kids.push_back(Read(c, page, depth + 1)); }
        return e;
    }
    // `e` as the last child of top-level element `root`.
    void Append(const Element& e, int root)
    {
        std::map<std::string, uint32_t> seen;
        const auto text = [&](const std::wstring& w) {
            std::string s = Japanese(w);
            s.push_back(0);
            const auto it = seen.find(s);
            if (it != seen.end()) return it->second;
            const std::string look = std::string(1, 0) + s;
            const auto p = std::search(pool.begin(), pool.end(), look.begin(), look.end(), [](uint8_t a, char b) { return a == uint8_t(b); });
            const uint32_t at = p != pool.end() ? uint32_t(p - pool.begin()) + 1 : uint32_t(pool.size());
            if (p == pool.end()) pool.insert(pool.end(), s.begin(), s.end());
            return seen[s] = at;
        };
        const std::function<int(const Element&, uint32_t)> add = [&](const Element& x, uint32_t depth) {
            const int k = int(nodes.size());
            nodes.push_back({ text(x.name), depth, -1, x.kids.empty() ? -1 : k + 1, 0, uint32_t(x.attrs.size()), x.attrs.empty() ? -1 : int32_t(attrs.size()) });
            for (const auto& a : x.attrs) { const uint32_t n = text(a.first); attrs.emplace_back(n, text(a.second)); }
            int before = -1;
            for (const Element& q : x.kids) { const int i = add(q, depth + 1); if (before >= 0) nodes[size_t(before)].next = i; before = i; }
            return k;
        };
        int k = nodes.at(size_t(Top(root))).child;
        Need(k > 0, "An item table has an unknown layout.");
        while (nodes[size_t(k)].next > 0) k = nodes[size_t(k)].next;
        nodes[size_t(k)].next = int32_t(nodes.size());
        add(e, 1);
        Pad16(pool);
    }
};

class Importer
{
    Game& g_;
    WiiU& w_;
    std::map<std::pair<std::string, int>, uint32_t> packs_;
    std::unordered_map<uint32_t, std::map<size_t, std::vector<uint32_t>>> same_;
    std::unordered_map<uint32_t, uint32_t> next_;
    std::map<std::pair<std::string, uint32_t>, std::pair<uint32_t, std::map<uint32_t, uint32_t>>> done_;
    std::unordered_set<uint32_t> used_;
    std::set<std::string> effects_;
    uint32_t nextId_ = kNewTextureIds;
    std::unordered_map<uint32_t, size_t> where_;
    void New(uint32_t key, Bytes d)
    {
        const auto [it, fresh] = where_.try_emplace(key, added.size());
        if (fresh) added.emplace_back(key, std::move(d)); else added[it->second].second = std::move(d);
    }
    uint32_t PackKey(const std::string& code, int kind) const
    {
        const auto it = packs_.find({ code, kind });
        Need(it != packs_.end(), "A costume names an unknown group of files.");
        return it->second;
    }
    uint32_t Number(const std::string& code, int kind, const Bytes& d)
    {
        const uint32_t p = PackKey(code, kind);
        if (!same_.count(p))
        {
            auto& sizes = same_[p];
            uint32_t next = 0;
            for (uint32_t i = 0; i < 2000; ++i)
                if (const auto it = g_.at.find(Member(p, i)); it != g_.at.end()) { next = i + 1; sizes[it->second.size].push_back(i); }
            next_[p] = next;
        }
        for (const uint32_t i : same_[p][d.size()])
        {
            const uint32_t k = Member(p, i);
            const auto mine = where_.find(k);
            if (mine != where_.end() ? added[mine->second].second == d : g_.Read(k) == d) return i;
        }
        uint32_t i = next_[p];
        while (g_.Has(Member(p, i)) || where_.count(Member(p, i))) ++i;
        next_[p] = i + 1;
        New(Member(p, i), d);
        same_[p][d.size()].push_back(i);
        return i;
    }
    const std::pair<uint32_t, std::map<uint32_t, uint32_t>>& Texture(const std::string& code, uint32_t i)
    {
        const auto it = done_.find({ code, i });
        if (it != done_.end()) return it->second;
        const uint32_t p = PackKey(code, 8);
        const Bytes d = w_.Read(Member(p, i));
        const size_t before = added.size();
        const uint32_t n = Number(code, 8, TextureFile(d, [](uint32_t t) { return t; }));
        std::map<uint32_t, uint32_t> ids;
        if (added.size() > before)                        // not a file the 360 has: ids that are taken get new ones
        {
            New(Member(p, n), TextureFile(d, [&](uint32_t t) {
                if (!used_.count(t)) ids[t] = t;
                for (; !ids.count(t); ++nextId_) if (!used_.count(nextId_)) ids[t] = nextId_;
                return ids[t];
            }));
            for (const auto& x : ids) used_.insert(x.second);
        }
        return done_[{ code, i }] = { n, ids };
    }
    static uint32_t Number(const std::wstring& s)
    {
        Need(!s.empty() && s.size() < 9 && std::all_of(s.begin(), s.end(), [](wchar_t c) { return c >= '0' && c <= '9'; }), "A costume names a file by an unknown number.");
        return uint32_t(std::stoul(s));
    }
    void Group(const std::string& code, Element& e)
    {
        const auto attrs = e.attrs;
        std::map<uint32_t, uint32_t> ids;
        for (size_t i = 0; i < attrs.size(); ++i)
            if (attrs[i].first == L"ti" || attrs[i].first == L"tci")
            {
                const auto& t = Texture(attrs[i].first == L"tci" ? "cmn" : code, Number(attrs[i].second));
                ids = t.second;
                e.attrs[i].second = std::to_wstring(t.first);
            }
        for (size_t i = 0; i < attrs.size(); ++i)
        {
            const std::wstring& a = attrs[i].first;
            if (a == L"Filename" || a == L"ti" || a == L"tci" || a.empty() || a.back() != L'i') continue;
            const std::string pack = a.size() == 3 ? "cmn" : code;
            const int kind = a[0] == L'm' ? 7 : a[0] == L't' ? 8 : a[0] == L'b' || a[0] == L'e' ? 9 : a[0] == L'g' ? 10 : a[0] == L'p' ? 11 : 0;
            Need(kind != 0, "A costume names an unknown kind of file.");
            Bytes d = w_.Read(Member(PackKey(pack, kind), Number(attrs[i].second)));
            if (kind == 7) d = KnownShaders(ModelFile(d, ids));
            e.attrs[i].second = std::to_wstring(Number(pack, kind, d));
        }
    }
    bool MissingEffect(const std::wstring* name)
    {
        if (!name || name->size() < 4 || name->compare(name->size() - 4, 4, L".alo")) return false;
        if (effects_.empty())
            for (const Fighter& f : kFighters)
            {
                const Bytes d = g_.Read(KeyOf(std::string(f.code) + ".xml"));
                for (size_t i = 0; i + 4 <= d.size(); ++i)
                {
                    if (!Is(d, i, ".alo")) continue;
                    size_t a = i;
                    while (a && (isalnum(d[a - 1]) || d[a - 1] == '_' || d[a - 1] == '/')) --a;
                    effects_.emplace(d.begin() + a, d.begin() + i + 4);
                }
            }
        return !effects_.count(Japanese(*name));
    }
    bool Convert(const std::string& code, int number, Element& e)     // false: left out
    {
        if (e.name != L"Instance" && (MissingEffect(e.Find(L"Filename")) || MissingEffect(e.Find(L"effect")))) return false;
        if (e.name == L"Group") Group(code, e);
        else if (e.name == L"Instance") for (auto& a : e.attrs) if (a.first == L"index") a.second = std::to_wstring(number);
        std::vector<Element> kids;
        for (Element& k : e.kids) if (Convert(code, number, k)) kids.push_back(std::move(k));
        e.kids = std::move(kids);
        return true;
    }
public:
    std::vector<std::pair<uint32_t, Bytes>> added;       // in the order they were found, as the archive will hold them
    Importer(Game& g, WiiU& w, std::unordered_set<uint32_t> used) : g_(g), w_(w), used_(std::move(used))
    {
        for (const Pack& p : kPacks) packs_[{ p.code, p.kind }] = p.key;
    }
    int Add(const Fighter& f)                             // the suit's number in the item table; -1: no free costume slot
    {
        const std::string code = f.code;
        const uint32_t xml = KeyOf(code + ".xml");
        const Bytes raw = g_.Read(xml);
        Table table(raw);
        const Table theirs(w_.Read(xml));
        const Element mine = table.Read(0, kXbox);
        Need(table.Data() == raw, "An item table has an unknown layout.");
        std::set<std::wstring> labels;
        int number = 0;
        for (const Element& i : mine.kids) { labels.insert(i.Get(L"label")); number = std::max(number, std::stoi(i.Get(L"index"))); }
        ++number;
        std::vector<Element> suits;
        for (Element& i : theirs.Read(0, kWiiU).kids)
        {
            if (labels.count(i.Get(L"label"))) continue;
            const auto data = std::find_if(i.kids.begin(), i.kids.end(), [](const Element& k) { return k.name == L"Data"; });
            Need(data != i.kids.end(), "An item table has an unknown layout.");
            if (data->Get(L"EquipPos") == L"\u4E0A\u534A\u8EAB\u4E0B\u534A\u8EAB" && data->Get(L"EquipType") == L"\u4F5C\u5BB6\u30B3\u30B9\u30C1\u30E5\u30FC\u30E0") suits.push_back(std::move(i));
        }
        Need(suits.size() == 1, ("The Wii U copy has no Nintendo costume for \"" + code + "\".").c_str());
        const Bytes g3 = g_.Read(f.picture), g8 = w_.Read(f.picture);
        const auto p3 = Pictures(g3), p8 = Pictures(g8);
        if (p3.size() > 2) return -1;
        Element& suit = suits[0];
        Need(Convert(code, number, suit), "A costume is empty.");
        table.Append(suit, 0);
        // Where a held or worn part sits is a named entry of the table's second list; the suit's own ones come along.
        const auto entry = [](const Element& e) { return std::pair(e.Get(L"Name"), e.Get(L"Path")); };
        std::set<std::pair<std::wstring, std::wstring>> uses, have;
        for (const Element& m : suit.kids) for (const Element& q : m.kids) for (const Element& o : q.kids) if (o.name == L"Offset") uses.insert(entry(o));
        for (const Element& e : table.Read(table.Top(1), kXbox).kids) have.insert(entry(e));
        const Element list = theirs.Read(theirs.Top(1), kWiiU);
        for (const auto& u : uses)
        {
            if (have.count(u)) continue;
            const Element* found = nullptr;
            for (const Element& e : list.kids) if (entry(e) == u) found = &e;
            Need(found, "A costume's part has no place.");
            table.Append(*found, 1);
        }
        New(xml, table.Data());
        const Span& s = p8.at(p3.size());                 // the 360's pictures, then the suit's
        const Bytes whole = TextureFile(g8, [](uint32_t t) { return t; });
        Bytes picture;
        wiiu::Add(picture, g3, 0, 0x10);
        Put16(picture, 6, uint16_t(p3.size() + 1));
        for (const Span& a : p3) wiiu::Add(picture, g3, a.at, a.at + a.size);
        wiiu::Add(picture, whole, s.at, s.at + s.size);
        New(f.picture, std::move(picture));
        return number;
    }
};
} // namespace

bool Installed(const fs::path& game) { std::error_code e; return fs::exists(game / "wiiu-costumes.txt", e); }

Result Import(const fs::path& wua, const fs::path& game, const Progress& progress)
{
    Result r;
    const auto step = [&](int percent, const std::string& what) { if (progress && !progress(percent, what)) throw Stopped{}; };
    try
    {
        step(0, "Opening your Wii U copy");
        WiiU w(wua);
        step(5, "Reading the game's files");
        Game g(game);
        Importer im(g, w, g.TextureIds([&](size_t n, size_t of) { step(8 + int(n * 22 / of), "Reading the game's files"); }));
        std::string lines;
        int done = 0;
        for (size_t i = 0; i < std::size(kFighters); ++i)
        {
            step(30 + int(i * 60 / std::size(kFighters)), "Converting the costumes");
            const int number = im.Add(kFighters[i]);
            if (number >= 0) { lines += std::to_string(i) + " " + std::to_string(number) + "\n"; ++done; }
        }
        step(90, "Writing the costumes");                 // the last place it can be stopped
        std::error_code e;
        fs::remove(game / "wiiu-costumes.txt", e);        // no list beside files it does not describe
        g.Write(im.added);
        const std::string text = "# fighter (select id), the suit's number in its item table\n" + lines;
        WriteAll(game / "wiiu-costumes.txt", Bytes(text.begin(), text.end()));
        r.ok = true;
        r.suits = done;
        if (progress) progress(100, "Done");
    }
    catch (const Stopped&) { r.error = "Stopped. Nothing was changed."; }
    catch (const std::bad_alloc&) { r.error = "Not enough memory."; }
    catch (const fs::filesystem_error& e) { r.error = "The game folder could not be changed (" + e.code().message() + ")."; }
    catch (const std::exception& e) { r.error = e.what(); }
    std::error_code e;
    for (const char* n : { "data100.bin.new", "data100.ofs.new" }) fs::remove(game / "update" / n, e);
    return r;
}

Result Remove(const fs::path& game)
{
    Result r;
    try
    {
        const fs::path up = game / "update";
        Need(fs::exists(up / "data100.bin.before-wiiu") && fs::exists(up / "data100.ofs.before-wiiu"), "The original files were not found.");
        std::error_code e;
        fs::remove(game / "wiiu-costumes.txt", e);
        for (const char* n : { "data100.bin", "data100.ofs" }) fs::rename(up / (std::string(n) + ".before-wiiu"), up / n);
        r.ok = true;
    }
    catch (const fs::filesystem_error& e) { r.error = "The game folder could not be changed (" + e.code().message() + ")."; }
    catch (const std::exception& e) { r.error = e.what(); }
    return r;
}
} // namespace wiiu
