cmake_minimum_required(VERSION 3.20)
project(mengine LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
  message(STATUS "No build type given; defaulting to RelWithDebInfo")
endif()
include(FetchContent)
FetchContent_Declare(googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG        v1.15.2
  GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(googletest)
add_library(me
  src/order_book.cpp
  src/slow_book.cpp
)
target_include_directories(me PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(me PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(me PUBLIC $<$<CONFIG:Debug>:ME_DEBUG_INVARIANTS>)
enable_testing()
add_executable(me_tests
  tests/test_order_book.cpp
  tests/test_differential.cpp
  tests/test_determinism.cpp
)
target_link_libraries(me_tests PRIVATE me GTest::gtest_main)
target_compile_options(me_tests PRIVATE -Wall -Wextra)
include(GoogleTest)
gtest_discover_tests(me_tests)
