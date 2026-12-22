cmake_minimum_required (VERSION 3.22)

set(CMAKE_POLICY_DEFAULT_CMP0074 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)

# A release is a single exe, so that it can be downloaded and replaced by an update. That needs the static C++ runtime. The
# server can't use that because curlpp is a DLL, so it isn't included, and then vcpkg isn't needed either.
option(TG_RELEASE_APP "Build only the wxWidgets application, as a single exe" OFF)

if(TG_RELEASE_APP)
    # these have to be set before the project and for all of the dependencies
    set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

project("task-glacier")

find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} describe --tags --always
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE GIT_VERSION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
else()
    set(GIT_VERSION "unknown")
endif()

if(DEFINED ENV{RELEASE_VERSION})
    set(APP_VERSION $ENV{RELEASE_VERSION})
else()
    set(APP_VERSION ${GIT_VERSION})
endif()

message(STATUS "Building version: ${APP_VERSION}")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED TRUE)

set(CMAKE_SKIP_BUILD_RPATH TRUE)
set(CMAKE_BUILD_WITH_INSTALL_RPATH TRUE)
set(CMAKE_INSTALL_RPATH $ORIGIN)
 
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib CACHE PATH "Where to place compiled static libraries.")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib CACHE PATH "Where to place compiled shared libraries.")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin CACHE PATH "Where to place compiled executables.")

add_subdirectory(external)
add_subdirectory(lib)

if(NOT TG_RELEASE_APP)
    add_subdirectory(exe)
    add_subdirectory(test)
endif()

# prototype of the server and UI combined into a single application
option(TG_BUILD_APP "Build the wxWidgets application prototype" OFF)

if(TG_BUILD_APP OR TG_RELEASE_APP)
    add_subdirectory(app)
endif()
