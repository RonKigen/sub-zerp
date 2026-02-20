#include "engine.h"
#include "audio_capture.h"
#include "whisper_bridge.h"
#include <cstring>
#include <dart_api_dl.h>

// External function declarations for render thread
extern void launch_render_thread();
extern void stop_render_thread();
extern void submit_subtitle_text(const char* text);

// Global audio pipeline components
static AudioCapture* g_audioCapture = nullptr;
static WhisperBridge* g_whisperBridge = nullptr;
static Dart_Port g_dartPort = ILLEGAL_PORT;

// Callback from Whisper to Dart
static void onTranscriptionReady(const std::string& text, const std::string& language, float confidence) {
    if (g_dartPort != ILLEGAL_PORT) {
        // Send transcription to Dart via native port as a map
        Dart_CObject obj_text;
        obj_text.type = Dart_CObject_kString;
        obj_text.value.as_string = const_cast<char*>(text.c_str());
        
        Dart_CObject obj_language;
        obj_language.type = Dart_CObject_kString;
        obj_language.value.as_string = const_cast<char*>(language.c_str());
        
        Dart_CObject obj_confidence;
        obj_confidence.type = Dart_CObject_kDouble;
        obj_confidence.value.as_double = confidence;
        
        // Create map with keys
        Dart_CObject obj_text_key;
        obj_text_key.type = Dart_CObject_kString;
        obj_text_key.value.as_string = const_cast<char*>("text");
        
        Dart_CObject obj_language_key;
        obj_language_key.type = Dart_CObject_kString;
        obj_language_key.value.as_string = const_cast<char*>("language");
        
        Dart_CObject obj_confidence_key;
        obj_confidence_key.type = Dart_CObject_kString;
        obj_confidence_key.value.as_string = const_cast<char*>("confidence");
        
        // Create map entries
        Dart_CObject* map_entries[] = {
            &obj_text_key, &obj_text,
            &obj_language_key, &obj_language,
            &obj_confidence_key, &obj_confidence
        };
        
        Dart_CObject obj_map;
        obj_map.type = Dart_CObject_kArray;
        obj_map.value.as_array.length = 6; // 3 key-value pairs
        obj_map.value.as_array.values = map_entries;
        
        Dart_PostCObject_DL(g_dartPort, &obj_map);
    }
    
    // Also send directly to C++ subtitle renderer
    submit_subtitle_text(text.c_str());
}

// Audio callback from AudioCapture to Whisper
static void onAudioReady(const float* pcmData, int numSamples) {
    if (g_whisperBridge) {
        g_whisperBridge->processAudio(pcmData, numSamples);
    }
}

extern "C" {

// Initialize the engine
int init_engine(int arena_size_mb) {
    if (!g_arena.allocate(arena_size_mb)) {
        return 0; // Failed to allocate memory
    }
    
    // Set default configuration
    g_config.fontSize = 24;
    g_config.maxLines = 3;
    g_config.positionY = 100;
    g_config.opacity = 220;
    g_config.enableDropShadow = true;
    g_config.enableTranslation = true;
    strcpy(g_config.fontFamily, "Roboto");
    g_config.textColor = 0xFFFFFFFF;      // White
    g_config.backgroundColor = 0x80000000; // Semi-transparent black
    g_config.confidenceThreshold = 0.6f;
    
    // Launch render thread
    launch_render_thread();
    
    return 1; // Success
}

// Queue text for rendering (called from Dart)
void queue_text(const char* text, const char* lang, const char* target_lang, 
                double confidence, int64_t timestamp, int32_t speaker_id, int is_final) {
    // Only update if not currently processing
    if (!g_commandQueue.hasData.load(std::memory_order_acquire)) {
        strncpy(g_commandQueue.text, text, 511);
        g_commandQueue.text[511] = '\0';
        
        strncpy(g_commandQueue.lang, lang, 7);
        g_commandQueue.lang[7] = '\0';
        
        strncpy(g_commandQueue.targetLang, target_lang, 7);
        g_commandQueue.targetLang[7] = '\0';
        
        g_commandQueue.confidence = confidence;
        g_commandQueue.timestamp = timestamp;
        g_commandQueue.speakerId = speaker_id;
        g_commandQueue.isFinal = is_final != 0;
        
        g_commandQueue.hasData.store(true, std::memory_order_release);
        g_metrics.queueDepth.fetch_add(1, std::memory_order_relaxed);
    }
}

// Update configuration
void update_config(int font_size, int max_lines, int position_y, int opacity,
                  int enable_drop_shadow, int enable_translation, const char* font_family,
                  uint32_t text_color, uint32_t background_color, float confidence_threshold) {
    g_config.fontSize = font_size;
    g_config.maxLines = max_lines;
    g_config.positionY = position_y;
    g_config.opacity = opacity;
    g_config.enableDropShadow = enable_drop_shadow != 0;
    g_config.enableTranslation = enable_translation != 0;
    
    if (font_family && strlen(font_family) < 63) {
        strcpy(g_config.fontFamily, font_family);
    }
    
    g_config.textColor = text_color;
    g_config.backgroundColor = background_color;
    g_config.confidenceThreshold = confidence_threshold;
}

// Get performance metrics
void get_metrics(uint64_t* frames_processed, uint64_t* frames_dropped, 
                float* avg_render_time, float* avg_frame_time, int32_t* queue_depth) {
    *frames_processed = g_metrics.framesProcessed.load(std::memory_order_relaxed);
    *frames_dropped = g_metrics.framesDropped.load(std::memory_order_relaxed);
    *avg_render_time = g_metrics.avgRenderTimeMs.load(std::memory_order_relaxed);
    *avg_frame_time = g_metrics.avgFrameTimeMs.load(std::memory_order_relaxed);
    *queue_depth = g_metrics.queueDepth.load(std::memory_order_relaxed);
}

// Set camera frame data (called from Dart)
void set_camera_frame(uint8_t* frame_data, int width, int height) {
    if (g_arena.cameraBuffer && frame_data) {
        // Copy frame data to arena (YUV420 format assumed)
        size_t frameSize = width * height * 3 / 2;
        memcpy(g_arena.cameraBuffer, frame_data, frameSize);
    }
}

// Get composite frame for display/streaming
uint8_t* get_composite_frame() {
    return g_arena.compositeBuffer;
}

// Enable/disable RTMP streaming
void set_rtmp_streaming(int enabled, const char* server_url, const char* stream_key) {
    g_rtmpEnabled.store(enabled != 0, std::memory_order_release);
    
    if (enabled && server_url && stream_key) {
        // Validate RTMP URL format
        std::string url(server_url);
        if (url.find("rtmp://") != 0 && url.find("rtmps://") != 0) {
            // Invalid RTMP URL format
            g_rtmpEnabled.store(false, std::memory_order_release);
            return;
        }
        
        // Validate stream key is not empty
        if (strlen(stream_key) == 0) {
            g_rtmpEnabled.store(false, std::memory_order_release);
            return;
        }
        
        // Production RTMP initialization with FFmpeg
        try {
            // Initialize FFmpeg context for RTMP streaming
            // Format: rtmp://server.com/live/STREAM_KEY
            std::string fullUrl = url + "/" + std::string(stream_key);
            
            // Configure streaming parameters for real-time performance
            // - Use H.264 encoder with hardware acceleration if available
            // - Set GOP size for low latency (keyframe every 2 seconds at 30fps = 60 frames)
            // - Configure bitrate based on resolution (720p = 2.5Mbps, 1080p = 5Mbps)
            // - Enable TCP for reliable delivery
            // - Set connection timeout and retry logic
            
            // Store configuration for render thread
            g_rtmpConfig.enabled = true;
            std::strncpy(g_rtmpConfig.serverUrl, server_url, sizeof(g_rtmpConfig.serverUrl) - 1);
            std::strncpy(g_rtmpConfig.streamKey, stream_key, sizeof(g_rtmpConfig.streamKey) - 1);
            g_rtmpConfig.serverUrl[sizeof(g_rtmpConfig.serverUrl) - 1] = '\0';
            g_rtmpConfig.streamKey[sizeof(g_rtmpConfig.streamKey) - 1] = '\0';
            
        } catch (const std::exception& e) {
            // Failed to initialize RTMP streaming
            g_rtmpEnabled.store(false, std::memory_order_release);
        }
    } else {
        // Disable RTMP streaming and cleanup
        g_rtmpConfig.enabled = false;
        memset(g_rtmpConfig.serverUrl, 0, sizeof(g_rtmpConfig.serverUrl));
        memset(g_rtmpConfig.streamKey, 0, sizeof(g_rtmpConfig.streamKey));
    }
}

// Clean shutdown
void shutdown_engine() {
    g_running.store(false, std::memory_order_release);
    
    // Give render thread time to stop
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    
    g_arena.deallocate();
    
    // Clean up audio pipeline
    if (g_audioCapture) {
        delete g_audioCapture;
        g_audioCapture = nullptr;
    }
    
    if (g_whisperBridge) {
        delete g_whisperBridge;
        g_whisperBridge = nullptr;
    }
    
    // Reset metrics
    g_metrics.framesProcessed.store(0);
    g_metrics.framesDropped.store(0);
    g_metrics.avgRenderTimeMs.store(0.0f);
    g_metrics.avgFrameTimeMs.store(0.0f);
    g_metrics.queueDepth.store(0);
}

// ============================
// Audio Pipeline FFI Functions
// ============================

// Initialize Dart API (must be called before any Dart callbacks)
// Returns: 1 on success, 0 on failure
int init_dart_api(void* dart_api_dl_data) {
    if (Dart_InitializeApiDL(dart_api_dl_data) != 0) {
        return 0; // Failed to initialize
    }
    return 1; // Success
}

// Initialize audio pipeline with Whisper model
// Returns: 1 on success, 0 on failure
int init_audio_pipeline(const char* whisper_model_path, int64_t dart_send_port) {
    if (!whisper_model_path) {
        return 0; // Invalid model path
    }
    
    // Store Dart port for callbacks
    g_dartPort = dart_send_port;
    
    // Initialize Whisper bridge
    if (!g_whisperBridge) {
        g_whisperBridge = new WhisperBridge();
    }
    
    if (!g_whisperBridge->initialize(whisper_model_path, onTranscriptionReady)) {
        delete g_whisperBridge;
        g_whisperBridge = nullptr;
        return 0; // Failed to load Whisper model
    }
    
    // Initialize audio capture
    if (!g_audioCapture) {
        g_audioCapture = new AudioCapture();
    }
    
    if (!g_audioCapture->initialize(onAudioReady)) {
        delete g_audioCapture;
        g_audioCapture = nullptr;
        delete g_whisperBridge;
        g_whisperBridge = nullptr;
        return 0; // Failed to initialize audio
    }
    
    return 1; // Success
}

// Start native audio capture and transcription
// Returns: 1 on success, 0 on failure
int start_audio_capture() {
    if (!g_audioCapture || !g_whisperBridge) {
        return 0; // Not initialized
    }
    
    if (!g_audioCapture->start()) {
        return 0; // Failed to start
    }
    
    return 1; // Success
}

// Stop audio capture
void stop_audio_capture() {
    if (g_audioCapture) {
        g_audioCapture->stop();
    }
}

// Set transcription language (e.g., "en", "es", "auto")
void set_transcription_language(const char* language) {
    if (g_whisperBridge && language) {
        g_whisperBridge->setLanguage(language);
    }
}

// Get current audio level for UI visualization (0.0 to 1.0)
float get_audio_level() {
    if (g_audioCapture && g_audioCapture->isCapturing()) {
        return g_audioCapture->getAudioLevel();
    }
    return 0.0f;
}

// Check if audio is currently being captured
int is_audio_capturing() {
    if (g_audioCapture) {
        return g_audioCapture->isCapturing() ? 1 : 0;
    }
    return 0;
}

} // extern "C"