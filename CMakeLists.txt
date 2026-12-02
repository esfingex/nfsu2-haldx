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

set(NFSU2_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gen" CACHE PATH "Directory with the lifted NFSU2 C")
set(NFSU2_PCRECOMP "${CMAKE_CURRENT_SOURCE_DIR}/../pcrecomp" CACHE PATH "pcrecomp checkout (runtime headers)")

set(NFSU2_RUNTIME_DEFAULT OFF)
if(EXISTS "${NFSU2_GEN_DIR}/recomp_funcs.h" AND EXISTS "${NFSU2_PCRECOMP}/runtime/recomp32/recomp_types.h")
    set(NFSU2_RUNTIME_DEFAULT ON)
endif()
option(NFSU2_WITH_RUNTIME "Compile the lifted C and the guest runtime into the cartridge" ${NFSU2_RUNTIME_DEFAULT})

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
    target_compile_definitions(nfsu2_guest PRIVATE RECOMP_STRICT_ICALL)
    target_compile_options(nfsu2_guest PRIVATE
        -O0 -w -fno-strict-aliasing -fexceptions -ffp-contract=off
        -include "${CMAKE_CURRENT_SOURCE_DIR}/runtime/arm64_guest.h"
    )

    add_library(nfsu2_runtime STATIC
        runtime/guest_runtime.cpp
        runtime/performance_tuner.cpp
        runtime/audio_watchdog.cpp
        runtime/overrides.c
        runtime/linux/widescreen_stub.cpp
        runtime/linux/headless_stubs.cpp
    )
    target_include_directories(nfsu2_runtime PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
        "${CMAKE_CURRENT_SOURCE_DIR}/runtime/linux/compat"
        "${NFSU2_PCRECOMP}/runtime/recomp32"
        "${NFSU2_PCRECOMP}/runtime/win32hle"
        "${NFSU2_GEN_DIR}"
    )
    target_compile_definitions(nfsu2_runtime PRIVATE RECOMP_STRICT_ICALL)
    target_compile_options(nfsu2_runtime PRIVATE
        -Wall -Wextra -Wno-unused-function -Wno-unused-parameter
        -Wno-missing-field-initializers
    )
    target_link_libraries(nfsu2_runtime PUBLIC m pthread ${CMAKE_DL_LIBS})

    target_compile_definitions(nfsu2_cartridge PRIVATE NFSU2_WITH_RUNTIME=1)
    target_include_directories(nfsu2_cartridge PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/runtime")
    target_link_libraries(nfsu2_cartridge PRIVATE nfsu2_runtime $<TARGET_OBJECTS:nfsu2_guest>)
endif()

set_target_properties(nfsu2_cartridge PROPERTIES OUTPUT_NAME nfsu2_cartridge)

message(STATUS "nfsu2-haldx ${PROJECT_VERSION}: cartridge; lifted C ${NFSU2_GEN_DIR}; runtime ${NFSU2_WITH_RUNTIME}")
