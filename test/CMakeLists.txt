cmake_minimum_required(VERSION 3.12)
cmake_policy(VERSION 3.12)
# Avoid warning about DOWNLOAD_EXTRACT_TIMESTAMP in CMake 3.24 and up
if (POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

# For Windows: Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

# Prevent GoogleTest from being installed with xournalpp
# This is not strictly necessary as add_subdirectory is called on ./test with
# EXCLUDE_FROM_ALL, but better safe than sorry
option(INSTALL_GTEST "Enable installation of googletest." OFF)

# Explicit flag to enable gtest download
option(DOWNLOAD_GTEST "Force download of googletest." OFF)

if (${DOWNLOAD_GTEST})
  message(STATUS "Downloading gtest...")
  # Download and build GoogleTest
  include(FetchContent)
  FetchContent_Declare(
      googletest
      URL https://github.com/google/googletest/archive/refs/tags/v1.16.0.zip
  )
  # Prevent reloading if already downloaed
  set(FETCHCONTENT_UPDATES_DISCONNECTED ON)
  FetchContent_MakeAvailable(googletest)
else ()
  # Use system GoogleTest
  find_package(GTest)
  if (NOT ${GTEST_FOUND})
    message(FATAL_ERROR
      "googletest not found. If you would like to download it automatically, add\n"
      "    -DDOWNLOAD_GTEST=on\n"
      "to the cmake command."
    )
  endif ()
endif ()

# Load configure file including constants and helper Macros
configure_file (
    config-test.h.in
    config-test.h
    ESCAPE_QUOTES @ONLY
)
# The paths of this tree, which only test_paths.cpp includes
configure_file (
    config-test-paths.h.in
    config-test-paths.h
    ESCAPE_QUOTES @ONLY
)
set(test-paths-source "${CMAKE_CURRENT_SOURCE_DIR}/test_paths.cpp")

###############################################################################
# Define test-units
###############################################################################

# Get all unit test source files
file (GLOB_RECURSE test-units-sources CONFIGURE_DEPENDS
  unit_tests/*.cpp
  main.cpp
)
# Redirects XDG_*_HOME to a temporary directory so that running the binary directly never touches the real user config
set(test-xdg-isolation-source "${CMAKE_CURRENT_SOURCE_DIR}/xdg_isolation.cpp")
# The test programs wait for the threads which were left, as the program does
set(test-program-end-source "${CMAKE_CURRENT_SOURCE_DIR}/program_end.cpp")
list(APPEND test-units-sources "${test-xdg-isolation-source}" "${test-program-end-source}" "${test-paths-source}")

# Define test-units target
add_executable (test-units EXCLUDE_FROM_ALL ${test-units-sources})
target_link_libraries (test-units xoj::core xoj::util gtest)
target_compile_features(test-units PRIVATE cxx_std_20)
target_include_directories(test-units PRIVATE "${PROJECT_BINARY_DIR}/test" "${PROJECT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/common")

###############################################################################
# Define test-gtk-integration
###############################################################################

# Get all test-gtk test source files
file (GLOB_RECURSE test-gtk-sources CONFIGURE_DEPENDS
        gtk_tests/*.cpp
        )
list(APPEND test-gtk-sources "${test-xdg-isolation-source}" "${test-program-end-source}" "${test-paths-source}")

# Define test-gtk-integration target
add_executable (test-gtk-integration EXCLUDE_FROM_ALL ${test-gtk-sources})
target_link_libraries (test-gtk-integration xoj::core xoj::util gtest_main gtest)
target_compile_features(test-gtk-integration PRIVATE cxx_std_20)
target_include_directories(test-gtk-integration PRIVATE "${PROJECT_BINARY_DIR}/test" "${CMAKE_CURRENT_SOURCE_DIR}/common")

# Control loads UI files and page templates from the build folder, and the tests need the fonts which this brings
# along. Without it, building only a test target in a fresh build folder leaves them missing, and every test which
# creates a Control crashes
add_dependencies(test-units xournalpp-dev-resources)
add_dependencies(test-gtk-integration xournalpp-dev-resources)

# The test files are not optimized in the default build type: optimizing them took more than a third of their compile time.
# The program's library, which they test, stays as it is.
foreach (test-target test-units test-gtk-integration)
    target_compile_options(${test-target} PRIVATE
            "$<$<AND:$<CONFIG:RelWithDebInfo>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_ID:AppleClang>>>:-O0>")
endforeach ()

# The program which the tests of plugins run, instead of programs of others
pkg_check_modules(TalkerModules REQUIRED IMPORTED_TARGET "gio-2.0")
add_executable (talker EXCLUDE_FROM_ALL helpers/talker.cpp)
target_compile_features(talker PRIVATE cxx_std_20)
target_link_libraries (talker PRIVATE PkgConfig::TalkerModules)
set_target_properties(talker PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
add_dependencies(test-units talker)
add_dependencies(test-gtk-integration talker)

###############################################################################
# Discover and Register Tests
###############################################################################
# MacOs needs a bit longer to find the tests on azure
# Hence, set the timeout to 30s (default 5s)
include(GoogleTest)
# Tests create a real Control, which loads and saves settings.xml: never let them touch the user's own config.
# xdg_isolation.cpp does the same for binaries that are run directly (without ctest); ctest's own variables stay as a fallback.
set(TEST_XDG_ROOT "${CMAKE_CURRENT_BINARY_DIR}/test-xdg")
file(MAKE_DIRECTORY "${TEST_XDG_ROOT}/config" "${TEST_XDG_ROOT}/data" "${TEST_XDG_ROOT}/state" "${TEST_XDG_ROOT}/cache")
list(APPEND TEST_ENV_VARS
        "XDG_CONFIG_HOME=${TEST_XDG_ROOT}/config"
        "XDG_DATA_HOME=${TEST_XDG_ROOT}/data"
        "XDG_STATE_HOME=${TEST_XDG_ROOT}/state"
        "XDG_CACHE_HOME=${TEST_XDG_ROOT}/cache")
# gtest_discover_tests forwards PROPERTIES through a generated script: keep the list separators escaped.
string(REPLACE ";" "\\;" TEST_ENV_VARS "${TEST_ENV_VARS}")
gtest_discover_tests(test-units
  DISCOVERY_TIMEOUT 30
  PROPERTIES
    ENVIRONMENT "${TEST_ENV_VARS}"
  $<$<NOT:$<STREQUAL:${TEST_GDK_PIXBUF_LOADER_CACHE},"">>:
    DEPENDS create-gdk-pixbuf-loader-cache>
)
gtest_discover_tests(test-gtk-integration
        DISCOVERY_TIMEOUT 30
        PROPERTIES
        ENVIRONMENT "${TEST_ENV_VARS}"
        $<$<NOT:$<STREQUAL:${TEST_GDK_PIXBUF_LOADER_CACHE},"">>:
        DEPENDS create-gdk-pixbuf-loader-cache>
)

###############################################################################
# Define benchmarks: gtest-like app with benchmark units - not added to CTest or the `test` target
###############################################################################

file (GLOB_RECURSE benchmarks-sources CONFIGURE_DEPENDS benchmarks/*.cpp)
add_executable (benchmarks EXCLUDE_FROM_ALL ${benchmarks-sources} "${test-program-end-source}" "${test-paths-source}")
target_link_libraries (benchmarks xoj::core xoj::util gtest_main gtest)
target_include_directories(benchmarks PRIVATE "${PROJECT_BINARY_DIR}/test" "${CMAKE_CURRENT_SOURCE_DIR}/common")
target_compile_options(benchmarks PRIVATE "-O2") # Always optimize for benchmarks

###############################################################################
# Interactive end-to-end suite (real GTK4 input through a headless wlroots compositor)
# Not part of the default `ctest` run: it is slow and needs cage, grim, ffmpeg, gdbus, wayland-scanner.
# Enable with -DENABLE_E2E=ON and run with `ctest --test-dir <build> -L e2e --output-on-failure`.
###############################################################################
option(ENABLE_E2E "Register the interactive end-to-end suite as ctest label 'e2e'" OFF)
if (ENABLE_E2E)
  add_subdirectory(e2e)
endif ()
