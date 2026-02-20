cmake_minimum_required(VERSION 3.10)
project(subtitle_engine)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Platform-specific configurations
if(WIN32)
    add_definitions(-DWIN32_LEAN_AND_MEAN)
    set(PLATFORM_LIBS dwrite d2d1)
    set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
elseif(APPLE)
    find_library(CORE_TEXT CoreText)
    find_library(CORE_GRAPHICS CoreGraphics)
    set(PLATFORM_LIBS ${CORE_TEXT} ${CORE_GRAPHICS})
elseif(UNIX)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FREETYPE REQUIRED freetype2)
    set(PLATFORM_LIBS ${FREETYPE_LIBRARIES})
    include_directories(${FREETYPE_INCLUDE_DIRS})
endif()

# Source files
set(SOURCES
    engine/memory_arena.cpp
    engine/renderer.cpp
    engine/ffi_bindings.cpp
)

# Create shared library
add_library(subtitle_engine SHARED ${SOURCES})

# Link platform-specific libraries
target_link_libraries(subtitle_engine ${PLATFORM_LIBS})

# Set output name based on platform
if(WIN32)
    set_target_properties(subtitle_engine PROPERTIES OUTPUT_NAME "subtitle_engine")
    set_target_properties(subtitle_engine PROPERTIES SUFFIX ".dll")
elseif(APPLE)
    set_target_properties(subtitle_engine PROPERTIES OUTPUT_NAME "subtitle_engine")
    set_target_properties(subtitle_engine PROPERTIES SUFFIX ".dylib")
else()
    set_target_properties(subtitle_engine PROPERTIES OUTPUT_NAME "subtitle_engine")
    set_target_properties(subtitle_engine PROPERTIES SUFFIX ".so")
endif()

# Compiler flags for optimization
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    target_compile_options(subtitle_engine PRIVATE -O3 -flto)
    if(NOT WIN32)
        target_compile_options(subtitle_engine PRIVATE -march=native)
    endif()
endif()

# Include directories
target_include_directories(subtitle_engine PRIVATE engine)

# Enable position independent code
set_property(TARGET subtitle_engine PROPERTY POSITION_INDEPENDENT_CODE ON)