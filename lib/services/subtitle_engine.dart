import 'dart:async';
import 'package:flutter/foundation.dart';
import 'package:flutter_riverpod/flutter_riverpod.dart';
import 'package:hive_flutter/hive_flutter.dart';
import '../models/models.dart';
import '../services/subtitle_engine_ffi.dart';
import '../services/audio_processor.dart';
import '../services/translation_service.dart';

// Providers
final subtitleEngineProvider = ChangeNotifierProvider<SubtitleEngine>((ref) {
  return SubtitleEngine();
});

final configProvider = StateProvider<SubtitleConfig>((ref) {
  return SubtitleConfig();
});

final performanceMetricsProvider = StreamProvider<PerformanceMetrics>((ref) {
  final engine = ref.watch(subtitleEngineProvider);
  return engine.metricsStream;
});

class SubtitleEngine extends ChangeNotifier {
  // Core services
  final SubtitleEngineFFI _ffi = SubtitleEngineFFI.instance;
  final AudioProcessor _audioProcessor = AudioProcessor();
  final TranslationService _translationService = TranslationService.instance;

  // State
  bool _isInitialized = false;
  bool _isListening = false;
  SubtitleConfig _config = SubtitleConfig();

  // Hive boxes
  late Box<SubtitleConfig> _configBox;
  late Box<TranslationCache> _cacheBox;

  // Streams
  final StreamController<PerformanceMetrics> _metricsController =
      StreamController<PerformanceMetrics>.broadcast();
  final StreamController<SpeechResult> _speechController =
      StreamController<SpeechResult>.broadcast();
  final StreamController<String> _statusController =
      StreamController<String>.broadcast();

  // Subscriptions
  StreamSubscription<SpeechResult>? _speechSubscription;
  StreamSubscription<TranslationResult>? _translationSubscription;
  Timer? _metricsTimer;

  // Ring buffer for performance monitoring
  final List<int> _timestampBuffer = List.filled(300, 0);
  int _bufferIndex = 0;
  int _lastUIUpdate = 0;

  // Getters
  bool get isInitialized => _isInitialized;
  bool get isListening => _isListening;
  SubtitleConfig get config => _config;
  Stream<PerformanceMetrics> get metricsStream => _metricsController.stream;
  Stream<SpeechResult> get speechStream => _speechController.stream;
  Stream<String> get statusStream => _statusController.stream;

  Future<bool> initialize() async {
    try {
      _updateStatus('Initializing Hive database...');

      // Initialize Hive
      await Hive.initFlutter();

      // Register adapters
      if (!Hive.isAdapterRegistered(0)) {
        Hive.registerAdapter(SubtitleConfigAdapter());
      }
      if (!Hive.isAdapterRegistered(1)) {
        Hive.registerAdapter(TranslationCacheAdapter());
      }
      if (!Hive.isAdapterRegistered(2)) {
        Hive.registerAdapter(SpeechResultAdapter());
      }

      // Open boxes in background isolate to avoid UI freeze
      _configBox = await Hive.openBox<SubtitleConfig>('config');
      _cacheBox = await Hive.openBox<TranslationCache>('translations');

      _updateStatus('Loading configuration...');

      // Load configuration
      await _loadConfiguration();

      _updateStatus('Initializing FFI engine...');

      // Initialize FFI
      if (!await _ffi.initialize()) {
        throw Exception('Failed to initialize FFI engine');
      }

      if (!_ffi.initEngine()) {
        throw Exception('Failed to start native engine');
      }

      _updateStatus('Initializing audio processing...');

      // Initialize audio processor
      if (!await _audioProcessor.initialize()) {
        throw Exception('Failed to initialize audio processor');
      }

      _updateStatus('Initializing translation service...');

      // Initialize translation service
      if (!await _translationService.initialize()) {
        throw Exception('Failed to initialize translation service');
      }

      _updateStatus('Setting up streams...');

      // Setup streams
      _setupStreams();

      // Update native configuration
      _updateNativeConfig();

      // Start metrics monitoring
      _startMetricsMonitoring();

      _isInitialized = true;
      _updateStatus('Ready');
      notifyListeners();

      return true;
    } catch (e) {
      _updateStatus('Initialization failed: $e');
      debugPrint('SubtitleEngine initialization failed: $e');
      return false;
    }
  }

  Future<void> _loadConfiguration() async {
    // Load from Hive or create default
    final savedConfig = _configBox.get('current');
    if (savedConfig != null) {
      _config = savedConfig;
    } else {
      _config = SubtitleConfig();
      await _saveConfiguration();
    }

    // Pre-warm translation cache
    await _preWarmTranslationCache();
  }

  Future<void> _saveConfiguration() async {
    await _configBox.put('current', _config);
  }

  Future<void> _preWarmTranslationCache() async {
    // Load frequently used translations from cache
    final hotTranslations = _cacheBox.values
        .where((cache) => cache.hitCount > 5)
        .take(100)
        .toList();

    debugPrint('Pre-warmed ${hotTranslations.length} translation entries');
  }

  void _setupStreams() {
    // Speech results from audio processor (includes language detection)
    _speechSubscription = _audioProcessor.speechStream.listen((result) {
      _handleSpeechResult(result);
    });

    // Translation results from translation service
    _translationSubscription = _translationService.translationResults.listen((
      result,
    ) {
      _handleTranslationResult(result);
    });
  }

  void _handleSpeechResult(SpeechResult result) {
    // Update timestamp buffer
    _timestampBuffer[_bufferIndex] = DateTime.now().millisecondsSinceEpoch;
    _bufferIndex = (_bufferIndex + 1) % _timestampBuffer.length;

    // Check confidence threshold
    if (!result.shouldDisplay(_config.confidenceThreshold)) {
      return;
    }

    // Queue for translation if enabled
    if (_config.enableTranslation &&
        result.detectedLanguage != _config.targetLanguage) {
      _translationService.translateText(
        text: result.text,
        sourceLang: result.detectedLanguage,
        targetLang: _config.targetLanguage,
      );
    }

    // Queue text to native engine (non-blocking)
    _ffi.queueText(
      text: result.translatedText ?? result.text,
      lang: result.detectedLanguage,
      targetLang: _config.targetLanguage,
      confidence: result.confidence,
      timestamp: result.timestamp.millisecondsSinceEpoch,
      speakerId: 0,
      isFinal: result.isFinal,
    );

    // Emit to listeners
    _speechController.add(result);
  }

  void _handleTranslationResult(TranslationResult result) {
    // Update the speech result with translation
    // This would typically be matched with the original speech result
    debugPrint('Translation: ${result.sourceText} -> ${result.translatedText}');
  }

  void _updateNativeConfig() {
    _ffi.updateConfig(
      fontSize: _config.subtitleFontSize,
      maxLines: _config.maxSubtitleLines,
      positionY: _config.subtitlePositionY,
      opacity: _config.subtitleOpacity,
      enableDropShadow: _config.enableDropShadow,
      enableTranslation: _config.enableTranslation,
      fontFamily: _config.fontFamily,
      textColor: _parseColor(_config.textColorHex),
      backgroundColor: _parseColor(_config.backgroundColorHex),
      confidenceThreshold: _config.confidenceThreshold,
    );
  }

  int _parseColor(String hexColor) {
    // Convert hex color string to int (ARGB format)
    final hex = hexColor.replaceFirst('#', '');
    return int.parse(hex, radix: 16);
  }

  void _startMetricsMonitoring() {
    _metricsTimer = Timer.periodic(const Duration(milliseconds: 500), (_) {
      final metrics = _ffi.getMetrics();
      _metricsController.add(metrics);
    });
  }

  Future<void> startListening() async {
    if (!_isInitialized || _isListening) return;

    try {
      await _audioProcessor.startListening();
      _isListening = true;
      _updateStatus('Listening...');
      notifyListeners();
    } catch (e) {
      _updateStatus('Failed to start listening: $e');
    }
  }

  Future<void> stopListening() async {
    if (!_isListening) return;

    await _audioProcessor.stopListening();
    _isListening = false;
    _updateStatus('Ready');
    notifyListeners();
  }

  Future<void> updateConfiguration(SubtitleConfig newConfig) async {
    _config = newConfig;
    await _saveConfiguration();
    _updateNativeConfig();
    notifyListeners();
  }

  void enableRTMPStreaming({
    required bool enabled,
    String serverUrl = '',
    String streamKey = '',
  }) {
    _ffi.setRtmpStreaming(
      enabled: enabled,
      serverUrl: serverUrl,
      streamKey: streamKey,
    );
  }

  void _updateStatus(String status) {
    _statusController.add(status);
    debugPrint('SubtitleEngine: $status');
  }

  @override
  void dispose() {
    _isListening = false;
    _isInitialized = false;

    // Cancel subscriptions
    _speechSubscription?.cancel();
    _translationSubscription?.cancel();
    _metricsTimer?.cancel();

    // Close streams
    _metricsController.close();
    _speechController.close();
    _statusController.close();

    // Dispose services
    _audioProcessor.dispose();
    _translationService.dispose();
    _ffi.shutdown();

    super.dispose();
  }
}
