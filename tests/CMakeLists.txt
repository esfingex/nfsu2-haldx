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

add_executable(test_mods test_mods.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/mods.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/png_lut.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/tpf.cpp"
)
target_include_directories(test_mods PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
target_compile_definitions(test_mods PRIVATE NFS_D3D9_BACKEND=1)
target_link_libraries(test_mods PRIVATE haldx::haldx ZLIB::ZLIB)
if(MSVC)
    target_compile_options(test_mods PRIVATE /W4 /WX)
else()
    target_compile_options(test_mods PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.mods COMMAND test_mods)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME nfsu2.save_tool
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test_save_tool.py")
endif()
