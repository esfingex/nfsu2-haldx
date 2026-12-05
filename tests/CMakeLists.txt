# SPDX-License-Identifier: MIT
if(NOT TARGET nfsu2-player)
    return()
endif()

add_executable(test_dik test_dik.cpp)
target_include_directories(test_dik PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../runtime/linux"
    ${SDL3_INCLUDE_DIRS}
)
add_test(NAME nfsu2.dik COMMAND test_dik)
