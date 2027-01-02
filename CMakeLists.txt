cmake_minimum_required(VERSION 3.16)
project(spice_frontend VERSION 0.4.10 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)

# The warnings of every target; MSVC (the language server and the Python
# module for Windows) reads the sources as UTF-8 and takes its own options
if(MSVC)
  add_compile_options(/utf-8)
  set(SPICE_WARNINGS /W3)
  set(SPICE_LIBRARY_WARNINGS /W3)
else()
  set(SPICE_WARNINGS -Wall -Wextra -Wpedantic)
  set(SPICE_LIBRARY_WARNINGS ${SPICE_WARNINGS} -Wconversion)
endif()

# A build that looks for faults while it runs, several times slower:
# `-DSPICE_SANITIZE=address,undefined`, or `-DSPICE_SANITIZE=thread`
set(SPICE_SANITIZE "" CACHE STRING "The sanitizers of GCC and Clang to build with")
if(SPICE_SANITIZE)
  add_compile_options(-O1 -g1 -fno-omit-frame-pointer -fsanitize=${SPICE_SANITIZE}
                      -fno-sanitize-recover=all)
  add_link_options(-fsanitize=${SPICE_SANITIZE})
  add_compile_definitions(SPICE_SANITIZED) # (tests/time_limit.h)
endif()

# The library: every .cc file under src/. A new file needs no change here
# (run cmake again).
file(GLOB_RECURSE SPICE_SOURCES CONFIGURE_DEPENDS src/*.cc)
add_library(spice STATIC ${SPICE_SOURCES})
add_library(spice::spice ALIAS spice)
target_include_directories(spice PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                                        $<INSTALL_INTERFACE:include>
                                 PRIVATE src)
target_compile_features(spice PUBLIC cxx_std_17)
target_link_libraries(spice PUBLIC Threads::Threads)
target_compile_options(spice PRIVATE ${SPICE_LIBRARY_WARNINGS})
# (the two servers give it to the program that starts them)
target_compile_definitions(spice PRIVATE SPICE_VERSION="${PROJECT_VERSION}")

# Another project uses the target `spice::spice`, in one of two ways: after
# `cmake --install build --prefix DIR` with `find_package(spice_frontend)`, or
# with `add_subdirectory`, which makes the library alone.
include(CMakePackageConfigHelpers)
write_basic_package_version_file(spice_frontend-config-version.cmake
                                 COMPATIBILITY SameMinorVersion)
set(SPICE_PACKAGE lib/cmake/spice_frontend)
install(TARGETS spice EXPORT spice_frontend ARCHIVE DESTINATION lib)
install(DIRECTORY include/spice DESTINATION include)
install(EXPORT spice_frontend NAMESPACE spice:: DESTINATION ${SPICE_PACKAGE}
        FILE spice_frontend-targets.cmake)
install(FILES cmake/spice_frontend-config.cmake
              ${CMAKE_CURRENT_BINARY_DIR}/spice_frontend-config-version.cmake
        DESTINATION ${SPICE_PACKAGE})
if(NOT CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  return()
endif()

# The tools
set(SPICE_TOOLS spice_dump spice_bench spice_eval spice_models spice_elab spice_query)
foreach(tool ${SPICE_TOOLS})
  add_executable(${tool} tools/${tool}.cc)
  target_link_libraries(${tool} PRIVATE spice)
  target_include_directories(${tool} PRIVATE src)
  target_compile_options(${tool} PRIVATE ${SPICE_WARNINGS})
endforeach()

# The language server (src/lsp), which the VS Code extension starts, and the
# MCP server (src/mcp), which an agent starts
foreach(server lsp mcp)
  add_executable(netlist-${server} tools/netlist_${server}.cc)
  target_link_libraries(netlist-${server} PRIVATE spice)
  target_include_directories(netlist-${server} PRIVATE src)
  target_compile_options(netlist-${server} PRIVATE ${SPICE_WARNINGS})
endforeach()

# The engine of the Circuit Workbench, which its window and its agent ask
# about a netlist. Its package has a build of its own
# (editors/workbench/build.sh); this one is for its tests
# (editors/workbench/test.sh).
add_executable(circuit-engine editors/workbench/circuit/engine/main.cc)
target_link_libraries(circuit-engine PRIVATE spice)
target_include_directories(circuit-engine PRIVATE src)
target_compile_options(circuit-engine PRIVATE ${SPICE_WARNINGS})

# The Python module `netlist_db.netlist_db` (pybind/), with `-DSPICE_PYTHON=ON`:
# pip builds it so (pybind/pyproject.toml). One build serves CPython 3.10 and
# later (the limited API).
option(SPICE_PYTHON "Build the Python module" OFF)
if(SPICE_PYTHON)
  if(CMAKE_VERSION VERSION_LESS 3.26)
    message(FATAL_ERROR "The Python module needs CMake 3.26 or later")
  endif()
  find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.SABIModule)
  set_target_properties(spice PROPERTIES POSITION_INDEPENDENT_CODE ON
                        CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
  Python_add_library(netlist_db MODULE USE_SABI 3.10 WITH_SOABI pybind/module.cc)
  set_target_properties(netlist_db PROPERTIES CXX_VISIBILITY_PRESET hidden
                        VISIBILITY_INLINES_HIDDEN ON)
  target_link_libraries(netlist_db PRIVATE spice)
  target_include_directories(netlist_db PRIVATE src)
  target_compile_options(netlist_db PRIVATE ${SPICE_LIBRARY_WARNINGS})
  install(TARGETS netlist_db LIBRARY DESTINATION netlist_db COMPONENT python)
endif()

# The tests: `ctest --test-dir build`, or `build/spice_tests` for the C++
# tests alone (GoogleTest, vendored in third_party/). Some of them are scripts,
# and a script unpacks the decks for the others.
find_package(Python3 3.8 COMPONENTS Interpreter)
if(NOT Python3_FOUND)
  message(NOTICE "No Python 3.8 or later: the library and the tools are built, without the tests")
  return()
endif()
enable_testing()
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/googletest EXCLUDE_FROM_ALL)
include(GoogleTest)

# The decks of tests/hspice/, each in a folder with its name
set(SPICE_DECKS_DIR "${CMAKE_CURRENT_BINARY_DIR}/decks")
file(GLOB SPICE_DECK_FILES CONFIGURE_DEPENDS tests/hspice/*.txt)
add_custom_command(
  OUTPUT decks.stamp
  COMMAND ${CMAKE_COMMAND} -E remove_directory ${SPICE_DECKS_DIR}
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/hspice.py
          unpack ${SPICE_DECKS_DIR}
  COMMAND ${CMAKE_COMMAND} -E touch decks.stamp
  DEPENDS ${SPICE_DECK_FILES} tests/hspice.py
  COMMENT "Unpacking the decks of tests/hspice"
  VERBATIM)
add_custom_target(spice_decks DEPENDS decks.stamp)

file(GLOB SPICE_TEST_SOURCES CONFIGURE_DEPENDS tests/*_test.cc)
add_executable(spice_tests ${SPICE_TEST_SOURCES})
target_link_libraries(spice_tests PRIVATE spice GTest::gtest_main)
target_include_directories(spice_tests PRIVATE src)
target_compile_options(spice_tests PRIVATE ${SPICE_WARNINGS})
set(SPICE_TEST_FOLDERS SPICE_REPO_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
                       SPICE_DECKS_DIR="${SPICE_DECKS_DIR}")
target_compile_definitions(spice_tests PRIVATE ${SPICE_TEST_FOLDERS})
add_dependencies(spice_tests spice_decks)
gtest_discover_tests(spice_tests)

# The speed and memory gate of the queries: `build/spice_perf`, run on
# purpose, not by ctest. Its decks are written once under build/perf.
add_executable(spice_perf tests/perf/perf_gate.cc)
target_link_libraries(spice_perf PRIVATE spice GTest::gtest_main)
target_include_directories(spice_perf PRIVATE src tests tools)
target_compile_options(spice_perf PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(spice_perf PRIVATE ${SPICE_TEST_FOLDERS}
                                              SPICE_PERF_DIR="${CMAKE_CURRENT_BINARY_DIR}/perf")

# The tests that are scripts of tests/. All but layers run the tools of this
# build. expected: the outputs of the tools on the decks of the repository
# against tests/expected/. hspice: the circuits of the decks of tests/hspice/
# against what HSPICE printed. tools_cli: what the tools tell their user.
# random_netlists: what the tools of an agent say about small random netlists
# against a count of its own. lsp_stdio: the frames that the language server
# writes while the editor writes to it. layers: a file of src/ includes only
# what is above it.
foreach(test expected hspice tools_cli random_netlists lsp_stdio layers)
  add_test(NAME ${test}
           COMMAND ${CMAKE_COMMAND} -E env SPICE_BUILD=$<TARGET_FILE_DIR:spice_dump>
                   ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/${test}.py)
endforeach()
