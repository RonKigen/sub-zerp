#pragma once

#include <cstdint>
#include <functional>
#include <atomic>
#include <vector>

// Platform detection
#if defined(__ANDROID__)
    #define PLATFORM_ANDROID 1
#elif defined(__APPLE__)
    #include <TargetConditionals.h>
    #if TARGET_OS_IOS || TARGET_OS_IPHONE
        #define PLATFORM_IOS 1
    #endif
#endif

// Audio configuration constants
namespace AudioConfig {
    constexpr int SAMPLE_RATE = 16000;        // Whisper requires 16kHz
    constexpr int CHANNELS = 1;                // Mono audio
    constexpr int BUFFER_SIZE_MS = 500;        // 500ms chunks
    constexpr int SAMPLES_PER_BUFFER = (SAMPLE_RATE * BUFFER_SIZE_MS) / 1000;
    constexpr float DB_FLOOR = 1e-10f;        // -200 dB floor for level calculation
}

// Audio callback type: (float* pcmData, int numSamples) -> void
using AudioCallback = std::function<void(const float*, int)>;

// Cross-platform audio capture interface
class AudioCapture {
public:
    AudioCapture();
    ~AudioCapture();
    
    // Initialize audio capture with callback
    bool initialize(AudioCallback callback);
    
    // Start/stop capturing
    bool start();
    bool stop();
    
    // Check if currently capturing
    bool isCapturing() const { return m_isCapturing.load(); }
    
    // Get audio level (for UI feedback)
    float getAudioLevel() const { return m_audioLevel.load(); }
    
private:
    std::atomic<bool> m_isCapturing{false};
    std::atomic<float> m_audioLevel{0.0f};
    AudioCallback m_callback;
    
    // Internal buffer for audio processing
    std::vector<float> m_audioBuffer;
    
    // Background processing queue to avoid blocking audio callback
    struct AudioBufferQueue {
        std::mutex mutex;
        std::vector<std::vector<float>> buffers;
        void push(std::vector<float>&& buffer);
        bool pop(std::vector<float>& buffer);
    };
    AudioBufferQueue m_processingQueue;
    std::atomic<bool> m_processingThreadRunning{false};
    void processingThreadFunc();
    
#if PLATFORM_ANDROID
    // Oboe audio stream
    void* m_oboeStream = nullptr;
    bool initializeAndroid();
    void cleanupAndroid();
#elif PLATFORM_IOS
    // AudioUnit components
    void* m_audioUnit = nullptr;
    void* m_audioBufferList = nullptr;  // Heap-allocated to avoid stack overflow
    bool initializeIOS();
    void cleanupIOS();
    void handleInterruption(bool began);
#endif
    
    // Internal buffer for audio processing
    std::vector<float> m_audioBuffer;
};
