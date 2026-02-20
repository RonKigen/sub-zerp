import 'dart:ffi';
import 'dart:io';
import 'dart:typed_data';
import 'package:ffi/ffi.dart';

// C function signatures
typedef InitEngineNative = Int32 Function(Int32 arenaSizeMb);
typedef InitEngineDart = int Function(int arenaSizeMb);

typedef QueueTextNative =
    Void Function(
      Pointer<Utf8> text,
      Pointer<Utf8> lang,
      Pointer<Utf8> targetLang,
      Double confidence,
      Int64 timestamp,
      Int32 speakerId,
      Int32 isFinal,
    );
typedef QueueTextDart =
    void Function(
      Pointer<Utf8> text,
      Pointer<Utf8> lang,
      Pointer<Utf8> targetLang,
      double confidence,
      int timestamp,
      int speakerId,
      int isFinal,
    );

typedef UpdateConfigNative =
    Void Function(
      Int32 fontSize,
      Int32 maxLines,
      Int32 positionY,
      Int32 opacity,
      Int32 enableDropShadow,
      Int32 enableTranslation,
      Pointer<Utf8> fontFamily,
      Uint32 textColor,
      Uint32 backgroundColor,
      Float confidenceThreshold,
    );
typedef UpdateConfigDart =
    void Function(
      int fontSize,
      int maxLines,
      int positionY,
      int opacity,
      int enableDropShadow,
      int enableTranslation,
      Pointer<Utf8> fontFamily,
      int textColor,
      int backgroundColor,
      double confidenceThreshold,
    );

typedef GetMetricsNative =
    Void Function(
      Pointer<Uint64> framesProcessed,
      Pointer<Uint64> framesDropped,
      Pointer<Float> avgRenderTime,
      Pointer<Float> avgFrameTime,
      Pointer<Int32> queueDepth,
    );
typedef GetMetricsDart =
    void Function(
      Pointer<Uint64> framesProcessed,
      Pointer<Uint64> framesDropped,
      Pointer<Float> avgRenderTime,
      Pointer<Float> avgFrameTime,
      Pointer<Int32> queueDepth,
    );

typedef SetCameraFrameNative =
    Void Function(Pointer<Uint8> frameData, Int32 width, Int32 height);
typedef SetCameraFrameDart =
    void Function(Pointer<Uint8> frameData, int width, int height);

typedef GetCompositeFrameNative = Pointer<Uint8> Function();
typedef GetCompositeFrameDart = Pointer<Uint8> Function();

typedef SetRtmpStreamingNative =
    Void Function(
      Int32 enabled,
      Pointer<Utf8> serverUrl,
      Pointer<Utf8> streamKey,
    );
typedef SetRtmpStreamingDart =
    void Function(
      int enabled,
      Pointer<Utf8> serverUrl,
      Pointer<Utf8> streamKey,
    );

typedef ShutdownEngineNative = Void Function();
typedef ShutdownEngineDart = void Function();

class SubtitleEngineFFI {
  static SubtitleEngineFFI? _instance;
  late final DynamicLibrary _dylib;

  // Function pointers
  late final InitEngineDart _initEngine;
  late final QueueTextDart _queueText;
  late final UpdateConfigDart _updateConfig;
  late final GetMetricsDart _getMetrics;
  late final SetCameraFrameDart _setCameraFrame;
  late final GetCompositeFrameDart _getCompositeFrame;
  late final SetRtmpStreamingDart _setRtmpStreaming;
  late final ShutdownEngineDart _shutdownEngine;

  SubtitleEngineFFI._internal();

  static SubtitleEngineFFI get instance {
    _instance ??= SubtitleEngineFFI._internal();
    return _instance!;
  }

  bool get isInitialized => _dylib.handle != nullptr;

  Future<bool> initialize() async {
    try {
      // Load the dynamic library
      if (Platform.isWindows) {
        _dylib = DynamicLibrary.open('subtitle_engine.dll');
      } else if (Platform.isLinux) {
        _dylib = DynamicLibrary.open('libsubtitle_engine.so');
      } else if (Platform.isMacOS) {
        _dylib = DynamicLibrary.open('libsubtitle_engine.dylib');
      } else {
        throw UnsupportedError('Platform not supported');
      }

      // Bind functions
      _initEngine = _dylib.lookupFunction<InitEngineNative, InitEngineDart>(
        'init_engine',
      );
      _queueText = _dylib.lookupFunction<QueueTextNative, QueueTextDart>(
        'queue_text',
      );
      _updateConfig = _dylib
          .lookupFunction<UpdateConfigNative, UpdateConfigDart>(
            'update_config',
          );
      _getMetrics = _dylib.lookupFunction<GetMetricsNative, GetMetricsDart>(
        'get_metrics',
      );
      _setCameraFrame = _dylib
          .lookupFunction<SetCameraFrameNative, SetCameraFrameDart>(
            'set_camera_frame',
          );
      _getCompositeFrame = _dylib
          .lookupFunction<GetCompositeFrameNative, GetCompositeFrameDart>(
            'get_composite_frame',
          );
      _setRtmpStreaming = _dylib
          .lookupFunction<SetRtmpStreamingNative, SetRtmpStreamingDart>(
            'set_rtmp_streaming',
          );
      _shutdownEngine = _dylib
          .lookupFunction<ShutdownEngineNative, ShutdownEngineDart>(
            'shutdown_engine',
          );

      return true;
    } catch (e) {
      print('Failed to load subtitle engine: $e');
      return false;
    }
  }

  bool initEngine({int arenaSizeMb = 50}) {
    if (!isInitialized) return false;
    return _initEngine(arenaSizeMb) == 1;
  }

  void queueText({
    required String text,
    required String lang,
    required String targetLang,
    required double confidence,
    required int timestamp,
    int speakerId = 0,
    bool isFinal = false,
  }) {
    if (!isInitialized) return;

    final textPtr = text.toNativeUtf8();
    final langPtr = lang.toNativeUtf8();
    final targetLangPtr = targetLang.toNativeUtf8();

    try {
      _queueText(
        textPtr,
        langPtr,
        targetLangPtr,
        confidence,
        timestamp,
        speakerId,
        isFinal ? 1 : 0,
      );
    } finally {
      calloc.free(textPtr);
      calloc.free(langPtr);
      calloc.free(targetLangPtr);
    }
  }

  void updateConfig({
    required int fontSize,
    required int maxLines,
    required int positionY,
    required int opacity,
    required bool enableDropShadow,
    required bool enableTranslation,
    required String fontFamily,
    required int textColor,
    required int backgroundColor,
    required double confidenceThreshold,
  }) {
    if (!isInitialized) return;

    final fontFamilyPtr = fontFamily.toNativeUtf8();
    try {
      _updateConfig(
        fontSize,
        maxLines,
        positionY,
        opacity,
        enableDropShadow ? 1 : 0,
        enableTranslation ? 1 : 0,
        fontFamilyPtr,
        textColor,
        backgroundColor,
        confidenceThreshold,
      );
    } finally {
      calloc.free(fontFamilyPtr);
    }
  }

  PerformanceMetrics getMetrics() {
    if (!isInitialized) {
      return PerformanceMetrics(
        framesProcessed: 0,
        framesDropped: 0,
        avgRenderTime: 0.0,
        avgFrameTime: 0.0,
        queueDepth: 0,
      );
    }

    final framesProcessedPtr = calloc<Uint64>();
    final framesDroppedPtr = calloc<Uint64>();
    final avgRenderTimePtr = calloc<Float>();
    final avgFrameTimePtr = calloc<Float>();
    final queueDepthPtr = calloc<Int32>();

    try {
      _getMetrics(
        framesProcessedPtr,
        framesDroppedPtr,
        avgRenderTimePtr,
        avgFrameTimePtr,
        queueDepthPtr,
      );

      return PerformanceMetrics(
        framesProcessed: framesProcessedPtr.value,
        framesDropped: framesDroppedPtr.value,
        avgRenderTime: avgRenderTimePtr.value,
        avgFrameTime: avgFrameTimePtr.value,
        queueDepth: queueDepthPtr.value,
      );
    } finally {
      calloc.free(framesProcessedPtr);
      calloc.free(framesDroppedPtr);
      calloc.free(avgRenderTimePtr);
      calloc.free(avgFrameTimePtr);
      calloc.free(queueDepthPtr);
    }
  }

  void setCameraFrame(Uint8List frameData, int width, int height) {
    if (!isInitialized) return;

    final framePtr = calloc<Uint8>(frameData.length);
    try {
      final bytes = framePtr.asTypedList(frameData.length);
      bytes.setAll(0, frameData);
      _setCameraFrame(framePtr, width, height);
    } finally {
      calloc.free(framePtr);
    }
  }

  Uint8List? getCompositeFrame(int width, int height) {
    if (!isInitialized) return null;

    final framePtr = _getCompositeFrame();
    if (framePtr == nullptr) return null;

    // YUV420 format: Y + U/2 + V/2
    final frameSize = width * height * 3 ~/ 2;
    return framePtr.asTypedList(frameSize);
  }

  void setRtmpStreaming({
    required bool enabled,
    required String serverUrl,
    required String streamKey,
  }) {
    if (!isInitialized) return;

    final serverUrlPtr = serverUrl.toNativeUtf8();
    final streamKeyPtr = streamKey.toNativeUtf8();

    try {
      _setRtmpStreaming(enabled ? 1 : 0, serverUrlPtr, streamKeyPtr);
    } finally {
      calloc.free(serverUrlPtr);
      calloc.free(streamKeyPtr);
    }
  }

  void shutdown() {
    if (!isInitialized) return;
    _shutdownEngine();
  }
}

class PerformanceMetrics {
  final int framesProcessed;
  final int framesDropped;
  final double avgRenderTime;
  final double avgFrameTime;
  final int queueDepth;

  const PerformanceMetrics({
    required this.framesProcessed,
    required this.framesDropped,
    required this.avgRenderTime,
    required this.avgFrameTime,
    required this.queueDepth,
  });

  double get dropRate =>
      framesProcessed > 0 ? framesDropped / framesProcessed : 0.0;
  double get fps => avgFrameTime > 0 ? 1000.0 / avgFrameTime : 0.0;

  @override
  String toString() {
    return 'PerformanceMetrics('
        'processed: $framesProcessed, '
        'dropped: $framesDropped, '
        'drop rate: ${(dropRate * 100).toStringAsFixed(2)}%, '
        'fps: ${fps.toStringAsFixed(1)}, '
        'render time: ${avgRenderTime.toStringAsFixed(2)}ms'
        ')';
  }
}
