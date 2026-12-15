# Builds the MacMeeter engine and its tests. The app itself is built by SwiftPM
# (Package.swift at the repo root), which compiles the same sources.
cmake_minimum_required(VERSION 3.20)
project(MacMeeterEngine CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_library(macmeeter_engine STATIC
  src/mixer.cpp
  src/engine_core.cpp
  src/api.cpp
  src/backend_coreaudio.cpp
)
target_include_directories(macmeeter_engine PUBLIC include PRIVATE src)
target_compile_options(macmeeter_engine PRIVATE -Wall -Wextra -Wpedantic)
if(APPLE)
  target_link_libraries(macmeeter_engine PUBLIC "-framework CoreAudio" "-framework CoreFoundation")
endif()

enable_testing()
add_executable(engine_tests tests/test_main.cpp tests/test_api.cpp)
target_include_directories(engine_tests PRIVATE src)
find_package(Threads REQUIRED)
target_link_libraries(engine_tests PRIVATE macmeeter_engine Threads::Threads)
add_test(NAME engine_tests COMMAND engine_tests)
