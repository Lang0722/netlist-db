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

# The tools, and the tests: `ctest --test-dir build` (see README.md).
set(SPICE_TOOLS spice_dump spice_bench spice_eval spice_models spice_elab spice_query)
set(SPICE_TESTS unit_tests eval_tests elab_tests query_tests expr_tests rcl_tests lower_tests hier_tests
    params_tests paths_tests resolve_tests selector_tests nets_tests dspf_tests included_tests
    c_api_tests editor_tests usage_tests)
enable_testing()
foreach(tool ${SPICE_TOOLS})
  add_executable(${tool} tools/${tool}.cc)
endforeach()
foreach(test ${SPICE_TESTS})
  add_executable(${test} tests/${test}.cc)
  add_test(NAME ${test} COMMAND ${test})
endforeach()
foreach(program ${SPICE_TOOLS} ${SPICE_TESTS})
  target_link_libraries(${program} PRIVATE spice)
  target_compile_options(${program} PRIVATE -Wall -Wextra -Wpedantic)
endforeach()
# These also use headers of src/; the others use the public API alone.
foreach(program spice_eval spice_models spice_elab spice_query unit_tests eval_tests query_tests expr_tests
        rcl_tests lower_tests hier_tests params_tests paths_tests resolve_tests selector_tests nets_tests
        dspf_tests included_tests)
  target_include_directories(${program} PRIVATE src)
endforeach()
# These read decks of the repository (tests/decks/, query/tests/,
# golden/cases/).
foreach(test lower_tests paths_tests resolve_tests)
  target_compile_definitions(${test} PRIVATE SPICE_REPO_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
endforeach()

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
