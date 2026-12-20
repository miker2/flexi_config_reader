cmake_minimum_required(VERSION 3.28)

set(CFG_IS_MAIN_PROJECT OFF)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  set(CFG_IS_MAIN_PROJECT ON)
endif()

project (flexi_cfg LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)

# Set before any dependency is fetched so that everything in the build is
# instrumented consistently; mixing instrumented and uninstrumented code can
# produce false container-overflow reports.
option(CFG_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer." OFF)
if(CFG_SANITIZE)
  # -fno-sanitize-recover=undefined makes UBSan abort rather than just print,
  # so a finding fails the test instead of scrolling past in the log.
  set(_cfg_sanitize_flags
    -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_compile_options(${_cfg_sanitize_flags})
  add_link_options(${_cfg_sanitize_flags})
  message(STATUS "Enabling AddressSanitizer + UndefinedBehaviorSanitizer")
endif()

# Also set before any dependency is fetched: a translation unit has to be both
# compiled and linked with the instrumentation, so the flags have to be in place
# before any target is declared.
option(CFG_COVERAGE "Build with coverage instrumentation." OFF)
if(CFG_COVERAGE)
  # gcc and clang record coverage by different means, so the flags are not
  # interchangeable: gcov counters written beside the object files, versus an
  # LLVM profile written at exit plus a mapping section in the binary.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # -fprofile-abs-path puts absolute paths in the .gcno notes, so gcov and
    # lcov resolve sources the same way no matter which directory they run in.
    set(_cfg_coverage_flags --coverage -fprofile-abs-path)
  elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(_cfg_coverage_flags -fprofile-instr-generate -fcoverage-mapping)
  else()
    message(FATAL_ERROR
      "CFG_COVERAGE supports gcc and clang; this is ${CMAKE_CXX_COMPILER_ID}.")
  endif()
  # Optimization folds and reorders lines, which makes per-line counts report
  # against lines the source does not have. Coverage is only read off an
  # unoptimized build, so force -O0 rather than let the build type undo it.
  add_compile_options(${_cfg_coverage_flags} -O0 -g)
  add_link_options(${_cfg_coverage_flags})
  message(STATUS "Enabling coverage instrumentation for ${CMAKE_CXX_COMPILER_ID}")
endif()

include(${CMAKE_SOURCE_DIR}/cmake/colours.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/add_clang_format.cmake)
set(CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake/modules)

include(FetchContent)
include(FindPackageHandleStandardArgs)

# Get taocpp::pegtl
FetchContent_Declare(
  taocpp_pegtl
  GIT_REPOSITORY  https://github.com/taocpp/PEGTL.git
  GIT_TAG         3.2.7
  SYSTEM
  EXCLUDE_FROM_ALL
  )
FetchContent_MakeAvailable(taocpp_pegtl)

# magic_enum tag v0.9.8
option(CFG_MAGIC_ENUM_DIR "Specify the location of magic_enum headers" "")
# The sources include <magic_enum/magic_enum.hpp>, so we need the directory
# holding the magic_enum/ subdirectory, not the one holding the header.
find_path(MAGIC_ENUM_INCLUDE_DIR magic_enum/magic_enum.hpp HINTS ${CFG_MAGIC_ENUM_DIR})
find_package_handle_standard_args(magic_enum DEFAULT_MSG MAGIC_ENUM_INCLUDE_DIR)
if(magic_enum_FOUND)
  message(STATUS "Found magic_enum/magic_enum.hpp under ${MAGIC_ENUM_INCLUDE_DIR}")
  set(magic_enum_INCLUDE_DIR ${MAGIC_ENUM_INCLUDE_DIR})
  MARK_AS_ADVANCED(MAGIC_ENUM_INCLUDE_DIR)
else(magic_enum_FOUND)
  FetchContent_Declare(
    magic_enum
    GIT_REPOSITORY https://github.com/Neargye/magic_enum.git
    GIT_TAG        v0.9.8
    SYSTEM
    EXCLUDE_FROM_ALL
    )
  FetchContent_MakeAvailable(magic_enum)
  set(magic_enum_INCLUDE_DIR "${magic_enum_SOURCE_DIR}/include")
endif(magic_enum_FOUND)

# FMT tag 10.1.1
set(FMT_VERSION_REQUIRED 11.1.3)
FetchContent_Declare(
  fmt
  GIT_REPOSITORY "https://github.com/fmtlib/fmt.git"
  GIT_TAG ${FMT_VERSION_REQUIRED}
  CMAKE_ARGS -DFMT_DOC=OFF -DFMT_TEST=OFF -DFMT_INSTALL=ON -DFMT_LIB_DIR=lib
  SYSTEM
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(fmt)
set_target_properties(fmt PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

# range-v3
FetchContent_Declare(
  range-v3
  GIT_REPOSITORY "https://github.com/ericniebler/range-v3.git"
  GIT_TAG 0.12.0
  SYSTEM
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(range-v3)

option(ENABLE_CLANG_TIDY "Enable static analysis with clang-tidy" ON)
option(CFG_CLANG_TIDY_WARN_AS_ERROR "Enable warnings as errors for clang-tidy > 13" ON)

if(ENABLE_CLANG_TIDY)
  if(NOT CMAKE_CROSSCOMPILING) # adds invalid paths
    find_package(ClangTools QUIET)
    if(CLANG_TIDY_FOUND)
      if (COMPILER_VERSION_MAJOR GREATER 13 AND CFG_CLANG_TIDY_WARN_AS_ERROR)
        message(STATUS "Clang-Tidy > 13 - warning as errors")
        set(CMAKE_CXX_CLANG_TIDY "${CLANG_TIDY_BIN}" --warnings-as-errors=*)
      else()
        message(STATUS "Clang-Tidy - warnings as warnings")
        set(CMAKE_CXX_CLANG_TIDY "${CLANG_TIDY_BIN}" --warnings-as-errors=)
      endif()
    else(CLANG_TIDY_FOUND)
      message(STATUS "${Yellow}clang-tidy static analysis won't be done.${ColourReset}")
    endif(CLANG_TIDY_FOUND)
    if(NOT CLANG_FORMAT_FOUND)
      message(STATUS "${Yellow}clang-format not found. Style checks won't be done.${ColourReset}")
    endif(NOT CLANG_FORMAT_FOUND)
  endif(NOT CMAKE_CROSSCOMPILING)
else(ENABLE_CLANG_TIDY)
  set(CMAKE_CXX_CLANG_TIDY "")
endif(ENABLE_CLANG_TIDY)

option(CFG_ENABLE_DEBUG "Enable DEBUG logging." OFF)
option(CFG_ENABLE_PARSER_TRACE "Enable parser trace logging." OFF)
option(CFG_ENABLE_TEST "Enable unit tests." ON)
option(CFG_EXAMPLES "Build example applications." OFF)
option(CFG_PYTHON_BINDINGS "Build python bindings." OFF)
option(CFG_PYTHON_INSTALL_DIR "Installation directory of python bindings." "")

add_compile_definitions(-DEXAMPLE_DIR="${CMAKE_SOURCE_DIR}/examples")

if(CFG_ENABLE_DEBUG)
  add_compile_definitions(VERBOSE_DEBUG_ACTIONS=1)
  message(STATUS "Enabling VERBOSE_DEBUG_ACTIONS")
endif(CFG_ENABLE_DEBUG)

if(CFG_ENABLE_PARSER_TRACE)
  add_compile_definitions(ENABLE_PARSER_TRACE=1)
  message(STATUS "Enabling ENABLE_PARSER_TRACE")
endif(CFG_ENABLE_PARSER_TRACE)

set(PUBLIC_CFG_HEADERS include/flexi_cfg/reader.h include/flexi_cfg/parser.h)
set(CFG_HEADERS
  ${PUBLIC_CFG_HEADERS}
  include/flexi_cfg/config/actions.h
  include/flexi_cfg/config/classes.h
  include/flexi_cfg/config/exceptions.h
  include/flexi_cfg/config/grammar.h
  include/flexi_cfg/config/helpers.h
  include/flexi_cfg/config/parser-internal.h
  include/flexi_cfg/config/selector.h
  include/flexi_cfg/config/trace-internal.h
  include/details/ordered_map.h
  include/flexi_cfg/logger.h
  include/flexi_cfg/render.h
  include/flexi_cfg/render-fmt.h
  include/flexi_cfg/render-ostream.h
  include/flexi_cfg/math/actions.h
  include/flexi_cfg/math/grammar.h
  include/flexi_cfg/math/helpers.h
  include/flexi_cfg/visitor.h
  include/flexi_cfg/visitor-internal.h
  include/flexi_cfg/visitor-json.h
  include/flexi_cfg/utils.h)

add_library(flexi_cfg
  src/config_helpers.cpp
  src/config_parser.cpp
  src/config_reader.cpp
  src/math_helpers.cpp
)
add_library(flexi_cfg::flexi_cfg ALIAS flexi_cfg)
target_include_directories(flexi_cfg PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:$<INSTALL_PREFIX>/include>
  ${magic_enum_INCLUDE_DIR})
target_compile_features(flexi_cfg INTERFACE cxx_std_20)
# range-v3's meta.hpp forward-declares standard containers itself whenever Apple
# clang is detected. Those declarations do not compile against recent libc++,
# which dropped `_LIBCPP_TEMPLATE_VIS`. Opt out and let it include the real
# headers instead. No-op for the toolchains that skip that block.
target_compile_definitions(flexi_cfg PUBLIC META_NO_STD_FORWARD_DECLARATIONS)
set_target_properties(flexi_cfg PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_link_libraries(flexi_cfg
  taocpp::pegtl
  fmt::fmt
  range-v3::range-v3
)
add_clang_format(flexi_cfg)

install(TARGETS flexi_cfg
  LIBRARY DESTINATION lib)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/include/"
  DESTINATION include
  FILES_MATCHING
  PATTERN "*.h")

add_subdirectory(src)

if (CFG_ENABLE_TEST)
  # Get gtest
  FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.14.0
    SYSTEM
    EXCLUDE_FROM_ALL
    )
  FetchContent_MakeAvailable(googletest)

  # Silence clang-tidy warnings from googletest
  message( STATUS "Silencing CLANG_TIDY for gtest and gmock")
  # This doesn't seem to work for clang-13 :(
  set_target_properties(gtest PROPERTIES CXX_CLANG_TIDY "")
  set_target_properties(gtest_main PROPERTIES CXX_CLANG_TIDY "")
  set_target_properties(gmock PROPERTIES CXX_CLANG_TIDY "")
  set_target_properties(gmock_main PROPERTIES CXX_CLANG_TIDY "")

  enable_testing()
  add_subdirectory(tests)
endif()

if (CFG_PYTHON_BINDINGS)
  # Get pybind11
  FetchContent_Declare(
          pybind11
          GIT_REPOSITORY https://github.com/pybind/pybind11.git
          GIT_TAG        v2.12.0
          SYSTEM
          EXCLUDE_FROM_ALL
  )
  FetchContent_MakeAvailable(pybind11)

  message(STATUS "Building python bindings")
  add_subdirectory(python)
endif()
