cmake_minimum_required(VERSION 3.20)
project(tekken_recomp CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(TTT2_LOCAL_SAVES "Enable the experimental persistent local save container" OFF)

# Recompiler output + XenonRecomp runtime headers (generated / third-party, not in repo).
set(PPC_DIR      "${CMAKE_SOURCE_DIR}/../re/ppc"                       CACHE PATH "generated PPC C++")
set(XENON_UTILS  "${CMAKE_SOURCE_DIR}/../tools/XenonRecomp/XenonUtils" CACHE PATH "ppc_context.h")
set(SIMDE_DIR    "${CMAKE_SOURCE_DIR}/../tools/XenonRecomp/thirdparty/simde" CACHE PATH "simde")
set(TTT2_PPC_OPT_LEVEL "0" CACHE STRING "Optimization level for recompiled PPC code (0, 1, or 2)")
set_property(CACHE TTT2_PPC_OPT_LEVEL PROPERTY STRINGS 0 1 2)
if(NOT TTT2_PPC_OPT_LEVEL MATCHES "^[012]$")
    message(FATAL_ERROR "TTT2_PPC_OPT_LEVEL must be 0, 1, or 2")
endif()

file(GLOB PPC_SOURCES CONFIGURE_DEPENDS
    "${PPC_DIR}/ppc_recomp.*.cpp"
    "${PPC_DIR}/ppc_func_mapping.cpp")

# The recompiled game code, as a static library (Gate 1: it must compile & link).
add_library(tekken_ppc STATIC ${PPC_SOURCES})
target_include_directories(tekken_ppc PRIVATE "${PPC_DIR}" "${XENON_UTILS}" "${SIMDE_DIR}")
# Keep the quick bring-up build at O0; use a separate build directory for performance runs.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    # clang-cl parses bare -O1 as MSVC /O1 (size optimization). Forward the actual
    # Clang level, and undo Debug's /Ob0 explicitly: /Ob2 alone does not clear it.
    if(TTT2_PPC_OPT_LEVEL STREQUAL "0")
        target_compile_options(tekken_ppc PRIVATE -O0)
    else()
        target_compile_options(tekken_ppc PRIVATE "/clang:-O${TTT2_PPC_OPT_LEVEL}" /clang:-finline)
    endif()
else()
    target_compile_options(tekken_ppc PRIVATE "-O${TTT2_PPC_OPT_LEVEL}")
endif()
target_compile_options(tekken_ppc PRIVATE -Wno-everything)
# Host ISA for the recompiled code. With no -march, clang-cl targets baseline x86-64
# (SSE2), so SIMDe emulates every SSSE3/SSE4.1 op the VMX128 translation uses in scalar
# loops - including the pshufb byte swap in every lvx/stvx (191,722 sites) and vsldoi
# (alignr). Measured 2026-10-10: the WMV decoder's hottest function was ~2,800 x86
# instructions, mostly scalar lane loops. x86-64-v2 (SSSE3, SSE4.1/4.2, POPCNT) is the
# Windows 11 24H2 minimum, so it adds no new hardware requirement. The only result-visible
# difference from the portable path: simde_mm_dp_ps (vmsum3/4fp128) becomes native DPPS,
# which sums products pairwise rather than sequentially (last-bit differences possible).
# -ffp-contract=off keeps separate PPC multiply/add instructions unfused on any target.
set(TTT2_PPC_MARCH "x86-64-v2" CACHE STRING "clang -march for recompiled PPC code (empty = compiler default)")
if(TTT2_PPC_MARCH)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        target_compile_options(tekken_ppc PRIVATE "/clang:-march=${TTT2_PPC_MARCH}" /clang:-ffp-contract=off)
    else()
        target_compile_options(tekken_ppc PRIVATE "-march=${TTT2_PPC_MARCH}" -ffp-contract=off)
    endif()
endif()

# XMA audio decoding: a minimal static FFmpeg (C) built from the local download of its source.
enable_language(C)
add_subdirectory(third_party/ffmpeg_xma)

# The runtime executable: minimal host (memory, function table, entry) + kernel import stubs.
file(GLOB RUNTIME_KERNEL CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/runtime/kernel/*.cpp")
add_executable(tekken_recomp
    "${CMAKE_SOURCE_DIR}/src/runtime/main.cpp"
    "${CMAKE_SOURCE_DIR}/src/runtime/runtime_math.cpp"
    "${CMAKE_SOURCE_DIR}/src/runtime/guest_time.cpp"
    "${CMAKE_SOURCE_DIR}/src/runtime/audio_output.cpp"
    "${CMAKE_SOURCE_DIR}/src/runtime/kernel_stubs.gen.cpp"
    ${RUNTIME_KERNEL})
target_include_directories(tekken_recomp PRIVATE
    "${PPC_DIR}" "${XENON_UTILS}" "${SIMDE_DIR}"
    "${CMAKE_SOURCE_DIR}/src/runtime" "${CMAKE_SOURCE_DIR}/src/runtime/kernel"
    "${CMAKE_SOURCE_DIR}/third_party/dr_libs")   # TEKKEN TUNES decoders (kernel/xmp_player.cpp)
target_compile_definitions(tekken_recomp PRIVATE TTT2_LOCAL_SAVES=$<BOOL:${TTT2_LOCAL_SAVES}>)
target_compile_definitions(tekken_recomp PRIVATE TTT2_DRAW_CAPTURE_DIAGNOSTICS=1)
target_compile_definitions(tekken_recomp PRIVATE TTT2_D3D11_MOVIE_BACKEND=1)
# Hardware renderer (gpu_hw_d3d11.h); still opt-in at run time with TTT2_GPU_HW=1 / compare.
target_compile_definitions(tekken_recomp PRIVATE TTT2_GPU_HW_BACKEND=1)
target_link_libraries(tekken_recomp PRIVATE d3d11 dxgi d3dcompiler)
# lounge_video.cpp: GUIDs only, mfplat.dll itself is loaded when a match is watched
target_link_libraries(tekken_recomp PRIVATE mfuuid wmcodecdspuuid)
# The runtime is ~10 hand-written files, so optimising it costs seconds of build time - and it
# carries the software rasterizer, which interprets a pixel shader PER PIXEL and shades about
# 2.5 M pixels a frame. At -O0 that was slow enough that the opening video's white fade-in
# (alpha stepping down ~0.005 per rendered frame, so ~200 frames) never finished inside a run.
# The recompiled PPC library has its own configurable optimization level above.
# (C++ only: the target also compiles game.rc, and rc.exe rejects compiler flags.)
target_compile_options(tekken_recomp PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-O2;-Wno-everything>")
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    # Allow optimized renderer/runtime helpers to inline even in the Debug configuration.
    target_compile_options(tekken_recomp PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/clang:-finline>")
endif()
target_link_libraries(tekken_recomp PRIVATE tekken_ppc xaudio2 ole32 winmm ttt2_ffmpeg bcrypt ws2_32)
# Steam online (kernel/steam_net.cpp, port/ONLINE_PLAN.md): built when the Steamworks SDK sits in
# tools/steamworks_sdk_165 (user-supplied, not part of the repository). steam_api64.dll is
# delay-loaded and copied next to the executable; without it (or without a running Steam
# client) the game falls back to the loopback transport.
set(TTT2_STEAMWORKS "${CMAKE_SOURCE_DIR}/../tools/steamworks_sdk_165/sdk" CACHE PATH "Steamworks SDK (sdk folder)")
if(EXISTS "${TTT2_STEAMWORKS}/public/steam/steam_api.h" AND EXISTS "${TTT2_STEAMWORKS}/redistributable_bin/win64/steam_api64.lib")
    target_include_directories(tekken_recomp PRIVATE "${TTT2_STEAMWORKS}/public")
    target_compile_definitions(tekken_recomp PRIVATE TTT2_HAVE_STEAM=1)
    target_link_libraries(tekken_recomp PRIVATE "${TTT2_STEAMWORKS}/redistributable_bin/win64/steam_api64.lib" delayimp)
    target_link_options(tekken_recomp PRIVATE "/DELAYLOAD:steam_api64.dll")
    add_custom_command(TARGET tekken_recomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TTT2_STEAMWORKS}/redistributable_bin/win64/steam_api64.dll"
                "$<TARGET_FILE_DIR:tekken_recomp>/steam_api64.dll")
    message(STATUS "Steamworks SDK: ${TTT2_STEAMWORKS} (Steam online enabled)")
else()
    target_compile_definitions(tekken_recomp PRIVATE TTT2_HAVE_STEAM=0)
    message(STATUS "Steamworks SDK not found - Steam online disabled")
endif()
# Native input for every controller XInput does not read (kernel/ps_pads.cpp: PlayStation, Switch,
# DirectInput pads and arcade sticks, ...): built when the SDL3 VC development
# package (zlib licence, github.com/libsdl-org/SDL/releases) is unpacked in tools/SDL3-<version>.
# SDL3.dll is delay-loaded and copied next to the executable; without it those pads
# are simply not read natively (XInput, DS4Windows and Steam Input keep working).
set(TTT2_SDL3 "${CMAKE_SOURCE_DIR}/../tools/SDL3-3.4.18" CACHE PATH "SDL3 VC development package")
set(TTT2_SDL3_DLL "${TTT2_SDL3}/lib/x64/SDL3.dll")
if(EXISTS "${TTT2_SDL3}/include/SDL3/SDL.h" AND EXISTS "${TTT2_SDL3}/lib/x64/SDL3.lib" AND EXISTS "${TTT2_SDL3_DLL}")
    set(TTT2_HAVE_SDL ON)
    target_include_directories(tekken_recomp PRIVATE "${TTT2_SDL3}/include")
    target_compile_definitions(tekken_recomp PRIVATE TTT2_HAVE_SDL=1)
    target_link_libraries(tekken_recomp PRIVATE "${TTT2_SDL3}/lib/x64/SDL3.lib" delayimp)
    target_link_options(tekken_recomp PRIVATE "/DELAYLOAD:SDL3.dll")
    add_custom_command(TARGET tekken_recomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TTT2_SDL3_DLL}" "$<TARGET_FILE_DIR:tekken_recomp>/SDL3.dll")
    message(STATUS "SDL3: ${TTT2_SDL3} (native controller input enabled)")
else()
    set(TTT2_HAVE_SDL OFF)
    target_compile_definitions(tekken_recomp PRIVATE TTT2_HAVE_SDL=0)
    message(STATUS "SDL3 not found - native controller input (PlayStation, Switch, DirectInput) disabled")
endif()
# Discord Join / invite (kernel/discord_presence.cpp): built when the Discord Social SDK sits in
# tools/discord_social_sdk or tools/DiscordSocialSdk-<version>/discord_social_sdk (user-supplied
# from the Discord Developer Portal, not part of the repository: the SDK Terms do not allow
# publishing it). discord_partner_sdk.dll is delay-loaded and copied next to the executable.
# The Application ID comes from TTT2_DISCORD_APP_ID (this build directory's cache, never the
# repository) or [Discord] ApplicationId in settings.ini.
set(TTT2_DISCORD_SDK_DEFAULT "${CMAKE_SOURCE_DIR}/../tools/discord_social_sdk")
if(NOT EXISTS "${TTT2_DISCORD_SDK_DEFAULT}/include/discordpp.h")
    file(GLOB TTT2_DISCORD_SDK_FOUND "${CMAKE_SOURCE_DIR}/../tools/DiscordSocialSdk-*/discord_social_sdk")
    if(TTT2_DISCORD_SDK_FOUND)
        list(SORT TTT2_DISCORD_SDK_FOUND)
        list(REVERSE TTT2_DISCORD_SDK_FOUND)
        list(GET TTT2_DISCORD_SDK_FOUND 0 TTT2_DISCORD_SDK_DEFAULT)
    endif()
endif()
set(TTT2_DISCORD_SDK "${TTT2_DISCORD_SDK_DEFAULT}" CACHE PATH "Discord Social SDK (discord_social_sdk folder)")
set(TTT2_DISCORD_APP_ID "" CACHE STRING "Discord Application ID built into the game (empty: settings.ini only)")
set(TTT2_DISCORD_DLL "${TTT2_DISCORD_SDK}/bin/release/discord_partner_sdk.dll")
if(NOT TTT2_DISCORD_APP_ID MATCHES "^[0-9]*$")
    message(FATAL_ERROR "TTT2_DISCORD_APP_ID must be the numeric Application ID (or empty)")
endif()
if(EXISTS "${TTT2_DISCORD_SDK}/include/discordpp.h" AND EXISTS "${TTT2_DISCORD_SDK}/lib/release/discord_partner_sdk.lib"
   AND EXISTS "${TTT2_DISCORD_DLL}")
    set(TTT2_HAVE_DISCORD ON)
    target_include_directories(tekken_recomp PRIVATE "${TTT2_DISCORD_SDK}/include")
    target_compile_definitions(tekken_recomp PRIVATE TTT2_HAVE_DISCORD=1)
    if(TTT2_DISCORD_APP_ID)
        target_compile_definitions(tekken_recomp PRIVATE TTT2_DISCORD_APP_ID=${TTT2_DISCORD_APP_ID}ull)
    endif()
    target_link_libraries(tekken_recomp PRIVATE "${TTT2_DISCORD_SDK}/lib/release/discord_partner_sdk.lib" delayimp)
    target_link_options(tekken_recomp PRIVATE "/DELAYLOAD:discord_partner_sdk.dll")
    add_custom_command(TARGET tekken_recomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TTT2_DISCORD_DLL}"
                "$<TARGET_FILE_DIR:tekken_recomp>/discord_partner_sdk.dll")
    if(TTT2_DISCORD_APP_ID)
        message(STATUS "Discord Social SDK: ${TTT2_DISCORD_SDK} (Discord Join enabled, Application ID set)")
    else()
        message(STATUS "Discord Social SDK: ${TTT2_DISCORD_SDK} (Discord Join enabled; Application ID from settings.ini)")
    endif()
else()
    set(TTT2_HAVE_DISCORD OFF)
    target_compile_definitions(tekken_recomp PRIVATE TTT2_HAVE_DISCORD=0)
    message(STATUS "Discord Social SDK not found - Discord Join disabled")
endif()
# The Discord Social SDK Terms let the DLL ship integrated with the game; OFF leaves it out of
# the installer (the game then simply has no Discord Join).
option(TTT2_BUNDLE_DISCORD "Bundle discord_partner_sdk.dll in the installer" ON)
# Emit a linker map so faulting PC RVAs can be resolved to guest functions during bring-up.
target_link_options(tekken_recomp PRIVATE "/MAP:tekken_recomp.map")
# Community servers (kernel/community_*.cpp): TLS through SChannel, the server key's hash through CNG.
target_link_libraries(tekken_recomp PRIVATE secur32 crypt32)

# community_net_test: the community-server client (TLS + pinning, sessions, invites, GIN, the server list) against a
# running ttt2-server - port/tools/community_net_test.cpp. Built with warnings on; no game code.
add_executable(community_net_test
    "${CMAKE_SOURCE_DIR}/tools/community_net_test.cpp"
    "${CMAKE_SOURCE_DIR}/src/runtime/kernel/community_net.cpp"
    "${CMAKE_SOURCE_DIR}/src/runtime/kernel/server_list.cpp"
    "${CMAKE_SOURCE_DIR}/src/runtime/kernel/community_tls.cpp")
target_include_directories(community_net_test PRIVATE "${CMAKE_SOURCE_DIR}/src/runtime/kernel")
target_compile_options(community_net_test PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-O2;-W4>")
target_link_libraries(community_net_test PRIVATE ws2_32 secur32 crypt32 bcrypt)
target_compile_definitions(community_net_test PRIVATE _CRT_SECURE_NO_WARNINGS)

# --- Version, icon -------------------------------------------------------------------------
# One version for the game executable's VERSIONINFO, the installer and Add or remove programs.
set(TTT2_VERSION "0.2.30")
string(REPLACE "." "," TTT2_VERSION_COMMAS "${TTT2_VERSION},0")
# In-game updates (updater.cpp): the GitLab project (and its copy on the git.8gramlabs.com forge) whose latest release is offered. A release's
# version is read from its tag or its name and must be higher than TTT2_VERSION to be offered.
set(TTT2_UPDATE_REPO "octagram-labs-group/TTT2-Recomp" CACHE STRING "GitLab group/project the in-game updater checks")
# The second source, asked at the same time (the higher version wins); empty turns it off.
set(TTT2_UPDATE_FORGE_REPO "8gramlabs/TTT2-Recomp" CACHE STRING "git.8gramlabs.com owner/name the in-game updater also checks")
target_compile_definitions(tekken_recomp PRIVATE TTT2_VERSION_STR="${TTT2_VERSION}" TTT2_UPDATE_REPO="${TTT2_UPDATE_REPO}"
                           TTT2_UPDATE_FORGE_REPO="${TTT2_UPDATE_FORGE_REPO}")
target_link_libraries(tekken_recomp PRIVATE winhttp)
# Original art (port/tools/make_icon.py), not the game's.
set(TTT2_SETUP_ICON "${CMAKE_SOURCE_DIR}/src/setup/ttt2.ico")
# GRAPHICS SETTINGS' SMAA (iryoku, MIT) and FSR 1 (AMD FidelityFX, MIT) shader sources ride in
# game.rc as RCDATA; the renderer compiles them when first switched on. SMAA's lookup textures
# are C arrays (third_party/smaa/*Tex.h).
set(TTT2_SMAA_DIR "${CMAKE_SOURCE_DIR}/third_party/smaa")
set(TTT2_FSR1_DIR "${CMAKE_SOURCE_DIR}/third_party/fsr1")
target_include_directories(tekken_recomp PRIVATE "${TTT2_SMAA_DIR}")
configure_file(src/runtime/game.rc.in "${CMAKE_BINARY_DIR}/game.rc" @ONLY)
set_source_files_properties("${CMAKE_BINARY_DIR}/game.rc" PROPERTIES OBJECT_DEPENDS
    "${TTT2_SETUP_ICON};${TTT2_SMAA_DIR}/SMAA.hlsl;${TTT2_FSR1_DIR}/ffx_a.h;${TTT2_FSR1_DIR}/ffx_fsr1.h")
target_sources(tekken_recomp PRIVATE "${CMAKE_BINARY_DIR}/game.rc")

# --- Launcher (ttt2_launcher) ------------------------------------------------------------------
# A small window beside the game: starts it, and brings the Wii U version's costumes over from the player's own .wua
# (src/launcher). /MT: it needs no VC++ redist. Build: tools\build_launcher.cmd.
set(TTT2_LAUNCHER_MANIFEST "${CMAKE_SOURCE_DIR}/src/launcher/launcher.manifest")
# The window of the launcher and the installer (src/ui): original pictures, carried by both programs.
set(TTT2_ART "${CMAKE_SOURCE_DIR}/src/ui/art")
set(TTT2_ART_RC "IDR_ART_ARENA RCDATA \"${TTT2_ART}/arena.jpg\"\nIDR_ART_LOGO RCDATA \"${TTT2_ART}/logo.png\"\nIDR_ART_BAG RCDATA \"${TTT2_ART}/bag.png\"\n")
set(TTT2_ART_FILES "${TTT2_ART}/arena.jpg;${TTT2_ART}/logo.png;${TTT2_ART}/bag.png")
set(TTT2_UI_LIBS d2d1 dwrite windowscodecs winmm dwmapi)
configure_file(src/launcher/launcher.rc.in "${CMAKE_BINARY_DIR}/launcher.rc" @ONLY)
set_source_files_properties("${CMAKE_BINARY_DIR}/launcher.rc" PROPERTIES OBJECT_DEPENDS "${TTT2_SETUP_ICON};${TTT2_LAUNCHER_MANIFEST};${TTT2_ART_FILES};${TTT2_ART}/steam_tall.jpg;${TTT2_ART}/steam_wide.jpg")
add_executable(ttt2_launcher WIN32 EXCLUDE_FROM_ALL src/launcher/launcher_main.cpp src/launcher/wiiu_import.cpp
    src/launcher/fighters.cpp src/launcher/net_block.cpp
    src/launcher/steam_library.cpp src/runtime/kernel/updater.cpp src/ui/stage_ui.cpp src/ui/other_pads.cpp
    third_party/miniz/miniz.c third_party/zstd/zstddeclib.c "${CMAKE_BINARY_DIR}/launcher.rc")
target_compile_definitions(ttt2_launcher PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS
                           TTT2_VERSION_STR="${TTT2_VERSION}" TTT2_UPDATE_REPO="${TTT2_UPDATE_REPO}" TTT2_UPDATE_FORGE_REPO="${TTT2_UPDATE_FORGE_REPO}")
target_compile_options(ttt2_launcher PRIVATE -O2 $<$<COMPILE_LANGUAGE:C>:-Wno-everything>)
target_include_directories(ttt2_launcher PRIVATE src third_party)
target_link_libraries(ttt2_launcher PRIVATE user32 gdi32 shell32 ole32 oleaut32 uuid advapi32 ${TTT2_UI_LIBS})
target_link_options(ttt2_launcher PRIVATE /MANIFEST:NO)       # the manifest is in the .rc
set_property(TARGET ttt2_launcher PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
set_target_properties(ttt2_launcher PROPERTIES OUTPUT_NAME "TTT2 Launcher")
set(TTT2_LAUNCHER_EXE "${CMAKE_BINARY_DIR}/TTT2 Launcher.exe")

# --- XMA sounds for the fighter importer (tools/fighters/xma.cpp, bundle.py) -------------------
add_executable(ttt2_xma EXCLUDE_FROM_ALL tools/fighters/xma.cpp)
target_include_directories(ttt2_xma PRIVATE src)
target_link_libraries(ttt2_xma PRIVATE ttt2_ffmpeg bcrypt)
target_compile_definitions(ttt2_xma PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(ttt2_xma PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-O2>)
# (the C runtime as a DLL, like ttt2_ffmpeg: vcruntime140.dll is beside the importer's Python)
set_target_properties(ttt2_xma PROPERTIES OUTPUT_NAME "xma")

# --- Installer (ttt2_setup) ------------------------------------------------------------------
# Modeled on the Tom & Jerry port's tj_setup. It ships NO game data: the player supplies their
# own disc image + Title Update 3 and the installer builds game\ from them (src/setup/*). /MT so
# the installer itself needs no VC++ redist. Build: tools\build_setup.cmd (after build_port.cmd).
#
# The shipped game exe is tekken_recomp.exe with its PE subsystem switched to WINDOWS (no console
# window; installed mode logs to %LOCALAPPDATA%\TTT2Recomp\log.txt, see main.cpp InstalledLayout).
# The dev exe stays a console program so run_port.cmd / the test scripts keep their stderr.
set(TTT2_PAYLOAD_DIR "${CMAKE_BINARY_DIR}/payload")
set(TTT2_GAME_EXE "${TTT2_PAYLOAD_DIR}/Tekken Tag Tournament 2.exe")
set(TTT2_README_TXT "${CMAKE_SOURCE_DIR}/tools/dist_README.txt")
set(TTT2_STEAM_DLL "${TTT2_STEAMWORKS}/redistributable_bin/win64/steam_api64.dll")
set(XENON_THIRDPARTY "${XENON_UTILS}/../thirdparty")
find_program(TTT2_EDITBIN editbin)
file(GLOB TTT2_CRT_DIRS "C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Redist/MSVC/*/x64/Microsoft.VC*.CRT")
list(SORT TTT2_CRT_DIRS)
list(REVERSE TTT2_CRT_DIRS)
if(TTT2_CRT_DIRS AND TTT2_EDITBIN AND EXISTS "${TTT2_STEAM_DLL}" AND EXISTS "${XENON_UTILS}/xex_patcher.cpp")
    list(GET TTT2_CRT_DIRS 0 TTT2_CRT_DIR)
    set(CRT_MSVCP140        "${TTT2_CRT_DIR}/msvcp140.dll")
    set(CRT_MSVCP140_ATOMIC "${TTT2_CRT_DIR}/msvcp140_atomic_wait.dll")
    set(CRT_VCRUNTIME140    "${TTT2_CRT_DIR}/vcruntime140.dll")
    set(CRT_VCRUNTIME140_1  "${TTT2_CRT_DIR}/vcruntime140_1.dll")
    # Optional payload files: an .rc line each, and a define so payload.cpp lists them.
    set(TTT2_OPTIONAL_PAYLOAD_RC "")
    set(TTT2_OPTIONAL_PAYLOAD_FILES "")
    if(TTT2_HAVE_SDL)
        string(APPEND TTT2_OPTIONAL_PAYLOAD_RC "IDR_SDL3               RCDATA  \"${TTT2_SDL3_DLL}\"\n")
        list(APPEND TTT2_OPTIONAL_PAYLOAD_FILES "${TTT2_SDL3_DLL}")
    endif()
    set(TTT2_PAYLOAD_DISCORD OFF)
    if(TTT2_HAVE_DISCORD AND TTT2_BUNDLE_DISCORD)
        set(TTT2_PAYLOAD_DISCORD ON)
        string(APPEND TTT2_OPTIONAL_PAYLOAD_RC "IDR_DISCORD            RCDATA  \"${TTT2_DISCORD_DLL}\"\n")
        list(APPEND TTT2_OPTIONAL_PAYLOAD_FILES "${TTT2_DISCORD_DLL}")
    endif()

    # The fighter importer, unpacked into the folder "fighter importer" (payload.cpp). Made by hand before a release:
    #   python tools/fighters/bundle.py <new folder> --llvm <llvm-mingw>/bin --xma <build>/xma.exe --crt <VC redist>/x64/Microsoft.VC143.CRT --zip tools/fighters/native/importer.zip
    set(TTT2_IMPORTER_ZIP "${CMAKE_SOURCE_DIR}/tools/fighters/native/importer.zip")
    if(EXISTS "${TTT2_IMPORTER_ZIP}")
        string(APPEND TTT2_OPTIONAL_PAYLOAD_RC "IDR_IMPORTER           RCDATA  \"${TTT2_IMPORTER_ZIP}\"\n")
        list(APPEND TTT2_OPTIONAL_PAYLOAD_FILES "${TTT2_IMPORTER_ZIP}")
        set(TTT2_PAYLOAD_IMPORTER ON)
        message(STATUS "installer: with the fighter importer")
    else()
        set(TTT2_IMPORTER_ZIP "")
        set(TTT2_PAYLOAD_IMPORTER OFF)
        message(STATUS "installer: WITHOUT the fighter importer (tools/fighters/bundle.py --zip)")
    endif()

    # The Fighting Lounge's level (lounge/environments/<name>/: the .glb and its textures), installed next to the game
    # exe under the same paths (lounge_native.cpp looks there). One resource each, ids from 300 in sorted order; the
    # table payload.cpp writes them from is generated (lounge_payload.inc). All of it is original work
    # (FIGHTING_LOUNGE_ASSET_CREDITS.md), nothing from the game.
    set(TTT2_LOUNGE_ROOT "${CMAKE_SOURCE_DIR}/../lounge")
    file(GLOB_RECURSE TTT2_LOUNGE_RELATIVE RELATIVE "${TTT2_LOUNGE_ROOT}" CONFIGURE_DEPENDS
         "${TTT2_LOUNGE_ROOT}/environments/*.glb" "${TTT2_LOUNGE_ROOT}/environments/*.png")
    # only what the game loads: the level file and its textures (not the preview and engine-view pictures beside them)
    list(FILTER TTT2_LOUNGE_RELATIVE INCLUDE REGEX "^environments/[^/]+/([^/]+[.]glb|textures/[^/]+[.]png)$")
    list(SORT TTT2_LOUNGE_RELATIVE)
    set(TTT2_LOUNGE_TABLE "// Generated by CMake: the lounge files the installer carries (resource id, path under the install folder).\n")
    set(TTT2_LOUNGE_HASH_ARGS "")
    set(TTT2_LOUNGE_IDS "")
    set(TTT2_LOUNGE_ID 300)
    foreach(relative ${TTT2_LOUNGE_RELATIVE})
        if(NOT relative MATCHES "^[A-Za-z0-9_./-]+$")
            message(FATAL_ERROR "lounge file name not plain ASCII: ${relative}")
        endif()
        get_filename_component(absolute "${TTT2_LOUNGE_ROOT}/${relative}" ABSOLUTE)
        string(REPLACE "/" "\\\\" windows "lounge/${relative}")
        string(APPEND TTT2_OPTIONAL_PAYLOAD_RC "${TTT2_LOUNGE_ID}                    RCDATA  \"${absolute}\"\n")
        string(APPEND TTT2_LOUNGE_TABLE "{ ${TTT2_LOUNGE_ID}, L\"${windows}\" },\n")
        list(APPEND TTT2_OPTIONAL_PAYLOAD_FILES "${absolute}")
        list(APPEND TTT2_LOUNGE_HASH_ARGS "-DF${TTT2_LOUNGE_ID}=${absolute}")
        list(APPEND TTT2_LOUNGE_IDS ${TTT2_LOUNGE_ID})
        math(EXPR TTT2_LOUNGE_ID "${TTT2_LOUNGE_ID} + 1")
    endforeach()
    list(LENGTH TTT2_LOUNGE_RELATIVE TTT2_LOUNGE_COUNT)
    if(TTT2_LOUNGE_COUNT LESS 2)
        message(FATAL_ERROR "installer: the lounge level is missing (${TTT2_LOUNGE_ROOT}/environments)")
    endif()
    string(REPLACE ";" "," TTT2_LOUNGE_ID_LIST "${TTT2_LOUNGE_IDS}")
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated/setup")
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/generated/setup/lounge_payload.inc" CONTENT "${TTT2_LOUNGE_TABLE}")
    message(STATUS "installer: ${TTT2_LOUNGE_COUNT} lounge files")

    add_custom_command(OUTPUT "${TTT2_GAME_EXE}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${TTT2_PAYLOAD_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:tekken_recomp>" "${TTT2_GAME_EXE}"
        COMMAND "${TTT2_EDITBIN}" /nologo /SUBSYSTEM:WINDOWS "${TTT2_GAME_EXE}"
        DEPENDS tekken_recomp
        COMMENT "Game executable for the installer (GUI subsystem)"
        VERBATIM)
    # The checksums of everything the installer carries (it checks them before and after writing each file): the
    # optional SDL3 / Discord files too, when this build carries them.
    set(TTT2_PAYLOAD_HASHES "${TTT2_PAYLOAD_DIR}/payload.sha256")
    set(TTT2_HASH_SDL3 "")
    set(TTT2_HASH_DISCORD "")
    if(TTT2_HAVE_SDL)
        set(TTT2_HASH_SDL3 "${TTT2_SDL3_DLL}")
    endif()
    if(TTT2_PAYLOAD_DISCORD)
        set(TTT2_HASH_DISCORD "${TTT2_DISCORD_DLL}")
    endif()
    add_custom_command(OUTPUT "${TTT2_PAYLOAD_HASHES}"
        COMMAND ${CMAKE_COMMAND} "-DOUT=${TTT2_PAYLOAD_HASHES}" "-DF101=${TTT2_GAME_EXE}" "-DF102=${TTT2_STEAM_DLL}"
                "-DF103=${CRT_MSVCP140}" "-DF104=${CRT_MSVCP140_ATOMIC}" "-DF105=${CRT_VCRUNTIME140}"
                "-DF106=${CRT_VCRUNTIME140_1}" "-DF107=${TTT2_README_TXT}" "-DF112=${TTT2_LAUNCHER_EXE}" "-DF109=${TTT2_HASH_SDL3}"
                "-DF110=${TTT2_HASH_DISCORD}" "-DF113=${TTT2_IMPORTER_ZIP}" ${TTT2_LOUNGE_HASH_ARGS} "-DEXTRA=${TTT2_LOUNGE_ID_LIST}"
                -P "${CMAKE_SOURCE_DIR}/tools/hash_payload.cmake"
        DEPENDS "${TTT2_GAME_EXE}" "${TTT2_STEAM_DLL}" "${CRT_MSVCP140}" "${CRT_MSVCP140_ATOMIC}" "${CRT_VCRUNTIME140}"
                "${CRT_VCRUNTIME140_1}" "${TTT2_README_TXT}" ttt2_launcher "${TTT2_LAUNCHER_EXE}" ${TTT2_OPTIONAL_PAYLOAD_FILES}
                "${CMAKE_SOURCE_DIR}/tools/hash_payload.cmake"
        COMMENT "Installer payload checksums"
        VERBATIM)
    add_custom_target(ttt2_game_exe DEPENDS "${TTT2_GAME_EXE}" "${TTT2_PAYLOAD_HASHES}")

    # Disc / title-update readers + XenonUtils' XEX delta patcher (MIT) and its dependencies.
    add_library(ttt2_setup_core STATIC
        src/setup/xdvdfs.cpp
        src/setup/stfs.cpp
        src/setup/dlc_install.cpp
        src/setup/game_data.cpp
        "${XENON_UTILS}/xex_patcher.cpp"
        "${XENON_UTILS}/memory_mapped_file.cpp"
        "${XENON_THIRDPARTY}/libmspack/libmspack/mspack/lzxd.c"
        "${XENON_THIRDPARTY}/tiny-AES-c/aes.c")
    target_include_directories(ttt2_setup_core PUBLIC src PRIVATE
        "${XENON_UTILS}"
        "${XENON_THIRDPARTY}/libmspack/libmspack/mspack"
        "${XENON_THIRDPARTY}/tiny-AES-c"
        "${XENON_THIRDPARTY}/TinySHA1")
    target_compile_definitions(ttt2_setup_core PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(ttt2_setup_core PRIVATE -O2 -Wno-everything)
    set_property(TARGET ttt2_setup_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")

    # ttt2_setup: the shipped installer (requireAdministrator). ttt2_setup_probe: the same
    # program as asInvoker, so `/silent <iso> <tu> <folder>` can be scripted into a test folder.
    foreach(variant ttt2_setup ttt2_setup_probe)
        if(variant STREQUAL "ttt2_setup")
            set(TTT2_UAC_LEVEL "requireAdministrator")
        else()
            set(TTT2_UAC_LEVEL "asInvoker")
        endif()
        set(TTT2_SETUP_MANIFEST "${CMAKE_BINARY_DIR}/${variant}.manifest")
        configure_file(src/setup/setup.manifest.in "${TTT2_SETUP_MANIFEST}" @ONLY)
        configure_file(src/setup/payload.rc.in "${CMAKE_BINARY_DIR}/${variant}.rc" @ONLY)
        # The .rc pulls these in by PATH: without OBJECT_DEPENDS a rebuilt game exe would not
        # relink the installer, which would silently ship the previous build (T&J lesson).
        set_source_files_properties("${CMAKE_BINARY_DIR}/${variant}.rc" PROPERTIES OBJECT_DEPENDS
            "${TTT2_GAME_EXE};${TTT2_LAUNCHER_EXE};${TTT2_PAYLOAD_HASHES};${TTT2_SETUP_ICON};${TTT2_ART_FILES};${TTT2_README_TXT};${TTT2_STEAM_DLL};${TTT2_SETUP_MANIFEST};${TTT2_OPTIONAL_PAYLOAD_FILES}")
        add_executable(${variant} WIN32
            src/setup/setup_main.cpp
            src/setup/payload.cpp
            third_party/miniz/miniz.c
            src/ui/stage_ui.cpp
            src/ui/other_pads.cpp
            "${CMAKE_BINARY_DIR}/${variant}.rc")
        add_dependencies(${variant} ttt2_game_exe)
        target_include_directories(${variant} PRIVATE "${CMAKE_BINARY_DIR}/generated")
        target_link_libraries(${variant} PRIVATE ttt2_setup_core shell32 ole32 shlwapi advapi32 uuid bcrypt ${TTT2_UI_LIBS})
        target_compile_definitions(${variant} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
                                   TTT2_VERSION_STR="${TTT2_VERSION}"
                                   TTT2_PAYLOAD_SDL3=$<BOOL:${TTT2_HAVE_SDL}>
                                   TTT2_PAYLOAD_IMPORTER=$<BOOL:${TTT2_PAYLOAD_IMPORTER}>
                                   TTT2_PAYLOAD_DISCORD=$<BOOL:${TTT2_PAYLOAD_DISCORD}>)
        target_compile_options(${variant} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-O2>" "$<$<COMPILE_LANGUAGE:C>:-O2>" "$<$<COMPILE_LANGUAGE:C>:-Wno-everything>")
        target_link_options(${variant} PRIVATE /MANIFEST:NO)   # the manifest is in the .rc
        set_property(TARGET ${variant} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        set_target_properties(${variant} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/setup")
    endforeach()
    message(STATUS "installer: ttt2_setup available (CRT ${TTT2_CRT_DIR})")
else()
    message(STATUS "installer: unavailable (needs the x64 VC++ redist, editbin, the Steamworks SDK and XenonUtils)")
endif()
