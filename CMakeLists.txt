cmake_minimum_required(VERSION 3.16)
project(bcomp VERSION 2.0 LANGUAGES CXX C)

# ── C++17, no RTTI, no exceptions ────────────────────────────────────────────
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ── Build type default ────────────────────────────────────────────────────────
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ── Compiler-specific flags ───────────────────────────────────────────────────
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    add_compile_options(
        -O3
        -fno-exceptions
        -fno-rtti
        -ffunction-sections
        -fdata-sections
        -fomit-frame-pointer
        -Wall -Wextra -Wpedantic
        -Wno-unused-parameter
    )
    if(NOT APPLE)
        add_link_options(-Wl,--gc-sections -s)
    else()
        add_link_options(-Wl,-dead_strip)
    endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
    add_compile_options(
        /O2 /GR- /EHs- /W4
        /wd4100 /wd4996
    )
endif()

# ── bcomp executable ─────────────────────────────────────────────────────────
add_executable(bcomp
    src/main.cpp
    src/arena.cpp
    src/lexer.cpp
    src/parser.cpp
    src/codegen_c.cpp
    src/optimizer.cpp
    src/driver.cpp
    src/ir.cpp
    src/irgen.cpp
    src/ssa.cpp
    src/regalloc.cpp
    src/codegen_x64.cpp
    src/codegen_x64_emit.cpp
)
target_include_directories(bcomp PRIVATE include)
target_compile_definitions(bcomp PRIVATE NDEBUG)

# ── brt — B runtime (C99 static library) ─────────────────────────────────────
add_library(brt STATIC runtime/brt.c)
target_include_directories(brt PUBLIC runtime)
set_target_properties(brt PROPERTIES C_STANDARD 99)

# ── Install ───────────────────────────────────────────────────────────────────
include(GNUInstallDirs)
install(TARGETS bcomp DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES runtime/brt.h runtime/brt.c
        DESTINATION ${CMAKE_INSTALL_DATADIR}/bcomp/runtime)

# ── Summary ───────────────────────────────────────────────────────────────────
message(STATUS "bcomp v${PROJECT_VERSION}")
message(STATUS "  CXX: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  Build: ${CMAKE_BUILD_TYPE}")
message(STATUS "  Install prefix: ${CMAKE_INSTALL_PREFIX}")
