cmake_minimum_required(VERSION 3.16)
project(matching-engine
    VERSION   0.2.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Build optimized unless told otherwise, so benchmark numbers mean something.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ── Library: the matching engine core (no I/O) ──────────────────────────────
add_library(orderbook
    src/order_book.cpp
)
target_include_directories(orderbook PUBLIC include)
target_compile_options(orderbook PRIVATE -Wall -Wextra -Wpedantic)

# ── Web page: the same library compiled to WebAssembly ──────────────────────
# Configure with `emcmake cmake -B build-web`, then build.  The output is
# written into web/, next to the page that loads it.
if(EMSCRIPTEN)
    add_executable(engine web/bindings.cpp)
    target_link_libraries(engine PRIVATE orderbook)
    set_target_properties(engine PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/web)
    # SINGLE_FILE puts the WebAssembly inside engine.js, so the page also works
    # when index.html is opened straight from disk.
    target_link_options(engine PRIVATE
        --no-entry
        -sSINGLE_FILE=1
        -sMODULARIZE=1
        -sEXPORT_NAME=createEngine
        -sENVIRONMENT=web
        -sALLOW_MEMORY_GROWTH=1
        -sEXPORTED_RUNTIME_METHODS=cwrap
        -sEXPORTED_FUNCTIONS=_engine_add,_engine_cancel,_engine_book,_engine_reset)
    return()
endif()

# ── Executable: command-line front end ──────────────────────────────────────
add_executable(matching-engine src/main.cpp)
target_link_libraries(matching-engine PRIVATE orderbook)

# ── Testing ─────────────────────────────────────────────────────────────────
include(FetchContent)
FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.5.2
)
FetchContent_MakeAvailable(Catch2)
list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)

enable_testing()
add_subdirectory(tests)

# ── Benchmarks ──────────────────────────────────────────────────────────────
add_subdirectory(benchmarks)
