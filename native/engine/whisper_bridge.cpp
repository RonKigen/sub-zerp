#include "whisper_bridge.h"
#include "whisper.h"
#include <thread>
#include <cstring>

#if defined(__ANDROID__)
    #include <android/log.h>
    #define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, "WhisperBridge", __VA_ARGS__)
    #define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "WhisperBridge", __VA_ARGS__)
#elif defined(__APPLE__)
    #include <os/log.h>
    #define LOGD(...) os_log(OS_LOG_DEFAULT, __VA_ARGS__)
    #define LOGE(...) os_log_error(OS_LOG_DEFAULT, __VA_ARGS__)
#else
    #define LOGD(...) printf(__VA_ARGS__)
    #define LOGE(...) fprintf(stderr, __VA_ARGS__)
#endif

WhisperBridge::WhisperBridge() {
    m_audioBuffer.reserve(WHISPER_CHUNK_SIZE);
}

WhisperBridge::~WhisperBridge() {
    unload();
}

bool WhisperBridge::initialize(const char* modelPath, TranscriptionCallback callback) {
    if (!modelPath || !callback) {
        LOGE("Invalid parameters for Whisper initialization\n");
        return false;
    }
    
    m_callback = callback;
    
    LOGD("Loading Whisper model from: %s\n", modelPath);
    
    // Initialize Whisper context
    whisper_context_params cparams = whisper_context_default_params();
    
    // Enable hardware acceleration (respects config flag)
#if defined(__ANDROID__)
    // NNAPI requires Android 8.1+ (API 27)
    if (m_config.enableHardwareAcceleration && __ANDROID_API__ >= 27) {
        cparams.use_gpu = true;  // Enables NNAPI on Android
        LOGD("Whisper: NNAPI acceleration enabled\n");
    } else {
        cparams.use_gpu = false;
        LOGD("Whisper: CPU inference mode%s\n", 
             m_config.enableHardwareAcceleration ? " (NNAPI requires API 27+)" : " (disabled by config)");
    }
#elif defined(__APPLE__)
    if (m_config.enableHardwareAcceleration) {
        cparams.use_gpu = true;  // Metal acceleration (if whisper.cpp built with Metal)
        LOGD("Whisper: Metal acceleration enabled\n");
    } else {
        cparams.use_gpu = false;
        LOGD("Whisper: CPU inference mode (disabled by config)\n");
    }
#else
    cparams.use_gpu = false;
    LOGD("Whisper: CPU inference mode\n");
#endif
    
    m_ctx = whisper_init_from_file_with_params(modelPath, cparams);
    
    if (!m_ctx) {
        LOGE("Failed to load Whisper model\n");
        return false;
    }
    
    // Start persistent transcription worker thread
    m_running.store(true);
    m_transcriptionThread = std::thread([this]() { this->transcriptionWorker(); });
    
    LOGD("Whisper model loaded successfully\n");
    return true;
}

void WhisperBridge::processAudio(const float* pcmData, int numSamples) {
    if (!m_ctx || !m_callback) {
        return;
    }
    
    std::lock_guard<std::mutex> lock(m_bufferMutex);
    
    // CRITICAL: Prevent unbounded growth with bounded buffer
    const size_t MAX_BUFFER_SIZE = WHISPER_SAMPLE_RATE * m_config.maxBufferSeconds;
    if (m_audioBuffer.size() > MAX_BUFFER_SIZE) {
        LOGE("Audio buffer overflow (%zu samples), dropping oldest data\n", m_audioBuffer.size());
        m_audioBuffer.erase(
            m_audioBuffer.begin(),
            m_audioBuffer.begin() + (m_audioBuffer.size() - MAX_BUFFER_SIZE)
        );
    }
    
    // Accumulate audio samples
    m_audioBuffer.insert(m_audioBuffer.end(), pcmData, pcmData + numSamples);
    
    // Process when we have enough audio (configurable minimum)
    const int MIN_SAMPLES = WHISPER_SAMPLE_RATE * m_config.minAudioSeconds;
    
    if (m_audioBuffer.size() >= MIN_SAMPLES && !m_processing.load()) {
        m_processing.store(true);
        
        // Copy buffer for processing
        std::vector<float> processingBuffer = m_audioBuffer;
        
        // Keep configurable overlap to prevent word cutting
        const int OVERLAP_SAMPLES = WHISPER_SAMPLE_RATE * m_config.overlapSeconds;
        if (m_audioBuffer.size() > OVERLAP_SAMPLES) {
            m_audioBuffer.erase(
                m_audioBuffer.begin(),
                m_audioBuffer.begin() + (m_audioBuffer.size() - OVERLAP_SAMPLES)
            );
        }
        
        // Queue for persistent worker thread (prevents thread explosion)
        m_processingQueue.push(std::move(processingBuffer));
    }
}

void WhisperBridge::transcribe(const std::vector<float>& audioData) {
    if (!m_ctx) {
        m_processing.store(false);
        return;
    }
    
    whisper_context* ctx = static_cast<whisper_context*>(m_ctx);
    
    if (audioData.empty()) {
        m_processing.store(false);
        return;
    }
    
    // Voice Activity Detection: Skip silence to save battery
    float energy = 0.0f;
    for (float s : audioData) {
        energy += s * s;
    }
    energy /= audioData.size();
    
    if (energy < m_config.vadThreshold) {
        LOGD("Skipping silence (energy: %.6f)\n", energy);
        m_processing.store(false);
        return;
    }
    
    // Configure Whisper parameters for real-time transcription
    whisper_full_params wparams = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    
    // Optimize for speed and latency
    wparams.n_threads = std::min(4, (int)std::thread::hardware_concurrency());
    wparams.strategy = WHISPER_SAMPLING_GREEDY;
    wparams.audio_ctx = 0;                    // Disable context (faster)
    wparams.speed_up = true;                  // Enable speed optimizations
    wparams.translate = false;                // No translation, just transcription
    wparams.no_timestamps = false;            // Keep timestamps for sync
    wparams.single_segment = false;           // Allow multiple segments
    wparams.token_timestamps = false;         // Disable token-level timestamps
    wparams.print_progress = false;           // No progress output
    wparams.print_special = false;            // No special tokens
    wparams.print_realtime = false;           // No realtime print
    wparams.no_context = true;                // Avoid re-processing old tokens
    
    // Language settings
    if (m_targetLanguage == "auto") {
        wparams.language = nullptr;           // Auto-detect
    } else {
        wparams.language = m_targetLanguage.c_str();
    }
    
    // Run Whisper transcription
    int result = whisper_full(ctx, wparams, audioData.data(), audioData.size());
    
    if (result != 0) {
        LOGE("Whisper transcription failed: %d\n", result);
        m_processing.store(false);
        return;
    }
    
    // Extract transcribed text
    const int n_segments = whisper_full_n_segments(ctx);
    std::string fullText;
    
    for (int i = 0; i < n_segments; ++i) {
        const char* text = whisper_full_get_segment_text(ctx, i);
        if (text && text[0] != '\0') {
            fullText += text;
            fullText += " ";
        }
    }
    
    // Detect language if auto mode
    std::string detectedLanguage = m_targetLanguage;
    if (m_targetLanguage == "auto" && n_segments > 0) {
        int lang_id = whisper_full_lang_id(ctx);
        const char* lang = whisper_lang_str(lang_id);
        if (lang) {
            detectedLanguage = lang;
        }
    }
    
    // Calculate confidence using actual token probabilities
    float avgConfidence = 0.0f;
    int totalTokens = 0;
    
    if (n_segments > 0) {
        for (int i = 0; i < n_segments; ++i) {
            const int n_tokens = whisper_full_n_tokens(ctx, i);
            for (int j = 0; j < n_tokens; ++j) {
                avgConfidence += whisper_full_get_token_p(ctx, i, j);
                totalTokens++;
            }
        }
        if (totalTokens > 0) {
            avgConfidence /= totalTokens;
        }
    }
    
    // Call callback with results (wrapped in try-catch for safety)
    if (!fullText.empty() && m_callback) {
        // Trim whitespace
        size_t start = fullText.find_first_not_of(" \t\n\r");
        size_t end = fullText.find_last_not_of(" \t\n\r");
        if (start != std::string::npos && end != std::string::npos) {
            fullText = fullText.substr(start, end - start + 1);
        }
        
        try {
            m_callback(fullText, detectedLanguage, avgConfidence);
            LOGD("Transcribed: \"%s\" [%s, %.2f]\n", 
                 fullText.c_str(), detectedLanguage.c_str(), avgConfidence);
        } catch (...) {
            LOGE("Callback threw exception, ignoring\n");
        }
    }
    
    m_processing.store(false);
}

void WhisperBridge::setLanguage(const char* language) {
    if (language) {
        m_targetLanguage = language;
        LOGD("Language set to: %s\n", language);
    }
}

std::string WhisperBridge::getDetectedLanguage() const {
    return m_targetLanguage;
}

void WhisperBridge::unload() {
    // Stop worker thread
    m_running.store(false);
    if (m_transcriptionThread.joinable()) {
        m_transcriptionThread.join();
    }
    
    // Free Whisper context
    if (m_ctx) {
        whisper_free(static_cast<whisper_context*>(m_ctx));
        m_ctx = nullptr;
    }
    
    LOGD("Whisper model unloaded\n");
}

// Persistent worker thread (prevents thread explosion)
void WhisperBridge::transcriptionWorker() {
    while (m_running.load()) {
        std::vector<float> buffer;
        if (m_processingQueue.pop(buffer)) {
            transcribe(buffer);
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
}

// Processing queue implementation
void WhisperBridge::ProcessingQueue::push(std::vector<float>&& buffer) {
    std::lock_guard<std::mutex> lock(mutex);
    if (queue.size() < 5) {  // Limit queue depth
        queue.push(std::move(buffer));
    } else {
        LOGE("Processing queue full, dropping transcription request\n");
    }
}

bool WhisperBridge::ProcessingQueue::pop(std::vector<float>& buffer) {
    std::lock_guard<std::mutex> lock(mutex);
    if (queue.empty()) return false;
    buffer = std::move(queue.front());
    queue.pop();
    return true;
}
