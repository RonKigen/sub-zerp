import 'dart:async';
import 'dart:isolate';
import 'package:hive/hive.dart';
import 'package:google_mlkit_translation/google_mlkit_translation.dart';
import 'package:collection/collection.dart';
import '../models/models.dart';

class TranslationService {
  static TranslationService? _instance;

  late Box<TranslationCache> _cacheBox;
  final Map<String, OnDeviceTranslator> _translators = {};
  final Map<String, DateTime> _lastUsed = {};

  // LRU cache management
  static const int _maxCacheSize = 10000;
  static const Duration _translatorTimeout = Duration(minutes: 5);

  Isolate? _translationIsolate;
  SendPort? _isolateSendPort;
  ReceivePort? _isolateReceivePort;

  final StreamController<TranslationResult> _resultController =
      StreamController<TranslationResult>.broadcast();

  TranslationService._internal();

  static TranslationService get instance {
    _instance ??= TranslationService._internal();
    return _instance!;
  }

  Stream<TranslationResult> get translationResults => _resultController.stream;

  Future<bool> initialize() async {
    try {
      // Open Hive cache box
      _cacheBox = await Hive.openBox<TranslationCache>('translation_cache');

      // Clean up old cache entries
      await _cleanupCache();

      // Start translation isolate
      await _startTranslationIsolate();

      return true;
    } catch (e) {
      print('TranslationService initialization failed: $e');
      return false;
    }
  }

  Future<void> _startTranslationIsolate() async {
    _isolateReceivePort = ReceivePort();

    _translationIsolate = await Isolate.spawn(
      _translationIsolateEntryPoint,
      _isolateReceivePort!.sendPort,
    );

    _isolateReceivePort!.listen((message) {
      if (message is Map<String, dynamic>) {
        switch (message['type']) {
          case 'translationResult':
            _handleTranslationResult(message['data']);
            break;
          case 'ready':
            _isolateSendPort = message['sendPort'];
            print('Translation isolate ready');
            break;
        }
      }
    });
  }

  void _handleTranslationResult(Map<String, dynamic> data) {
    final result = TranslationResult.fromMap(data);

    // Cache the result
    _cacheTranslation(
      result.sourceText,
      result.sourceLang,
      result.targetLang,
      result.translatedText,
      result.confidence,
    );

    _resultController.add(result);
  }

  Future<String?> translateText({
    required String text,
    required String sourceLang,
    required String targetLang,
  }) async {
    if (text.isEmpty || sourceLang == targetLang) {
      return text;
    }

    // Check cache first
    final cacheKey = TranslationCache.generateKeyStatic(
      text,
      sourceLang,
      targetLang,
    );
    final cached = _cacheBox.get(cacheKey);

    if (cached != null) {
      cached.incrementHit();
      return cached.translatedText;
    }

    // Send to isolate for processing
    _isolateSendPort?.send({
      'type': 'translate',
      'text': text,
      'sourceLang': sourceLang,
      'targetLang': targetLang,
      'timestamp': DateTime.now().millisecondsSinceEpoch,
    });

    return null; // Will be delivered via stream
  }

  void _cacheTranslation(
    String sourceText,
    String sourceLang,
    String targetLang,
    String translatedText,
    double confidence,
  ) {
    try {
      final cache = TranslationCache(
        sourceText: sourceText,
        sourceLang: sourceLang,
        targetLang: targetLang,
        translatedText: translatedText,
        confidence: confidence,
      );

      _cacheBox.put(cache.key, cache);

      // Trigger LRU cleanup if needed
      if (_cacheBox.length > _maxCacheSize) {
        _performLRUCleanup();
      }
    } catch (e) {
      print('Cache storage error: $e');
    }
  }

  Future<void> _cleanupCache() async {
    final keysToDelete = <String>[];

    for (final key in _cacheBox.keys) {
      final cache = _cacheBox.get(key);
      if (cache?.isStale() ?? true) {
        keysToDelete.add(key);
      }
    }

    for (final key in keysToDelete) {
      await _cacheBox.delete(key);
    }

    print('Cleaned up ${keysToDelete.length} stale cache entries');
  }

  void _performLRUCleanup() {
    final allEntries = _cacheBox.values.toList();
    allEntries.sort((a, b) => a.lruScore.compareTo(b.lruScore));

    // Remove bottom 20% of entries
    final entriesToRemove = (allEntries.length * 0.2).round();
    for (int i = 0; i < entriesToRemove; i++) {
      _cacheBox.delete(allEntries[i].key);
    }

    print('LRU cleanup: removed $entriesToRemove entries');
  }

  List<String> getSupportedLanguages() {
    return [
      'en',
      'es',
      'fr',
      'de',
      'it',
      'pt',
      'ru',
      'ja',
      'ko',
      'zh',
      'ar',
      'hi',
      'tr',
      'pl',
      'nl',
      'sv',
      'da',
      'no',
      'fi',
      'cs',
    ];
  }

  CacheStatistics getCacheStatistics() {
    final entries = _cacheBox.values;
    final totalHits = entries.fold<int>(
      0,
      (sum, cache) => sum + cache.hitCount,
    );
    final verifiedCount = entries.where((cache) => cache.isUserVerified).length;

    return CacheStatistics(
      totalEntries: entries.length,
      totalHits: totalHits,
      verifiedEntries: verifiedCount,
      averageConfidence: entries.isEmpty
          ? 0.0
          : entries.fold<double>(0, (sum, cache) => sum + cache.confidence) /
                entries.length,
    );
  }

  void dispose() {
    _translationIsolate?.kill(priority: Isolate.immediate);
    _isolateReceivePort?.close();
    _resultController.close();

    // Clean up translators
    for (final translator in _translators.values) {
      translator.close();
    }
    _translators.clear();
  }
}

// Isolate entry point for translation processing
void _translationIsolateEntryPoint(SendPort mainSendPort) async {
  final receivePort = ReceivePort();

  mainSendPort.send({'type': 'ready', 'sendPort': receivePort.sendPort});

  final Map<String, OnDeviceTranslator> translators = {};
  final Map<String, DateTime> lastUsed = {};

  receivePort.listen((message) async {
    if (message is Map<String, dynamic> && message['type'] == 'translate') {
      final text = message['text'] as String;
      final sourceLang = message['sourceLang'] as String;
      final targetLang = message['targetLang'] as String;
      final timestamp = message['timestamp'] as int;

      try {
        final translatorKey = '${sourceLang}_$targetLang';

        // Get or create translator
        OnDeviceTranslator? translator = translators[translatorKey];
        if (translator == null) {
          translator = OnDeviceTranslator(
            sourceLanguage: TranslateLanguage.values.firstWhere(
              (lang) => lang.bcpCode == sourceLang,
              orElse: () => TranslateLanguage.english,
            ),
            targetLanguage: TranslateLanguage.values.firstWhere(
              (lang) => lang.bcpCode == targetLang,
              orElse: () => TranslateLanguage.spanish,
            ),
          );

          translators[translatorKey] = translator;
        }

        lastUsed[translatorKey] = DateTime.now();

        // Perform translation
        final translatedText = await translator.translateText(text);

        final result = TranslationResult(
          sourceText: text,
          translatedText: translatedText,
          sourceLang: sourceLang,
          targetLang: targetLang,
          confidence: 0.9, // ML-Kit doesn't provide confidence scores
          timestamp: DateTime.fromMillisecondsSinceEpoch(timestamp),
        );

        mainSendPort.send({
          'type': 'translationResult',
          'data': result.toMap(),
        });

        // Clean up old translators
        _cleanupOldTranslators(translators, lastUsed);
      } catch (e) {
        print('Translation error: $e');
      }
    }
  });
}

void _cleanupOldTranslators(
  Map<String, OnDeviceTranslator> translators,
  Map<String, DateTime> lastUsed,
) {
  final now = DateTime.now();
  final keysToRemove = <String>[];

  for (final entry in lastUsed.entries) {
    if (now.difference(entry.value) > const Duration(minutes: 5)) {
      keysToRemove.add(entry.key);
    }
  }

  for (final key in keysToRemove) {
    translators[key]?.close();
    translators.remove(key);
    lastUsed.remove(key);
  }
}

class TranslationResult {
  final String sourceText;
  final String translatedText;
  final String sourceLang;
  final String targetLang;
  final double confidence;
  final DateTime timestamp;

  const TranslationResult({
    required this.sourceText,
    required this.translatedText,
    required this.sourceLang,
    required this.targetLang,
    required this.confidence,
    required this.timestamp,
  });

  Map<String, dynamic> toMap() {
    return {
      'sourceText': sourceText,
      'translatedText': translatedText,
      'sourceLang': sourceLang,
      'targetLang': targetLang,
      'confidence': confidence,
      'timestamp': timestamp.millisecondsSinceEpoch,
    };
  }

  static TranslationResult fromMap(Map<String, dynamic> map) {
    return TranslationResult(
      sourceText: map['sourceText'],
      translatedText: map['translatedText'],
      sourceLang: map['sourceLang'],
      targetLang: map['targetLang'],
      confidence: map['confidence'],
      timestamp: DateTime.fromMillisecondsSinceEpoch(map['timestamp']),
    );
  }
}

class CacheStatistics {
  final int totalEntries;
  final int totalHits;
  final int verifiedEntries;
  final double averageConfidence;

  const CacheStatistics({
    required this.totalEntries,
    required this.totalHits,
    required this.verifiedEntries,
    required this.averageConfidence,
  });

  double get hitRate => totalEntries > 0 ? totalHits / totalEntries : 0.0;
  double get verificationRate =>
      totalEntries > 0 ? verifiedEntries / totalEntries : 0.0;
}
