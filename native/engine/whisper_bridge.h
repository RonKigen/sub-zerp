#pragma once

#include <string>
#include <functional>
#include <atomic>
#include <vector>
#include <mutex>
#include <queue>
#include <thread>

// Whisper configuration parameters
struct WhisperConfig {
    float minAudioSeconds = 1.25f;     // Minimum audio before transcription
    float overlapSeconds = 2.0f;       // Overlap to prevent word cutting
    float vadThreshold = 1e-4f;        // Voice activity detection threshold
    size_t maxBufferSeconds = 10;      // Maximum buffer size before dropping
    bool enableHardwareAcceleration = true;  // Use GPU/NPU (disable for testing fallback)
};

// Whisper transcription callback: (text, language, confidence) -> void
// NOTE: Callback is invoked from background thread. Use platform-specific
// mechanism (e.g., Dart_PostCObject) to dispatch to main thread if needed.
// IMPORTANT: Callback must not throw exceptions (wrap with try-catch if needed).
using TranscriptionCallback = std::function<void(const std::string&, const std::string&, float)>;

// Whisper.cpp bridge for real-time speech recognition
class WhisperBridge {
public:
    WhisperBridge();
    ~WhisperBridge();
    
    // Delete copy operations (non-copyable due to unique resources)
    WhisperBridge(const WhisperBridge&) = delete;
    WhisperBridge& operator=(const WhisperBridge&) = delete;
    
    // Enable move operations (transferable ownership)
    WhisperBridge(WhisperBridge&&) noexcept = default;
    WhisperBridge& operator=(WhisperBridge&&) noexcept = default;
    
    // Initialize Whisper with model file
    // modelPath: Path to ggml model file (e.g., "ggml-tiny.en.bin")
    bool initialize(const char* modelPath, TranscriptionCallback callback);
    
    // Process audio chunk (16kHz, mono, float32)
    void processAudio(const float* pcmData, int numSamples);
    
    // Set target language (e.g., "en", "es", "auto" for detection)
    void setLanguage(const char* language);
    
    // Get last detected language
    std::string getDetectedLanguage() const;
    
    // Check if model is loaded
    bool isInitialized() const { return m_ctx != nullptr; }
    
    // Unload model (for switching models or cleanup)
    void unload();
    
private:
    // Whisper context (opaque pointer)
    void* m_ctx = nullptr;
    
    // Transcription callback
    TranscriptionCallback m_callback;
    
    // Configuration
    WhisperConfig m_config;
    
    // Audio buffer for Whisper processing
    static constexpr int WHISPER_SAMPLE_RATE = 16000;
    static constexpr int WHISPER_CHUNK_SIZE = WHISPER_SAMPLE_RATE * 30; // 30 seconds
    std::vector<float> m_audioBuffer;
    std::mutex m_bufferMutex;
    
    // Processing queue for persistent worker thread
    struct ProcessingQueue {
        std::mutex mutex;
        std::queue<std::vector<float>> queue;
        void push(std::vector<float>&& buffer);
        bool pop(std::vector<float>& buffer);
    };
    ProcessingQueue m_processingQueue;
    
    // Persistent worker thread
    std::thread m_transcriptionThread;
    std::atomic<bool> m_running{false};
    void transcriptionWorker();
    
    // Language settings
    std::string m_targetLanguage = "auto";
    std::atomic<bool> m_processing{false};
    
    // Internal transcription worker (accepts buffer copy to avoid race conditions)
    void transcribe(const std::vector<float>& audioData);
};
