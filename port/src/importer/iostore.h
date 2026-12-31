// Read-only access to an Unreal Engine 5 IoStore container (a .utoc index beside its .ucas data): the files of the
// player's own Tekken 8.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace importer {

class IoStore
{
public:
    struct Block { uint64_t offset; uint32_t packed, size; uint8_t method; };
    struct Chunk { uint64_t id; uint16_t index; uint8_t type; uint64_t offset, length; };

    // Throws std::runtime_error with a reason when the index cannot be read.
    explicit IoStore(const std::filesystem::path& utoc);

    bool Encrypted() const { return (m_flags & 2) != 0; }
    const std::vector<Chunk>& Chunks() const { return m_chunks; }
    const std::vector<Block>& Blocks() const { return m_blocks; }
    const std::vector<std::string>& Methods() const { return m_methods; }    // [0] = stored as it is
    const std::unordered_map<std::string, uint32_t>& Files() const { return m_files; }   // path -> chunk

    // A block's bytes as they lie in the container.
    std::vector<uint8_t> PackedBlock(size_t block) const;
    // A whole chunk, unpacked.
    std::vector<uint8_t> Read(size_t chunk) const;
    // The first 20 bytes of the chunk's BLAKE3 hash as the index has them; nullptr when it has none.
    const uint8_t* Hash(size_t chunk) const { return m_hashes.empty() ? nullptr : m_hashes.data() + chunk * 20; }

private:
    void ReadDirectory(const uint8_t* data, size_t size);

    std::filesystem::path m_base;
    uint8_t m_flags = 0;
    uint32_t m_blockSize = 0;
    uint64_t m_partitionSize = 0;
    uint32_t m_partitions = 1;
    std::vector<Chunk> m_chunks;
    std::vector<Block> m_blocks;
    std::vector<std::string> m_methods;
    std::vector<uint8_t> m_hashes;
    std::unordered_map<std::string, uint32_t> m_files;
};

}
