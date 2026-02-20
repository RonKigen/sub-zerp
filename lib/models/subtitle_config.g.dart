// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'subtitle_config.dart';

// **************************************************************************
// TypeAdapterGenerator
// **************************************************************************

class SubtitleConfigAdapter extends TypeAdapter<SubtitleConfig> {
  @override
  final int typeId = 0;

  @override
  SubtitleConfig read(BinaryReader reader) {
    final numOfFields = reader.readByte();
    final fields = <int, dynamic>{
      for (int i = 0; i < numOfFields; i++) reader.readByte(): reader.read(),
    };
    return SubtitleConfig(
      targetLanguage: fields[0] as String,
      enableSpeakerDiarization: fields[1] as bool,
      speakerNames: (fields[2] as Map).cast<String, String>(),
      subtitleFontSize: fields[3] as int,
      enabledLanguages: (fields[4] as List).cast<String>(),
      enableDropShadow: fields[5] as bool,
      fontFamily: fields[6] as String,
      subtitleOpacity: fields[7] as int,
      enableAutoLanguageDetection: fields[8] as bool,
      audioSensitivity: fields[9] as double,
      maxSubtitleLines: fields[10] as int,
      enableRTMPStreaming: fields[11] as bool,
      rtmpServerUrl: fields[12] as String,
      rtmpStreamKey: fields[13] as String,
      enableTranslation: fields[14] as bool,
      subtitlePositionY: fields[15] as int,
      enableProfanityFilter: fields[16] as bool,
      confidenceThreshold: fields[17] as double,
      enableTimestamps: fields[18] as bool,
      backgroundColorHex: fields[19] as String,
      textColorHex: fields[20] as String,
    );
  }

  @override
  void write(BinaryWriter writer, SubtitleConfig obj) {
    writer
      ..writeByte(21)
      ..writeByte(0)
      ..write(obj.targetLanguage)
      ..writeByte(1)
      ..write(obj.enableSpeakerDiarization)
      ..writeByte(2)
      ..write(obj.speakerNames)
      ..writeByte(3)
      ..write(obj.subtitleFontSize)
      ..writeByte(4)
      ..write(obj.enabledLanguages)
      ..writeByte(5)
      ..write(obj.enableDropShadow)
      ..writeByte(6)
      ..write(obj.fontFamily)
      ..writeByte(7)
      ..write(obj.subtitleOpacity)
      ..writeByte(8)
      ..write(obj.enableAutoLanguageDetection)
      ..writeByte(9)
      ..write(obj.audioSensitivity)
      ..writeByte(10)
      ..write(obj.maxSubtitleLines)
      ..writeByte(11)
      ..write(obj.enableRTMPStreaming)
      ..writeByte(12)
      ..write(obj.rtmpServerUrl)
      ..writeByte(13)
      ..write(obj.rtmpStreamKey)
      ..writeByte(14)
      ..write(obj.enableTranslation)
      ..writeByte(15)
      ..write(obj.subtitlePositionY)
      ..writeByte(16)
      ..write(obj.enableProfanityFilter)
      ..writeByte(17)
      ..write(obj.confidenceThreshold)
      ..writeByte(18)
      ..write(obj.enableTimestamps)
      ..writeByte(19)
      ..write(obj.backgroundColorHex)
      ..writeByte(20)
      ..write(obj.textColorHex);
  }

  @override
  int get hashCode => typeId.hashCode;

  @override
  bool operator ==(Object other) =>
      identical(this, other) ||
      other is SubtitleConfigAdapter &&
          runtimeType == other.runtimeType &&
          typeId == other.typeId;
}
