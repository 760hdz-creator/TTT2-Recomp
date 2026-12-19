// WORLD ARENA's lobby server - title server "Pudding2", Xbox LIVE service 4E4D083F (MEASURED 2026-12-17:
// XNetServerToInAddr from lr 8267A894 in game mode 36) - as a service peer in the game: it answers the arena's hello
// with one lobby, the Fighting Lounge (lounge.cpp), and logs what the game opens and sends. TTT2_ARENA_SPIKE=1 adds the
// development hooks below.
#include "arena_spike.h"
#include "kernel_shared.h"
#include "lounge.h"
#include "xsocket_service.h"
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace arena_spike {
namespace {
class Service final : public xsvc::Handler
{
public:
    void Open(uint32_t conn, uint16_t port) override { std::fprintf(stderr, "[arena] open conn %08X port %u\n", conn, port); }
    void Data(uint32_t conn, const uint8_t* data, size_t size) override
    {
        std::string hex, text;
        for (size_t i = 0; i < size && i < 256; ++i)
        {
            char b[4];
            std::snprintf(b, sizeof(b), "%02X ", data[i]);
            hex += b;
            text += data[i] >= 0x20 && data[i] < 0x7F ? char(data[i]) : '.';
        }
        std::fprintf(stderr, "[arena] data conn %08X, %zu bytes: %s| %s\n", conn, size, hex.c_str(), text.c_str());
        std::fflush(stderr);
        // The hello (request M_820E4874, type 0): the lobby list (response M_820E3D3C type 0, result 0, f100 M_820E2BA0
        // {f1 string, f2 seven int32, repeated f3 {area, lobby, capacity, players}}) - one
        // area with one lobby, the lounge (port/tools/protoc_dump.py; MEASURED 2026-12-17: the game closes the
        // connection and opens the arena's area menu).
        if (!std::getenv("TTT2_ARENA_REPLY") && size >= 10 && data[8] == 0x08 && data[9] == 0x00)
        {
            // The entry's numbers 3 and 4 are the lobby's capacity and its players, in that order (sub_826794C8 copies
            // them to the list's node +24 / +28; sub_826A5A88 writes players * 100 / capacity). The lounge's row shows
            // its players as they are (lounge.cpp "the lobby list's players"), asked for from here on.
            int count = 0, most = lounge::kArenaCapacity;
            if (const char* c = std::getenv("TTT2_ARENA_COUNT")) std::sscanf(c, "%d,%d", &count, &most);
            lounge::ArenaCount();
            auto varint = [](std::string& out, uint32_t v) { while (v >= 0x80) { out += char(v | 0x80); v >>= 7; } out += char(v); };
            std::string config, entry, list, body;
            for (int k = 1; k <= 7; ++k) { config += char(k << 3); config += char(1); }
            list += char(0x0A); list += char(4); list += "TTT2";
            list += char(0x12); varint(list, uint32_t(config.size())); list += config;
            for (int lobby = 1; lobby <= lounge::kArenaLobbyCount; ++lobby)   // one area, its lobbies: the lounges
            {
                const int values[4] = { 1, lobby, most, count };
                entry.clear();
                for (int k = 1; k <= 4; ++k) { entry += char(k << 3); varint(entry, uint32_t(values[k - 1])); }
                list += char(0x1A); varint(list, uint32_t(entry.size())); list += entry;
            }
            body += char(0x08); body += char(0); body += char(0x10); body += char(0);
            body += char(0xA2); body += char(0x06); varint(body, uint32_t(list.size())); body += list;
            std::vector<uint8_t> frame(8, 0);
            frame[6] = uint8_t(body.size() >> 8); frame[7] = uint8_t(body.size());
            frame.insert(frame.end(), body.begin(), body.end());
            std::thread([conn, frame] {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                xsvc::Reply(kLobbyPeer, conn, frame.data(), frame.size());
            }).detach();
            return;
        }
        // TTT2_ARENA_REPLY=<hex>[,<hex>...]: the k-th answer to the k-th message the game sends (experiments)
        static int count = 0;
        const char* e = std::getenv("TTT2_ARENA_REPLY");
        std::string all = e ? e : "", one;
        for (int k = 0; k <= count; ++k)
        {
            const size_t comma = all.find(',');
            one = all.substr(0, comma);
            all = comma == std::string::npos ? "" : all.substr(comma + 1);
        }
        ++count;
        std::vector<uint8_t> bytes;
        for (size_t i = 0; i + 1 < one.size(); i += 2) bytes.push_back(uint8_t(std::stoul(one.substr(i, 2), nullptr, 16)));
        if (!bytes.empty())
            std::thread([conn, bytes] {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                std::fprintf(stderr, "[arena] reply conn %08X, %zu bytes\n", conn, bytes.size());
                xsvc::Reply(kLobbyPeer, conn, bytes.data(), bytes.size());
            }).detach();
    }
    void Close(uint32_t conn) override { std::fprintf(stderr, "[arena] close conn %08X\n", conn); }
};
Service g_service;
}

void Start()
{
    static const bool once = [] { xsvc::Register(kLobbyPeer, &g_service); return true; }();
    (void)once;
}
} // namespace arena_spike

// The lobby transport's receive (sub_826970A0) hands each framed message (8-byte header: 4 bytes, 4 bytes body length)
// to sub_82696C68(r3, queue = [[transport + 12]], packet): logged, to find who takes them off.
extern "C" PPC_FUNC(__imp__sub_82696C68);
PPC_FUNC(sub_82696C68)
{
    static const bool on = [] { const char* e = std::getenv("TTT2_ARENA_SPIKE"); return e && *e == '1'; }();
    if (on) std::fprintf(stderr, "[arena] queued: r3 %08X r4 %08X r5 %08X (lr %08X)\n", ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, uint32_t(ctx.lr));
    // The TCP path's packet (lr 82697388): {kind, 16 address bytes, buffer at +20, size at +28}. With TTT2_DATAWATCH=1 its
    // buffer is watched (data_watch.cpp reads datawatch.txt) before the game goes on: the hits name the code that reads
    // the message - its parser.
    if (on && uint32_t(ctx.lr) == 0x82697388u && std::getenv("TTT2_DATAWATCH"))
    {
        const uint32_t packet = ctx.r5.u32, buffer = PPC_LOAD_U32(packet + 20), size = PPC_LOAD_U32(packet + 28);
        char hex[3 * 24 + 1] = {};
        for (uint32_t i = 0; i < 24 && i < size; ++i) std::snprintf(hex + 3 * i, 4, "%02X ", PPC_LOAD_U8(buffer + i));
        std::fprintf(stderr, "[arena] packet %08X: buffer %08X, size %u: %s- watching\n", packet, buffer, size, hex);
        if (FILE* f = std::fopen("C:/ttt2/port/datawatch.txt", "w")) { std::fprintf(f, "%08X r %08X\n", buffer + 8, buffer); std::fclose(f); }
        std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    }
    __imp__sub_82696C68(ctx, base);
}

// sub_826978B8 moves the queued messages of one connection into the caller's list: who asks, by return address chain
// (each distinct chain once).
extern "C" PPC_FUNC(__imp__sub_826978B8);
PPC_FUNC(sub_826978B8)
{
    static const bool on = [] { const char* e = std::getenv("TTT2_ARENA_SPIKE"); return e && *e == '1'; }();
    if (on)
    {
        static uint32_t seen[16]; static int count = 0;
        const uint32_t lr = uint32_t(ctx.lr);
        bool known = false;
        for (int i = 0; i < count; ++i) known = known || seen[i] == lr;
        if (!known && count < 16)
        {
            seen[count++] = lr;
            char line[256];
            int n = std::snprintf(line, sizeof(line), "[arena] take: r3 %08X r4 %08X r5 %08X r6 %08X lr %08X bt:", ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, lr);
            uint32_t frame = ctx.r1.u32;
            for (int i = 0; i < 10 && frame && n < int(sizeof(line)) - 12; ++i)
            {
                const uint32_t prev = PPC_LOAD_U32(frame);
                if (!prev || prev <= frame || prev - frame > 0x10000) break;
                n += std::snprintf(line + n, sizeof(line) - n, " %08X", PPC_LOAD_U32(prev - 8));
                frame = prev;
            }
            std::fprintf(stderr, "%s\n", line);
        }
    }
    __imp__sub_826978B8(ctx, base);
}
