# SPDX-License-Identifier: MIT
# Standalone test for the Forge-generated HLE include (no game assets/player).
add_executable(test_generated_hle test_generated_hle.cpp)
target_include_directories(test_generated_hle PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
if(MSVC)
    target_compile_options(test_generated_hle PRIVATE /W4 /WX)
else()
    target_compile_options(test_generated_hle PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.generated_hle COMMAND test_generated_hle)

add_executable(test_perf_window test_perf_window.cpp)
target_include_directories(test_perf_window PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
if(MSVC)
    target_compile_options(test_perf_window PRIVATE /W4 /WX)
else()
    target_compile_options(test_perf_window PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.perf_window COMMAND test_perf_window)

add_executable(test_decompress test_decompress.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/decompress.c"
)
target_include_directories(test_decompress PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
if(MSVC)
    target_compile_options(test_decompress PRIVATE /W4 /WX)
else()
    target_compile_options(test_decompress PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.decompress COMMAND test_decompress)

add_executable(test_decompress_override test_decompress_override.c
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/overrides.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/decompress.c"
)
target_include_directories(test_decompress_override PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/stub_recomp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
if(MSVC)
    target_compile_options(test_decompress_override PRIVATE /W4 /WX)
else()
    target_compile_options(test_decompress_override PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.decompress_override COMMAND test_decompress_override)

add_test(NAME nfsu2.doctor
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/doctor_selftest.sh"
)

add_executable(test_guest_profile test_guest_profile.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/guest_profile.cpp"
)
target_include_directories(test_guest_profile PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
target_link_libraries(test_guest_profile PRIVATE haldx::haldx_port)
if(MSVC)
    target_compile_options(test_guest_profile PRIVATE /W4 /WX)
else()
    target_compile_options(test_guest_profile PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.guest_profile COMMAND test_guest_profile)

add_executable(test_native_hooks test_native_hooks.c
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/native_hooks.c"
)
target_include_directories(test_native_hooks PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/stub_recomp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
if(MSVC)
    target_compile_options(test_native_hooks PRIVATE /W4 /WX)
else()
    target_compile_options(test_native_hooks PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.native_hooks COMMAND test_native_hooks)

if(NOT TARGET nfsu2-player)
    return()
endif()

add_executable(test_thunk_cache test_thunk_cache.cpp)
target_compile_definitions(test_thunk_cache PRIVATE
    NFSU2_GRAPHICS_CACHE_SO="${CMAKE_SOURCE_DIR}/work/rust-target/release/libgraphics_cache.so"
)
target_link_libraries(test_thunk_cache PRIVATE ${CMAKE_DL_LIBS})
if(MSVC)
    target_compile_options(test_thunk_cache PRIVATE /W4 /WX)
else()
    target_compile_options(test_thunk_cache PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.thunk_cache COMMAND test_thunk_cache)

add_executable(test_input_mapping test_input_mapping.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/input_mapping.cpp")
target_include_directories(test_input_mapping PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
add_test(NAME nfsu2.input_mapping COMMAND test_input_mapping)

add_executable(test_resolution_persistence test_resolution_persistence.cpp)
target_include_directories(test_resolution_persistence PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
if(MSVC)
    target_compile_options(test_resolution_persistence PRIVATE /W4 /WX)
else()
    target_compile_options(test_resolution_persistence PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.resolution_persistence COMMAND test_resolution_persistence)

add_executable(test_tpf test_tpf.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/tpf.cpp"
)
target_include_directories(test_tpf PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
target_link_libraries(test_tpf PRIVATE ZLIB::ZLIB)
if(MSVC)
    target_compile_options(test_tpf PRIVATE /W4 /WX)
else()
    target_compile_options(test_tpf PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.tpf COMMAND test_tpf)

find_package(Threads REQUIRED)
add_executable(test_mods test_mods.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/mods.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/music_player.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/flac_decoder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/ea_music.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/ea_trax_music.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/soundtrack_catalog.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/png_lut.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/tpf.cpp"
)
target_include_directories(test_mods PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
    ${NFSU2_FLAC_INCLUDE_DIRS}
    ${NFSU2_MPG123_INCLUDE_DIRS}
)
target_compile_definitions(test_mods PRIVATE NFS_D3D9_BACKEND=1)
if(NFSU2_FLAC_FOUND)
    target_compile_definitions(test_mods PRIVATE NFS_HAVE_FLAC=1)
endif()
if(NFSU2_MPG123_FOUND)
    target_compile_definitions(test_mods PRIVATE NFS_HAVE_MPG123=1)
endif()
target_link_libraries(test_mods PRIVATE haldx::haldx ZLIB::ZLIB Threads::Threads)
if(NFSU2_FLAC_FOUND)
    target_link_libraries(test_mods PRIVATE "${NFSU2_FLAC_LIBRARY}")
endif()
if(NFSU2_MPG123_FOUND)
    target_link_libraries(test_mods PRIVATE "${NFSU2_MPG123_LIBRARY}")
endif()
if(MSVC)
    target_compile_options(test_mods PRIVATE /W4 /WX)
else()
    target_compile_options(test_mods PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.mods COMMAND test_mods)

if(NFSU2_FLAC_FOUND)
    add_executable(test_music test_music.cpp
        "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/music_player.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/flac_decoder.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/ea_music.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/ea_trax_music.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/soundtrack_catalog.cpp"
    )
    target_include_directories(test_music PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
        ${NFSU2_FLAC_INCLUDE_DIRS}
        ${NFSU2_MPG123_INCLUDE_DIRS}
    )
    target_compile_definitions(test_music PRIVATE NFS_HAVE_FLAC=1)
    if(NFSU2_MPG123_FOUND)
        target_compile_definitions(test_music PRIVATE NFS_HAVE_MPG123=1)
    endif()
    target_link_libraries(test_music PRIVATE haldx::haldx Threads::Threads "${NFSU2_FLAC_LIBRARY}")
    if(NFSU2_MPG123_FOUND)
        target_link_libraries(test_music PRIVATE "${NFSU2_MPG123_LIBRARY}")
    endif()
    add_test(NAME nfsu2.music COMMAND test_music)
endif()


add_executable(test_ea_trax_hook test_ea_trax_hook.c
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/ea_trax_hook.c"
)
target_include_directories(test_ea_trax_hook PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/stub_recomp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
if(MSVC)
    target_compile_options(test_ea_trax_hook PRIVATE /W4 /WX)
else()
    target_compile_options(test_ea_trax_hook PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.ea_trax_hook COMMAND test_ea_trax_hook)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME nfsu2.save_tool
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_save_tool.py")
endif()
