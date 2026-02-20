#pragma once
#include <cstdint>
#include <atomic>
#include <memory>
#include <string>
#include <map>

// Memory arena for zero-allocation rendering
// PRODUCTION VALIDATION: Buffers sized for max resolution (1920x1080)
struct RenderArena {
    static constexpr size_t MAX_FRAME_WIDTH = 1920;
    static constexpr size_t MAX_FRAME_HEIGHT = 1080;
    static constexpr size_t CAMERA_BUFFER_SIZE = MAX_FRAME_WIDTH * MAX_FRAME_HEIGHT * 3 / 2;  // YUV420
    static constexpr size_t COMPOSITE_BUFFER_SIZE = CAMERA_BUFFER_SIZE;
    static constexpr size_t SUBTITLE_BITMAP_SIZE = 2048 * 256;  // 512KB for RGBA subtitles
    static constexpr size_t TEXT_LAYOUT_CACHE_SIZE = 1024 * 64;  // 64KB for layout cache
    
    uint8_t* cameraBuffer;      // Reused camera frame (YUV420 format)
    uint8_t* subtitleBitmap;    // Pre-rendered subtitle strip (RGBA)
    uint8_t* compositeBuffer;   // Final frame for RTMP (YUV420)
    char* textLayoutCache;      // LRU cache for text layouts
    size_t arenaSize;           // Total allocated size
    
    bool allocate(size_t sizeMb);
    void deallocate();
};

// Command queue for lock-free communication with Dart
struct CommandQueue {
    std::atomic<bool> hasData{false};
    char text[512];
    char lang[8];
    char targetLang[8];
    double confidence;
    int64_t timestamp;
    int32_t speakerId;
    bool isFinal;
};

// Configuration structure matching Dart SubtitleConfig
struct SubtitleConfig {
    int32_t fontSize;
    int32_t maxLines;
    int32_t positionY;
    int32_t opacity;
    bool enableDropShadow;
    bool enableTranslation;
    char fontFamily[64];
    uint32_t textColor;      // ARGB
    uint32_t backgroundColor; // ARGB
    float confidenceThreshold;
};

// Performance metrics
// PRODUCTION VALIDATION: All fields use std::atomic for thread safety ✓
struct PerformanceMetrics {
    std::atomic<uint64_t> framesProcessed{0};
    std::atomic<uint64_t> framesDropped{0};
    std::atomic<float> avgRenderTimeMs{0.0f};     // Atomic float confirmed!
    std::atomic<float> avgFrameTimeMs{0.0f};
    std::atomic<int32_t> queueDepth{0};
};

// RTMP Streaming Configuration
struct RTMPConfig {
    bool enabled;
    char serverUrl[256];
    char streamKey[128];
    int bitrate;
    int width;
    int height;
    int fps;
    
    RTMPConfig() : enabled(false), bitrate(2500000), width(1280), height(720), fps(30) {
        memset(serverUrl, 0, sizeof(serverUrl));
        memset(streamKey, 0, sizeof(streamKey));
    }
};

// Global state
extern RenderArena g_arena;
extern CommandQueue g_commandQueue;
extern SubtitleConfig g_config;
extern PerformanceMetrics g_metrics;
extern std::atomic<bool> g_running;
extern std::atomic<bool> g_rtmpEnabled;
extern RTMPConfig g_rtmpConfig;

// Thread management functions
void launch_render_thread();
void shutdown_render_thread();
void set_frame_dimensions(int32_t width, int32_t height);