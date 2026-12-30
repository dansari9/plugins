# daveydidit plugins — root build file.
# Build one plugin:   cmake -B build -DCMAKE_BUILD_TYPE=Release -DPLUGIN=starling && cmake --build build
# Build every plugin: cmake -B build -DCMAKE_BUILD_TYPE=Release -DPLUGIN=all      && cmake --build build
# PLUGIN is one of: arsonist crumb gulp liven mince pitch rust starling snap (legacy/snap), or all.
# Each plugin folder is also a standalone CMake project: cmake -S starling -B starling/build ...
# JUCE 8.0.15 is fetched once into a shared cache (.juce-cache/, git-ignored) and reused by every plugin.
cmake_minimum_required(VERSION 3.22)
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS binary")
endif()
project(daveydidit-plugins LANGUAGES NONE)

set(PLUGIN "all" CACHE STRING "Plugin to build: arsonist crumb gulp liven mince pitch rust starling snap, or all")
set(JUCE_SHARED_CACHE "${CMAKE_CURRENT_SOURCE_DIR}/.juce-cache" CACHE PATH "Shared JUCE 8.0.15 download cache")

set(_all arsonist crumb gulp liven mince pitch rust starling snap)
if(PLUGIN STREQUAL "all")
    set(_want ${_all})
else()
    set(_want ${PLUGIN})
endif()

foreach(p ${_want})
    if(NOT p IN_LIST _all)
        message(FATAL_ERROR "Unknown PLUGIN '${p}'. Choose one of: ${_all} all")
    endif()
    set(dir "${p}")
    if(p STREQUAL "snap")
        set(dir "legacy/snap")
    endif()
    set(FETCHCONTENT_BASE_DIR "${JUCE_SHARED_CACHE}" CACHE PATH "" FORCE)
    add_subdirectory("${dir}" "${CMAKE_CURRENT_BINARY_DIR}/${p}")
endforeach()
