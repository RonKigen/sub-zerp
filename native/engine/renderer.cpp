#include "engine.h"
#include <thread>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <unordered_map>

// Platform detection for mobile
#if defined(__ANDROID__)
    #define PLATFORM_ANDROID 1
    #include <android/log.h>
    #define LOG_TAG "SubZero"
    #define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, LOG_TAG, __VA_ARGS__)
    #define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#elif defined(__APPLE__)
    #include <TargetConditionals.h>
    #if TARGET_OS_IOS || TARGET_OS_IPHONE
        #define PLATFORM_IOS 1
        #include <os/log.h>
    #endif
    #define LOGD(...) os_log(OS_LOG_DEFAULT, __VA_ARGS__)
    #define LOGE(...) os_log_error(OS_LOG_DEFAULT, __VA_ARGS__)
#else
    #define LOGD(...) printf(__VA_ARGS__)
    #define LOGE(...) fprintf(stderr, __VA_ARGS__)
#endif

// Rate-limited logging (max once per second)
static inline bool should_log() {
    static auto last_log = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::seconds>(now - last_log).count() >= 1) {
        last_log = now;
        return true;
    }
    return false;
}
#define LOGD_THROTTLED(...) if (should_log()) LOGD(__VA_ARGS__)

// ARM NEON SIMD support for mobile
#if defined(__ARM_NEON__) || defined(__ARM_NEON)
    #include <arm_neon.h>
    #define HAS_NEON 1
    LOGD("ARM NEON acceleration enabled\n");
#endif

// FFmpeg for mobile ARM platforms
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

// Mobile text rendering libraries
#if PLATFORM_ANDROID
    #include <ft2build.h>
    #include FT_FREETYPE_H
    #include <hb.h>
    #include <hb-ft.h>
#elif PLATFORM_IOS
    #include <CoreText/CoreText.h>
    #include <CoreGraphics/CoreGraphics.h>
#endif

// Global state
RenderArena g_arena;
CommandQueue g_commandQueue;
SubtitleConfig g_config;
PerformanceMetrics g_metrics;
std::atomic<bool> g_running{true};
std::atomic<bool> g_rtmpEnabled{false};
RTMPConfig g_rtmpConfig;

// Dynamic frame dimensions (not hardcoded)
struct FrameInfo {
    int32_t width = 1920;
    int32_t height = 1080;
    std::mutex mutex;
};
static FrameInfo g_frameInfo;

// Thread-safe command queue with blocking pop and non-blocking push
// Uses condition variable to avoid busy-waiting (battery-friendly)
// NOTE: std::queue internally resizes, so no data loss on burst speech
struct ThreadSafeCommandQueue {
    std::mutex mutex;
    std::condition_variable cv;
    std::queue<std::string> textQueue;
    
    void push(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex);
        textQueue.push(text);
        cv.notify_one();
    }
    
    bool pop(std::string& text, std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mutex);
        if (cv.wait_for(lock, timeout, [this] { return !textQueue.empty(); })) {
            text = textQueue.front();
            textQueue.pop();
            return true;
        }
        return false;
    }
};
static ThreadSafeCommandQueue g_safeCommandQueue;

static std::thread g_renderThread;

// Mobile-optimized text renderer
class MobileTextRenderer {
public:
    struct RenderedText {
        uint8_t* bitmap = nullptr;      // Heap-allocated, caller must free()
        int32_t width = 0;
        int32_t height = 0;
        int32_t pitch = 0;
        bool fromPool = false;          // Track if from reuse pool
    };
    
    bool initialize(float dpiScale = 1.0f);
    RenderedText renderText(const char* text, const SubtitleConfig& config);
    void cleanup();
    ~MobileTextRenderer();
    
private:
    float m_dpiScale = 1.0f;
    
#if PLATFORM_ANDROID
    FT_Library m_ftLibrary;
    FT_Face m_ftFace;
    hb_font_t* m_hbFont;
    hb_buffer_t* m_hbBuffer;
#elif PLATFORM_IOS
    CTFontRef m_font;
    CGColorSpaceRef m_colorSpace;
#endif
    
    // O(1) hash map glyph cache with LRU eviction
    static constexpr size_t MAX_GLYPH_CACHE = 256;
    struct CachedGlyph {
        uint8_t* bitmap = nullptr;
        int32_t width = 0, height = 0;
        int32_t bearingX = 0, bearingY = 0;
        int32_t advance = 0;
        uint32_t lastUsed = 0; // For LRU eviction
    };
    std::unordered_map<uint32_t, CachedGlyph> m_glyphCache;
    uint32_t m_cacheCounter = 0; // LRU counter
    
    CachedGlyph* lookupGlyph(uint32_t codepoint);
    void cacheGlyph(uint32_t codepoint, const CachedGlyph& glyph);
    
    // Bitmap reuse pool to avoid malloc/free overhead
    // NOTE: Single buffer design for single-threaded subtitle rendering.
    // For concurrent multi-subtitle support (speaker diarization), upgrade to:
    // std::array<std::unique_ptr<uint8_t[]>, N> with atomic round-robin.
    uint8_t* m_bitmapPool = nullptr;
    size_t m_bitmapPoolSize = 0;
};

static MobileTextRenderer s_textRenderer;

// Frame pool to avoid expensive malloc/free per frame
class FramePool {
    std::vector<AVFrame*> m_pool;
    std::mutex m_mutex;
    static constexpr size_t MAX_POOL_SIZE = RenderConfig::MAX_FRAME_POOL_SIZE;
public:
    AVFrame* acquire() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_pool.empty()) {
            AVFrame* frame = m_pool.back();
            m_pool.pop_back();
            return frame;
        }
        return av_frame_alloc();
    }
    
    void release(AVFrame* frame) {
        if (!frame) return;
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_pool.size() < MAX_POOL_SIZE) {
            av_frame_unref(frame);
            m_pool.push_back(frame);
        } else {
            // Pool full, discard to prevent unbounded growth
            av_frame_free(&frame);
        }
    }
    
    ~FramePool() {
        for (auto* f : m_pool) {
            if (f) av_frame_free(&f);
        }
    }
};
static FramePool g_framePool;

// Production constants (mobile-optimized)
// DEPLOYMENT CHECKLIST before production:
// 1. Verify engine.h: RenderArena buffers sized for max resolution
// 2. Verify engine.h: PerformanceMetrics uses std::atomic<float> for avgRenderTimeMs
// 3. Add bundled font to Flutter assets and update fontPaths[] above
// 4. Test RTMP reconnection under network instability
// 5. Profile memory with Instruments (iOS) or Android Studio Profiler
namespace RenderConfig {
    constexpr int TARGET_FPS = 30;                      // Mobile battery optimization
    constexpr int TARGET_FRAME_TIME_US = 1000000 / TARGET_FPS;  // 33333 microseconds
    constexpr size_t MAX_BITMAP_SIZE_KB = 512;         // 512KB mobile memory limit
    constexpr size_t MAX_FRAME_POOL_SIZE = 8;          // Prevent unbounded growth
    constexpr int RTMP_MIN_RETRY_MS = 1000;            // 1 second
    constexpr int RTMP_MAX_RETRY_MS = 30000;           // 30 seconds max backoff
    constexpr int SUBTITLE_QUEUE_TIMEOUT_MS = 10;      // Queue poll timeout
}

bool MobileTextRenderer::initialize(float dpiScale) {
    m_dpiScale = dpiScale;
    
#if PLATFORM_ANDROID
    // Initialize FreeType for Android
    FT_Error error = FT_Init_FreeType(&m_ftLibrary);
    if (error) {
        LOGE("Failed to initialize FreeType: %d\n", error);
        return false;
    }
    
    // Try multiple font paths for robustness (bundled → system → legacy)
    // PRODUCTION DEPLOYMENT: Uncomment the bundled font line after adding fonts to assets/
    const char* fontPaths[] = {
        // "assets/fonts/Roboto-Regular.ttf",  // TODO: Uncomment after adding font (see assets/fonts/README.md)
        "/system/fonts/Roboto-Regular.ttf",     // Standard Android
        "/system/fonts/DroidSans.ttf",          // Legacy Android fallback
        "/system/fonts/NotoSans-Regular.ttf",   // Android 5.0+
        nullptr
    };
    
    bool fontLoaded = false;
    for (const char** path = fontPaths; *path; ++path) {
        error = FT_New_Face(m_ftLibrary, *path, 0, &m_ftFace);
        if (error == 0) {
            LOGD("Loaded font: %s\n", *path);
            fontLoaded = true;
            break;
        }
    }
    
    if (!fontLoaded) {
        LOGE("Failed to load any font (tried %zu paths). Ship a bundled font!\n", 
             sizeof(fontPaths)/sizeof(fontPaths[0]) - 1);
        FT_Done_FreeType(m_ftLibrary);
        return false;
    }
    
    // Initialize HarfBuzz for text shaping
    m_hbFont = hb_ft_font_create(m_ftFace, nullptr);
    if (!m_hbFont) {
        LOGE("Failed to create HarfBuzz font\n");
        FT_Done_Face(m_ftFace);
        FT_Done_FreeType(m_ftLibrary);
        return false;
    }
    
    m_hbBuffer = hb_buffer_create();
    if (!m_hbBuffer) {
        LOGE("Failed to create HarfBuzz buffer\n");
        hb_font_destroy(m_hbFont);
        FT_Done_Face(m_ftFace);
        FT_Done_FreeType(m_ftLibrary);
        return false;
    }
    
    // Allocate bitmap reuse pool (512KB)
    m_bitmapPoolSize = RenderConfig::MAX_BITMAP_SIZE_KB * 1024;
    m_bitmapPool = static_cast<uint8_t*>(malloc(m_bitmapPoolSize));
    if (!m_bitmapPool) {
        LOGE("Failed to allocate bitmap pool\n");
    }
    
    LOGD("TextRenderer initialized (Android: FreeType + HarfBuzz)\n");
    return true;
    
#elif PLATFORM_IOS
    // Initialize CoreText for iOS with Retina scaling
    // Try primary font first, fallback to system font
    const CFStringRef fontNames[] = {
        CFSTR("HelveticaNeue"),      // Preferred
        CFSTR(".AppleSystemUIFont"), // System fallback
        nullptr
    };
    
    CGFloat fontSize = 24.0 * m_dpiScale;
    for (const CFStringRef* name = fontNames; *name; ++name) {
        m_font = CTFontCreateWithName(*name, fontSize, nullptr);
        if (m_font) {
            LOGD("Loaded iOS font\n");
            break;
        }
    }
    
    if (!m_font) {
        LOGE("Failed to create any CoreText font\n");
        return false;
    }
    
    m_colorSpace = CGColorSpaceCreateDeviceRGB();
    if (!m_colorSpace) {
        LOGE("Failed to create color space\n");
        CFRelease(m_font);
        return false;
    }
    
    // Allocate bitmap reuse pool
    m_bitmapPoolSize = RenderConfig::MAX_BITMAP_SIZE_KB * 1024;
    m_bitmapPool = static_cast<uint8_t*>(malloc(m_bitmapPoolSize));
    if (!m_bitmapPool) {
        LOGE("Failed to allocate bitmap pool\n");
    }
    
    LOGD("TextRenderer initialized (iOS: CoreText, scale=%.1f)\n", m_dpiScale);
    return true;
    
#else
    LOGE("Unsupported platform for text rendering\n");
    return false;
#endif
}

MobileTextRenderer::CachedGlyph* MobileTextRenderer::lookupGlyph(uint32_t codepoint) {
    auto it = m_glyphCache.find(codepoint);
    if (it != m_glyphCache.end()) {
        it->second.lastUsed = ++m_cacheCounter; // Update LRU
        return &it->second;
    }
    return nullptr;
}

void MobileTextRenderer::cacheGlyph(uint32_t codepoint, const CachedGlyph& glyph) {
    if (m_glyphCache.size() < MAX_GLYPH_CACHE) {
        // Add to cache
        CachedGlyph newGlyph = glyph;
        newGlyph.lastUsed = ++m_cacheCounter;
        m_glyphCache[codepoint] = newGlyph;
    } else {
        // LRU eviction: find least recently used
        uint32_t lruCodepoint = 0;
        uint32_t minUsed = UINT32_MAX;
        for (auto& pair : m_glyphCache) {
            if (pair.second.lastUsed < minUsed) {
                minUsed = pair.second.lastUsed;
                lruCodepoint = pair.first;
            }
        }
        
        // Free old glyph bitmap
        auto it = m_glyphCache.find(lruCodepoint);
        if (it != m_glyphCache.end()) {
            if (it->second.bitmap) {
                free(it->second.bitmap);
            }
            m_glyphCache.erase(it);
        }
        
        // Add new glyph
        CachedGlyph newGlyph = glyph;
        newGlyph.lastUsed = ++m_cacheCounter;
        m_glyphCache[codepoint] = newGlyph;
    }
}

MobileTextRenderer::RenderedText MobileTextRenderer::renderText(const char* text, const SubtitleConfig& config) {
    RenderedText result = {};
    
    int32_t scaledFontSize = static_cast<int32_t>(config.fontSize * m_dpiScale);
    
#if PLATFORM_ANDROID
    // Shape text with HarfBuzz
    hb_buffer_clear_contents(m_hbBuffer);
    hb_buffer_add_utf8(m_hbBuffer, text, -1, 0, -1);
    hb_buffer_set_direction(m_hbBuffer, HB_DIRECTION_LTR);
    hb_buffer_set_script(m_hbBuffer, HB_SCRIPT_LATIN);
    hb_buffer_set_language(m_hbBuffer, hb_language_from_string("en", -1));
    hb_shape(m_hbFont, m_hbBuffer, nullptr, 0);
    
    // Get glyph info
    unsigned int glyphCount;
    hb_glyph_info_t* glyphInfo = hb_buffer_get_glyph_infos(m_hbBuffer, &glyphCount);
    hb_glyph_position_t* glyphPos = hb_buffer_get_glyph_positions(m_hbBuffer, &glyphCount);
    
    // Calculate text dimensions
    int32_t totalWidth = 0;
    int32_t maxHeight = scaledFontSize;
    
    for (unsigned int i = 0; i < glyphCount; ++i) {
        totalWidth += glyphPos[i].x_advance >> 6; // Convert from 26.6 fixed point
    }
    
    result.width = totalWidth;
    result.height = static_cast<int32_t>(maxHeight * 1.2f); // Line spacing
    
#elif PLATFORM_IOS
    // Measure text with CoreText
    CFStringRef textString = CFStringCreateWithCString(nullptr, text, kCFStringEncodingUTF8);
    CFMutableAttributedStringRef attrString = CFAttributedStringCreateMutable(nullptr, 0);
    CFAttributedStringReplaceString(attrString, CFRangeMake(0, 0), textString);
    CFAttributedStringSetAttribute(attrString, CFRangeMake(0, CFStringGetLength(textString)),
                                    kCTFontAttributeName, m_font);
    
    CTLineRef line = CTLineCreateWithAttributedString(attrString);
    CGRect bounds = CTLineGetImageBounds(line, nullptr);
    
    result.width = static_cast<int32_t>(CGRectGetWidth(bounds));
    result.height = static_cast<int32_t>(scaledFontSize * 1.2f);
    
    CFRelease(line);  // FIX: Release line to prevent memory leak
    CFRelease(textString);
    CFRelease(attrString);
#endif
    
    result.pitch = result.width * 4; // RGBA
    
    // Mobile-safe memory allocation with size limits
    const size_t maxBitmapSize = RenderConfig::MAX_BITMAP_SIZE_KB * 1024;
    size_t requiredSize = result.width * result.height * 4;
    
    if (requiredSize > maxBitmapSize) {
        LOGE("Subtitle too large: %zu bytes (max %zu), scaling down\n", requiredSize, maxBitmapSize);
        float scale = sqrtf(static_cast<float>(maxBitmapSize) / requiredSize);
        result.width = static_cast<int32_t>(result.width * scale);
        result.height = static_cast<int32_t>(result.height * scale);
        requiredSize = result.width * result.height * 4;
    }
    
    // Try bitmap reuse pool first to avoid malloc overhead
    void* alignedBitmap = nullptr;
    bool usingPool = false;
    
    if (m_bitmapPool && requiredSize <= m_bitmapPoolSize) {
        alignedBitmap = m_bitmapPool;
        usingPool = true;
    } else {
        // Allocate new bitmap with alignment for NEON (64-byte aligned)
#if defined(__ANDROID__) || defined(__APPLE__)
        int ret = posix_memalign(&alignedBitmap, 64, requiredSize);
        if (ret != 0) {
            LOGE("posix_memalign failed (%d), falling back to malloc\n", ret);
            alignedBitmap = malloc(requiredSize);
            if (!alignedBitmap) {
                LOGE("Failed to allocate %zu bytes for subtitle bitmap\n", requiredSize);
                return result;
            }
        }
#else
        alignedBitmap = malloc(requiredSize);
        if (!alignedBitmap) {
            LOGE("Failed to allocate %zu bytes for subtitle bitmap\n", requiredSize);
            return result;
        }
#endif
    }
    
    result.bitmap = static_cast<uint8_t*>(alignedBitmap);
    if (!result.bitmap) {
        LOGE("Null bitmap pointer\n");
        return result;
    }
    memset(result.bitmap, 0, requiredSize);
    
    // Track if bitmap is from pool (caller must not free pool memory)
    result.fromPool = usingPool;
    
    // Render glyphs
    int32_t penX = 0;
    int32_t penY = result.height - static_cast<int32_t>(scaledFontSize * 0.25f);
    
    uint8_t textR = (config.textColor >> 16) & 0xFF;
    uint8_t textG = (config.textColor >> 8) & 0xFF;
    uint8_t textB = config.textColor & 0xFF;
    
#if PLATFORM_ANDROID
    FT_Set_Pixel_Sizes(m_ftFace, 0, scaledFontSize);
    
    for (unsigned int i = 0; i < glyphCount; ++i) {
        FT_UInt glyphIndex = glyphInfo[i].codepoint;
        
        // Try cache first
        CachedGlyph* cached = lookupGlyph(glyphIndex);
        
        if (!cached) {
            // Render glyph
            if (FT_Load_Glyph(m_ftFace, glyphIndex, FT_LOAD_RENDER) == 0) {
                FT_GlyphSlot slot = m_ftFace->glyph;
                
                // Cache glyph
                CachedGlyph newGlyph;
                newGlyph.codepoint = glyphIndex;
                newGlyph.width = slot->bitmap.width;
                newGlyph.height = slot->bitmap.rows;
                newGlyph.bearingX = slot->bitmap_left;
                newGlyph.bearingY = slot->bitmap_top;
                newGlyph.advance = slot->advance.x >> 6;
                
                size_t glyphSize = newGlyph.width * newGlyph.height;
                newGlyph.bitmap = static_cast<uint8_t*>(malloc(glyphSize));
                if (newGlyph.bitmap) {
                    memcpy(newGlyph.bitmap, slot->bitmap.buffer, glyphSize);
                    cacheGlyph(glyphIndex, newGlyph);
                    cached = lookupGlyph(glyphIndex);
                }
            }
        }
        
        // Blit glyph
        if (cached && cached->bitmap) {
            int32_t x0 = penX + cached->bearingX;
            int32_t y0 = penY - cached->bearingY;
            
            for (int32_t y = 0; y < cached->height; ++y) {
                for (int32_t x = 0; x < cached->width; ++x) {
                    int32_t dstX = x0 + x;
                    int32_t dstY = y0 + y;
                    
                    if (dstX >= 0 && dstX < result.width && dstY >= 0 && dstY < result.height) {
                        uint8_t alpha = cached->bitmap[y * cached->width + x];
                        if (alpha > 0) {
                            uint8_t* pixel = result.bitmap + (dstY * result.width + dstX) * 4;
                            
                            // Premultiplied alpha
                            uint8_t finalAlpha = (alpha * config.opacity) / 255;
                            pixel[0] = (textR * finalAlpha) / 255;
                            pixel[1] = (textG * finalAlpha) / 255;
                            pixel[2] = (textB * finalAlpha) / 255;
                            pixel[3] = finalAlpha;
                        }
                    }
                }
            }
            
            penX += cached->advance;
        }
    }
    
#elif PLATFORM_IOS
    // Draw with CoreGraphics
    CGContextRef ctx = CGBitmapContextCreate(result.bitmap, result.width, result.height,
                                             8, result.pitch, m_colorSpace,
                                             kCGImageAlphaPremultipliedLast);
    if (ctx) {
        // Set text color
        CGFloat r = textR / 255.0f;
        CGFloat g = textG / 255.0f;
        CGFloat b = textB / 255.0f;
        CGFloat a = config.opacity / 255.0f;
        CGContextSetRGBFillColor(ctx, r, g, b, a);
        
        // Draw text
        CTLineDraw(line, ctx);
        
        CGContextRelease(ctx);
    } else {
        LOGE("Failed to create CGBitmapContext\n");
    }
#endif
    
    return result;
}

MobileTextRenderer::~MobileTextRenderer() {
    // Ensure cleanup on destruction to prevent leaks
    cleanup();
}

void MobileTextRenderer::cleanup() {
#if PLATFORM_ANDROID
    // Free all cached glyphs
    for (auto& pair : m_glyphCache) {
        if (pair.second.bitmap) {
            free(pair.second.bitmap);
        }
    }
    m_glyphCache.clear();
    
    // Free HarfBuzz resources
    if (m_hbBuffer) {
        hb_buffer_destroy(m_hbBuffer);
        m_hbBuffer = nullptr;
    }
    if (m_hbFont) {
        hb_font_destroy(m_hbFont);
        m_hbFont = nullptr;
    }
    
    // Free FreeType resources
    if (m_ftFace) {
        FT_Done_Face(m_ftFace);
        m_ftFace = nullptr;
    }
    if (m_ftLibrary) {
        FT_Done_FreeType(m_ftLibrary);
        m_ftLibrary = nullptr;
    }
    
    LOGD("TextRenderer cleaned up (Android)\n");
    
#elif PLATFORM_IOS
    // Free all cached glyphs
    for (auto& pair : m_glyphCache) {
        if (pair.second.bitmap) {
            free(pair.second.bitmap);
        }
    }
    m_glyphCache.clear();
    
    if (m_font) {
        CFRelease(m_font);
        m_font = nullptr;
    }
    if (m_colorSpace) {
        CGColorSpaceRelease(m_colorSpace);
        m_colorSpace = nullptr;
    }
    
    LOGD("TextRenderer cleaned up (iOS)\n");
#endif
    
    // Free bitmap pool
    if (m_bitmapPool) {
        free(m_bitmapPool);
        m_bitmapPool = nullptr;
    }
}

// ARM NEON-optimized RGBA to YUV conversion (mobile-specific)
#ifdef HAS_NEON
void neon_rgba_to_yuv420(const uint8_t* rgba, int width, int height,
                         uint8_t* yPlane, uint8_t* uvPlane,
                         int subtitleX, int subtitleY,
                         int frameWidth, int frameHeight) {
    // NEON constants for Rec.709 (fixed-point)
    const int16x8_t coef_ry = vdupq_n_s16(54);   // 0.2126 * 256
    const int16x8_t coef_gy = vdupq_n_s16(183);  // 0.7152 * 256
    const int16x8_t coef_by = vdupq_n_s16(18);   // 0.0722 * 256
    const int16x8_t coef_ru = vdupq_n_s16(-29);  // -0.1146 * 256
    const int16x8_t coef_gu = vdupq_n_s16(-99);  // -0.3854 * 256
    const int16x8_t coef_bu = vdupq_n_s16(128);  // 0.5000 * 256
    const int16x8_t coef_rv = vdupq_n_s16(128);  // 0.5000 * 256
    const int16x8_t coef_gv = vdupq_n_s16(-116); // -0.4542 * 256
    const int16x8_t coef_bv = vdupq_n_s16(-12);  // -0.0458 * 256
    
    for (int y = 0; y < height && (subtitleY + y) < frameHeight; ++y) {
        const uint8_t* srcRow = rgba + y * width * 4;
        int dstY = subtitleY + y;
        
        // Process 8 pixels at once with NEON
        int x = 0;
        for (; x + 7 < width && (subtitleX + x + 7) < frameWidth; x += 8) {
            // Load 8 RGBA pixels
            uint8x8x4_t rgba_pixels = vld4_u8(srcRow + x * 4);
            
            // Quick alpha check
            uint8x8_t alphaMask = vcgt_u8(rgba_pixels.val[3], vdup_n_u8(0));
            uint64_t hasMask = vget_lane_u64(vreinterpret_u64_u8(alphaMask), 0);
            if (hasMask == 0) continue;
            
            // Convert to 16-bit for multiplication
            uint16x8_t r16 = vmovl_u8(rgba_pixels.val[0]);
            uint16x8_t g16 = vmovl_u8(rgba_pixels.val[1]);
            uint16x8_t b16 = vmovl_u8(rgba_pixels.val[2]);
            uint16x8_t a16 = vmovl_u8(rgba_pixels.val[3]);
            
            // Calculate Y = 16 + (54*R + 183*G + 18*B) >> 8
            int16x8_t y_calc = vaddq_s16(
                vaddq_s16(
                    vmulq_s16(vreinterpretq_s16_u16(r16), coef_ry),
                    vmulq_s16(vreinterpretq_s16_u16(g16), coef_gy)
                ),
                vmulq_s16(vreinterpretq_s16_u16(b16), coef_by)
            );
            uint8x8_t y_result = vqmovun_s16(vshrq_n_s16(y_calc, 8));
            y_result = vadd_u8(y_result, vdup_n_u8(16));
            
            // Write Y values with alpha blending
            for (int i = 0; i < 8 && (x + i) < width; ++i) {
                int dstX = subtitleX + x + i;
                if (dstX < frameWidth) {
                    uint8_t srcY = vget_lane_u8(y_result, i);
                    uint8_t alpha = vget_lane_u8(rgba_pixels.val[3], i);
                    if (alpha > 0) {
                        uint8_t* yPixel = yPlane + dstY * frameWidth + dstX;
                        *yPixel = (srcY * alpha + *yPixel * (255 - alpha)) / 255;
                    }
                }
            }
        }
        
        // Process remaining pixels scalar
        for (; x < width && (subtitleX + x) < frameWidth; ++x) {
            const uint8_t* pixel = srcRow + x * 4;
            int dstX = subtitleX + x;
            
            if (pixel[3] > 0) {
                int r = pixel[0], g = pixel[1], b = pixel[2], a = pixel[3];
                uint8_t srcY = 16 + ((54*r + 183*g + 18*b) >> 8);
                
                uint8_t* yPixel = yPlane + dstY * frameWidth + dstX;
                *yPixel = (srcY * a + *yPixel * (255 - a)) / 255;
                
                // UV subsampling (2x2)
                if ((dstX & 1) == 0 && (dstY & 1) == 0) {
                    uint8_t srcU = 128 + ((-29*r - 99*g + 128*b) >> 8);
                    uint8_t srcV = 128 + ((128*r - 116*g - 12*b) >> 8);
                    
                    uint8_t* uPixel = uvPlane + (dstY/2) * frameWidth + (dstX & ~1);
                    uint8_t* vPixel = uPixel + 1;
                    *uPixel = (srcU * a + *uPixel * (255 - a)) / 255;
                    *vPixel = (srcV * a + *vPixel * (255 - a)) / 255;
                }
            }
        }
    }
}
#endif

// Fallback scalar RGBA to YUV conversion
void scalar_rgba_to_yuv420(const uint8_t* rgba, int width, int height,
                           uint8_t* yPlane, uint8_t* uvPlane,
                           int subtitleX, int subtitleY,
                           int frameWidth, int frameHeight) {
    
    for (int y = 0; y < height && (subtitleY + y) < frameHeight; ++y) {
        const uint8_t* srcRow = rgba + y * width * 4;
        int dstY = subtitleY + y;
        
        for (int x = 0; x < width && (subtitleX + x) < frameWidth; ++x) {
            const uint8_t* pixel = srcRow + x * 4;
            int dstX = subtitleX + x;
            
            if (pixel[3] > 0) { // Has alpha
                // Integer fixed-point Rec.709 conversion
                int r = pixel[0], g = pixel[1], b = pixel[2], a = pixel[3];
                
                uint8_t srcY = 16 + ((54*r + 183*g + 18*b) >> 8);
                uint8_t srcU = 128 + ((-29*r - 99*g + 128*b) >> 8);
                uint8_t srcV = 128 + ((128*r - 116*g - 12*b) >> 8);
                
                // Alpha blend Y
                uint8_t* yPixel = yPlane + dstY * frameWidth + dstX;
                *yPixel = (srcY * a + *yPixel * (255 - a)) / 255;
                
                // Alpha blend UV (subsampled 2x2)
                if ((dstX & 1) == 0 && (dstY & 1) == 0) {
                    uint8_t* uPixel = uvPlane + (dstY/2) * frameWidth + (dstX & ~1);
                    uint8_t* vPixel = uPixel + 1;
                    *uPixel = (srcU * a + *uPixel * (255 - a)) / 255;
                    *vPixel = (srcV * a + *vPixel * (255 - a)) / 255;
                }
            }
        }
    }
}

// Main render loop
void render_loop() {
    // Detect DPI scale dynamically
    float dpiScale = 1.0f;
#if PLATFORM_ANDROID
    // TODO: Get from DisplayMetrics.density via JNI
    // dpiScale = getDisplayDensity();
    dpiScale = 2.0f; // Default for typical high-DPI Android
#elif PLATFORM_IOS
    // TODO: Get from UIScreen.main.scale via Objective-C
    // dpiScale = [[UIScreen mainScreen] scale];
    dpiScale = 2.0f; // Default for Retina
#endif
    
    if (!s_textRenderer.initialize(dpiScale)) {
        LOGE("Failed to initialize text renderer\n");
        return;
    }
    
    LOGD("Mobile render loop started (DPI scale: %.1f)\n", dpiScale);
    
    auto lastFrameTime = std::chrono::high_resolution_clock::now();
    const auto targetFrameTime = std::chrono::microseconds(RenderConfig::TARGET_FRAME_TIME_US);
    
    // FFmpeg streaming state
    AVFormatContext* formatCtx = nullptr;
    AVCodecContext* codecCtx = nullptr;
    SwsContext* swsCtx = nullptr;
    bool streamingInitialized = false;
    bool encodingError = false;
    
    // RTMP error recovery with exponential backoff
    auto lastRtmpError = std::chrono::steady_clock::now();
    int rtmpRetryDelayMs = RenderConfig::RTMP_MIN_RETRY_MS;
    
    while (g_running.load(std::memory_order_acquire)) {
        auto frameStart = std::chrono::high_resolution_clock::now();
        
        // Process subtitle command from thread-safe queue
        std::string subtitleText;
        if (g_safeCommandQueue.pop(subtitleText, std::chrono::milliseconds(RenderConfig::SUBTITLE_QUEUE_TIMEOUT_MS))) {
            auto rendered = s_textRenderer.renderText(subtitleText.c_str(), g_config);
            
            // Composite onto camera frame
            if (rendered.bitmap && g_arena.cameraBuffer && g_arena.compositeBuffer) {
                // Get dynamic frame dimensions
                int frameWidth, frameHeight;
                {
                    std::lock_guard<std::mutex> lock(g_frameInfo.mutex);
                    frameWidth = g_frameInfo.width;
                    frameHeight = g_frameInfo.height;
                }
                
                // Copy camera base (assumes RenderArena buffers are sized for max resolution)
                // IMPORTANT: engine.h must allocate buffers >= frameWidth * frameHeight * 3/2
                const size_t frameSize = frameWidth * frameHeight * 3 / 2;
                memcpy(g_arena.compositeBuffer, g_arena.cameraBuffer, frameSize);
                
                // Calculate subtitle position with bounds checking (centered horizontally, bottom aligned)
                int posY = std::max(0, std::min(g_config.positionY, frameHeight));
                int subtitleX = std::max(0, (frameWidth - rendered.width) / 2);
                int subtitleY = std::max(0, frameHeight - rendered.height - posY);
                
                uint8_t* yPlane = g_arena.compositeBuffer;
                uint8_t* uvPlane = yPlane + frameWidth * frameHeight;
                
                // Use NEON-accelerated blending if available
#ifdef HAS_NEON
                neon_rgba_to_yuv420(rendered.bitmap, rendered.width, rendered.height,
                                    yPlane, uvPlane, subtitleX, subtitleY,
                                    frameWidth, frameHeight);
#else
                scalar_rgba_to_yuv420(rendered.bitmap, rendered.width, rendered.height,
                                      yPlane, uvPlane, subtitleX, subtitleY,
                                      frameWidth, frameHeight);
#endif
                
                // Free bitmap only if not from pool
                if (!rendered.fromPool && rendered.bitmap) {
                    free(rendered.bitmap);
                }
            }
            
            g_metrics.framesProcessed.fetch_add(1, std::memory_order_relaxed);
        }
        
        // RTMP streaming (mobile-optimized with hardware encoding)
        if (g_rtmpEnabled.load(std::memory_order_acquire) && g_rtmpConfig.enabled) {
            // Error recovery with exponential backoff
            if (encodingError) {
                auto now = std::chrono::steady_clock::now();
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastRtmpError).count();
                
                if (elapsed > rtmpRetryDelayMs) {
                    LOGD("Attempting RTMP reconnection after %d ms...\n", rtmpRetryDelayMs);
                    encodingError = false;
                    streamingInitialized = false;
                    
                    // Exponential backoff
                    rtmpRetryDelayMs = std::min(rtmpRetryDelayMs * 2, RenderConfig::RTMP_MAX_RETRY_MS);
                    
                    // Clean up failed contexts
                    if (swsCtx) {
                        sws_freeContext(swsCtx);
                        swsCtx = nullptr;
                    }
                    if (codecCtx) {
                        avcodec_free_context(&codecCtx);
                        codecCtx = nullptr;
                    }
                    if (formatCtx) {
                        if (!(formatCtx->oformat->flags & AVFMT_NOFILE)) {
                            avio_closep(&formatCtx->pb);
                        }
                        avformat_free_context(formatCtx);
                        formatCtx = nullptr;
                    }
                } else {
                    // Still in backoff period, skip this frame
                    goto frame_timing;
                }
            }
            
            if (!encodingError) {
            if (!streamingInitialized) {
                LOGD("Initializing mobile FFmpeg RTMP streaming...\n");
                
                // Select hardware encoder based on platform
                AVCodec* codec = nullptr;
#if PLATFORM_ANDROID
                // Try MediaCodec hardware encoder first
                codec = avcodec_find_encoder_by_name("h264_mediacodec");
                if (!codec) {
                    LOGE("MediaCodec not available, falling back to software encoder\n");
                    codec = avcodec_find_encoder(AV_CODEC_ID_H264);
                }
#elif PLATFORM_IOS
                // Try VideoToolbox hardware encoder
                codec = avcodec_find_encoder_by_name("h264_videotoolbox");
                if (!codec) {
                    LOGE("VideoToolbox not available, falling back to software encoder\n");
                    codec = avcodec_find_encoder(AV_CODEC_ID_H264);
                }
#else
                codec = avcodec_find_encoder(AV_CODEC_ID_H264);
#endif
                
                if (!codec) {
                    LOGE("No H.264 encoder found\n");
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                LOGD("Using encoder: %s\n", codec->name);
                
                // Allocate codec context
                codecCtx = avcodec_alloc_context3(codec);
                if (!codecCtx) {
                    LOGE("Failed to allocate codec context\n");
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                // Get dynamic frame dimensions
                int streamWidth, streamHeight;
                {
                    std::lock_guard<std::mutex> lock(g_frameInfo.mutex);
                    // Use 720p for mobile streaming (better performance)
                    streamWidth = (g_frameInfo.width > 1280) ? 1280 : g_frameInfo.width;
                    streamHeight = (g_frameInfo.height > 720) ? 720 : g_frameInfo.height;
                }
                
                // Configure encoder for mobile streaming
                codecCtx->width = streamWidth;
                codecCtx->height = streamHeight;
                codecCtx->time_base = AVRational{1, 30};
                codecCtx->framerate = AVRational{30, 1};
                codecCtx->gop_size = 60;  // Keyframe every 2 seconds
                codecCtx->max_b_frames = 0;  // No B-frames for low latency
                codecCtx->pix_fmt = AV_PIX_FMT_YUV420P;
                codecCtx->bit_rate = g_rtmpConfig.bitrate > 0 ? g_rtmpConfig.bitrate : 1500000; // 1.5 Mbps default
                
                // Set mobile-optimized encoder options
                av_opt_set(codecCtx->priv_data, "preset", "ultrafast", 0);
                av_opt_set(codecCtx->priv_data, "tune", "zerolatency", 0);
                
#if PLATFORM_IOS
                // VideoToolbox specific options
                av_opt_set(codecCtx->priv_data, "profile", "baseline", 0);
#endif
                
                // Open codec
                int ret = avcodec_open2(codecCtx, codec, nullptr);
                if (ret < 0) {
                    char errBuf[256];
                    av_strerror(ret, errBuf, sizeof(errBuf));
                    LOGE("Failed to open encoder: %s\n", errBuf);
                    avcodec_free_context(&codecCtx);
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                // Allocate output format context for RTMP
                std::string rtmpUrl = std::string(g_rtmpConfig.serverUrl);
                if (g_rtmpConfig.streamKey[0]) {
                    rtmpUrl += "/";
                    rtmpUrl += g_rtmpConfig.streamKey;
                }
                
                ret = avformat_alloc_output_context2(&formatCtx, nullptr, "flv", rtmpUrl.c_str());
                if (ret < 0) {
                    char errBuf[256];
                    av_strerror(ret, errBuf, sizeof(errBuf));
                    LOGE("Failed to allocate output context: %s\n", errBuf);
                    avcodec_free_context(&codecCtx);
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                // Create video stream
                AVStream* stream = avformat_new_stream(formatCtx, nullptr);
                if (!stream) {
                    LOGE("Failed to create video stream\n");
                    avformat_free_context(formatCtx);
                    avcodec_free_context(&codecCtx);
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                stream->time_base = codecCtx->time_base;
                stream->codecpar->codec_id = codecCtx->codec_id;
                stream->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
                stream->codecpar->width = codecCtx->width;
                stream->codecpar->height = codecCtx->height;
                stream->codecpar->format = codecCtx->pix_fmt;
                stream->codecpar->bit_rate = codecCtx->bit_rate;
                
                // Open RTMP network connection
                if (!(formatCtx->oformat->flags & AVFMT_NOFILE)) {
                    ret = avio_open(&formatCtx->pb, rtmpUrl.c_str(), AVIO_FLAG_WRITE);
                    if (ret < 0) {
                        char errBuf[256];
                        av_strerror(ret, errBuf, sizeof(errBuf));
                        LOGE("Failed to open RTMP connection: %s\n", errBuf);
                        avformat_free_context(formatCtx);
                        avcodec_free_context(&codecCtx);
                        encodingError = true;
                        lastRtmpError = std::chrono::steady_clock::now();
                        goto frame_timing;
                    }
                }
                
                // Write stream header
                ret = avformat_write_header(formatCtx, nullptr);
                if (ret < 0) {
                    char errBuf[256];
                    av_strerror(ret, errBuf, sizeof(errBuf));
                    LOGE("Failed to write RTMP header: %s\n", errBuf);
                    if (!(formatCtx->oformat->flags & AVFMT_NOFILE)) {
                        avio_closep(&formatCtx->pb);
                    }
                    avformat_free_context(formatCtx);
                    avcodec_free_context(&codecCtx);
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                // Initialize SWS context for frame scaling/conversion
                int srcWidth, srcHeight;
                {
                    std::lock_guard<std::mutex> lock(g_frameInfo.mutex);
                    srcWidth = g_frameInfo.width;
                    srcHeight = g_frameInfo.height;
                }
                
                // Source is NV12 (interleaved UV), convert to YUV420P for encoding
                swsCtx = sws_getContext(
                    srcWidth, srcHeight, AV_PIX_FMT_NV12,
                    codecCtx->width, codecCtx->height, AV_PIX_FMT_YUV420P,
                    SWS_FAST_BILINEAR, nullptr, nullptr, nullptr
                );
                
                if (!swsCtx) {
                    LOGE("Failed to create SWS context\n");
                    av_write_trailer(formatCtx);
                    if (!(formatCtx->oformat->flags & AVFMT_NOFILE)) {
                        avio_closep(&formatCtx->pb);
                    }
                    avformat_free_context(formatCtx);
                    avcodec_free_context(&codecCtx);
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                streamingInitialized = true;
                LOGD("Mobile RTMP streaming initialized: %dx%d @ %d kbps to %s\n",
                     codecCtx->width, codecCtx->height, codecCtx->bit_rate / 1000, rtmpUrl.c_str());
            }
            
            // Encode and stream frame (if streaming is active)
            if (streamingInitialized && codecCtx && formatCtx && swsCtx && g_arena.compositeBuffer) {
                // Get frame from pool to avoid malloc overhead
                AVFrame* frame = g_framePool.acquire();
                if (!frame) {
                    LOGE("Failed to acquire frame from pool\n");
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                frame->format = codecCtx->pix_fmt;
                frame->width = codecCtx->width;
                frame->height = codecCtx->height;
                
                int ret = av_frame_get_buffer(frame, 32);
                if (ret < 0) {
                    LOGE("Failed to allocate frame buffers\n");
                    g_framePool.release(frame);
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                // Get source frame dimensions
                int srcWidth, srcHeight;
                {
                    std::lock_guard<std::mutex> lock(g_frameInfo.mutex);
                    srcWidth = g_frameInfo.width;
                    srcHeight = g_frameInfo.height;
                }
                
                // Prepare source NV12 data from composite buffer (interleaved UV)
                uint8_t* srcData[4] = {nullptr};
                int srcLinesize[4] = {0};
                
                srcData[0] = g_arena.compositeBuffer;  // Y plane
                srcData[1] = g_arena.compositeBuffer + srcWidth * srcHeight;  // Interleaved UV plane
                
                srcLinesize[0] = srcWidth;
                srcLinesize[1] = srcWidth;  // Full width for interleaved UV
                
                // Scale/convert NV12 to YUV420P using SWS
                sws_scale(
                    swsCtx,
                    srcData, srcLinesize, 0, srcHeight,
                    frame->data, frame->linesize
                );
                
                // Set PTS (presentation timestamp) for proper frame timing
                frame->pts = g_metrics.framesProcessed.load(std::memory_order_relaxed);
                
                // Send frame to encoder
                ret = avcodec_send_frame(codecCtx, frame);
                if (ret < 0) {
                    char errBuf[256];
                    av_strerror(ret, errBuf, sizeof(errBuf));
                    LOGE("Error sending frame to encoder: %s\n", errBuf);
                    g_framePool.release(frame);
                    encodingError = true;
                    lastRtmpError = std::chrono::steady_clock::now();
                    goto frame_timing;
                }
                
                // Receive and write encoded packets
                while (ret >= 0) {
                    AVPacket* pkt = av_packet_alloc();
                    if (!pkt) break;
                    
                    ret = avcodec_receive_packet(codecCtx, pkt);
                    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                        av_packet_free(&pkt);
                        break;
                    } else if (ret < 0) {
                        char errBuf[256];
                        av_strerror(ret, errBuf, sizeof(errBuf));
                        LOGE("Error receiving packet: %s\n", errBuf);
                        av_packet_free(&pkt);
                        encodingError = true;
                        lastRtmpError = std::chrono::steady_clock::now();
                        break;
                    }
                    
                    // Set stream index
                    pkt->stream_index = 0;
                    
                    // Rescale packet timestamps
                    av_packet_rescale_ts(pkt, codecCtx->time_base, formatCtx->streams[0]->time_base);
                    
                    // Write packet to RTMP stream
                    ret = av_interleaved_write_frame(formatCtx, pkt);
                    if (ret < 0) {
                        char errBuf[256];
                        av_strerror(ret, errBuf, sizeof(errBuf));
                        LOGE("Error writing frame to RTMP: %s\n", errBuf);
                        av_packet_free(&pkt);
                        encodingError = true;
                        lastRtmpError = std::chrono::steady_clock::now();
                        break;
                    }
                    
                    av_packet_free(&pkt);
                    
                    // Success! Reset retry delay
                    rtmpRetryDelayMs = RenderConfig::RTMP_MIN_RETRY_MS;
                    
                    // Log success (throttled)
                    LOGD_THROTTLED("Streamed frame PTS=%lld\n", frame->pts);
                }
                
                // Return frame to pool for reuse
                g_framePool.release(frame);
            }
            }
        }
        
frame_timing:
        // Frame timing
        auto frameEnd = std::chrono::high_resolution_clock::now();
        auto frameTime = frameEnd - frameStart;
        
        float frameTimeMs = std::chrono::duration<float, std::milli>(frameTime).count();
        g_metrics.avgRenderTimeMs.store(frameTimeMs, std::memory_order_relaxed);
        
        // Target: RenderConfig::TARGET_FPS for mobile battery optimization
        if (frameTime < targetFrameTime) {
            std::this_thread::sleep_for(targetFrameTime - frameTime);
        } else {
            g_metrics.framesDropped.fetch_add(1, std::memory_order_relaxed);
        }
    }
    
    // Cleanup text renderer
    s_textRenderer.cleanup();
    
    // Cleanup FFmpeg resources
    if (streamingInitialized) {
        LOGD("Cleaning up FFmpeg streaming resources...\n");
        
        // Flush encoder
        if (codecCtx) {
            avcodec_send_frame(codecCtx, nullptr);
            AVPacket* pkt = av_packet_alloc();
            while (avcodec_receive_packet(codecCtx, pkt) == 0) {
                pkt->stream_index = 0;
                av_packet_rescale_ts(pkt, codecCtx->time_base, formatCtx->streams[0]->time_base);
                av_interleaved_write_frame(formatCtx, pkt);
                av_packet_unref(pkt);
            }
            av_packet_free(&pkt);
        }
        
        // Write stream trailer
        if (formatCtx) {
            av_write_trailer(formatCtx);
            
            // Close network connection
            if (!(formatCtx->oformat->flags & AVFMT_NOFILE)) {
                avio_closep(&formatCtx->pb);
            }
        }
    }
    
    // Free all FFmpeg contexts
    if (swsCtx) {
        sws_freeContext(swsCtx);
        swsCtx = nullptr;
    }
    if (codecCtx) {
        avcodec_free_context(&codecCtx);
        codecCtx = nullptr;
    }
    if (formatCtx) {
        avformat_free_context(formatCtx);
        formatCtx = nullptr;
    }
    
    LOGD("Mobile render loop stopped\n");
}

// Launch render thread
void launch_render_thread() {
    g_running.store(true, std::memory_order_release);
    g_renderThread = std::thread(render_loop);
    LOGD("Mobile render thread launched\n");
}

// Stop render thread (properly join for cleanup)
// NOTE: If thread is blocked in FFmpeg I/O (rare), this may take 1-2 seconds.
// For instant shutdown, consider pthread_cancel() as last resort (not implemented
// to avoid resource leaks). Current approach prioritizes clean FFmpeg teardown.
void stop_render_thread() {
    g_running.store(false, std::memory_order_release);
    
    // Wake up queue to allow thread to exit
    g_safeCommandQueue.push("");
    
    // Join thread if joinable (may block briefly during FFmpeg cleanup)
    if (g_renderThread.joinable()) {
        g_renderThread.join();
        LOGD("Mobile render thread stopped\n");
    }
}

// Set dynamic frame dimensions (call when camera resolution changes)
void set_frame_dimensions(int32_t width, int32_t height) {
    std::lock_guard<std::mutex> lock(g_frameInfo.mutex);
    g_frameInfo.width = width;
    g_frameInfo.height = height;
    LOGD("Frame dimensions updated: %dx%d\n", width, height);
}

// Thread-safe subtitle text submission
void submit_subtitle_text(const char* text) {
    if (text && text[0]) {
        g_safeCommandQueue.push(std::string(text));
    }
}
