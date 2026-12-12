cmake_minimum_required(VERSION 3.20)
project(TickBridge VERSION 1.0.0 LANGUAGES CXX)
find_package(Java 21 REQUIRED COMPONENTS Development)
add_executable(tickbridge cpp/main.cpp cpp/decoder.cpp cpp/metrics.cpp cpp/render.cpp)
target_compile_features(tickbridge PRIVATE cxx_std_20)
set_target_properties(tickbridge PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
  target_compile_options(tickbridge PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(tickbridge PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()
set(producer_sources
  "${CMAKE_CURRENT_SOURCE_DIR}/java/tickbridge/Producer.java"
  "${CMAKE_CURRENT_SOURCE_DIR}/java/tickbridge/Recording.java")
set(classes "${CMAKE_CURRENT_BINARY_DIR}/classes")
set(jar "${CMAKE_CURRENT_BINARY_DIR}/producer.jar")
add_custom_command(OUTPUT "${jar}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${classes}"
  COMMAND "${Java_JAVAC_EXECUTABLE}" -Xlint:all -Werror -encoding UTF-8 --release 21
          -d "${classes}" ${producer_sources}
  COMMAND "${Java_JAR_EXECUTABLE}" --create --file "${jar}" --main-class tickbridge.Producer
          -C "${classes}" tickbridge
  DEPENDS ${producer_sources} VERBATIM)
add_custom_target(producer ALL DEPENDS "${jar}")
include(CTest)
if(BUILD_TESTING)
  find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
  add_test(NAME interoperability COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/check.py"
    "${Java_JAVA_EXECUTABLE}" "${jar}" "$<TARGET_FILE:tickbridge>")
  set_tests_properties(interoperability PROPERTIES TIMEOUT 180)
endif()
