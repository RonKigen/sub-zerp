import 'package:hive/hive.dart';

part 'speech_result.g.dart';

@HiveType(typeId: 2)
class SpeechResult extends HiveObject {
  @HiveField(0)
  late String text;

  @HiveField(1)
  late String detectedLanguage;

  @HiveField(2)
  late double confidence;

  @HiveField(3)
  late DateTime timestamp;

  @HiveField(4)
  late String? speakerId;

  @HiveField(5)
  late bool isFinal; // Whether this is a final or partial result

  @HiveField(6)
  late String? translatedText;

  @HiveField(7)
  late double? translationConfidence;

  @HiveField(8)
  late bool isProcessed; // Whether C++ layer has processed this

  @HiveField(9)
  late int frameIndex; // For synchronization with video frames

  @HiveField(10)
  late double audioLevel; // Audio amplitude when this was spoken

  SpeechResult({
    required this.text,
    required this.detectedLanguage,
    required this.confidence,
    required this.timestamp,
    this.speakerId,
    this.isFinal = false,
    this.translatedText,
    this.translationConfidence,
    this.isProcessed = false,
    this.frameIndex = 0,
    this.audioLevel = 0.0,
  });

  // Duration since this result was created
  Duration get age => DateTime.now().difference(timestamp);

  // Whether this result should be displayed (confidence above threshold)
  bool shouldDisplay(double threshold) =>
      confidence >= threshold && text.isNotEmpty;

  // Create a copy with updated fields
  SpeechResult copyWith({
    String? text,
    String? detectedLanguage,
    double? confidence,
    DateTime? timestamp,
    String? speakerId,
    bool? isFinal,
    String? translatedText,
    double? translationConfidence,
    bool? isProcessed,
    int? frameIndex,
    double? audioLevel,
  }) {
    return SpeechResult(
      text: text ?? this.text,
      detectedLanguage: detectedLanguage ?? this.detectedLanguage,
      confidence: confidence ?? this.confidence,
      timestamp: timestamp ?? this.timestamp,
      speakerId: speakerId ?? this.speakerId,
      isFinal: isFinal ?? this.isFinal,
      translatedText: translatedText ?? this.translatedText,
      translationConfidence:
          translationConfidence ?? this.translationConfidence,
      isProcessed: isProcessed ?? this.isProcessed,
      frameIndex: frameIndex ?? this.frameIndex,
      audioLevel: audioLevel ?? this.audioLevel,
    );
  }

  @override
  String toString() {
    return 'SpeechResult($detectedLanguage, ${(confidence * 100).toStringAsFixed(1)}%): "$text"';
  }

  // Factory method for creating from map
  static SpeechResult fromMap(Map<String, dynamic> map) {
    return SpeechResult(
      text: map['text'],
      detectedLanguage: map['detectedLanguage'],
      confidence: map['confidence'],
      timestamp: DateTime.fromMillisecondsSinceEpoch(map['timestamp']),
      speakerId: map['speakerId'],
      isFinal: map['isFinal'],
      translatedText: map['translatedText'],
      translationConfidence: map['translationConfidence'],
      isProcessed: map['isProcessed'],
      frameIndex: map['frameIndex'],
      audioLevel: map['audioLevel'],
    );
  }

  // Convert to map for serialization
  Map<String, dynamic> toMap() {
    return {
      'text': text,
      'detectedLanguage': detectedLanguage,
      'confidence': confidence,
      'timestamp': timestamp.millisecondsSinceEpoch,
      'speakerId': speakerId,
      'isFinal': isFinal,
      'translatedText': translatedText,
      'translationConfidence': translationConfidence,
      'isProcessed': isProcessed,
      'frameIndex': frameIndex,
      'audioLevel': audioLevel,
    };
  }
}
