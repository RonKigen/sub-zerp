#include "audio_capture.h"
#include <cstring>
#include <algorithm>
#include <cmath>
#include <thread>
#include <queue>

#ifdef __ARM_NEON__
    #include <arm_neon.h>
#endif

#if PLATFORM_ANDROID
    #include <android/log.h>
    #include <oboe/Oboe.h>
    #define LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, "AudioCapture", __VA_ARGS__)
    #define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "AudioCapture", __VA_ARGS__)
#elif PLATFORM_IOS
    #include <os/log.h>
    #include <AudioUnit/AudioUnit.h>
    #include <AVFoundation/AVFoundation.h>
    #define LOGD(...) os_log(OS_LOG_DEFAULT, __VA_ARGS__)
    #define LOGE(...) os_log_error(OS_LOG_DEFAULT, __VA_ARGS__)
#else
    #define LOGD(...) printf(__VA_ARGS__)
    #define LOGE(...) fprintf(stderr, __VA_ARGS__)
#endif

// Background processing queue implementation
void AudioCapture::AudioBufferQueue::push(std::vector<float>&& buffer) {
    std::lock_guard<std::mutex> lock(mutex);
    if (buffers.size() < 10) {  // Limit queue depth to prevent memory bloat
        buffers.push_back(std::move(buffer));
    }
}

bool AudioCapture::AudioBufferQueue::pop(std::vector<float>& buffer) {
    std::lock_guard<std::mutex> lock(mutex);
    if (buffers.empty()) return false;
    buffer = std::move(buffers.front());
    buffers.erase(buffers.begin());
    return true;
}

void AudioCapture::processingThreadFunc() {
    while (m_processingThreadRunning.load()) {
        std::vector<float> buffer;
        if (m_processingQueue.pop(buffer) && m_callback) {
            m_callback(buffer.data(), buffer.size());
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
}

AudioCapture::AudioCapture() {
    m_audioBuffer.resize(AudioConfig::SAMPLES_PER_BUFFER);
}

AudioCapture::~AudioCapture() {
    stop();
    m_processingThreadRunning.store(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));  // Wait for thread
#if PLATFORM_ANDROID
    cleanupAndroid();
#elif PLATFORM_IOS
    cleanupIOS();
#endif
}

bool AudioCapture::initialize(AudioCallback callback) {
    if (!callback) {
        LOGE("Audio callback is null\n");
        return false;
    }
    
    m_callback = callback;
    
    // Start background processing thread
    m_processingThreadRunning.store(true);
    std::thread([this]() { this->processingThreadFunc(); }).detach();
    
#if PLATFORM_ANDROID
    return initializeAndroid();
#elif PLATFORM_IOS
    return initializeIOS();
#else
    LOGE("Unsupported platform for audio capture\n");
    return false;
#endif
}

bool AudioCapture::start() {
    if (m_isCapturing.load()) {
        return true;
    }
    
#if PLATFORM_ANDROID
    auto* stream = static_cast<oboe::AudioStream*>(m_oboeStream);
    if (!stream) {
        LOGE("Oboe stream not initialized\n");
        return false;
    }
    
    oboe::Result result = stream->requestStart();
    if (result != oboe::Result::OK) {
        LOGE("Failed to start Oboe stream: %s\n", oboe::convertToText(result));
        return false;
    }
    
    m_isCapturing.store(true);
    LOGD("Android audio capture started\n");
    return true;
    
#elif PLATFORM_IOS
    AudioUnit audioUnit = static_cast<AudioUnit>(m_audioUnit);
    if (!audioUnit) {
        LOGE("AudioUnit not initialized\n");
        return false;
    }
    
    OSStatus status = AudioOutputUnitStart(audioUnit);
    if (status != noErr) {
        LOGE("Failed to start AudioUnit: %d\n", status);
        return false;
    }
    
    m_isCapturing.store(true);
    LOGD("iOS audio capture started\n");
    return true;
#else
    return false;
#endif
}

bool AudioCapture::stop() {
    if (!m_isCapturing.load()) {
        return true;
    }
    
#if PLATFORM_ANDROID
    auto* stream = static_cast<oboe::AudioStream*>(m_oboeStream);
    if (stream) {
        stream->requestStop();
    }
    
#elif PLATFORM_IOS
    AudioUnit audioUnit = static_cast<AudioUnit>(m_audioUnit);
    if (audioUnit) {
        AudioOutputUnitStop(audioUnit);
    }
#endif
    
    m_isCapturing.store(false);
    LOGD("Audio capture stopped\n");
    return true;
}

// ============================================================================
// Android Implementation (Oboe)
// ============================================================================
#if PLATFORM_ANDROID

class OboeCallback : public oboe::AudioStreamDataCallback {
public:
    OboeCallback(AudioCapture* capture) : m_capture(capture) {}
    
    oboe::DataCallbackResult onAudioReady(
        oboe::AudioStream* stream,
        void* audioData,
        int32_t numFrames) override {
        
        // CRITICAL: Bounds checking to prevent buffer overflow
        const int32_t maxFrames = m_capture->m_audioBuffer.size();
        const int32_t framesToProcess = std::min(numFrames, maxFrames);
        
        if (framesToProcess == 0) {
            LOGE("Buffer size mismatch: %d frames but buffer is %zu\n", numFrames, m_capture->m_audioBuffer.size());
            return oboe::DataCallbackResult::Continue;
        }
        
        // Convert int16 to float
        auto* samples = static_cast<int16_t*>(audioData);
        for (int32_t i = 0; i < framesToProcess; ++i) {
            m_capture->m_audioBuffer[i] = samples[i] / 32768.0f;  // Normalize to [-1, 1]
        }
        
        // Calculate RMS with NEON optimization
        float rms = 0.0f;
#ifdef __ARM_NEON__
        // SIMD-accelerated RMS (4x faster)
        float32x4_t sum_vec = vdupq_n_f32(0.0f);
        int32_t i = 0;
        for (; i + 3 < framesToProcess; i += 4) {
            float32x4_t samples_vec = vld1q_f32(&m_capture->m_audioBuffer[i]);
            sum_vec = vmlaq_f32(sum_vec, samples_vec, samples_vec);
        }
        float sum = vaddvq_f32(sum_vec);
        // Handle remaining samples
        for (; i < framesToProcess; ++i) {
            float sample = m_capture->m_audioBuffer[i];
            sum += sample * sample;
        }
        rms = std::sqrt(sum / framesToProcess);
#else
        // Scalar fallback
        for (int32_t i = 0; i < framesToProcess; ++i) {
            float sample = m_capture->m_audioBuffer[i];
            rms += sample * sample;
        }
        rms = std::sqrt(rms / framesToProcess);
#endif
        
        // Update audio level (in dB)
        float levelDb = 20.0f * std::log10(rms + AudioConfig::DB_FLOOR);
        m_capture->m_audioLevel.store(levelDb);
        
        // Queue for background processing (non-blocking)
        std::vector<float> bufferCopy(m_capture->m_audioBuffer.begin(), 
                                     m_capture->m_audioBuffer.begin() + framesToProcess);
        m_capture->m_processingQueue.push(std::move(bufferCopy));
        
        return oboe::DataCallbackResult::Continue;
    }
    
private:
    AudioCapture* m_capture;
};

static OboeCallback* g_oboeCallback = nullptr;

bool AudioCapture::initializeAndroid() {
    LOGD("Initializing Oboe audio capture...\n");
    
    g_oboeCallback = new OboeCallback(this);
    
    oboe::AudioStreamBuilder builder;
    builder.setDirection(oboe::Direction::Input)
           ->setFormat(oboe::AudioFormat::I16)  // 16-bit PCM
           ->setChannelCount(AudioConfig::CHANNELS)
           ->setSampleRate(AudioConfig::SAMPLE_RATE)
           ->setSampleRateConversionQuality(oboe::SampleRateConversionQuality::Medium)
           ->setInputPreset(oboe::InputPreset::VoiceRecognition)  // AGC + noise suppression
           ->setDataCallback(g_oboeCallback);
    
    // CRITICAL: Check API level for performance mode
    if (__ANDROID_API__ >= 27) {
        builder.setPerformanceMode(oboe::PerformanceMode::LowLatency)
               ->setSharingMode(oboe::SharingMode::Exclusive);
        LOGD("Using LowLatency mode (API 27+)\\n");
    } else {
        builder.setPerformanceMode(oboe::PerformanceMode::None);
        LOGD("Using compatibility mode (API < 27)\\n");
    }
    
    oboe::AudioStream* stream = nullptr;
    oboe::Result result = builder.openStream(&stream);
    
    if (result != oboe::Result::OK) {
        LOGE("Failed to create Oboe stream: %s\n", oboe::convertToText(result));
        delete g_oboeCallback;
        return false;
    }
    
    m_oboeStream = stream;
    
    // CRITICAL: Resize buffer to match hardware capacity
    const int32_t capacity = stream->getBufferCapacityInFrames();
    m_audioBuffer.resize(capacity);
    
    LOGD("Oboe initialized: %d Hz (requested %d), %d channels, buffer: %d frames\\n",
         stream->getSampleRate(),
         AudioConfig::SAMPLE_RATE,
         stream->getChannelCount(),
         capacity);
    
    // Warn if sample rate doesn't match
    if (stream->getSampleRate() != AudioConfig::SAMPLE_RATE) {
        LOGD("WARNING: Hardware rate %d != requested %d (will resample)\\n",
             stream->getSampleRate(), AudioConfig::SAMPLE_RATE);
    }
    
    return true;
}

void AudioCapture::cleanupAndroid() {
    if (m_oboeStream) {
        auto* stream = static_cast<oboe::AudioStream*>(m_oboeStream);
        stream->close();
        delete stream;
        m_oboeStream = nullptr;
    }
    
    if (g_oboeCallback) {
        delete g_oboeCallback;
        g_oboeCallback = nullptr;
    }
}

#endif // PLATFORM_ANDROID

// ============================================================================
// iOS Implementation (AudioUnit)
// ============================================================================
#if PLATFORM_IOS

static OSStatus audioInputCallback(
    void* inRefCon,
    AudioUnitRenderActionFlags* ioActionFlags,
    const AudioTimeStamp* inTimeStamp,
    UInt32 inBusNumber,
    UInt32 inNumberFrames,
    AudioBufferList* ioData) {
    
    AudioCapture* capture = static_cast<AudioCapture*>(inRefCon);
    
    // Prepare buffer list for audio data (Apple-strict allocation)
    AudioBufferList bufferList;
    bufferList.mNumberBuffers = 1;
    bufferList.mBuffers[0] = {
        AudioConfig::CHANNELS,
        inNumberFrames * sizeof(float),
        capture->m_audioBuffer.data()
    };
    
    // Pull audio from AudioUnit
    AudioUnit audioUnit = static_cast<AudioUnit>(capture->m_audioUnit);
    OSStatus status = AudioUnitRender(
        audioUnit,
        ioActionFlags,
        inTimeStamp,
        inBusNumber,
        inNumberFrames,
        &bufferList
    );
    
    if (status != noErr) {
        return status;
    }
    
    // Calculate audio level
    float* samples = static_cast<float*>(bufferList.mBuffers[0].mData);
    float rms = 0.0f;
    for (UInt32 i = 0; i < inNumberFrames; ++i) {
        rms += samples[i] * samples[i];
    }
    rms = std::sqrt(rms / inNumberFrames);
    float levelDb = 20.0f * std::log10(rms + 1e-10f);
    capture->m_audioLevel.store(levelDb);
    
    // Call Whisper.cpp callback
    if (capture->m_callback) {
        capture->m_callback(samples, inNumberFrames);
    }
    
    return noErr;
}

bool AudioCapture::initializeIOS() {
    LOGD("Initializing iOS AudioUnit...\n");
    
    // CRITICAL: Check microphone permission
    AVAudioSession* session = [AVAudioSession sharedInstance];
    AVAudioSessionRecordPermission permission = [session recordPermission];
    
    if (permission == AVAudioSessionRecordPermissionDenied) {
        LOGE("Microphone permission denied\n");
        return false;
    } else if (permission == AVAudioSessionRecordPermissionUndetermined) {
        LOGD("Microphone permission not determined - will request on first use\n");
    }
    
    // Set audio session category
    NSError* error = nil;
    [session setCategory:AVAudioSessionCategoryRecord error:&error];
    if (error) {
        LOGE("Failed to set audio session category\n");
        return false;
    }
    
    // CRITICAL: Register interruption handler (required for App Store)
    [[NSNotificationCenter defaultCenter] 
        addObserverForName:AVAudioSessionInterruptionNotification
        object:session
        queue:nil
        usingBlock:^(NSNotification* notification) {
            NSNumber* typeNumber = notification.userInfo[AVAudioSessionInterruptionTypeKey];
            AVAudioSessionInterruptionType type = (AVAudioSessionInterruptionType)[typeNumber unsignedIntegerValue];
            
            if (type == AVAudioSessionInterruptionTypeBegan) {
                LOGD("Audio interrupted (phone call, Siri, etc.)\n");
                this->handleInterruption(true);
            } else {
                LOGD("Audio interruption ended\n");
                this->handleInterruption(false);
            }
        }];
    
    [session setActive:YES error:&error];
    if (error) {
        LOGE("Failed to activate audio session\n");
        return false;
    }
    
    // Create AudioComponentDescription for RemoteIO
    AudioComponentDescription desc;
    desc.componentType = kAudioUnitType_Output;
    desc.componentSubType = kAudioUnitSubType_RemoteIO;
    desc.componentManufacturer = kAudioUnitManufacturer_Apple;
    desc.componentFlags = 0;
    desc.componentFlagsMask = 0;
    
    AudioComponent component = AudioComponentFindNext(NULL, &desc);
    if (!component) {
        LOGE("Failed to find RemoteIO component\n");
        return false;
    }
    
    AudioUnit audioUnit;
    OSStatus status = AudioComponentInstanceNew(component, &audioUnit);
    if (status != noErr) {
        LOGE("Failed to create AudioUnit instance: %d\n", status);
        return false;
    }
    
    // Enable input on bus 1
    UInt32 enableInput = 1;
    status = AudioUnitSetProperty(
        audioUnit,
        kAudioOutputUnitProperty_EnableIO,
        kAudioUnitScope_Input,
        1,  // Input bus
        &enableInput,
        sizeof(enableInput)
    );
    
    if (status != noErr) {
        LOGE("Failed to enable input: %d\n", status);
        AudioComponentInstanceDispose(audioUnit);
        return false;
    }
    
    // Set audio format (32-bit float, mono, 16kHz)
    AudioStreamBasicDescription format;
    format.mSampleRate = AudioConfig::SAMPLE_RATE;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    format.mBytesPerPacket = sizeof(float);
    format.mFramesPerPacket = 1;
    format.mBytesPerFrame = sizeof(float);
    format.mChannelsPerFrame = AudioConfig::CHANNELS;
    format.mBitsPerChannel = 32;
    
    status = AudioUnitSetProperty(
        audioUnit,
        kAudioUnitProperty_StreamFormat,
        kAudioUnitScope_Output,
        1,  // Input bus output
        &format,
        sizeof(format)
    );
    
    if (status != noErr) {
        LOGE("Failed to set audio format: %d\n", status);
        AudioComponentInstanceDispose(audioUnit);
        return false;
    }
    
    // Set input callback
    AURenderCallbackStruct callbackStruct;
    callbackStruct.inputProc = audioInputCallback;
    callbackStruct.inputProcRefCon = this;
    
    status = AudioUnitSetProperty(
        audioUnit,
        kAudioOutputUnitProperty_SetInputCallback,
        kAudioUnitScope_Global,
        0,
        &callbackStruct,
        sizeof(callbackStruct)
    );
    
    if (status != noErr) {
        LOGE("Failed to set input callback: %d\n", status);
        AudioComponentInstanceDispose(audioUnit);
        return false;
    }
    
    // Initialize AudioUnit
    status = AudioUnitInitialize(audioUnit);
    if (status != noErr) {
        LOGE("Failed to initialize AudioUnit: %d\n", status);
        AudioComponentInstanceDispose(audioUnit);
        return false;
    }
    
    m_audioUnit = audioUnit;
    
    LOGD("iOS AudioUnit initialized: 16kHz, mono, 32-bit float\n");
    return true;
}

void AudioCapture::cleanupIOS() {
    if (m_audioUnit) {
        AudioUnit audioUnit = static_cast<AudioUnit>(m_audioUnit);
        AudioUnitUninitialize(audioUnit);
        AudioComponentInstanceDispose(audioUnit);
        m_audioUnit = nullptr;
    }
    
    // Remove interruption observer
    [[NSNotificationCenter defaultCenter] 
        removeObserver:nil 
        name:AVAudioSessionInterruptionNotification 
        object:[AVAudioSession sharedInstance]];
    
    // Deactivate audio session
    AVAudioSession* session = [AVAudioSession sharedInstance];
    [session setActive:NO error:nil];
}

void AudioCapture::handleInterruption(bool began) {
    if (began) {
        // Interruption began - stop capturing
        stop();
    } else {
        // Interruption ended - resume capturing
        start();
    }
}

#endif // PLATFORM_IOS
