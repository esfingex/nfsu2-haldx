# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)

project(nfsu2_haldx VERSION 0.1.0 LANGUAGES C CXX)

# The lifted gen code is tuned for clang (the documented toolchain). A GCC
# build of the same sources freezes the game in the intro movies: configure
# with -DCMAKE_{C,CXX}_COMPILER=clang{,++}.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(WARNING
        "nfsu2-haldx: the project is validated with clang; this configure uses "
        "${CMAKE_CXX_COMPILER_ID}. GCC builds of the lifted code freeze in the "
        "intro movies. Configure with -DCMAKE_C_COMPILER=clang "
        "-DCMAKE_CXX_COMPILER=clang++.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

option(NFSU2_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(NFSU2_BUILD_PLAYER "Build the SDL3 + DXVK Native Linux player" ON)
option(NFSU2_GUEST_LTO "ThinLTO over the lifted guest C (Clang + lld; slow cold build)" OFF)

# haldx is the console; this project is only the cartridge. Install haldx once
# and point CMAKE_PREFIX_PATH at the install prefix:
#   cmake --install ../haldx/build/release --prefix ~/.local/share/haldx
#   cmake -S . -B build -DCMAKE_PREFIX_PATH=~/.local/share/haldx
find_package(haldx 0.1 REQUIRED)
find_package(ZLIB REQUIRED)

find_library(NFSU2_FLAC_LIBRARY NAMES FLAC)
find_path(NFSU2_FLAC_INCLUDE_DIR NAMES FLAC/stream_decoder.h)
set(NFSU2_FLAC_INCLUDE_DIRS)
if(NFSU2_FLAC_LIBRARY AND NFSU2_FLAC_INCLUDE_DIR)
    set(NFSU2_FLAC_FOUND ON)
    list(APPEND NFSU2_FLAC_INCLUDE_DIRS "${NFSU2_FLAC_INCLUDE_DIR}")
    message(STATUS "nfsu2-haldx: libFLAC found; FLAC custom-music mod enabled")
else()
    set(NFSU2_FLAC_FOUND OFF)
    message(STATUS
        "nfsu2-haldx: libFLAC not found; FLAC custom-music mod disabled "
        "(install flac/libflac-dev and reconfigure)")
endif()

find_library(NFSU2_MPG123_LIBRARY NAMES mpg123)
find_path(NFSU2_MPG123_INCLUDE_DIR NAMES mpg123.h)
set(NFSU2_MPG123_INCLUDE_DIRS)
if(NFSU2_MPG123_LIBRARY AND NFSU2_MPG123_INCLUDE_DIR)
    set(NFSU2_MPG123_FOUND ON)
    list(APPEND NFSU2_MPG123_INCLUDE_DIRS "${NFSU2_MPG123_INCLUDE_DIR}")
    message(STATUS "nfsu2-haldx: libmpg123 found; original soundtrack fallback enabled")
else()
    set(NFSU2_MPG123_FOUND OFF)
    message(STATUS
        "nfsu2-haldx: libmpg123 not found; original soundtrack fallback disabled "
        "(install mpg123/libmpg123-dev and reconfigure)")
endif()

set(NFSU2_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gen" CACHE PATH "Directory with the lifted NFSU2 C")
set(NFSU2_PCRECOMP "${CMAKE_CURRENT_SOURCE_DIR}/../pcrecomp" CACHE PATH "pcrecomp checkout (runtime headers)")

set(NFSU2_RUNTIME_DEFAULT OFF)
if(EXISTS "${NFSU2_GEN_DIR}/recomp_funcs.h" AND EXISTS "${NFSU2_PCRECOMP}/runtime/recomp32/recomp_types.h")
    set(NFSU2_RUNTIME_DEFAULT ON)
endif()
option(NFSU2_WITH_RUNTIME "Compile the lifted C and the guest runtime into the cartridge" ${NFSU2_RUNTIME_DEFAULT})

# Platform source tree selection. Linux is the active target in this pass;
# Android platform sources live under android/ and are kept for a later build.
set(NFSU2_PLATFORM "linux" CACHE STRING "Platform source tree (linux)")
if(NOT NFSU2_PLATFORM STREQUAL "linux")
    message(FATAL_ERROR "NFSU2_PLATFORM='${NFSU2_PLATFORM}' is not wired yet; use linux (android/ sources are isolated for the future port)")
endif()
set(NFSU2_PLATFORM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/${NFSU2_PLATFORM}")
set(NFSU2_PLATFORM_INCLUDE_DIRS
    "${NFSU2_PLATFORM_DIR}"
    "${NFSU2_PLATFORM_DIR}/platform"
    "${NFSU2_PLATFORM_DIR}/compat"
)

add_library(nfsu2_cartridge SHARED src/cartridge.cpp)
target_link_libraries(nfsu2_cartridge PRIVATE haldx::haldx)

if(MSVC)
    target_compile_options(nfsu2_cartridge PRIVATE /W4 /permissive-)
    if(NFSU2_WARNINGS_AS_ERRORS)
        target_compile_options(nfsu2_cartridge PRIVATE /WX)
    endif()
else()
    target_compile_options(nfsu2_cartridge PRIVATE -O2 -Wall -Wextra -Wpedantic -Wshadow)
    if(NFSU2_WARNINGS_AS_ERRORS)
        target_compile_options(nfsu2_cartridge PRIVATE -Werror)
    endif()
endif()

if(NFSU2_WITH_RUNTIME)
    if(NOT EXISTS "${NFSU2_GEN_DIR}/recomp_funcs.h")
        message(FATAL_ERROR "NFSU2_WITH_RUNTIME requires the lifted C in ${NFSU2_GEN_DIR}")
    endif()
    if(NOT EXISTS "${NFSU2_PCRECOMP}/runtime/recomp32/recomp_types.h")
        message(FATAL_ERROR "NFSU2_WITH_RUNTIME requires pcrecomp at ${NFSU2_PCRECOMP}")
    endif()

    file(GLOB GEN_SOURCES CONFIGURE_DEPENDS "${NFSU2_GEN_DIR}/recomp_*.c")
    if(NOT GEN_SOURCES)
        message(FATAL_ERROR "No recomp_*.c under ${NFSU2_GEN_DIR}")
    endif()

    add_library(nfsu2_guest OBJECT ${GEN_SOURCES})
    target_include_directories(nfsu2_guest PRIVATE
        "${NFSU2_PCRECOMP}/runtime/recomp32"
        "${NFSU2_GEN_DIR}"
    )
    # Same lifted-code optimization contract as the Android port (validated by
    # scripts/difftest_real.py --cc clang-o2 --local-regs):
    # - RECOMP_LOCAL_REGS keeps the eight guest registers in locals of each
    #   lifted function (written back at calls/returns) instead of reloading
    #   globals after every memory store.
    # - RECOMP_MEM_QUAL= removes volatile from guest memory accesses; the
    #   untyped guest memory needs -fno-strict-aliasing and lifted loops still
    #   call RECOMP_BACKEDGE.
    # - RECOMP_X87_WINDOW turns fp_push/fp_pop into a sliding window instead of
    #   shifting 16 values on every x87 push/pop. Every unit of the binary must
    #   agree on it, so the runtime/player targets define it too.
    # - -fwrapv matches x86 wrapping arithmetic; hidden visibility turns
    #   cross-file lifted calls into direct calls. ThinLTO (optional,
    #   NFSU2_GUEST_LTO=ON with Clang + lld) can inline small lifted helpers
    #   across generated files, at the cost of a much slower cold link.
    target_compile_definitions(nfsu2_guest PRIVATE
        RECOMP_STRICT_ICALL RECOMP_LOCAL_REGS RECOMP_X87_WINDOW "RECOMP_MEM_QUAL="
    )
    target_compile_options(nfsu2_guest PRIVATE
        -O2 -w -fwrapv -fno-strict-aliasing -fexceptions -ffp-contract=off
        -g0 -fvisibility=hidden
        -include "${CMAKE_CURRENT_SOURCE_DIR}/runtime/arm64_guest.h"
    )
    set(NFSU2_GUEST_LINK_OPTIONS)
    if(NFSU2_GUEST_LTO AND CMAKE_C_COMPILER_ID MATCHES "Clang")
        find_program(NFSU2_LLD NAMES lld ld.lld)
        if(NFSU2_LLD)
            target_compile_options(nfsu2_guest PRIVATE -flto=thin)
            set(NFSU2_GUEST_LINK_OPTIONS -flto=thin -fuse-ld=lld)
            message(STATUS "nfsu2-haldx: ThinLTO enabled for nfsu2_guest (${NFSU2_LLD})")
        else()
            message(STATUS "nfsu2-haldx: lld not found; building nfsu2_guest without ThinLTO")
        endif()
    endif()

    add_library(nfsu2_runtime STATIC
        runtime/guest_runtime.cpp
        runtime/guest_profile.cpp
        runtime/mods.cpp
        runtime/flac_decoder.cpp
        runtime/music_player.cpp
        runtime/ea_music.cpp
        runtime/ea_trax_music.cpp
        runtime/ea_trax_hook.c
        runtime/soundtrack_catalog.cpp
        runtime/png_lut.cpp
        runtime/tpf.cpp
        runtime/overrides.c
        runtime/decompress.c
        runtime/widescreen.c
        runtime/native_hooks.c
        "${NFSU2_PLATFORM_DIR}/headless_stubs.cpp"
        "${NFSU2_PLATFORM_DIR}/platform/overrides_linux.c"
    )
    target_include_directories(nfsu2_runtime PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
        ${NFSU2_PLATFORM_INCLUDE_DIRS}
        "${NFSU2_PCRECOMP}/runtime/recomp32"
        "${NFSU2_PCRECOMP}/runtime/win32hle"
        "${NFSU2_GEN_DIR}"
        ${NFSU2_FLAC_INCLUDE_DIRS}
        ${NFSU2_MPG123_INCLUDE_DIRS}
    )
    target_compile_definitions(nfsu2_runtime PRIVATE RECOMP_STRICT_ICALL RECOMP_X87_WINDOW)
    if(NFSU2_FLAC_FOUND)
        target_compile_definitions(nfsu2_runtime PRIVATE NFS_HAVE_FLAC=1)
    endif()
    if(NFSU2_MPG123_FOUND)
        target_compile_definitions(nfsu2_runtime PRIVATE NFS_HAVE_MPG123=1)
    endif()
    target_compile_options(nfsu2_runtime PRIVATE
        -O2 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter
        -Wno-missing-field-initializers
    )
    target_link_libraries(nfsu2_runtime PUBLIC haldx::haldx haldx::haldx_port m pthread ZLIB::ZLIB ${CMAKE_DL_LIBS})
    if(NFSU2_FLAC_FOUND)
        target_link_libraries(nfsu2_runtime PUBLIC "${NFSU2_FLAC_LIBRARY}")
    endif()
    if(NFSU2_MPG123_FOUND)
        target_link_libraries(nfsu2_runtime PUBLIC "${NFSU2_MPG123_LIBRARY}")
    endif()

    target_include_directories(nfsu2_cartridge PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/runtime")
    if(NFSU2_GUEST_LINK_OPTIONS)
        target_link_options(nfsu2_cartridge PRIVATE ${NFSU2_GUEST_LINK_OPTIONS})
    endif()
endif()

set_target_properties(nfsu2_cartridge PROPERTIES OUTPUT_NAME nfsu2_cartridge)

if(NFSU2_WITH_RUNTIME AND NFSU2_BUILD_PLAYER AND UNIX AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL3 REQUIRED sdl3)

    # The runtime dlopens libgraphics_cache.so (Rust SIMD kernels for the audio
    # mixer and graphics) from the loader path; build/bin is the dev-run
    # LD_LIBRARY_PATH. Restore it on every configure so a wiped build directory
    # cannot wedge the intro movies again: without it the C++ fallback froze
    # the movie audio cursor and the streamer deadlocked before the intro.
    set(NFSU2_GRAPHICS_CACHE_SRC "${CMAKE_CURRENT_SOURCE_DIR}/work/rust-target/release/libgraphics_cache.so")
    if(EXISTS "${NFSU2_GRAPHICS_CACHE_SRC}")
        file(COPY "${NFSU2_GRAPHICS_CACHE_SRC}" DESTINATION "${CMAKE_BINARY_DIR}/bin")
    else()
        message(STATUS
            "nfsu2-haldx: libgraphics_cache.so not found under work/rust-target/release; "
            "the player falls back to the pure C++ audio path (correct since the "
            "haldx mixer cursor fix, just slower).")
    endif()

    set(DXVK_NATIVE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/work/dxvk-native" CACHE PATH
        "Extracted dxvk-native steamrt-sniper package")
    find_library(DXVK_D3D9_LIB NAMES dxvk_d3d9
        PATHS "${DXVK_NATIVE_ROOT}/usr/lib" NO_DEFAULT_PATH)

    if(NOT DXVK_D3D9_LIB)
        message(WARNING
            "DXVK Native not found under ${DXVK_NATIVE_ROOT}; nfsu2-player disabled. "
            "Run scripts/prepare_dxvk.sh <dxvk-native.tar.gz>.")
    else()
        add_executable(nfsu2-input
            "${NFSU2_PLATFORM_DIR}/input_mapper/main.cpp"
            runtime/input_mapping.cpp
        )
        target_compile_options(nfsu2-input PRIVATE -O2)
        target_include_directories(nfsu2-input PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
            ${SDL3_INCLUDE_DIRS}
        )
        target_link_directories(nfsu2-input PRIVATE ${SDL3_LIBRARY_DIRS})
        target_link_libraries(nfsu2-input PRIVATE ${SDL3_LIBRARIES})

        add_library(nfsu2_player_core OBJECT
            "${NFSU2_PLATFORM_DIR}/player/player_config.cpp"
            "${NFSU2_PLATFORM_DIR}/sdl3_host.cpp"
            "${NFSU2_PLATFORM_DIR}/sdl_audio.cpp"
            "${NFSU2_PLATFORM_DIR}/platform/overrides_linux.c"
            runtime/guest_runtime.cpp
            runtime/guest_profile.cpp
            runtime/mods.cpp
            runtime/flac_decoder.cpp
            runtime/music_player.cpp
            runtime/ea_music.cpp
            runtime/ea_trax_music.cpp
            runtime/ea_trax_hook.c
            runtime/soundtrack_catalog.cpp
            runtime/png_lut.cpp
            runtime/tpf.cpp
            runtime/overrides.c
            runtime/decompress.c
            "${NFSU2_PLATFORM_DIR}/headless_stubs.cpp"
            "${NFSU2_PLATFORM_DIR}/adpf_stub.cpp"
            runtime/widescreen.c
            runtime/native_hooks.c
        )
        target_include_directories(nfsu2_player_core PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
            ${NFSU2_PLATFORM_INCLUDE_DIRS}
            "${DXVK_NATIVE_ROOT}/usr/include/dxvk"
            "${NFSU2_PCRECOMP}/runtime/recomp32"
            "${NFSU2_PCRECOMP}/runtime/win32hle"
            "${NFSU2_GEN_DIR}"
            ${SDL3_INCLUDE_DIRS}
            ${NFSU2_FLAC_INCLUDE_DIRS}
            ${NFSU2_MPG123_INCLUDE_DIRS}
        )
        target_compile_definitions(nfsu2_player_core PRIVATE
            NFS_D3D9_BACKEND=1
            RECOMP_STRICT_ICALL
            RECOMP_X87_WINDOW
        )
        if(NFSU2_FLAC_FOUND)
            target_compile_definitions(nfsu2_player_core PRIVATE NFS_HAVE_FLAC=1)
        endif()
        if(NFSU2_MPG123_FOUND)
            target_compile_definitions(nfsu2_player_core PRIVATE NFS_HAVE_MPG123=1)
        endif()
        target_compile_options(nfsu2_player_core PRIVATE
            -O2 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter
            -Wno-missing-field-initializers -Wno-unused-variable -Wno-sign-compare
        )
        target_link_directories(nfsu2_player_core PRIVATE ${SDL3_LIBRARY_DIRS})
        target_link_libraries(nfsu2_player_core PUBLIC haldx::haldx_port_sdl haldx::d3d9 haldx::sdl3_host ZLIB::ZLIB)
        if(NFSU2_FLAC_FOUND)
            target_link_libraries(nfsu2_player_core PUBLIC "${NFSU2_FLAC_LIBRARY}")
        endif()
        if(NFSU2_MPG123_FOUND)
            target_link_libraries(nfsu2_player_core PUBLIC "${NFSU2_MPG123_LIBRARY}")
        endif()

        add_executable(nfsu2-player
            "${NFSU2_PLATFORM_DIR}/player/main.cpp"
            $<TARGET_OBJECTS:nfsu2_player_core>
            $<TARGET_OBJECTS:nfsu2_guest>
        )
        target_include_directories(nfsu2-player PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
            ${NFSU2_PLATFORM_INCLUDE_DIRS}
            "${DXVK_NATIVE_ROOT}/usr/include/dxvk"
            "${NFSU2_PCRECOMP}/runtime/recomp32"
            "${NFSU2_PCRECOMP}/runtime/win32hle"
            "${NFSU2_GEN_DIR}"
            ${SDL3_INCLUDE_DIRS}
        )
        target_link_directories(nfsu2-player PRIVATE ${SDL3_LIBRARY_DIRS})
        target_link_libraries(nfsu2-player PRIVATE
            haldx::haldx_port_sdl
            haldx::d3d9
            haldx::sdl3_host
            ${SDL3_LIBRARIES}
            "${DXVK_D3D9_LIB}"
            ZLIB::ZLIB
            m pthread ${CMAKE_DL_LIBS}
        )
        if(NFSU2_FLAC_FOUND)
            target_link_libraries(nfsu2-player PRIVATE "${NFSU2_FLAC_LIBRARY}")
        endif()
        if(NFSU2_MPG123_FOUND)
            target_link_libraries(nfsu2-player PRIVATE "${NFSU2_MPG123_LIBRARY}")
        endif()
        target_link_options(nfsu2-player PRIVATE -Wl,--wrap=sub_004580E0)
        if(NFSU2_GUEST_LINK_OPTIONS)
            target_link_options(nfsu2-player PRIVATE ${NFSU2_GUEST_LINK_OPTIONS})
        endif()
        set_target_properties(nfsu2-player PROPERTIES
            BUILD_RPATH "${DXVK_NATIVE_ROOT}/usr/lib"
            INSTALL_RPATH "$ORIGIN/dxvk;$ORIGIN"
        )
        # Keep a local, gitignored nfsu2-player.conf next to the binary so the
        # player also finds it when launched from another directory.
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/nfsu2-player.conf")
            add_custom_command(TARGET nfsu2-player POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_CURRENT_SOURCE_DIR}/nfsu2-player.conf"
                    "$<TARGET_FILE_DIR:nfsu2-player>/nfsu2-player.conf")
        endif()

        # The cartridge itself exposes the same interactive player entry point
        # so `haldx <cartridge>` can run the full game without a separate
        # nfsu2-player executable. The generic D3D9/DXVK/SDL layers come from
        # haldx; only NFSU2 runtime/hooks/config live here.
        if(NFSU2_WITH_RUNTIME)
            target_sources(nfsu2_cartridge PRIVATE
                $<TARGET_OBJECTS:nfsu2_player_core>
                $<TARGET_OBJECTS:nfsu2_guest>
            )
            target_compile_definitions(nfsu2_cartridge PRIVATE
                NFSU2_WITH_RUNTIME=1
                NFSU2_INTERACTIVE_CARTRIDGE=1
            )
            target_link_directories(nfsu2_cartridge PRIVATE ${SDL3_LIBRARY_DIRS})
            target_link_libraries(nfsu2_cartridge PRIVATE
                haldx::haldx_port_sdl
                haldx::d3d9
                haldx::sdl3_host
                ${SDL3_LIBRARIES}
                "${DXVK_D3D9_LIB}"
                ZLIB::ZLIB
                m pthread ${CMAKE_DL_LIBS}
            )
            if(NFSU2_FLAC_FOUND)
                target_link_libraries(nfsu2_cartridge PRIVATE "${NFSU2_FLAC_LIBRARY}")
            endif()
            if(NFSU2_MPG123_FOUND)
                target_link_libraries(nfsu2_cartridge PRIVATE "${NFSU2_MPG123_LIBRARY}")
            endif()
            target_link_options(nfsu2_cartridge PRIVATE -Wl,--wrap=sub_004580E0)
            if(NFSU2_GUEST_LINK_OPTIONS)
                target_link_options(nfsu2_cartridge PRIVATE ${NFSU2_GUEST_LINK_OPTIONS})
            endif()
            set_target_properties(nfsu2_cartridge PROPERTIES
                BUILD_RPATH "${DXVK_NATIVE_ROOT}/usr/lib"
                INSTALL_RPATH "$ORIGIN/dxvk;$ORIGIN"
            )
        endif()
        message(STATUS "nfsu2-haldx: nfsu2-player and interactive cartridge enabled with DXVK ${DXVK_D3D9_LIB}")
    endif()
endif()

if(NFSU2_WITH_RUNTIME AND NOT TARGET nfsu2_player_core)
    target_compile_definitions(nfsu2_cartridge PRIVATE NFSU2_WITH_RUNTIME=1)
    target_link_libraries(nfsu2_cartridge PRIVATE nfsu2_runtime $<TARGET_OBJECTS:nfsu2_guest>)
    target_link_options(nfsu2_cartridge PRIVATE -Wl,--wrap=sub_004580E0)
endif()
if(NFSU2_WITH_RUNTIME AND TARGET nfsu2_player_core AND NOT NFSU2_BUILD_PLAYER)
    target_compile_definitions(nfsu2_cartridge PRIVATE NFSU2_WITH_RUNTIME=1)
    target_link_libraries(nfsu2_cartridge PRIVATE nfsu2_runtime $<TARGET_OBJECTS:nfsu2_guest>)
    target_link_options(nfsu2_cartridge PRIVATE -Wl,--wrap=sub_004580E0)
endif()

enable_testing()
add_subdirectory(tests)

message(STATUS "nfsu2-haldx ${PROJECT_VERSION}: cartridge; lifted C ${NFSU2_GEN_DIR}; runtime ${NFSU2_WITH_RUNTIME}")
