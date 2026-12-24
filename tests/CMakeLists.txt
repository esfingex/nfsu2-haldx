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

add_executable(test_bridge_arena test_bridge_arena.cpp)
target_include_directories(test_bridge_arena PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
if(MSVC)
    target_compile_options(test_bridge_arena PRIVATE /W4 /WX)
else()
    target_compile_options(test_bridge_arena PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.bridge_arena COMMAND test_bridge_arena)

if(NOT TARGET nfsu2-player)
    return()
endif()

add_executable(test_thunk_guard test_thunk_guard.cpp)
target_include_directories(test_thunk_guard PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
if(MSVC)
    target_compile_options(test_thunk_guard PRIVATE /W4 /WX)
else()
    target_compile_options(test_thunk_guard PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME nfsu2.thunk_guard COMMAND test_thunk_guard)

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

add_executable(test_dik test_dik.cpp)
target_include_directories(test_dik PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../linux"
    ${SDL3_INCLUDE_DIRS}
)
add_test(NAME nfsu2.dik COMMAND test_dik)

add_executable(test_input_mapping test_input_mapping.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/input_mapping.cpp")
target_include_directories(test_input_mapping PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime"
)
add_test(NAME nfsu2.input_mapping COMMAND test_input_mapping)
