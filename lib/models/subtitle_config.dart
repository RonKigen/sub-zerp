import 'package:hive/hive.dart';

part 'subtitle_config.g.dart';

@HiveType(typeId: 0)
class SubtitleConfig extends HiveObject {
  @HiveField(0)
  String targetLanguage;

  @HiveField(1)
  bool enableSpeakerDiarization;

  @HiveField(2)
  Map<String, String> speakerNames;

  @HiveField(3)
  int subtitleFontSize;

  @HiveField(4)
  List<String> enabledLanguages;

  @HiveField(5)
  bool enableDropShadow;

  @HiveField(6)
  String fontFamily;

  @HiveField(7)
  int subtitleOpacity; // 0-255

  @HiveField(8)
  bool enableAutoLanguageDetection;

  @HiveField(9)
  double audioSensitivity; // 0.0-1.0

  @HiveField(10)
  int maxSubtitleLines;

  @HiveField(11)
  bool enableRTMPStreaming;

  @HiveField(12)
  String rtmpServerUrl;

  @HiveField(13)
  String rtmpStreamKey;

  @HiveField(14)
  bool enableTranslation;

  @HiveField(15)
  int subtitlePositionY; // Pixels from bottom

  @HiveField(16)
  bool enableProfanityFilter;

  @HiveField(17)
  double confidenceThreshold; // Minimum confidence to display

  @HiveField(18)
  bool enableTimestamps;

  @HiveField(19)
  String backgroundColorHex; // e.g., "#80000000" for semi-transparent black

  @HiveField(20)
  String textColorHex; // e.g., "#FFFFFF" for white

  SubtitleConfig({
    this.targetLanguage = 'es',
    this.enableSpeakerDiarization = true,
    this.speakerNames = const {},
    this.subtitleFontSize = 24,
    this.enabledLanguages = const ['en', 'es', 'fr', 'de', 'pt', 'it'],
    this.enableDropShadow = true,
    this.fontFamily = 'Roboto',
    this.subtitleOpacity = 220,
    this.enableAutoLanguageDetection = true,
    this.audioSensitivity = 0.7,
    this.maxSubtitleLines = 3,
    this.enableRTMPStreaming = false,
    this.rtmpServerUrl = '',
    this.rtmpStreamKey = '',
    this.enableTranslation = true,
    this.subtitlePositionY = 100,
    this.enableProfanityFilter = false,
    this.confidenceThreshold = 0.6,
    this.enableTimestamps = false,
    this.backgroundColorHex = '#80000000',
    this.textColorHex = '#FFFFFF',
  });

  // Copy with method for immutable updates
  SubtitleConfig copyWith({
    String? targetLanguage,
    bool? enableSpeakerDiarization,
    Map<String, String>? speakerNames,
    int? subtitleFontSize,
    List<String>? enabledLanguages,
    bool? enableDropShadow,
    String? fontFamily,
    int? subtitleOpacity,
    bool? enableAutoLanguageDetection,
    double? audioSensitivity,
    int? maxSubtitleLines,
    bool? enableRTMPStreaming,
    String? rtmpServerUrl,
    String? rtmpStreamKey,
    bool? enableTranslation,
    int? subtitlePositionY,
    bool? enableProfanityFilter,
    double? confidenceThreshold,
    bool? enableTimestamps,
    String? backgroundColorHex,
    String? textColorHex,
  }) {
    return SubtitleConfig(
      targetLanguage: targetLanguage ?? this.targetLanguage,
      enableSpeakerDiarization:
          enableSpeakerDiarization ?? this.enableSpeakerDiarization,
      speakerNames: speakerNames ?? this.speakerNames,
      subtitleFontSize: subtitleFontSize ?? this.subtitleFontSize,
      enabledLanguages: enabledLanguages ?? this.enabledLanguages,
      enableDropShadow: enableDropShadow ?? this.enableDropShadow,
      fontFamily: fontFamily ?? this.fontFamily,
      subtitleOpacity: subtitleOpacity ?? this.subtitleOpacity,
      enableAutoLanguageDetection:
          enableAutoLanguageDetection ?? this.enableAutoLanguageDetection,
      audioSensitivity: audioSensitivity ?? this.audioSensitivity,
      maxSubtitleLines: maxSubtitleLines ?? this.maxSubtitleLines,
      enableRTMPStreaming: enableRTMPStreaming ?? this.enableRTMPStreaming,
      rtmpServerUrl: rtmpServerUrl ?? this.rtmpServerUrl,
      rtmpStreamKey: rtmpStreamKey ?? this.rtmpStreamKey,
      enableTranslation: enableTranslation ?? this.enableTranslation,
      subtitlePositionY: subtitlePositionY ?? this.subtitlePositionY,
      enableProfanityFilter:
          enableProfanityFilter ?? this.enableProfanityFilter,
      confidenceThreshold: confidenceThreshold ?? this.confidenceThreshold,
      enableTimestamps: enableTimestamps ?? this.enableTimestamps,
      backgroundColorHex: backgroundColorHex ?? this.backgroundColorHex,
      textColorHex: textColorHex ?? this.textColorHex,
    );
  }

  @override
  String toString() {
    return 'SubtitleConfig(targetLanguage: $targetLanguage, fontSize: $subtitleFontSize)';
  }
}
