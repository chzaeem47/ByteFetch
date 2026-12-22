cmake_minimum_required(VERSION 3.16)

project(ByteFetch VERSION 0.8.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Required dependencies
find_package(PkgConfig REQUIRED)

pkg_check_modules(
    CURL REQUIRED IMPORTED_TARGET libcurl>=7.85
)

find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

# JSON library
find_path(JSON_INCLUDE_DIR nlohmann/json.hpp)

if(NOT JSON_INCLUDE_DIR)

    message(
        FATAL_ERROR
        "Install nlohmann-json3-dev"
    )

endif()

# Source files
add_executable(bytefetch
    src/main.cpp
    src/network/http.cpp
    src/archive/explorer.cpp
    src/github/github.cpp
)

# Header directories
target_include_directories(bytefetch PRIVATE
    include
    ${JSON_INCLUDE_DIR}
)

# Compiler warnings
target_compile_options(bytefetch PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

# Link libraries
target_link_libraries(bytefetch PRIVATE
    PkgConfig::CURL
    ZLIB::ZLIB
    Threads::Threads
)

# Automated testing
enable_testing()

add_test(
    NAME startup
    COMMAND bytefetch
)

find_package(Python3 COMPONENTS Interpreter)

if(Python3_Interpreter_FOUND)

    foreach(test IN ITEMS http archive)

        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/${test}_test.py")

            add_test(
                NAME ${test}
                COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/${test}_test.py"
                $<TARGET_FILE:bytefetch>
            )

            set_tests_properties(
                ${test}
                PROPERTIES TIMEOUT 30
            )

        endif()

    endforeach()

endif()

# Invalid path rejection test
add_test(
    NAME reject_path
    COMMAND bytefetch github file
    https://github.com/a/b
    ../bad
)

set_tests_properties(
    reject_path
    PROPERTIES WILL_FAIL TRUE
)

# Phase 6 - Thread pool testing
add_executable(
    pool_test
    tests/pool_test.cpp
)

target_include_directories(
    pool_test PRIVATE include
)

target_link_libraries(
    pool_test PRIVATE Threads::Threads
)

add_test(
    NAME worker_pool
    COMMAND pool_test
)

set_tests_properties(
    worker_pool
    PROPERTIES TIMEOUT 15
)


# Phase 7 - Persistent download manager

find_package(SQLite3 REQUIRED)

target_sources(bytefetch PRIVATE
    src/network/queue.cpp
)

target_link_libraries(bytefetch PRIVATE
    SQLite::SQLite3
)

if(Python3_Interpreter_FOUND)

    add_test(
        NAME queue
        COMMAND ${Python3_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/queue_test.py"
        $<TARGET_FILE:bytefetch>
    )

    set_tests_properties(
        queue
        PROPERTIES TIMEOUT 30
    )

endif()


# Phase 8 - Bandwidth scheduling tests

if(Python3_Interpreter_FOUND)

    add_test(
        NAME bandwidth
        COMMAND ${Python3_EXECUTABLE}
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/speed_test.py"
        $<TARGET_FILE:bytefetch>
    )

    set_tests_properties(
        bandwidth
        PROPERTIES TIMEOUT 25
    )

endif()


# Phase 9 - Offline media processing

target_compile_definitions(
    bytefetch PRIVATE
    MEDIA_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
)

add_test(
    NAME media
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/.media/bin/python"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/media_test.py"
    $<TARGET_FILE:bytefetch>
)

set_tests_properties(
    media
    PROPERTIES TIMEOUT 120
)


# Phase 10 - ByteFetch Local REST API

set(
    HTTP_HEADER
    "${CMAKE_BINARY_DIR}/vendor/httplib.h"
)

file(
    MAKE_DIRECTORY
    "${CMAKE_BINARY_DIR}/vendor"
)

file(
    DOWNLOAD
    "https://raw.githubusercontent.com/yhirose/cpp-httplib/v0.28.0/httplib.h"
    "${HTTP_HEADER}"
    TLS_VERIFY ON
    EXPECTED_HASH SHA256=9e5cafaa227dad5c10e837990a736cecaff03258f50d37067cedeee1dba5d344
)

add_executable(
    bytefetch_api
    src/api.cpp
)

target_include_directories(
    bytefetch_api PRIVATE
    "${CMAKE_BINARY_DIR}/vendor"
    ${JSON_INCLUDE_DIR}
)

target_link_libraries(
    bytefetch_api PRIVATE
    SQLite::SQLite3
    Threads::Threads
)

add_dependencies(
    bytefetch_api
    bytefetch
)

add_test(
    NAME api
    COMMAND ${Python3_EXECUTABLE}
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/api_test.py"
    $<TARGET_FILE:bytefetch_api>
)

set_tests_properties(
    api
    PROPERTIES TIMEOUT 35
)
