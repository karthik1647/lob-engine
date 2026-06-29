cmake_minimum_required(VERSION 3.16)
project(lob_engine VERSION 1.0.0 LANGUAGES CXX)

# ─── Compiler settings ───────────────────────────────────────────────────────
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Optimise for benchmarking; strip debug info in Release.
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native -DNDEBUG")
set(CMAKE_CXX_FLAGS_DEBUG   "-O0 -g -fsanitize=address,undefined")

# ─── Include path ────────────────────────────────────────────────────────────
include_directories(include)

# ─── Main demo binary ────────────────────────────────────────────────────────
add_executable(lob_demo src/main.cpp)
target_compile_options(lob_demo PRIVATE -Wall -Wextra -Wpedantic)

# ─── Unit tests ──────────────────────────────────────────────────────────────
add_executable(lob_tests tests/test_orderbook.cpp)
target_compile_options(lob_tests PRIVATE -Wall -Wextra -Wpedantic)

enable_testing()
add_test(NAME unit_tests COMMAND lob_tests)

# ─── Install ─────────────────────────────────────────────────────────────────
install(TARGETS lob_demo DESTINATION bin)
install(DIRECTORY include/ DESTINATION include/lob_engine)
