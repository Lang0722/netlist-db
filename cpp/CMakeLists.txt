cmake_minimum_required(VERSION 3.16)
project(spice_frontend LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)

# The library: every .cc file under src/. A new file needs no change here
# (run cmake again).
file(GLOB_RECURSE SPICE_SOURCES CONFIGURE_DEPENDS src/*.cc)
add_library(spice STATIC ${SPICE_SOURCES})
target_include_directories(spice PUBLIC include PRIVATE src)
target_link_libraries(spice PUBLIC Threads::Threads)
target_compile_options(spice PRIVATE -Wall -Wextra -Wpedantic -Wconversion)

add_executable(spice_dump tools/spice_dump.cc)
target_link_libraries(spice_dump PRIVATE spice)
target_compile_options(spice_dump PRIVATE -Wall -Wextra -Wpedantic)

add_executable(spice_bench tools/spice_bench.cc)
target_link_libraries(spice_bench PRIVATE spice)
target_compile_options(spice_bench PRIVATE -Wall -Wextra -Wpedantic)

# Tests: `ctest --test-dir build` (see README.md).
enable_testing()

add_executable(unit_tests tests/unit_tests.cc)
target_link_libraries(unit_tests PRIVATE spice)
target_include_directories(unit_tests PRIVATE src)
target_compile_options(unit_tests PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME unit_tests COMMAND unit_tests)

# The dumps of the decks of the repository against tests/expected/.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME expected_dumps
           COMMAND ${CMAKE_COMMAND} -E env SPICE_DUMP=$<TARGET_FILE:spice_dump>
                   ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/expected.py)
endif()
