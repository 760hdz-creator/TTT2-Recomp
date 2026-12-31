#include "iostore.h"
#include "kraken.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace importer {
namespace {

constexpr uint32_t kNone = 0xFFFFFFFFu;

// A cursor that refuses to leave its buffer: the index is a file from disk, not to be trusted.
struct Cursor
{
    const uint8_t* at;
    size_t left;

    const uint8_t* Take(uint64_t n)
    {
        if (n > left) throw std::runtime_error("the container's index ends too early");
        const uint8_t* p = at;
        at += n;
        left -= size_t(n);
        return p;
    }
    template <class T> T Get() { T v; std::memcpy(&v, Take(sizeof v), sizeof v); return v; }
    std::string Text()
    {
        const int32_t n = Get<int32_t>();
        std::string s;
        if (n >= 0)
            s.assign(reinterpret_cast<const char*>(Take(uint64_t(n))), size_t(n));
        else
        {
            const uint64_t count = uint64_t(-int64_t(n));
            const uint8_t* p = Take(count * 2);
            for (uint64_t i = 0; i < count; ++i)       // (paths are ASCII; anything else only has to stay distinct)
            {
                const unsigned c = p[i * 2] | p[i * 2 + 1] << 8;
                if (c < 0x80) s += char(c);
                else if (c < 0x800) { s += char(0xC0 | c >> 6); s += char(0x80 | (c & 63)); }
                else { s += char(0xE0 | c >> 12); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
            }
        }
        while (!s.empty() && s.back() == '\0') s.pop_back();
        return s;
    }
};

uint64_t Big40(const uint8_t* p)
{
    return uint64_t(p[0]) << 32 | uint64_t(p[1]) << 24 | uint64_t(p[2]) << 16 | uint64_t(p[3]) << 8 | p[4];
}

std::vector<uint8_t> WholeFile(const std::filesystem::path& path)
{
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("cannot open " + path.string());
    std::vector<uint8_t> d(size_t(f.tellg()));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(d.data()), std::streamsize(d.size())))
        throw std::runtime_error("cannot read " + path.string());
    return d;
}

}

IoStore::IoStore(const std::filesystem::path& utoc) : m_base(utoc)
{
    m_base.replace_extension();
    const std::vector<uint8_t> data = WholeFile(utoc);
    Cursor head{ data.data(), data.size() };
    if (std::memcmp(head.Take(16), "-==--==--==--==-", 16) != 0) throw std::runtime_error("not a container index");
    const uint8_t version = head.Get<uint8_t>();
    head.Take(3);
    const uint32_t headerSize = head.Get<uint32_t>(), chunks = head.Get<uint32_t>(), blocks = head.Get<uint32_t>();
    const uint32_t blockEntry = head.Get<uint32_t>(), methods = head.Get<uint32_t>(), methodLength = head.Get<uint32_t>();
    m_blockSize = head.Get<uint32_t>();
    const uint32_t directorySize = head.Get<uint32_t>();
    m_partitions = head.Get<uint32_t>();
    head.Take(8 + 16);                                  // container id, key id
    m_flags = head.Get<uint8_t>();
    head.Take(3);
    const uint32_t seeds = head.Get<uint32_t>();
    m_partitionSize = head.Get<uint64_t>();
    const uint32_t withoutHash = head.Get<uint32_t>();
    if (version < 3 || blockEntry != 12 || !m_blockSize) throw std::runtime_error("an unknown form of container index");

    Cursor c{ data.data(), data.size() };
    c.Take(headerSize);
    const uint8_t* ids = c.Take(uint64_t(chunks) * 12);
    const uint8_t* spans = c.Take(uint64_t(chunks) * 10);
    c.Take(uint64_t(seeds) * 4);
    if (version >= 5) c.Take(uint64_t(withoutHash) * 4);
    const uint8_t* packed = c.Take(uint64_t(blocks) * 12);

    m_chunks.resize(chunks);
    for (uint32_t i = 0; i < chunks; ++i)
    {
        Chunk& k = m_chunks[i];
        const uint8_t* id = ids + size_t(i) * 12;
        std::memcpy(&k.id, id, 8);
        k.index = uint16_t(id[8] << 8 | id[9]);
        k.type = id[11];
        k.offset = Big40(spans + size_t(i) * 10);
        k.length = Big40(spans + size_t(i) * 10 + 5);
    }
    m_blocks.resize(blocks);
    for (uint32_t i = 0; i < blocks; ++i)
    {
        const uint8_t* p = packed + size_t(i) * 12;
        uint64_t low;
        std::memcpy(&low, p, 8);
        m_blocks[i] = { low & 0xFFFFFFFFFFull, uint32_t(low >> 40), uint32_t(p[8] | p[9] << 8 | p[10] << 16), p[11] };
    }
    m_methods.push_back("");
    for (uint32_t i = 0; i < methods; ++i)
    {
        const char* name = reinterpret_cast<const char*>(c.Take(methodLength));
        m_methods.emplace_back(name, strnlen(name, methodLength));
    }
    if (m_flags & 4)                                    // signed: two signatures, then a hash for every block
    {
        const int32_t n = c.Get<int32_t>();
        if (n < 0) throw std::runtime_error("a bad signature size");
        c.Take(uint64_t(n) * 2 + uint64_t(blocks) * 20);
    }
    const uint8_t* directory = c.Take(directorySize);
    if ((m_flags & 8) && directorySize && !Encrypted()) ReadDirectory(directory, directorySize);
    if (c.left == uint64_t(chunks) * 33)                // a 32 byte hash (20 used) and flags for every chunk
    {
        m_hashes.resize(size_t(chunks) * 20);
        for (size_t i = 0; i < chunks; ++i) std::memcpy(&m_hashes[i * 20], c.at + i * 33, 20);
    }
}

void IoStore::ReadDirectory(const uint8_t* data, size_t size)
{
    struct Folder { uint32_t name, child, sibling, file; };
    struct File { uint32_t name, next, chunk; };
    Cursor c{ data, size };
    std::string mount = c.Text();
    while (mount.rfind("../", 0) == 0) mount.erase(0, 3);
    auto table = [&c](auto& out) {
        const uint32_t n = c.Get<uint32_t>();
        const uint8_t* p = c.Take(uint64_t(n) * sizeof(out[0]));
        out.resize(n);
        if (n) std::memcpy(out.data(), p, size_t(n) * sizeof(out[0]));
    };
    std::vector<Folder> folders;
    std::vector<File> files;
    table(folders);
    table(files);
    std::vector<std::string> names;
    const uint32_t count = c.Get<uint32_t>();
    if (count > c.left / 4) throw std::runtime_error("a bad name table");
    names.reserve(count);
    for (uint32_t i = 0; i < count; ++i) names.push_back(c.Text());

    auto name = [&names](uint32_t i) -> const std::string& {
        if (i >= names.size()) throw std::runtime_error("a bad name in the container's directory");
        return names[i];
    };
    struct Open { uint32_t folder; std::string path; };
    std::vector<Open> open;
    if (!folders.empty()) open.push_back({ 0, mount });
    size_t steps = 0;
    while (!open.empty())
    {
        const Open now = std::move(open.back());
        open.pop_back();
        if (now.folder >= folders.size() || ++steps > folders.size()) throw std::runtime_error("a bad container directory");
        const Folder& f = folders[now.folder];
        size_t seen = 0;
        for (uint32_t i = f.file; i != kNone; i = files[i].next)
        {
            if (i >= files.size() || ++seen > files.size() || files[i].chunk >= m_chunks.size())
                throw std::runtime_error("a bad file in the container's directory");
            m_files.emplace(now.path + name(files[i].name), files[i].chunk);
        }
        seen = 0;
        for (uint32_t i = f.child; i != kNone; i = folders[i].sibling)
        {
            if (i >= folders.size() || ++seen > folders.size()) throw std::runtime_error("a bad folder in the container's directory");
            open.push_back({ i, now.path + name(folders[i].name) + "/" });
        }
    }
}

std::vector<uint8_t> IoStore::PackedBlock(size_t block) const
{
    const Block& b = m_blocks.at(block);
    const uint64_t part = m_partitions > 1 && m_partitionSize ? b.offset / m_partitionSize : 0;
    const uint64_t at = part ? b.offset % m_partitionSize : b.offset;
    std::filesystem::path file = m_base;
    file += part ? "_s" + std::to_string(part) + ".ucas" : std::string(".ucas");
    std::ifstream f(file, std::ios::binary);
    std::vector<uint8_t> d(b.packed);
    if (!f || !f.seekg(std::streamoff(at)) || !f.read(reinterpret_cast<char*>(d.data()), std::streamsize(d.size())))
        throw std::runtime_error("cannot read " + file.string());
    return d;
}

std::vector<uint8_t> IoStore::Read(size_t chunk) const
{
    if (Encrypted()) throw std::runtime_error("the container is encrypted");
    const Chunk& k = m_chunks.at(chunk);
    std::vector<uint8_t> out(size_t(k.length));
    std::vector<uint8_t> whole;
    for (uint64_t at = 0; at < k.length;)
    {
        const uint64_t from = k.offset + at;
        const size_t block = size_t(from / m_blockSize), skip = size_t(from % m_blockSize);
        const Block& b = m_blocks.at(block);
        if (skip >= b.size) throw std::runtime_error("a file outside its container");
        std::vector<uint8_t> packed = PackedBlock(block);
        if (!b.method)
            whole = std::move(packed);
        else
        {
            if (b.method >= m_methods.size() || m_methods[b.method] != "Oodle") throw std::runtime_error("an unknown packing");
            whole.resize(b.size);
            UnpackKraken(packed.data(), packed.size(), whole.data(), whole.size());
        }
        if (whole.size() < b.size) throw std::runtime_error("a block that is too short");
        const size_t n = size_t(std::min<uint64_t>(b.size - skip, k.length - at));
        std::memcpy(out.data() + at, whole.data() + skip, n);
        at += n;
    }
    return out;
}

}
