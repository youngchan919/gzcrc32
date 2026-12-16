cmake_minimum_required(VERSION 3.16)
project(gzcrc32 VERSION 0.3.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_LIBRARIES ZLIB::ZLIB)
check_cxx_source_compiles("
  #include <zlib.h>
  int main() {
    static_assert(sizeof(z_off64_t) >= 8);
    return int(crc32_combine64(1, 2, 3));
  }" HAVE_COMBINE64)
check_cxx_source_compiles("
  #include <zlib.h>
  int main() {
    static_assert(sizeof(z_off_t) >= 8);
    return int(crc32_combine(1, 2, 3));
  }" HAVE_WIDE_COMBINE)
unset(CMAKE_REQUIRED_LIBRARIES)
option(PORTABLE_COMBINE "Exercise the portable CRC implementation" OFF)
set(READ_CHUNK 131072 CACHE STRING "Maximum bytes per fread (1..1048576)")
if(NOT READ_CHUNK MATCHES "^[1-9][0-9]*$" OR READ_CHUNK GREATER 1048576)
  message(FATAL_ERROR "Invalid READ_CHUNK")
endif()
add_executable(gzcrc32 src/main.cpp src/gzip.cpp src/deflate.cpp src/combine.cpp
  src/index.cpp src/parallel.cpp src/segment.cpp)
target_link_libraries(gzcrc32 PRIVATE ZLIB::ZLIB Threads::Threads)
target_compile_definitions(gzcrc32 PRIVATE
  VERSION_STRING="${PROJECT_VERSION}" READ_CHUNK=${READ_CHUNK})
if(NOT PORTABLE_COMBINE)
  if(HAVE_COMBINE64)
    target_compile_definitions(gzcrc32 PRIVATE HAVE_COMBINE64)
  elseif(HAVE_WIDE_COMBINE)
    target_compile_definitions(gzcrc32 PRIVATE HAVE_WIDE_COMBINE)
  endif()
endif()
if(MSVC)
  target_compile_options(gzcrc32 PRIVATE /W4 /permissive-)
  target_compile_definitions(gzcrc32 PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
  target_compile_options(gzcrc32 PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
endif()
install(TARGETS gzcrc32 RUNTIME DESTINATION bin)
include(CTest)
if(BUILD_TESTING)
  find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
  add_executable(counters tests/counters.cpp src/combine.cpp)
  target_include_directories(counters PRIVATE src)
  target_link_libraries(counters PRIVATE ZLIB::ZLIB)
  target_compile_definitions(counters PRIVATE READ_CHUNK=${READ_CHUNK})
  add_test(NAME counters COMMAND counters)
  foreach(test smoke format differential metadata parallel)
    add_test(NAME ${test} COMMAND ${Python3_EXECUTABLE}
      ${PROJECT_SOURCE_DIR}/tests/${test}.py $<TARGET_FILE:gzcrc32>)
  endforeach()
endif()
