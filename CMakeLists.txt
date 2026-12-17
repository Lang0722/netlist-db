cmake_minimum_required(VERSION 3.16)
project(spice_frontend VERSION 0.4.10 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)

# The warnings of every target; MSVC (the language server for Windows) reads
# the sources as UTF-8 and takes its own options
if(MSVC)
  add_compile_options(/utf-8)
  set(SPICE_WARNINGS /W3)
  set(SPICE_LIBRARY_WARNINGS /W3)
else()
  set(SPICE_WARNINGS -Wall -Wextra -Wpedantic)
  set(SPICE_LIBRARY_WARNINGS ${SPICE_WARNINGS} -Wconversion)
endif()

# The library: every .cc file under src/. A new file needs no change here
# (run cmake again).
file(GLOB_RECURSE SPICE_SOURCES CONFIGURE_DEPENDS src/*.cc)
add_library(spice STATIC ${SPICE_SOURCES})
target_include_directories(spice PUBLIC include PRIVATE src)
target_link_libraries(spice PUBLIC Threads::Threads)
target_compile_options(spice PRIVATE ${SPICE_LIBRARY_WARNINGS})
# (the language server gives it to the editor)
target_compile_definitions(spice PRIVATE SPICE_VERSION="${PROJECT_VERSION}")

# The tools
set(SPICE_TOOLS spice_dump spice_bench spice_eval spice_models spice_elab spice_query)
foreach(tool ${SPICE_TOOLS})
  add_executable(${tool} tools/${tool}.cc)
  target_link_libraries(${tool} PRIVATE spice)
  target_include_directories(${tool} PRIVATE src)
  target_compile_options(${tool} PRIVATE ${SPICE_WARNINGS})
endforeach()

# The language server (src/lsp), which the VS Code extension starts
add_executable(netlist-lsp tools/netlist_lsp.cc)
target_link_libraries(netlist-lsp PRIVATE spice)
target_include_directories(netlist-lsp PRIVATE src)
target_compile_options(netlist-lsp PRIVATE ${SPICE_WARNINGS})

# The tests: `ctest --test-dir build`, or `build/spice_tests` for the C++
# tests alone (GoogleTest, vendored in third_party/).
enable_testing()
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/googletest EXCLUDE_FROM_ALL)
include(GoogleTest)

file(GLOB SPICE_TEST_SOURCES CONFIGURE_DEPENDS tests/*_test.cc)
add_executable(spice_tests ${SPICE_TEST_SOURCES})
target_link_libraries(spice_tests PRIVATE spice GTest::gtest_main)
target_include_directories(spice_tests PRIVATE src)
target_compile_options(spice_tests PRIVATE ${SPICE_WARNINGS})
# The decks of the repository that the tests read
target_compile_definitions(spice_tests PRIVATE SPICE_REPO_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
gtest_discover_tests(spice_tests)

# The tests that run the tools of this build (tests/repo.py finds them by
# these variables).
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  set(SPICE_TOOL_PATHS SPICE_DUMP=$<TARGET_FILE:spice_dump> SPICE_EVAL=$<TARGET_FILE:spice_eval>
      SPICE_MODELS=$<TARGET_FILE:spice_models> SPICE_ELAB=$<TARGET_FILE:spice_elab>)
  # expected_outputs: the outputs of the tools on the decks of the
  # repository against tests/expected/. golden_circuits: the circuits of
  # the decks of golden/cases against what HSPICE printed. models_cli:
  # what `spice_models` tells its user.
  foreach(test expected_outputs:expected golden_circuits:golden models_cli:models_cli)
    string(REPLACE ":" ";" test ${test})
    list(GET test 0 name)
    list(GET test 1 script)
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -E env ${SPICE_TOOL_PATHS}
                     ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/${script}.py)
  endforeach()
endif()
