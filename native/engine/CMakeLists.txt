# Mobile CMakeLists.txt for Android/iOS with Whisper.cpp Audio Pipeline
cmake_minimum_required(VERSION 3.10)
project(sub_zero_native LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Include FetchContent for dependency management
include(FetchContent)

# Platform detection
if(ANDROID)
    set(PLATFORM_MOBILE_ANDROID TRUE)
    message(STATUS "Building for Android (${ANDROID_ABI})")
elseif(IOS)
    set(PLATFORM_MOBILE_IOS TRUE)
    message(STATUS "Building for iOS")
endif()

# Source files
set(SOURCE_FILES
    engine.h
    renderer.cpp
    ffi_bindings.cpp
    audio_capture.cpp
    whisper_bridge.cpp
)

# Create shared library for Flutter FFI
add_library(${PROJECT_NAME} SHARED ${SOURCE_FILES})

# ============================================================================
# Whisper.cpp Dependency (FetchContent for automatic download)
# ============================================================================
FetchContent_Declare(
    whisper_cpp
    GIT_REPOSITORY https://github.com/ggerganov/whisper.cpp.git
    GIT_TAG        v1.5.4  # Use stable version, update as needed
    GIT_SHALLOW    TRUE    # Faster clone
)

# Configure Whisper.cpp before making it available
set(WHISPER_BUILD_TESTS OFF CACHE BOOL "Build tests" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "Build examples" FORCE)

# Platform-specific acceleration
if(ANDROID)
    set(WHISPER_NNAPI ON CACHE BOOL "Enable NNAPI (Android Neural Networks)" FORCE)
    message(STATUS "Whisper.cpp: NNAPI acceleration enabled for Android")
elseif(IOS)
    set(WHISPER_COREML ON CACHE BOOL "Enable CoreML acceleration" FORCE)
    message(STATUS "Whisper.cpp: CoreML acceleration enabled for iOS")
endif()

FetchContent_MakeAvailable(whisper_cpp)

# ============================================================================
# Oboe Audio Library for Android (Low-latency audio)
# ============================================================================
if(ANDROID)
    FetchContent_Declare(
        oboe
        GIT_REPOSITORY https://github.com/google/oboe.git
        GIT_TAG        1.8.0
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(oboe)
endif()

# Android-specific configuration
if(ANDROID)
    # Find Android NDK libraries
    find_library(log-lib log)
    find_library(android-lib android)
    
    # FreeType (you need to build or use prebuilt)
    # Download from: https://github.com/ubawurinna/freetype-android
    set(FREETYPE_DIR "${CMAKE_SOURCE_DIR}/third_party/freetype")
    include_directories(${FREETYPE_DIR}/include)
    link_directories(${FREETYPE_DIR}/lib/${ANDROID_ABI})
    
    # HarfBuzz (you need to build or use prebuilt)
    set(HARFBUZZ_DIR "${CMAKE_SOURCE_DIR}/third_party/harfbuzz")
    include_directories(${HARFBUZZ_DIR}/include)
    link_directories(${HARFBUZZ_DIR}/lib/${ANDROID_ABI})
    
    # FFmpeg (prebuilt for Android ARM)
    # Download from: https://github.com/tanersener/mobile-ffmpeg
    set(FFMPEG_DIR "${CMAKE_SOURCE_DIR}/third_party/ffmpeg-android")
    include_directories(${FFMPEG_DIR}/include)
    link_directories(${FFMPEG_DIR}/lib/${ANDROID_ABI})
    
    # Link Android libraries
    target_link_libraries(${PROJECT_NAME}
        ${log-lib}
        ${android-lib}
        freetype
        harfbuzz
        avformat
        avcodec
        avutil
        swscale
        whisper  # Whisper.cpp
        oboe     # Low-latency audio
        OpenSLES # Android audio API
    )
    
    # Enable ARM NEON for optimization
    if(${ANDROID_ABI} MATCHES "^arm64-v8a$")
        target_compile_options(${PROJECT_NAME} PRIVATE -march=armv8-a+simd)
        message(STATUS "Enabling ARM64 NEON optimizations")
    elseif(${ANDROID_ABI} MATCHES "^armeabi-v7a$")
        target_compile_options(${PROJECT_NAME} PRIVATE -mfpu=neon)
        message(STATUS "Enabling ARMv7 NEON optimizations")
    endif()
    
endif()

# iOS-specific configuration
if(IOS)
    # CoreText and CoreGraphics are part of system frameworks
    target_link_libraries(${PROJECT_NAME}
        "-framework CoreText"
        "-framework CoreGraphics"
        "-framework Foundation"
        "-framework AudioUnit"      # Low-latency iOS audio
        "-framework AVFoundation"   # Audio capture
        "-framework CoreML"         # Whisper acceleration
        "-framework Accelerate"     # SIMD optimizations
        whisper                     # Whisper.cpp
    )
    
    # FFmpeg for iOS (prebuilt)
    # Download from: https://github.com/tanersener/mobile-ffmpeg
    set(FFMPEG_DIR "${CMAKE_SOURCE_DIR}/third_party/ffmpeg-ios")
    include_directories(${FFMPEG_DIR}/include)
    link_directories(${FFMPEG_DIR}/lib)
    
    target_link_libraries(${PROJECT_NAME}
        avformat
        avcodec
        avutil
        swscale
        "-framework VideoToolbox"  # Hardware encoding
    )
    
    # Enable ARM64 NEON
    target_compile_options(${PROJECT_NAME} PRIVATE -march=armv8-a+simd)
    message(STATUS "Enabling iOS ARM64 NEON optimizations")
    
    # iOS-specific settings
    set_target_properties(${PROJECT_NAME} PROPERTIES
        FRAMEWORK TRUE
        MACOSX_FRAMEWORK_IDENTIFIER com.subzero.native
    )
endif()

# Common compiler flags
target_compile_options(${PROJECT_NAME} PRIVATE
    -Wall
    -Wextra
    -O3              # Maximum optimization for mobile
    -ffast-math      # Fast floating point (safe for multimedia)
    -fvisibility=hidden  # Hide symbols by default
)

# Definitions
target_compile_definitions(${PROJECT_NAME} PRIVATE
    $<$<BOOL:${ANDROID}>:PLATFORM_ANDROID=1>
    $<$<BOOL:${IOS}>:PLATFORM_IOS=1>
)

message(STATUS "Mobile native library configuration complete")
