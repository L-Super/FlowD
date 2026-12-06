cmake_minimum_required(VERSION 3.26)
project(FlowD VERSION 1.0.0.0 LANGUAGES CXX)

option(BUILD_GUI "Build the Qt Widgets download manager" ON)
option(BUILD_TEST "Build and register FlowD tests" OFF)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CheckCXXSourceCompiles)
check_cxx_source_compiles([=[
    #include <expected>
    int main() {
        std::expected<int, int> result = std::unexpected(1);
        std::expected<void, int> done;
        return done && !result ? result.error() - 1 : 1;
    }
]=] HAS_STD_EXPECTED)
if (NOT HAS_STD_EXPECTED)
    message(FATAL_ERROR "Requires a C++23 compiler and standard library with <expected> support.")
endif ()

if (MSVC)
    add_compile_options(/utf-8 /W4)
else ()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif ()

# Download CPM.cmake
set(CPM_VERSION 0.43.2)
if(DEFINED FLOWD_CPM_FILE)
    set(CPM_LOCATION "${FLOWD_CPM_FILE}")
else()
    set(CPM_LOCATION "${CMAKE_BINARY_DIR}/cmake/CPM_${CPM_VERSION}.cmake")
endif()

if(DEFINED FLOWD_CPM_FILE AND NOT EXISTS "${CPM_LOCATION}")
    message(FATAL_ERROR "FLOWD_CPM_FILE does not exist: ${CPM_LOCATION}")
endif()

if(NOT EXISTS "${CPM_LOCATION}" OR CPM_LOCATION STREQUAL "")
    message(STATUS "Downloading CPM.cmake")
    file(DOWNLOAD
        "https://github.com/cpm-cmake/CPM.cmake/releases/download/v${CPM_VERSION}/CPM.cmake"
        "${CPM_LOCATION}"
        SHOW_PROGRESS
        STATUS CPM_DOWNLOAD_STATUS
    )
    message(STATUS "Download CPM status: ${CPM_DOWNLOAD_STATUS}")
    list(GET CPM_DOWNLOAD_STATUS 0 CPM_DOWNLOAD_CODE)
    if(NOT CPM_DOWNLOAD_CODE EQUAL 0)
        message(FATAL_ERROR "Could not download CPM.cmake: ${CPM_DOWNLOAD_STATUS}")
    endif()
endif()

include("${CPM_LOCATION}")

add_subdirectory(src)

if (BUILD_TEST)
    message(STATUS "Building tests")
    enable_testing()
    add_subdirectory(tests)
endif ()
