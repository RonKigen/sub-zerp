import 'dart:async';
import 'package:camera/camera.dart';
import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:permission_handler/permission_handler.dart';
import '../services/subtitle_engine_ffi.dart';

class CameraService extends ChangeNotifier {
  CameraController? _controller;
  List<CameraDescription> _cameras = [];
  bool _isInitialized = false;
  bool _isStreaming = false;

  // Frame processing
  StreamSubscription<CameraImage>? _imageSubscription;
  int _frameCount = 0;
  DateTime? _lastFrameTime;

  // Performance tracking
  double _fps = 0.0;
  int _droppedFrames = 0;

  final SubtitleEngineFFI _ffi = SubtitleEngineFFI.instance;

  // Getters
  bool get isInitialized => _isInitialized;
  bool get isStreaming => _isStreaming;
  CameraController? get controller => _controller;
  double get fps => _fps;
  int get droppedFrames => _droppedFrames;

  Future<bool> initialize() async {
    try {
      // Request camera permission
      final cameraPermission = await Permission.camera.request();
      if (!cameraPermission.isGranted) {
        throw Exception('Camera permission not granted');
      }

      // Get available cameras
      _cameras = await availableCameras();
      if (_cameras.isEmpty) {
        throw Exception('No cameras found');
      }

      // Initialize with back camera (or first available)
      final camera = _cameras.firstWhere(
        (camera) => camera.lensDirection == CameraLensDirection.back,
        orElse: () => _cameras.first,
      );

      // Create controller with optimized settings for performance
      _controller = CameraController(
        camera,
        ResolutionPreset.high, // 720p for performance
        enableAudio: false, // Audio handled separately
        imageFormatGroup:
            ImageFormatGroup.yuv420, // Optimal format for processing
      );

      await _controller!.initialize();
      _isInitialized = true;
      notifyListeners();

      return true;
    } catch (e) {
      debugPrint('Camera initialization failed: $e');
      return false;
    }
  }

  Future<void> startStreaming() async {
    if (!_isInitialized || _isStreaming || _controller == null) return;

    try {
      // Start image stream with limited frame rate to prevent overload
      await _controller!.startImageStream((CameraImage image) {
        _processFrame(image);
      });

      _isStreaming = true;
      _frameCount = 0;
      _lastFrameTime = DateTime.now();
      notifyListeners();
    } catch (e) {
      debugPrint('Failed to start camera streaming: $e');
    }
  }

  Future<void> stopStreaming() async {
    if (!_isStreaming || _controller == null) return;

    try {
      await _controller!.stopImageStream();
      _isStreaming = false;
      notifyListeners();
    } catch (e) {
      debugPrint('Failed to stop camera streaming: $e');
    }
  }

  void _processFrame(CameraImage image) {
    // Frame rate limiting and performance tracking
    final now = DateTime.now();
    if (_lastFrameTime != null) {
      final timeDiff = now.difference(_lastFrameTime!).inMilliseconds;
      _fps = timeDiff > 0 ? 1000.0 / timeDiff : 0.0;
    }
    _lastFrameTime = now;
    _frameCount++;

    // Only process every 3rd frame to maintain 20fps (60/3)
    if (_frameCount % 3 != 0) {
      _droppedFrames++;
      return;
    }

    try {
      // Convert CameraImage to byte array
      final frameData = _convertYUV420ToBytes(image);

      if (frameData != null) {
        // Send frame to native engine (non-blocking)
        _ffi.setCameraFrame(frameData, image.width, image.height);
      }
    } catch (e) {
      debugPrint('Frame processing error: $e');
      _droppedFrames++;
    }
  }

  Uint8List? _convertYUV420ToBytes(CameraImage image) {
    try {
      // YUV420 format: Y plane + U plane + V plane
      final yPlane = image.planes[0];
      final uPlane = image.planes[1];
      final vPlane = image.planes[2];

      final ySize = yPlane.bytes.length;
      final uvSize = uPlane.bytes.length + vPlane.bytes.length;

      final bytes = Uint8List(ySize + uvSize);

      // Copy Y plane
      bytes.setRange(0, ySize, yPlane.bytes);

      // Copy U and V planes (check for interleaved format)
      // Most modern cameras use NV21/NV12 format (interleaved UV)
      if (uPlane.bytesPerRow == vPlane.bytesPerRow &&
          uPlane.bytesPerRow == uPlane.bytes.length) {
        // Separate U and V planes (I420 format)
        bytes.setRange(ySize, ySize + uPlane.bytes.length, uPlane.bytes);
        bytes.setRange(ySize + uPlane.bytes.length, bytes.length, vPlane.bytes);
      } else {
        // Interleaved UV (NV21/NV12 format)
        int uvIndex = ySize;
        final minLength = uPlane.bytes.length < vPlane.bytes.length
            ? uPlane.bytes.length
            : vPlane.bytes.length;

        for (int i = 0; i < minLength; i++) {
          if (uvIndex < bytes.length) {
            bytes[uvIndex++] = uPlane.bytes[i];
          }
          if (uvIndex < bytes.length) {
            bytes[uvIndex++] = vPlane.bytes[i];
          }
        }
      }

      return bytes;
    } catch (e) {
      debugPrint('YUV conversion error: $e');
      return null;
    }
  }

  Future<void> switchCamera() async {
    if (!_isInitialized || _cameras.length < 2) return;

    try {
      final wasStreaming = _isStreaming;
      if (wasStreaming) {
        await stopStreaming();
      }

      final currentCamera = _controller!.description;
      final newCamera = _cameras.firstWhere(
        (camera) => camera != currentCamera,
        orElse: () => currentCamera,
      );

      await _controller!.dispose();

      _controller = CameraController(
        newCamera,
        ResolutionPreset.high,
        enableAudio: false,
        imageFormatGroup: ImageFormatGroup.yuv420,
      );

      await _controller!.initialize();

      if (wasStreaming) {
        await startStreaming();
      }

      notifyListeners();
    } catch (e) {
      debugPrint('Camera switch failed: $e');
    }
  }

  Future<void> setResolution(ResolutionPreset preset) async {
    if (!_isInitialized) return;

    try {
      final wasStreaming = _isStreaming;
      final currentCamera = _controller!.description;

      if (wasStreaming) {
        await stopStreaming();
      }

      await _controller!.dispose();

      _controller = CameraController(
        currentCamera,
        preset,
        enableAudio: false,
        imageFormatGroup: ImageFormatGroup.yuv420,
      );

      await _controller!.initialize();

      if (wasStreaming) {
        await startStreaming();
      }

      notifyListeners();
    } catch (e) {
      debugPrint('Resolution change failed: $e');
    }
  }

  Future<Uint8List?> getCompositeFrame() async {
    if (!_isInitialized || _controller == null) return null;

    try {
      // Get composite frame from native engine
      return _ffi.getCompositeFrame(
        _controller!.value.previewSize!.width.toInt(),
        _controller!.value.previewSize!.height.toInt(),
      );
    } catch (e) {
      debugPrint('Failed to get composite frame: $e');
      return null;
    }
  }

  List<String> getAvailableResolutions() {
    return ResolutionPreset.values.map((preset) => preset.name).toList();
  }

  CameraStats getStats() {
    return CameraStats(
      fps: _fps,
      totalFrames: _frameCount,
      droppedFrames: _droppedFrames,
      resolution: _controller?.value.previewSize,
      isStreaming: _isStreaming,
    );
  }

  @override
  void dispose() {
    _imageSubscription?.cancel();
    _controller?.dispose();
    super.dispose();
  }
}

class CameraStats {
  final double fps;
  final int totalFrames;
  final int droppedFrames;
  final Size? resolution;
  final bool isStreaming;

  const CameraStats({
    required this.fps,
    required this.totalFrames,
    required this.droppedFrames,
    required this.resolution,
    required this.isStreaming,
  });

  double get dropRate => totalFrames > 0 ? droppedFrames / totalFrames : 0.0;

  @override
  String toString() {
    return 'CameraStats('
        'fps: ${fps.toStringAsFixed(1)}, '
        'frames: $totalFrames, '
        'dropped: $droppedFrames (${(dropRate * 100).toStringAsFixed(1)}%), '
        'resolution: ${resolution?.width.toInt()}x${resolution?.height.toInt()}, '
        'streaming: $isStreaming'
        ')';
  }
}
