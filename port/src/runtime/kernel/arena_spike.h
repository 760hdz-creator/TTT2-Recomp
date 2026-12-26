// TTT2_ARENA_SPIKE=1 (development): WORLD ARENA's lobby server as a logging service peer (arena_spike.cpp).
#pragma once
#include "xsocket_service.h"
#include <cstdint>

namespace arena_spike {
constexpr uint32_t kLobbyService = 0x4E4D083F;
constexpr uint64_t kLobbyPeer = xsvc::kServicePeer | kLobbyService;
void Start();
}
