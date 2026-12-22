cmake_minimum_required(VERSION 3.16)

project(ByteFetch VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Required libraries
find_package(PkgConfig REQUIRED)

pkg_check_modules(
    CURL REQUIRED IMPORTED_TARGET libcurl>=7.85
)

find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

# Source files
add_executable(bytefetch
    src/main.cpp
    src/network/http.cpp
    src/archive/explorer.cpp
)

# Header files
target_include_directories(bytefetch PRIVATE
    include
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

    add_test(
        NAME http
        COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/http_test.py
        $<TARGET_FILE:bytefetch>
    )

    set_tests_properties(http PROPERTIES TIMEOUT 30)

endif()