cmake_minimum_required(VERSION 3.25)
project(canlog VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(CANLOG_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

# 64-bit file offsets and time on the 32-bit Pi: log files and /data exceed 2 GiB.
add_compile_definitions(_FILE_OFFSET_BITS=64 _TIME_BITS=64)
add_compile_options(-Wall -Wextra -Werror)
if(CANLOG_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(YAMLCPP REQUIRED IMPORTED_TARGET yaml-cpp)

enable_testing()

add_subdirectory(third_party)
add_subdirectory(libs/j1939req)
add_subdirectory(libs/cancore)
add_subdirectory(libs/config)
add_subdirectory(tests)
add_subdirectory(logger)
add_subdirectory(emulator)
