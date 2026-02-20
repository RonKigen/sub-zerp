import 'package:hive/hive.dart';
import 'dart:convert';
import 'package:crypto/crypto.dart';

part 'translation_cache.g.dart';

@HiveType(typeId: 1)
class TranslationCache extends HiveObject {
  @HiveField(0)
  @override
  late String key; // hash of "sourceText+sourceLang+targetLang"

  @HiveField(1)
  late String translatedText;

  @HiveField(2)
  late DateTime lastUsed;

  @HiveField(3)
  late int hitCount;

  @HiveField(4)
  late String sourceText;

  @HiveField(5)
  late String sourceLang;

  @HiveField(6)
  late String targetLang;

  @HiveField(7)
  late double confidence; // Original translation confidence

  @HiveField(8)
  late DateTime createdAt;

  @HiveField(9)
  late bool isUserVerified; // User confirmed this translation

  TranslationCache({
    required this.sourceText,
    required this.sourceLang,
    required this.targetLang,
    required this.translatedText,
    this.confidence = 0.0,
    this.hitCount = 0,
    this.isUserVerified = false,
    DateTime? lastUsed,
    DateTime? createdAt,
  }) {
    lastUsed = lastUsed ?? DateTime.now();
    createdAt = createdAt ?? DateTime.now();
    key = _generateKey(sourceText, sourceLang, targetLang);
  }

  static String _generateKey(
    String sourceText,
    String sourceLang,
    String targetLang,
  ) {
    final combined = '$sourceText|$sourceLang|$targetLang'.toLowerCase();
    final bytes = utf8.encode(combined);
    final digest = sha256.convert(bytes);
    return digest.toString();
  }

  static String generateKeyStatic(
    String sourceText,
    String sourceLang,
    String targetLang,
  ) {
    return _generateKey(sourceText, sourceLang, targetLang);
  }

  void incrementHit() {
    hitCount++;
    lastUsed = DateTime.now();
    save(); // Save to Hive immediately
  }

  void markAsVerified() {
    isUserVerified = true;
    save();
  }

  // Check if this cache entry is stale and should be evicted
  bool isStale({Duration maxAge = const Duration(days: 30)}) {
    return DateTime.now().difference(lastUsed) > maxAge;
  }

  // Score for LRU eviction (higher = more valuable)
  double get lruScore {
    final daysSinceUsed = DateTime.now().difference(lastUsed).inDays;
    final ageWeight = 1.0 / (1.0 + daysSinceUsed * 0.1);
    final hitWeight = hitCount * 0.1;
    final verifiedWeight = isUserVerified ? 5.0 : 1.0;

    return ageWeight + hitWeight + verifiedWeight;
  }

  @override
  String toString() {
    return 'TranslationCache($sourceLang->$targetLang: "$sourceText" = "$translatedText", hits: $hitCount)';
  }

  // Factory constructor for creating from existing key
  factory TranslationCache.fromKey(
    String key,
    String translatedText, {
    required String sourceText,
    required String sourceLang,
    required String targetLang,
    double confidence = 0.0,
    int hitCount = 0,
    bool isUserVerified = false,
    DateTime? lastUsed,
    DateTime? createdAt,
  }) {
    return TranslationCache(
      sourceText: sourceText,
      sourceLang: sourceLang,
      targetLang: targetLang,
      translatedText: translatedText,
      confidence: confidence,
      hitCount: hitCount,
      isUserVerified: isUserVerified,
      lastUsed: lastUsed,
      createdAt: createdAt,
    );
  }
}
