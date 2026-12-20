# SPDX-License-Identifier: MIT
if(NOT TARGET nfsu2-player)
    return()
endif()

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
