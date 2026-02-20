// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'speech_result.dart';

// **************************************************************************
// TypeAdapterGenerator
// **************************************************************************

class SpeechResultAdapter extends TypeAdapter<SpeechResult> {
  @override
  final int typeId = 2;

  @override
  SpeechResult read(BinaryReader reader) {
    final numOfFields = reader.readByte();
    final fields = <int, dynamic>{
      for (int i = 0; i < numOfFields; i++) reader.readByte(): reader.read(),
    };
    return SpeechResult(
      text: fields[0] as String,
      detectedLanguage: fields[1] as String,
      confidence: fields[2] as double,
      timestamp: fields[3] as DateTime,
      speakerId: fields[4] as String?,
      isFinal: fields[5] as bool,
      translatedText: fields[6] as String?,
      translationConfidence: fields[7] as double?,
      isProcessed: fields[8] as bool,
      frameIndex: fields[9] as int,
      audioLevel: fields[10] as double,
    );
  }

  @override
  void write(BinaryWriter writer, SpeechResult obj) {
    writer
      ..writeByte(11)
      ..writeByte(0)
      ..write(obj.text)
      ..writeByte(1)
      ..write(obj.detectedLanguage)
      ..writeByte(2)
      ..write(obj.confidence)
      ..writeByte(3)
      ..write(obj.timestamp)
      ..writeByte(4)
      ..write(obj.speakerId)
      ..writeByte(5)
      ..write(obj.isFinal)
      ..writeByte(6)
      ..write(obj.translatedText)
      ..writeByte(7)
      ..write(obj.translationConfidence)
      ..writeByte(8)
      ..write(obj.isProcessed)
      ..writeByte(9)
      ..write(obj.frameIndex)
      ..writeByte(10)
      ..write(obj.audioLevel);
  }

  @override
  int get hashCode => typeId.hashCode;

  @override
  bool operator ==(Object other) =>
      identical(this, other) ||
      other is SpeechResultAdapter &&
          runtimeType == other.runtimeType &&
          typeId == other.typeId;
}
