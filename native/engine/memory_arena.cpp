#include "engine.h"
#include <cstdlib>
#include <cstring>

// Global instances
RenderArena g_arena = {};
CommandQueue g_commandQueue = {};
SubtitleConfig g_config = {};
PerformanceMetrics g_metrics = {};
std::atomic<bool> g_running{false};
std::atomic<bool> g_rtmpEnabled{false};

bool RenderArena::allocate(size_t sizeMb) {
    // PRODUCTION VALIDATION: Use constants from engine.h for buffer sizes
    arenaSize = CAMERA_BUFFER_SIZE + SUBTITLE_BITMAP_SIZE + COMPOSITE_BUFFER_SIZE + TEXT_LAYOUT_CACHE_SIZE;
    
    // Allocate one large block
    void* memory = malloc(arenaSize);
    if (!memory) return false;
    
    // Partition the memory using validated constants
    uint8_t* ptr = static_cast<uint8_t*>(memory);
    
    cameraBuffer = ptr;
    ptr += CAMERA_BUFFER_SIZE;
    
    subtitleBitmap = ptr;
    ptr += SUBTITLE_BITMAP_SIZE;
    
    compositeBuffer = ptr;
    ptr += COMPOSITE_BUFFER_SIZE;
    
    textLayoutCache = reinterpret_cast<char*>(ptr);
    ptr += TEXT_LAYOUT_CACHE_SIZE;
    
    // Zero out the memory
    memset(memory, 0, arenaSize);
    
    return true;
}

void RenderArena::deallocate() {
    if (cameraBuffer) {
        free(cameraBuffer);
        cameraBuffer = nullptr;
        subtitleBitmap = nullptr;
        compositeBuffer = nullptr;
        textLayoutCache = nullptr;
    }
}