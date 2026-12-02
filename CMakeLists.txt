# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)

project(nfsu2_haldx VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

option(NFSU2_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

# haldx is the console; this project is only the cartridge. Install haldx once
# and point CMAKE_PREFIX_PATH at the install prefix:
#   cmake --install ../haldx/build/release --prefix ../haldx-install
#   cmake -S . -B build -DCMAKE_PREFIX_PATH=../haldx-install
find_package(haldx 0.1 REQUIRED)

add_library(nfsu2_cartridge SHARED src/cartridge.cpp)
target_link_libraries(nfsu2_cartridge PRIVATE haldx::haldx)

if(MSVC)
    target_compile_options(nfsu2_cartridge PRIVATE /W4 /permissive-)
    if(NFSU2_WARNINGS_AS_ERRORS)
        target_compile_options(nfsu2_cartridge PRIVATE /WX)
    endif()
else()
    target_compile_options(nfsu2_cartridge PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
    if(NFSU2_WARNINGS_AS_ERRORS)
        target_compile_options(nfsu2_cartridge PRIVATE -Werror)
    endif()
endif()

set_target_properties(nfsu2_cartridge PROPERTIES OUTPUT_NAME nfsu2_cartridge)

# The lifted C lives in gen/ (gitignored). It cannot be compiled into the
# cartridge until haldx grows the guest runtime/HLE. Keep the path declared so
# the next milestone can wire it without moving files again.
set(NFSU2_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gen" CACHE PATH "Directory with the lifted NFSU2 C")
message(STATUS "nfsu2-haldx ${PROJECT_VERSION}: cartridge stub; lifted C expected in ${NFSU2_GEN_DIR}")
