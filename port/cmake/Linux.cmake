# Native Linux x86_64 build (included from port/CMakeLists.txt; the Windows build never reads this).
#
# The game code, the GPU frontend and the D3D11 backend are the same sources as on Windows:
# D3D11 runs on DXVK Native (Vulkan), HLSL is compiled by vkd3d-shader, and the window, input
# and audio go through SDL3. The Win32 calls the runtime makes for threads, locks, time and
# files are provided by port/src/runtime/linux (win32_compat.h); guest memory protection,
# write-watch and fault handling use the host_vm / host_fault layer from PR #47 (iotlineage).
# Windows-only features are compiled out here: the installer and in-game updater, Discord,
# the D3D11/GDI Fighting Lounge presenter (the lounge's native list is used instead).
# Build steps: BUILDING.md, "Linux".
enable_language(C)

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "The Linux build needs Clang (the generated PPC code uses Clang builtins): -DCMAKE_CXX_COMPILER=clang++")
endif()
find_package(SDL3 3.2.0 REQUIRED CONFIG)
find_package(OpenSSL 3.0 REQUIRED)
find_package(Threads REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(PPC_DIR     "${CMAKE_SOURCE_DIR}/../re/ppc"                             CACHE PATH "generated PPC C++")
set(XENON_UTILS "${CMAKE_SOURCE_DIR}/../tools/XenonRecomp/XenonUtils"       CACHE PATH "ppc_context.h")
set(SIMDE_DIR   "${CMAKE_SOURCE_DIR}/../tools/XenonRecomp/thirdparty/simde" CACHE PATH "simde")
set(FFMPEG_SRC   "${CMAKE_SOURCE_DIR}/../tools/ffmpeg_dl/FFmpeg-n7.1"        CACHE PATH "FFmpeg n7.1 source")
set(FFMPEG_BUILD "${CMAKE_SOURCE_DIR}/../tools/ffmpeg_dl/build-linux"        CACHE PATH "FFmpeg configure output (Linux)")
set(TTT2_DXVK_NATIVE_ROOT "" CACHE PATH "DXVK Native install prefix (lib/libdxvk_d3d11.so)")
set(TTT2_DXVK_NATIVE_INCLUDE "" CACHE PATH "DXVK Native source include/native (directx/, windows/)")
set(TTT2_VKD3D_ROOT "" CACHE PATH "vkd3d install prefix (include/vkd3d, lib/libvkd3d-shader.so)")
set(TTT2_OPENH264 "" CACHE PATH "openh264 source tree with libopenh264.a built (H.264 for the lounge screen and PAIR PLAY)")
set(TTT2_STEAMWORKS "${CMAKE_SOURCE_DIR}/../tools/steamworks_sdk_165/sdk" CACHE PATH "Steamworks SDK (sdk folder)")
set(TTT2_PPC_OPT_LEVEL "1" CACHE STRING "Optimization level for recompiled PPC code (0, 1, or 2)")
set(TTT2_PPC_MARCH "x86-64-v2" CACHE STRING "-march for recompiled PPC code")
set(TTT2_PPC_PREBUILT "" CACHE FILEPATH "Existing Linux PPC archive (skips compiling re/ppc)")

# Keep local paths out of the binary (asserts and __FILE__).
add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=port" "-ffile-prefix-map=${CMAKE_BINARY_DIR}=build")

# clang-cl defaults that change generated code: no strict aliasing (-relaxed-aliasing) and MSVC
# volatile (acquire / release). The Windows build gets both implicitly; the generated PPC code's
# loads and stores are volatile, so these keep both builds' code alike.
set(TTT2_MSVC_SEMANTICS -fno-strict-aliasing -fms-volatile)

# --- Recompiled game code -------------------------------------------------------------------
if(TTT2_PPC_PREBUILT)
    add_library(tekken_ppc STATIC IMPORTED GLOBAL)
    set_target_properties(tekken_ppc PROPERTIES IMPORTED_LOCATION "${TTT2_PPC_PREBUILT}")
else()
    file(GLOB PPC_SOURCES CONFIGURE_DEPENDS "${PPC_DIR}/ppc_recomp.*.cpp" "${PPC_DIR}/ppc_func_mapping.cpp")
    if(NOT PPC_SOURCES)
        message(FATAL_ERROR "Generated PPC sources are missing in ${PPC_DIR}")
    endif()
    # Some generated units exceed 50 MB; split those at function boundaries so one clang
    # process does not need several GB (tools/split_ppc_units.py, from PR #47).
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/split_ppc_units.py"
            --output-dir "${CMAKE_BINARY_DIR}/ppc_split" --threshold-bytes 4194304 --chunk-bytes 2097152
            ${PPC_SOURCES}
        OUTPUT_VARIABLE _ttt2_ppc_lines ERROR_VARIABLE _ttt2_ppc_err RESULT_VARIABLE _ttt2_ppc_res
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT _ttt2_ppc_res EQUAL 0 OR _ttt2_ppc_lines STREQUAL "")
        message(FATAL_ERROR "Cannot split generated PPC units: ${_ttt2_ppc_err}")
    endif()
    string(REPLACE "\n" ";" PPC_COMPILE_SOURCES "${_ttt2_ppc_lines}")
    add_library(tekken_ppc STATIC ${PPC_COMPILE_SOURCES})
    target_include_directories(tekken_ppc PRIVATE "${PPC_DIR}" "${XENON_UTILS}" "${SIMDE_DIR}")
    set_target_properties(tekken_ppc PROPERTIES CXX_EXTENSIONS OFF)
    # Same code generation as the Windows release (O1, x86-64-v2, no FMA contraction), so both
    # simulate the same frames for rollback / lockstep online play.
    target_compile_options(tekken_ppc PRIVATE "-O${TTT2_PPC_OPT_LEVEL}" "-march=${TTT2_PPC_MARCH}"
        -ffp-contract=off -Wno-everything ${TTT2_MSVC_SEMANTICS})
    target_compile_options(tekken_ppc PRIVATE -finline)
endif()

# --- XMA decoding (FFmpeg subset, configured by tools/configure_ffmpeg_linux.sh) --------------
add_subdirectory(third_party/ffmpeg_xma)

# --- Runtime ---------------------------------------------------------------------------------
set(RT "${CMAKE_SOURCE_DIR}/src/runtime")
file(GLOB RUNTIME_KERNEL CONFIGURE_DEPENDS "${RT}/kernel/*.cpp")
# Windows-only parts, replaced by linux/updater_linux.cpp and linux/lounge_view_linux.cpp: the
# in-game updater (it downloads and runs the Windows installer) and the GDI lounge painter.
# (discord_presence.cpp builds without the Discord SDK: TTT2_HAVE_DISCORD=0.)
foreach(_excluded updater.cpp lounge_view.cpp)
    list(REMOVE_ITEM RUNTIME_KERNEL "${RT}/kernel/${_excluded}")
endforeach()
file(GLOB RUNTIME_LINUX CONFIGURE_DEPENDS "${RT}/linux/*.cpp")
list(REMOVE_ITEM RUNTIME_LINUX "${RT}/linux/setup_stubs.cpp")   # ttt2_setup only

# Kernel import stubs for every Xbox import without a real implementation (generated here, so
# a new real import can never collide with a stale stub).
set(TTT2_KERNEL_STUBS "${CMAKE_BINARY_DIR}/generated/kernel_stubs.gen.cpp")
file(GLOB _ttt2_runtime_inputs CONFIGURE_DEPENDS "${RT}/*.cpp" "${RT}/kernel/*.cpp" "${RT}/linux/*.cpp")
add_custom_command(OUTPUT "${TTT2_KERNEL_STUBS}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen_kernel_stubs.py"
        --ppc-dir "${PPC_DIR}" --runtime "${RT}" --output "${TTT2_KERNEL_STUBS}"
    DEPENDS "${CMAKE_SOURCE_DIR}/tools/gen_kernel_stubs.py" ${_ttt2_runtime_inputs}
    VERBATIM COMMENT "Generating Xbox import stubs")

add_executable(tekken_recomp
    "${RT}/main.cpp"
    "${RT}/runtime_math.cpp"
    "${RT}/guest_time.cpp"
    "${RT}/audio_output.cpp"
    "${RT}/native_d3dcompiler.cpp"
    "${TTT2_KERNEL_STUBS}"
    ${RUNTIME_KERNEL}
    ${RUNTIME_LINUX})
# linux/include first: its windows.h (and friends) adds the Win32 subset the runtime uses on top
# of DXVK Native's Windows ABI headers.
target_include_directories(tekken_recomp PRIVATE
    "${RT}/linux/include"
    "${TTT2_DXVK_NATIVE_INCLUDE}/directx" "${TTT2_DXVK_NATIVE_INCLUDE}/windows"
    "${TTT2_VKD3D_ROOT}/include/vkd3d"
    "${PPC_DIR}" "${XENON_UTILS}" "${SIMDE_DIR}"
    "${RT}" "${RT}/kernel" "${RT}/linux"
    "${CMAKE_SOURCE_DIR}/third_party/dr_libs"
    "${CMAKE_SOURCE_DIR}/third_party/smaa" "${CMAKE_BINARY_DIR}/generated")
set(TTT2_VERSION "0.2.26")     # keep in step with TTT2_VERSION in port/CMakeLists.txt
target_compile_definitions(tekken_recomp PRIVATE
    TTT2_LOCAL_SAVES=1 TTT2_DRAW_CAPTURE_DIAGNOSTICS=1 TTT2_D3D11_MOVIE_BACKEND=1 TTT2_GPU_HW_BACKEND=1
    TTT2_HAVE_DISCORD=0 TTT2_HAVE_SDL=1
    TTT2_VERSION_STR="${TTT2_VERSION}" TTT2_UPDATE_REPO="octagram-labs-group/TTT2-Recomp"
    TTT2_UPDATE_FORGE_REPO="8gramlabs/TTT2-Recomp")
# -fdeclspec: __declspec(noinline) etc.; msvc_crt.h: the MSVC CRT spellings in every file.
target_compile_options(tekken_recomp PRIVATE -O2 -Wno-everything -fdeclspec ${TTT2_MSVC_SEMANTICS}
    "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${RT}/linux/msvc_crt.h>")
set_source_files_properties("${TTT2_KERNEL_STUBS}" PROPERTIES GENERATED TRUE)

# DXVK Native (D3D11/DXGI on Vulkan), vkd3d-shader (D3DCompile)
find_library(TTT2_DXVK_D3D11 dxvk_d3d11 HINTS "${TTT2_DXVK_NATIVE_ROOT}/lib" "${TTT2_DXVK_NATIVE_ROOT}/lib/x86_64-linux-gnu" REQUIRED)
find_library(TTT2_DXVK_DXGI  dxvk_dxgi  HINTS "${TTT2_DXVK_NATIVE_ROOT}/lib" "${TTT2_DXVK_NATIVE_ROOT}/lib/x86_64-linux-gnu" REQUIRED)
find_library(TTT2_VKD3D_SHADER vkd3d-shader HINTS "${TTT2_VKD3D_ROOT}/lib" REQUIRED)
target_include_directories(tekken_recomp PRIVATE "${TTT2_OPENH264}/codec/api")
target_link_libraries(tekken_recomp PRIVATE tekken_ppc ttt2_ffmpeg "${TTT2_OPENH264}/libopenh264.a" SDL3::SDL3 OpenSSL::SSL OpenSSL::Crypto
    Threads::Threads dl "${TTT2_DXVK_D3D11}" "${TTT2_DXVK_DXGI}" "${TTT2_VKD3D_SHADER}")

# Steam (lobbies, relay transport): libsteam_api.so from the Steamworks SDK, loaded at run time.
if(EXISTS "${TTT2_STEAMWORKS}/public/steam/steam_api.h" AND EXISTS "${TTT2_STEAMWORKS}/redistributable_bin/linux64/libsteam_api.so")
    target_include_directories(tekken_recomp PRIVATE "${TTT2_STEAMWORKS}/public")
    target_compile_definitions(tekken_recomp PRIVATE TTT2_HAVE_STEAM=1)
    target_link_libraries(tekken_recomp PRIVATE "${TTT2_STEAMWORKS}/redistributable_bin/linux64/libsteam_api.so")
    add_custom_command(TARGET tekken_recomp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TTT2_STEAMWORKS}/redistributable_bin/linux64/libsteam_api.so"
                "$<TARGET_FILE_DIR:tekken_recomp>/libsteam_api.so")
    message(STATUS "Steamworks SDK: ${TTT2_STEAMWORKS} (Steam online enabled)")
else()
    target_compile_definitions(tekken_recomp PRIVATE TTT2_HAVE_STEAM=0)
    message(STATUS "Steamworks SDK not found - Steam online disabled")
endif()
# Shared libraries next to the executable (libsteam_api.so, and lib/ for DXVK and vkd3d in a package).
set_target_properties(tekken_recomp PROPERTIES BUILD_RPATH "$ORIGIN;$ORIGIN/lib;${TTT2_DXVK_NATIVE_ROOT}/lib/x86_64-linux-gnu;${TTT2_VKD3D_ROOT}/lib"
    INSTALL_RPATH "$ORIGIN;$ORIGIN/lib")

# community_net_test: the community-server client against a running ttt2-server.
add_executable(community_net_test EXCLUDE_FROM_ALL
    "${CMAKE_SOURCE_DIR}/tools/community_net_test.cpp"
    "${RT}/kernel/community_net.cpp" "${RT}/kernel/server_list.cpp" "${RT}/kernel/community_tls.cpp"
    ${RUNTIME_LINUX})
target_include_directories(community_net_test PRIVATE "${RT}/linux/include" "${TTT2_DXVK_NATIVE_INCLUDE}/windows"
    "${RT}/kernel" "${RT}/linux")
target_link_libraries(community_net_test PRIVATE OpenSSL::SSL OpenSSL::Crypto Threads::Threads SDL3::SDL3 dl)

# game.rc's RCDATA (the GRAPHICS SETTINGS SMAA / FSR 1 shader sources) as C arrays, found by id
# through FindResource / LoadResource (linux/win32_resources.cpp).
set(_ttt2_rc "${CMAKE_BINARY_DIR}/generated/linux_resources.cpp")
set(_ttt2_rc_text "// Generated by cmake/Linux.cmake from game.rc's RCDATA.\n#include <cstddef>\n")
set(_ttt2_rc_table "")
foreach(_entry "201|${CMAKE_SOURCE_DIR}/third_party/smaa/SMAA.hlsl" "202|${CMAKE_SOURCE_DIR}/third_party/fsr1/ffx_a.h"
               "203|${CMAKE_SOURCE_DIR}/third_party/fsr1/ffx_fsr1.h")
    string(REPLACE "|" ";" _parts "${_entry}")
    list(GET _parts 0 _id)
    list(GET _parts 1 _file)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_file}")
    file(READ "${_file}" _hex HEX)
    string(LENGTH "${_hex}" _len)
    math(EXPR _bytes "${_len} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _arr "${_hex}")
    string(APPEND _ttt2_rc_text "static const unsigned char kRes${_id}[] = {${_arr}0};\n")
    string(APPEND _ttt2_rc_table "    {${_id}, kRes${_id}, ${_bytes}},\n")
endforeach()
string(APPEND _ttt2_rc_text "struct Win32RcEntry { int id; const unsigned char* data; size_t size; };\n"
    "extern const Win32RcEntry kWin32Resources[] = {\n${_ttt2_rc_table}    {0, nullptr, 0},\n};\n")
file(WRITE "${_ttt2_rc}.in" "${_ttt2_rc_text}")
configure_file("${_ttt2_rc}.in" "${_ttt2_rc}" COPYONLY)
target_sources(tekken_recomp PRIVATE "${_ttt2_rc}")

# --- ttt2_setup: the game folder from the player's disc image + Title Update 3 ----------------
# The Windows installer's portable core (src/setup: XDVDFS, STFS, the TU3 image and archive steps, DLC) on
# the same Win32 compatibility layer as the game; src/setup/setup_linux.cpp is its command line.
set(XENON_THIRDPARTY "${XENON_UTILS}/../thirdparty")
add_executable(ttt2_setup
    src/setup/setup_linux.cpp src/setup/xdvdfs.cpp src/setup/stfs.cpp src/setup/game_data.cpp src/setup/dlc_install.cpp
    "${XENON_UTILS}/xex_patcher.cpp" "${XENON_UTILS}/memory_mapped_file.cpp"
    "${XENON_THIRDPARTY}/libmspack/libmspack/mspack/lzxd.c" "${XENON_THIRDPARTY}/tiny-AES-c/aes.c"
    "${RT}/linux/win32_compat.cpp" "${RT}/linux/win32_memory.cpp" "${RT}/linux/setup_stubs.cpp")
target_include_directories(ttt2_setup PRIVATE src "${RT}/linux/include" "${TTT2_DXVK_NATIVE_INCLUDE}/windows" "${RT}/linux"
    "${XENON_UTILS}" "${XENON_THIRDPARTY}/libmspack/libmspack/mspack" "${XENON_THIRDPARTY}/tiny-AES-c"
    "${XENON_THIRDPARTY}/TinySHA1")
target_compile_options(ttt2_setup PRIVATE -O2 -Wno-everything "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${RT}/linux/msvc_crt.h>")
target_link_libraries(ttt2_setup PRIVATE OpenSSL::Crypto Threads::Threads dl)
