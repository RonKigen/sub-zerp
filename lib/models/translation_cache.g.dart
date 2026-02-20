// GENERATED CODE - DO NOT MODIFY BY HAND

part of 'translation_cache.dart';

// **************************************************************************
// TypeAdapterGenerator
// **************************************************************************

class TranslationCacheAdapter extends TypeAdapter<TranslationCache> {
  @override
  final int typeId = 1;

  @override
  TranslationCache read(BinaryReader reader) {
    final numOfFields = reader.readByte();
    final fields = <int, dynamic>{
      for (int i = 0; i < numOfFields; i++) reader.readByte(): reader.read(),
    };
    return TranslationCache(
      sourceText: fields[4] as String,
      sourceLang: fields[5] as String,
      targetLang: fields[6] as String,
      translatedText: fields[1] as String,
      confidence: fields[7] as double,
      hitCount: fields[3] as int,
      isUserVerified: fields[9] as bool,
      lastUsed: fields[2] as DateTime?,
      createdAt: fields[8] as DateTime?,
    )..key = fields[0] as String;
  }

  @override
  void write(BinaryWriter writer, TranslationCache obj) {
    writer
      ..writeByte(10)
      ..writeByte(0)
      ..write(obj.key)
      ..writeByte(1)
      ..write(obj.translatedText)
      ..writeByte(2)
      ..write(obj.lastUsed)
      ..writeByte(3)
      ..write(obj.hitCount)
      ..writeByte(4)
      ..write(obj.sourceText)
      ..writeByte(5)
      ..write(obj.sourceLang)
      ..writeByte(6)
      ..write(obj.targetLang)
      ..writeByte(7)
      ..write(obj.confidence)
      ..writeByte(8)
      ..write(obj.createdAt)
      ..writeByte(9)
      ..write(obj.isUserVerified);
  }

  @override
  int get hashCode => typeId.hashCode;

  @override
  bool operator ==(Object other) =>
      identical(this, other) ||
      other is TranslationCacheAdapter &&
          runtimeType == other.runtimeType &&
          typeId == other.typeId;
}
