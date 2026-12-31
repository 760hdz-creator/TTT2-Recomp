// Resource ids shared between payload.rc and the installer sources.
#pragma once

#define IDI_TTT2SETUP            1

#define IDR_GAME_EXE           101
#define IDR_STEAM_API          102
#define IDR_MSVCP140           103
#define IDR_MSVCP140_ATOMIC    104
#define IDR_VCRUNTIME140       105
#define IDR_VCRUNTIME140_1     106
#define IDR_README             107
#define IDR_SDL3               109
#define IDR_DISCORD            110
#define IDR_PAYLOAD_SHA256     111   // "<id> <sha256>" per line for every file installed (tools/hash_payload.cmake)

#define IDR_LAUNCHER           112
#define IDR_IMPORTER           113   // the fighter importer as a zip (tools/fighters/bundle.py --zip), in builds that have one

// NOTE: d3dcompiler_47.dll is deliberately NOT shipped: it is inbox on Windows 10 and 11 and is
// not redistributable (the Tom & Jerry installer's rule). The UCRT, d3d11, xinput and xaudio2
// are inbox too.
